#include "CudaTransferBatch.hpp"
#include "TransferMath.cuh"

#include <cuda_runtime.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace cuda_transfer
{
namespace
{
using Clock = std::chrono::steady_clock;
constexpr unsigned threads = 128;
static_assert(sizeof(TransferBatchQuery) == 24 && sizeof(Summary) == 40);
static_assert(sizeof(detail::Endpoints) == 112 && sizeof(orbit::detail::PreparedOrbit) == 112);
static_assert(std::is_trivially_copyable_v<TransferBatchQuery> && std::is_trivially_copyable_v<Summary>);

void check(cudaError_t code, const char *operation)
{
    if (code != cudaSuccess) { throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(code)); }
}

unsigned blocks(std::size_t n) { return static_cast<unsigned>((n + threads - 1) / threads); }

template <class T, bool Pinned = false>
struct Buffer
{
    explicit Buffer(std::size_t n)
    {
        if (!n) { return; }
        void *memory = nullptr;
        if constexpr (Pinned) { check(cudaMallocHost(&memory, n*sizeof(T)), "allocate pinned transfer buffer"); }
        else { check(cudaMalloc(&memory, n*sizeof(T)), "allocate device transfer buffer"); }
        data = static_cast<T *>(memory);
    }
    ~Buffer()
    {
        if constexpr (Pinned) { if (data) { cudaFreeHost(data); } }
        else { if (data) { cudaFree(data); } }
    }
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;
    T *data = nullptr;
};

struct Stream
{
    Stream() { check(cudaStreamCreateWithFlags(&value, cudaStreamNonBlocking), "create transfer stream"); }
    ~Stream() { cudaStreamDestroy(value); }
    cudaStream_t value{};
};

struct Event
{
    Event() { check(cudaEventCreate(&value), "create transfer event"); }
    ~Event() { cudaEventDestroy(value); }
    cudaEvent_t value{};
};

std::size_t checked(std::size_t count)
{
    if (count == 0 || count > INT_MAX) { throw std::invalid_argument("Invalid CUDA transfer capacity or orbit count"); }
    return count;
}

std::size_t checkedOrbits(const std::vector<orbit::Elements> &orbits, double start)
{
    if (std::any_of(orbits.begin(), orbits.end(), [=](const auto &o) { return o.referenceDays != start; }))
    {
        throw std::invalid_argument("Orbit reference epochs must equal the problem start epoch");
    }
    return checked(orbits.size());
}

__global__ void prepare(const orbit::Elements *orbits, orbit::detail::PreparedOrbit *out, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x}*blockDim.x + threadIdx.x;
    if (i < count) { out[i] = orbit::detail::prepare(orbits[i]); }
}

__global__ void propagate(const TransferBatchQuery *q, const orbit::detail::PreparedOrbit *orbits,
                          std::size_t orbitCount, double start, detail::Endpoints *out, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x}*blockDim.x + threadIdx.x;
    if (i < count) { out[i] = detail::endpoints(q[i], orbits, orbitCount, start); }
}

__global__ void solve(const detail::Endpoints *in, Summary *out, Limits limits, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x}*blockDim.x + threadIdx.x;
    if (i < count) { out[i] = detail::transfer(in[i], limits); }
}
}

struct Batch::Impl
{
    Impl(const std::vector<orbit::Elements> &orbits, Limits rules, std::size_t requested)
        : capacity(checked(requested)), orbitCount(checkedOrbits(orbits, rules.startDays)), limits(rules), table(orbitCount),
          queries(capacity), endpoints(capacity), results(capacity), pinnedQueries(capacity), pinnedResults(capacity)
    {
        Buffer<orbit::Elements> upload(orbitCount);
        check(cudaMemcpy(upload.data, orbits.data(), orbitCount * sizeof(orbit::Elements), cudaMemcpyHostToDevice),
              "upload orbit table");
        prepare<<<blocks(orbitCount), threads, 0, stream.value>>>(upload.data, table.data, orbitCount);
        check(cudaGetLastError(), "launch orbit preparation");
        check(cudaStreamSynchronize(stream.value), "complete orbit preparation");
    }

    void mark(int i) { check(cudaEventRecord(events[i].value, stream.value), "record transfer event"); }
    double ms(int i)
    {
        float value;
        check(cudaEventElapsedTime(&value, events[i].value, events[i+1].value), "read transfer event");
        return value;
    }

    const std::size_t capacity, orbitCount;
    const Limits limits;
    Stream stream;
    Event events[5];
    Buffer<orbit::detail::PreparedOrbit> table;
    Buffer<TransferBatchQuery> queries;
    Buffer<detail::Endpoints> endpoints;
    Buffer<Summary> results;
    Buffer<TransferBatchQuery, true> pinnedQueries;
    Buffer<Summary, true> pinnedResults;
};

Batch::Batch(const std::vector<orbit::Elements> &orbits, Limits limits, std::size_t capacity)
    : impl_(std::make_unique<Impl>(orbits, limits, capacity)) {}
Batch::~Batch() = default;

TransferBatchProgress Batch::evaluate(const TransferBatchQuery *queries, Summary *results, std::size_t count,
                                      std::size_t callAllowance, Times *times)
{
    if (times) { *times = {}; }
    const auto n = std::min(count, callAllowance);
    if (!n) { return {}; }
    auto &p = *impl_;
    if (n > p.capacity || !queries || !results) { throw std::invalid_argument("Invalid transfer batch buffers or size"); }

    const auto inputBytes = n*sizeof(TransferBatchQuery), outputBytes = n*sizeof(Summary);
    const auto stream = p.stream.value;
    std::memcpy(p.pinnedQueries.data, queries, inputBytes);
    try
    {
        if (times) { p.mark(0); }
        check(cudaMemcpyAsync(p.queries.data, p.pinnedQueries.data, inputBytes, cudaMemcpyHostToDevice, stream),
              "upload transfer queries");
        if (times) { p.mark(1); }
        propagate<<<blocks(n), threads, 0, stream>>>(p.queries.data, p.table.data, p.orbitCount, p.limits.startDays,
                                                     p.endpoints.data, n);
        check(cudaGetLastError(), "launch transfer propagation");
        if (times) { p.mark(2); }
        solve<<<blocks(n), threads, 0, stream>>>(p.endpoints.data, p.results.data, p.limits, n);
        check(cudaGetLastError(), "launch transfer Lambert");
        if (times) { p.mark(3); }
        check(cudaMemcpyAsync(p.pinnedResults.data, p.results.data, outputBytes, cudaMemcpyDeviceToHost, stream),
              "read transfer summaries");
        if (times) { p.mark(4); }
        const auto before = times ? Clock::now() : Clock::time_point{};
        check(cudaStreamSynchronize(stream), "complete transfer batch");
        if (times)
        {
            const auto sync = std::chrono::duration<double, std::milli>(Clock::now()-before).count();
            *times = {p.ms(0), p.ms(1), p.ms(2), p.ms(3), sync};
        }
    }
    catch (...)
    {
        cudaStreamSynchronize(stream);
        throw;
    }
    std::memcpy(results, p.pinnedResults.data, outputBytes);
    return {n, n};
}
}
