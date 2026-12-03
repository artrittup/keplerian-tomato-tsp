#pragma once

#include "CudaTransferResult.hpp"
#include "OrbitalPropagation.hpp"

#include <cstddef>
#include <type_traits>

// Windows x64 C ABI. All memory ownership stays with the allocating compiler.
// Caller arrays are borrowed only during the call, and no exception crosses it.
namespace cuda_optimizer_abi
{
struct Timing
{
    double h2dMs, propagationMs, lambertMs, d2hMs, syncMs;
};

using Open = void *(*)(const orbit::Elements *, std::uint32_t, cuda_transfer::Limits, std::uint32_t);
using Run = int (*)(void *, const TransferBatchQuery *, cuda_transfer::Summary *, std::uint32_t, Timing *);
using Close = void (*)(void *);

static_assert(sizeof(TransferBatchQuery) == 24 && offsetof(TransferBatchQuery, departureDays) == 8);
static_assert(sizeof(orbit::Elements) == 56 && sizeof(cuda_transfer::Limits) == 24);
static_assert(sizeof(TransferResult) == 16 && offsetof(TransferResult, deltaVMps) == 8 && sizeof(TransferStatus) == 4);
static_assert(sizeof(cuda_transfer::Summary) == 40 && offsetof(cuda_transfer::Summary, reasons) == 16);
static_assert(sizeof(Timing) == 40);
static_assert(std::is_trivially_copyable_v<TransferBatchQuery> &&
              std::is_trivially_copyable_v<cuda_transfer::Summary> &&
              std::is_trivially_copyable_v<orbit::Elements>);
}
