#pragma once

#include "TransferBatch.hpp"

#include <filesystem>
#include <iosfwd>
#include <memory>

class Problem;

// Optional Windows worker. The same immutable Problem is used for GPU inputs and CPU retries.
class HybridTransferBatch final : public TransferBatchEvaluator
{
public:
    HybridTransferBatch(const Problem &problem, const std::filesystem::path &worker,
                        std::size_t capacity, std::size_t minimumGpuQueries, std::size_t matrixMinimumGpuQueries);
    ~HybridTransferBatch() override;

    std::size_t minimumPreferredBatch() const noexcept override;
    TransferBatchProgress evaluate(const TransferBatchQuery *queries, TransferResult *results,
                                   std::size_t count, std::size_t callAllowance) const override;
    void stage(bool scheduling);
    void report(std::ostream &out, std::size_t logicalCalls) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
