#pragma once

#include "TransferBatch.hpp"

#include <cmath>

namespace cuda_transfer
{
enum Reason : std::uint32_t
{
    EndpointFailure = 1u << 0,
    LambertFailure = 1u << 1,
    IllConditioned = 1u << 2,
    BranchBirth = 1u << 3,
    ReferenceRisk = 1u << 4,
    CloseWinner = 1u << 5,
    NearNormal = 1u << 6,
    NearException = 1u << 7,
    OutsideQualification = 1u << 8
};

struct Summary
{
    TransferResult transfer;
    std::uint32_t reasons;
    int winner;
    int counts[2];
    int failedBranches;
};

struct Limits
{
    double startDays, normalMps, exceptionMps;
};

// Exact existing policy comparisons. Uncertainty is handled separately.
inline DeltaVClassification classification(Limits limits, double value, bool published)
{
    if (!std::isfinite(value) || value < 0 || !std::isfinite(limits.normalMps) || limits.normalMps < 0 ||
        !std::isfinite(limits.exceptionMps) || limits.exceptionMps < limits.normalMps)
    {
        return DeltaVClassification::Infeasible;
    }
    if (value <= limits.normalMps) { return DeltaVClassification::Normal; }
    if (value <= limits.exceptionMps + (published ? 1e-6 : 0.0)) { return DeltaVClassification::Exception; }
    return DeltaVClassification::Infeasible;
}
}
