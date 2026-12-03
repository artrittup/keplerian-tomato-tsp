#pragma once

#include "CudaTransferResult.hpp"
#include "OrbitalPropagation.hpp"

#include <memory>
#include <vector>

namespace cuda_transfer
{
struct Times
{
    double h2dMs, propagationMs, lambertMs, d2hMs, syncMs;
};

class Batch
{
public:
    Batch(const std::vector<orbit::Elements> &orbits, Limits limits, std::size_t capacity);
    ~Batch();

    // A single synchronous caller on the construction device. Over-budget slots stay untouched.
    TransferBatchProgress evaluate(const TransferBatchQuery *queries, Summary *results, std::size_t count,
                                   std::size_t callAllowance, Times *times = nullptr);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
