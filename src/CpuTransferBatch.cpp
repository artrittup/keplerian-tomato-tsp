#include "CpuTransferBatch.hpp"

#include <algorithm>
#include <stdexcept>

TransferBatchProgress CpuTransferBatch::evaluate(const TransferBatchQuery *queries, TransferResult *results,
                                                 std::size_t count, std::size_t callAllowance) const
{
    const auto admitted = std::min(count, callAllowance);
    if (admitted != 0 && (!queries || !results))
    {
        throw std::invalid_argument("Nonempty batch requires query and result buffers");
    }

    for (std::size_t i = 0; i < admitted; ++i)
    {
        const auto &query = queries[i];
        results[i] = TransferSolver::evaluate(problem_, query.source, query.destination,
                                              query.departureDays, query.flightDays);
    }
    return {admitted, admitted};
}
