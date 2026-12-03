#include "CudaLambert.hpp"
#include "LambertMath.cuh"

#include <cuda_runtime.h>

#include <array>
#include <cstring>
#include <climits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace lambert
{
namespace
{
constexpr unsigned threads = 128;
static_assert(std::is_trivially_copyable_v<Query> && std::is_trivially_copyable_v<Result> &&
              std::is_trivially_copyable_v<Candidate>);

void check(cudaError_t code, const char *operation)
{
    if (code != cudaSuccess) { throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(code)); }
}

template <bool Diagnose>
__global__ void evaluateBatch(const Query *queries, Result *results, Candidate *candidates, std::size_t count)
{
    const auto i = std::size_t{blockIdx.x} * blockDim.x + threadIdx.x;
    if (i < count)
    {
        results[i] = detail::evaluate(queries[i], Diagnose ? candidates + i*slotCount : nullptr);
    }
}

template <class T, bool Pinned>
class Buffer
{
public:
    explicit Buffer(std::size_t count)
    {
        if (count == 0) { return; }
        void *memory = nullptr;
        if constexpr (Pinned) { check(cudaMallocHost(&memory, count*sizeof(T)), "allocate pinned buffer"); }
        else { check(cudaMalloc(&memory, count*sizeof(T)), "allocate device buffer"); }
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
    T *data = nullptr;
};

struct Stream
{
    Stream() { check(cudaStreamCreateWithFlags(&value, cudaStreamNonBlocking), "create Lambert stream"); }
    ~Stream() { cudaStreamDestroy(value); }
    cudaStream_t value{};
};

struct Event
{
    Event() { check(cudaEventCreate(&value), "create Lambert event"); }
    ~Event() { cudaEventDestroy(value); }
    cudaEvent_t value{};
};

std::size_t bounded(std::size_t capacity, bool diagnostics)
{
    if (capacity == 0 || capacity > INT_MAX || (diagnostics && capacity > 1024))
    {
        throw std::invalid_argument("Unsupported Lambert batch capacity");
    }
    return capacity;
}
}

struct CudaLambert::Impl
{
    Impl(std::size_t count, bool diagnostic)
        : capacity(bounded(count, diagnostic)), detailed(diagnostic),
          in(capacity), out(capacity), branches(detailed ? capacity*slotCount : 0),
          stagingIn(capacity), stagingOut(capacity), stagingBranches(detailed ? capacity*slotCount : 0) {}

    void mark(int i) { check(cudaEventRecord(events[i].value, stream.value), "record Lambert event"); }

    double elapsed(int i)
    {
        float ms = 0;
        check(cudaEventElapsedTime(&ms, events[i].value, events[i+1].value), "read Lambert event");
        return ms;
    }

    const std::size_t capacity;
    const bool detailed;
    Stream stream;
    std::array<Event, 4> events;
    Buffer<Query, false> in;
    Buffer<Result, false> out;
    Buffer<Candidate, false> branches;
    Buffer<Query, true> stagingIn;
    Buffer<Result, true> stagingOut;
    Buffer<Candidate, true> stagingBranches;
};

CudaLambert::CudaLambert(std::size_t capacity, bool diagnostics)
    : impl_(std::make_unique<Impl>(capacity, diagnostics)) {}
CudaLambert::~CudaLambert() = default;

void CudaLambert::evaluate(const Query *queries, Result *results, std::size_t count,
                           Candidate *candidates, Times *times)
{
    if (times) { *times = {}; }
    if (count == 0) { return; }
    auto &p = *impl_;
    if (count > p.capacity || !queries || !results || p.detailed != (candidates != nullptr))
    {
        throw std::invalid_argument("Missing Lambert buffer, incorrect diagnostic mode or exceeded capacity");
    }
    const auto queryBytes = count * sizeof(Query), resultBytes = count * sizeof(Result);
    const auto candidateBytes = count * slotCount * sizeof(Candidate);
    const auto blocks = static_cast<unsigned>((count + threads - 1) / threads);
    const auto stream = p.stream.value;
    std::memcpy(p.stagingIn.data, queries, queryBytes);
    try
    {
        if (times) { p.mark(0); }
        check(cudaMemcpyAsync(p.in.data, p.stagingIn.data, queryBytes, cudaMemcpyHostToDevice, stream),
              "upload Lambert inputs");
        if (times) { p.mark(1); }
        if (p.detailed)
        {
            evaluateBatch<true><<<blocks, threads, 0, stream>>>(p.in.data, p.out.data, p.branches.data, count);
        }
        else
        {
            evaluateBatch<false><<<blocks, threads, 0, stream>>>(p.in.data, p.out.data, nullptr, count);
        }
        check(cudaGetLastError(), "launch Lambert batch");
        if (times) { p.mark(2); }
        check(cudaMemcpyAsync(p.stagingOut.data, p.out.data, resultBytes, cudaMemcpyDeviceToHost, stream),
              "read Lambert results");
        if (p.detailed)
        {
            check(cudaMemcpyAsync(p.stagingBranches.data, p.branches.data, candidateBytes, cudaMemcpyDeviceToHost,
                                  stream), "read Lambert branches");
        }
        if (times) { p.mark(3); }
        check(cudaStreamSynchronize(stream), "complete Lambert batch");
    }
    catch (...)
    {
        cudaStreamSynchronize(stream);
        throw;
    }
    if (times) { *times = {p.elapsed(0), p.elapsed(1), p.elapsed(2)}; }
    std::memcpy(results, p.stagingOut.data, resultBytes);
    if (p.detailed) { std::memcpy(candidates, p.stagingBranches.data, candidateBytes); }
}
}
