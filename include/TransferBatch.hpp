#pragma once

#include "TransferSolver.hpp"

#include <cstddef>
#include <cstdint>

struct TransferQuery
{
    std::uint32_t source;
    std::uint32_t destination;
    double departureDays; // Absolute MJD2000 epoch.
    double flightDays;
};

struct TransferBatchProgress
{
    std::size_t completed;
    std::size_t orbitalCalls;
};

class TransferBatchEvaluator
{
public:
    virtual ~TransferBatchEvaluator() = default;

    // Buffers have count slots. Results correspond to queries in original order.
    // Complete a prefix within callAllowance, leaving other output slots untouched.
    // Empty or zero-budget calls may use null buffers. Backend-wide errors throw.
    virtual TransferBatchProgress evaluate(const TransferQuery *queries, TransferResult *results,
                                           std::size_t count, std::size_t callAllowance) const = 0;
};
