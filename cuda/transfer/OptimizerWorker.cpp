#include "CudaOptimizerAbi.hpp"
#include "CudaTransferBatch.hpp"

extern "C" __declspec(dllexport) void *kttsp_cuda_open_v1(const orbit::Elements *orbits, std::uint32_t count,
                                                          cuda_transfer::Limits limits, std::uint32_t capacity)
{
    try
    {
        if (!orbits || count == 0 || capacity == 0) { return nullptr; }
        return new cuda_transfer::Batch({orbits, orbits + count}, limits, capacity);
    }
    catch (...) { return nullptr; }
}

extern "C" __declspec(dllexport) int kttsp_cuda_run_v1(void *context, const TransferBatchQuery *queries,
                                                       cuda_transfer::Summary *results, std::uint32_t count,
                                                       cuda_optimizer_abi::Timing *timing)
{
    try
    {
        if (!context || !timing) { return 0; }
        cuda_transfer::Times times{};
        const auto progress = static_cast<cuda_transfer::Batch *>(context)->evaluate(queries, results, count, count, &times);
        *timing = {times.h2dMs, times.propagationMs, times.lambertMs, times.d2hMs, times.syncMs};
        return progress.completed == count && progress.orbitalCalls == count;
    }
    catch (...) { return 0; }
}

extern "C" __declspec(dllexport) void kttsp_cuda_close_v1(void *context)
{
    delete static_cast<cuda_transfer::Batch *>(context);
}
