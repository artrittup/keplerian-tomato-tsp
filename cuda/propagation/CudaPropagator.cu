#include "CudaPropagator.hpp"
#include "PropagationMath.cuh"

#include <cuda_runtime.h>

#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace orbit
{
namespace
{
constexpr unsigned blockSize = 128;
static_assert(std::is_trivially_copyable_v<Query> && std::is_trivially_copyable_v<State> &&
              std::is_trivially_copyable_v<Elements>);

void check(cudaError_t code, const char *operation)
{
    if (code != cudaSuccess)
    {
        throw std::runtime_error(std::string(operation) + " failed: " + cudaGetErrorString(code));
    }
}

unsigned blocks(std::size_t count)
{
    return static_cast<unsigned>((count + blockSize - 1) / blockSize);
}

__global__ void prepareTable(const Elements *elements, detail::PreparedOrbit *table, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x} * blockDim.x + threadIdx.x;
    if (i < count) { table[i] = detail::prepare(elements[i]); }
}

__global__ void evaluateTable(const detail::PreparedOrbit *table, std::size_t orbitCount,
                              const Query *queries, State *states, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x} * blockDim.x + threadIdx.x;
    if (i >= count) { return; }
    const auto query = queries[i];
    states[i] = query.orbitIndex < orbitCount
        ? detail::propagate(table[query.orbitIndex], query.epochDays)
        : State{Status::InvalidInput, {}, {}};
}

template <class T, bool Pinned = false>
class Buffer
{
public:
    explicit Buffer(std::size_t count)
    {
        void *memory = nullptr;
        if (count > 0)
        {
            if constexpr (Pinned) { check(cudaMallocHost(&memory, count * sizeof(T)), "cudaMallocHost"); }
            else { check(cudaMalloc(&memory, count * sizeof(T)), "cudaMalloc"); }
        }
        data = static_cast<T *>(memory);
    }
    ~Buffer()
    {
        if (!data) { return; }
        if constexpr (Pinned) { cudaFreeHost(data); }
        else { cudaFree(data); }
    }
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;
    T *data;
};

struct Stream
{
    Stream() { check(cudaStreamCreateWithFlags(&value, cudaStreamNonBlocking), "cudaStreamCreate"); }
    ~Stream() { cudaStreamDestroy(value); }
    cudaStream_t value{};
};

struct Event
{
    Event() { check(cudaEventCreate(&value), "cudaEventCreate"); }
    ~Event() { cudaEventDestroy(value); }
    cudaEvent_t value{};
};

std::size_t checkedCount(std::size_t count)
{
    if (count > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        throw std::invalid_argument("CUDA propagation count exceeds supported range");
    }
    return count;
}
}

struct CudaPropagator::Impl
{
    Impl(const std::vector<Elements> &orbits, std::size_t maxBatch)
        : capacity(checkedCount(maxBatch)), orbitCount(checkedCount(orbits.size())), table(orbitCount),
          deviceQueries(capacity), deviceStates(capacity), hostQueries(capacity), hostStates(capacity)
    {
        if (orbitCount == 0) { return; }
        const Buffer<Elements> input(orbitCount);
        check(cudaMemcpy(input.data, orbits.data(), orbitCount * sizeof(Elements), cudaMemcpyHostToDevice),
              "orbit upload");
        prepareTable<<<blocks(orbitCount), blockSize, 0, stream.value>>>(input.data, table.data, orbitCount);
        check(cudaGetLastError(), "orbit preparation launch");
        check(cudaStreamSynchronize(stream.value), "orbit table preparation");
    }

    void mark(std::size_t index)
    {
        check(cudaEventRecord(events[index].value, stream.value), "cudaEventRecord");
    }

    double elapsed(std::size_t start)
    {
        float ms;
        check(cudaEventElapsedTime(&ms, events[start].value, events[start + 1].value), "cudaEventElapsedTime");
        return ms;
    }

    std::size_t capacity, orbitCount;
    Stream stream;
    std::array<Event, 4> events;
    Buffer<detail::PreparedOrbit> table;
    Buffer<Query> deviceQueries;
    Buffer<State> deviceStates;
    Buffer<Query, true> hostQueries;
    Buffer<State, true> hostStates;
};

CudaPropagator::CudaPropagator(const std::vector<Elements> &orbits, std::size_t capacity)
    : impl_(std::make_unique<Impl>(orbits, capacity)) {}

CudaPropagator::~CudaPropagator() = default;

void CudaPropagator::evaluate(const Query *queries, State *states, std::size_t count, CudaTimes *times)
{
    if (times) { *times = {}; }
    if (count == 0) { return; }
    auto &p = *impl_;
    if (count > p.capacity || !queries || !states)
    {
        throw std::invalid_argument("CUDA propagation batch exceeds capacity or lacks a buffer");
    }

    std::memcpy(p.hostQueries.data, queries, count * sizeof(Query));
    try
    {
        if (times) { p.mark(0); }
        check(cudaMemcpyAsync(p.deviceQueries.data, p.hostQueries.data, count * sizeof(Query),
                              cudaMemcpyHostToDevice, p.stream.value), "query upload");
        if (times) { p.mark(1); }
        evaluateTable<<<blocks(count), blockSize, 0, p.stream.value>>>(
            p.table.data, p.orbitCount, p.deviceQueries.data, p.deviceStates.data, count);
        check(cudaGetLastError(), "propagation launch");
        if (times) { p.mark(2); }
        check(cudaMemcpyAsync(p.hostStates.data, p.deviceStates.data, count * sizeof(State),
                              cudaMemcpyDeviceToHost, p.stream.value), "state readback");
        if (times) { p.mark(3); }
        check(cudaStreamSynchronize(p.stream.value), "propagation and readback");
    }
    catch (...)
    {
        // Drain submitted copies before the staging buffers can be reused or freed.
        cudaStreamSynchronize(p.stream.value);
        throw;
    }
    if (times) { *times = {p.elapsed(0), p.elapsed(1), p.elapsed(2)}; }
    std::memcpy(states, p.hostStates.data, count * sizeof(State));
}
}
