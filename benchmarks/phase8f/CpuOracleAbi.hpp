#pragma once

#include "CudaTransferResult.hpp"
#include "OrbitalPropagation.hpp"

#include <cstddef>
#include <type_traits>

namespace cuda_transfer
{
// Windows x64 C boundary. DLL owns the opaque context, caller owns the arrays.
struct Reference
{
    double deltaV;
    std::uint32_t status;
    std::int32_t winner;
    std::int32_t counts[2];
    std::int32_t failedBranches;
    std::uint32_t auditMismatch;
};

using OpenOracle = int (*)(const orbit::Elements *, std::uint32_t, const Limits *, void **) noexcept;
using CloseOracle = void (*)(void *) noexcept;
using EvaluateOracle = int (*)(void *, const TransferBatchQuery *, Reference *, std::uint32_t, std::uint32_t) noexcept;

inline TransferResult authoritative(const Reference &reference)
{
    return {static_cast<TransferStatus>(reference.status), reference.deltaV};
}

static_assert(sizeof(Reference) == 32 && offsetof(Reference, winner) == 12 &&
              offsetof(Reference, auditMismatch) == 28);
static_assert(sizeof(TransferBatchQuery) == 24 && offsetof(TransferBatchQuery, departureDays) == 8 &&
              offsetof(TransferBatchQuery, flightDays) == 16);
static_assert(sizeof(Limits) == 24 && sizeof(orbit::Elements) == 56);
static_assert(std::is_standard_layout_v<Reference> && std::is_trivially_copyable_v<Reference> &&
              std::is_standard_layout_v<TransferBatchQuery> && std::is_trivially_copyable_v<TransferBatchQuery> &&
              std::is_standard_layout_v<orbit::Elements> && sizeof(double) == 8);
}
