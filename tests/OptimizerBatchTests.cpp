#include "FixedOrderScheduler.hpp"
#include "PermutationScreening.hpp"

#include <algorithm>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string_view>

namespace
{
void require(bool success, const char *message)
{
    if (!success) { throw std::runtime_error(message); }
}

Problem circular()
{
    Problem problem;
    problem.tomatoes.assign(3, Tomato{10000000.0, 0, 0, 0, 0, 0});
    problem.startTime = 2.0;
    problem.minTimeOfFlight = 0.125;
    problem.maxTotalTime = 2.5;
    problem.maxDeltaV = 0.01;
    problem.maxExceptionDeltaV = 1.0;
    problem.maxExceptions = 1;
    return problem;
}

class ReferenceBatch final : public TransferBatchEvaluator
{
public:
    explicit ReferenceBatch(const Problem &problem, std::size_t minimum = 1) : problem_(problem), minimum_(minimum) {}

    std::size_t minimumPreferredBatch() const noexcept override { return minimum_; }

    TransferBatchProgress evaluate(const TransferBatchQuery *queries, TransferResult *results,
                                   std::size_t count, std::size_t allowance) const override
    {
        require(count <= allowance, "Dispatcher passed an over-budget batch");
        batches.push_back(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto &q = queries[i];
            results[i] = TransferSolver::evaluate(problem_, q.source, q.destination, q.departureDays, q.flightDays);
        }
        return {count, count};
    }

    mutable std::vector<std::size_t> batches;
private:
    const Problem &problem_;
    std::size_t minimum_;
};

bool sameCache(const TransferCacheStats &a, const TransferCacheStats &b)
{
    return std::tie(a.hits, a.misses, a.solverCalls, a.budgetDenials, a.evictions, a.entries) ==
           std::tie(b.hits, b.misses, b.solverCalls, b.budgetDenials, b.evictions, b.entries);
}

void matrix(MatrixBatching mode)
{
    const auto problem = circular();
    // Cover a partial pair traversal, a truncated coarse grid, and adaptive refinement.
    for (const std::size_t budget : {5, 59, 600})
    {
        for (const auto &bounds : {TransferWindowBounds{}, TransferWindowBounds{2.0, 2.0, 0.125, 0.125, 2.125}})
        {
            ReferenceBatch backend(problem);
            const TransferEvidenceConfig config{budget, 100, 2};
            TransferEvidenceMatrix scalar(problem, config), batched(problem, config);
            scalar.sampleAll(bounds);
            batched.sampleAll(bounds, &backend, 25, mode);
            require(!backend.batches.empty(), "Matrix never called the batch evaluator");
            if (mode == MatrixBatching::Adaptive)
            {
                require(*std::max_element(backend.batches.begin(), backend.batches.end()) <= 25,
                        "Matrix wave exceeded capacity");
                require(std::accumulate(backend.batches.begin(), backend.batches.end(), std::size_t{}) ==
                        scalar.stats().solverCalls, "Adaptive wave evaluated an extra query");
            }
            // A second pass may encounter keys from the first pass and must use the scalar cache path.
            const auto dispatches = backend.batches.size();
            scalar.sampleAll(bounds);
            batched.sampleAll(bounds, &backend, 25, mode);
            require(backend.batches.size() == dispatches, "Sampled matrix dispatched uncertain cache misses");
            require(sameCache(scalar.stats(), batched.stats()), "Matrix batching changed the logical cache work");
            for (std::size_t from = 0; from < 3; ++from)
            {
                for (std::size_t to = 0; to < 3; ++to)
                {
                    if (from == to) { continue; }
                    const auto &a = scalar.at(from, to);
                    const auto &b = batched.at(from, to);
                    require(std::tie(a.normal, a.exceptions, a.rejected, a.solverFailures, a.earliestArrival, a.latestDeparture) ==
                            std::tie(b.normal, b.exceptions, b.rejected, b.solverFailures, b.earliestArrival, b.latestDeparture),
                            "Matrix batching changed pair evidence");
                }
            }
        }
    }
}

void cache()
{
    const auto problem = circular();
    ReferenceBatch backend(problem);
    TransferCache scalar(problem, 2), batched(problem, 2);
    const std::vector<TransferBatchQuery> first{{2, 0, 2.0, 0.125}, {0, 1, 2.125, 0.125}, {1, 0, 2.25, 0.125}};
    std::vector<TransferResult> results;
    require(!batched.evaluateIndependent(backend, first, results, 2), "Over-budget batch dispatched");
    require(!batched.evaluateIndependent(backend, {first[0], first[0]}, results, 3), "Duplicate batch dispatched");
    require(backend.batches.empty() && sameCache(scalar.stats(), batched.stats()), "Declined batch touched the cache");
    require(batched.evaluateIndependent(backend, first, results, 3), "Guaranteed misses were rejected");
    for (const auto &q : first) { scalar.evaluate({q.source, q.destination, q.departureDays, q.flightDays}, 3); }
    require(!batched.evaluateIndependent(backend, {first[1]}, results, 4), "Resident hit dispatched");
    for (auto *c : {&scalar, &batched})
    {
        require(c->evaluate({0, 1, 2.125, 0.125}, 3).has_value(), "Hit at call cap was denied");
        require(!c->evaluate({2, 0, 2.0, 0.125}, 3), "Batch changed eviction order");
    }
    require(sameCache(scalar.stats(), batched.stats()), "Batch changed logical accounting");
}

void schedule()
{
    const auto problem = circular();
    const std::vector<int> order{2, 0, 1};
    const FixedOrderConfig config{600, 4, 50, 2.0, 7, 8, TransferCacheIndex::Hash};
    ReferenceBatch backend(problem);
    const auto scalar = FixedOrderScheduler::compare(problem, order, config);
    const auto batched = FixedOrderScheduler::compare(problem, order, config, &backend, 13);
    ReferenceBatch largeOnly(problem, 100);
    const auto dispatchedOnCpu = FixedOrderScheduler::compare(problem, order, config, &largeOnly, 100);
    require(largeOnly.batches.empty() && sameCache(scalar.discovery, dispatchedOnCpu.discovery),
            "Small scheduling groups must keep their scalar cache path");
    require(!backend.batches.empty() && *std::max_element(backend.batches.begin(), backend.batches.end()) == 13,
            "Scheduling did not respect the batch capacity");
    require(sameCache(scalar.discovery, batched.discovery) && batched.discovery.solverCalls <= config.maxOrbitalCalls - 2,
            "Scheduling changed the logical cache work or exceeded its budget");
    for (std::size_t i = 0; i < scalar.coverage.size(); ++i)
    {
        const auto &a = scalar.coverage[i];
        const auto &b = batched.coverage[i];
        require(std::tie(a.normal, a.exception, a.solverFailures, a.solverCalls, a.lowestDeltaVMps) ==
                std::tie(b.normal, b.exception, b.solverFailures, b.solverCalls, b.lowestDeltaVMps),
                "Batch changed adaptive coverage");
    }
    const auto &a = scalar.earliest;
    const auto &b = batched.earliest;
    require(a.solution && b.solution && a.completionDays == b.completionDays && b.validationCalls == 2 &&
            a.exceptionsByDepth == b.exceptionsByDepth && b.solution->visitingOrder == order &&
            a.solution->departureTimes == b.solution->departureTimes && a.solution->timesOfFlight == b.solution->timesOfFlight,
            "Batch changed the independent validation or schedule");
}
}

int main(int argc, char *argv[])
{
    try
    {
        if (argc != 2) { return 1; }
        const std::string_view mode = argv[1];
        if (mode == "matrix") { matrix(MatrixBatching::Coarse); }
        else if (mode == "adaptive_matrix") { matrix(MatrixBatching::Adaptive); }
        else if (mode == "cache") { cache(); }
        else if (mode == "schedule") { schedule(); }
        else { return 1; }
        return 0;
    }
    catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
