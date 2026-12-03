#pragma once

#include "Problem.hpp"
#include "TransferBatch.hpp"

class CpuTransferBatch final : public TransferBatchEvaluator
{
public:
    explicit CpuTransferBatch(const Problem &problem) : problem_(problem) {}

    TransferBatchProgress evaluate(const TransferBatchQuery *queries, TransferResult *results,
                                   std::size_t count, std::size_t callAllowance) const override;

private:
    const Problem problem_;
};
