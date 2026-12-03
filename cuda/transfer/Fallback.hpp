#pragma once

#include "CudaTransferResult.hpp"

#include <stdexcept>
#include <vector>

namespace cuda_transfer
{
struct VerificationProgress
{
    std::size_t completed;
    std::size_t cpuCalls;
};

class Fallback
{
public:
    explicit Fallback(std::size_t capacity) : capacity_(capacity)
    {
        pending_.reserve(capacity);
        slots_.reserve(capacity);
        answers_.reserve(capacity);
    }

    // Keep the raw result for any unverified suffix. A separate CPU allowance caps physical retries.
    template <class Oracle>
    VerificationProgress verify(const TransferBatchQuery *queries, Summary *results, std::size_t count,
                                std::size_t cpuAllowance, Oracle &&oracle)
    {
        if (count > capacity_ || (count && (!queries || !results)))
        {
            throw std::invalid_argument("Invalid CPU reevaluation buffers or size");
        }
        pending_.clear();
        slots_.clear();
        std::size_t prefix = 0;
        for (; prefix < count; ++prefix)
        {
            if (results[prefix].reasons == 0) { continue; }
            if (pending_.size() == cpuAllowance) { break; }
            pending_.push_back(queries[prefix]);
            slots_.push_back(prefix);
        }
        answers_.resize(pending_.size());
        if (!pending_.empty())
        {
            oracle(pending_.data(), answers_.data(), pending_.size());
            for (std::size_t i = 0; i < slots_.size(); ++i) { results[slots_[i]].transfer = answers_[i]; }
        }
        return {prefix, pending_.size()};
    }
private:
    std::size_t capacity_;
    std::vector<TransferBatchQuery> pending_;
    std::vector<std::size_t> slots_;
    std::vector<TransferResult> answers_;
};
}
