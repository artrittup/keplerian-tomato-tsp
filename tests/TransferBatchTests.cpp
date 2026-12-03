#include "CpuTransferBatch.hpp"
#include "OrbitalDiagnostics.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace
{
Problem makeProblem()
{
    Problem problem;
    problem.minTimeOfFlight = 0.001;
    problem.maxTotalTime = 10.0;
    problem.tomatoes = {
        {14968611.0, 0.01, 1.0, 0.0, 0.0, 0.0},
        {14978277.26, 0.01, 1.0, 0.0, 0.0, 0.4},
        {14968611.0, 0.01, 1.0, 0.0, 0.0, 0.0}
    };
    return problem;
}

void require(bool condition, const char *message)
{
    if (!condition) { throw std::runtime_error(message); }
}

bool identical(const TransferResult &a, const TransferResult &b)
{
    return a.status == b.status && std::memcmp(&a.deltaVMps, &b.deltaVMps, sizeof(double)) == 0;
}

void orderAndResults()
{
    const Problem problem = makeProblem();
    const CpuTransferBatch cpu(problem);
    const TransferBatchEvaluator &batch = cpu;
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    // Include physically evaluable queries outside the route's timing constraints.
    const std::array<TransferBatchQuery, 8> queries{{
        {0, 1, -0.25, 0.5}, {1, 0, 10.0, 0.75}, {0, 1, -0.25, 0.5},
        {3, 1, 0.0, 0.5}, {0, 1, nan, 0.5}, {1, 0, 0.0, -0.0},
        {0, 1, 0.0, 1e20}, {0, 2, 1.0, 1e-18}
    }};
    const std::array<TransferStatus, queries.size()> statuses{{
        TransferStatus::Ok, TransferStatus::Ok, TransferStatus::Ok,
        TransferStatus::InvalidInput, TransferStatus::InvalidInput, TransferStatus::InvalidInput,
        TransferStatus::NumericalFailure, TransferStatus::NoFiniteCandidate
    }};
    std::array<TransferResult, queries.size()> results{};
    const auto progress = batch.evaluate(queries.data(), results.data(), queries.size(), queries.size());
    require(progress.completed == queries.size() && progress.orbitalCalls == queries.size(),
            "Expected all queries, including duplicates and failures, to be evaluated");
    for (std::size_t i = 0; i < queries.size(); ++i)
    {
        const auto &q = queries[i];
        const auto scalar = TransferSolver::evaluate(problem, q.source, q.destination, q.departureDays, q.flightDays);
        require(identical(results[i], scalar) && scalar.status == statuses[i], "Unexpected result or ordering");
    }
    require(!identical(results[0], results[1]), "The two successful queries must distinguish ordering");
    require(identical(results[0], results[2]), "Duplicate results differ");
}

void budget()
{
    const CpuTransferBatch batch(makeProblem());
    const std::array<TransferBatchQuery, 4> queries{{
        {0, 1, 0.0, 0.0}, {1, 0, 0.0, 0.5}, {1, 0, 0.0, 0.5}, {0, 1, 1.0, 0.5}
    }};
    const TransferResult sentinel{TransferStatus::NumericalFailure, -1.0};
    std::array<TransferResult, queries.size()> results;
    results.fill(sentinel);
    OrbitalDiagnostics diagnostics(true, {});
    const auto first = batch.evaluate(queries.data(), results.data(), results.size(), 2);
    require(first.completed == 2 && first.orbitalCalls == 2, "Expected two admitted queries");
    require(results[0].status == TransferStatus::InvalidInput && results[1].status == TransferStatus::Ok,
            "An invalid transfer must consume one call");
    require(identical(results[2], sentinel) && identical(results[3], sentinel), "Over-budget output was modified");
    const auto second = batch.evaluate(queries.data() + first.completed, results.data() + first.completed,
                                       results.size() - first.completed, 3 - first.orbitalCalls);
    require(second.completed == 1 && second.orbitalCalls == 1 && identical(results[1], results[2]),
            "Resumed duplicate should consume the last call");
    require(identical(results[3], sentinel), "Output changed after exhausting budget");
    const auto exhausted = batch.evaluate(nullptr, nullptr, 1, 0);
    const auto empty = batch.evaluate(nullptr, nullptr, 0, 1);
    require(exhausted.completed == 0 && exhausted.orbitalCalls == 0 &&
            empty.completed == 0 && empty.orbitalCalls == 0, "Zero work must consume no calls");

    bool rejected = false;
    try { batch.evaluate(queries.data(), nullptr, 1, 1); }
    catch (const std::invalid_argument &) { rejected = true; }
    require(rejected, "Missing result buffer must fail before starting a nonempty batch");
    std::ostringstream report;
    diagnostics.finish(report);
    require(report.str().find("profile.matrix.calls=3\n") != std::string::npos,
            "Expected exactly three actual TransferSolver entries");
}

void snapshot()
{
    auto problem = makeProblem();
    const CpuTransferBatch batch(problem);
    const TransferBatchQuery query{0, 1, -0.0, 0.5};
    const auto expected = TransferSolver::evaluate(problem, query.source, query.destination,
                                                   query.departureDays, query.flightDays);
    problem.tomatoes.clear();
    TransferResult result{};
    batch.evaluate(&query, &result, 1, 1);
    require(expected.status == TransferStatus::Ok && identical(result, expected),
            "Batch must keep its original Problem snapshot");
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string_view test = argc == 2 ? argv[1] : "";
        if (test == "order_and_results") { orderAndResults(); }
        else if (test == "budget") { budget(); }
        else if (test == "snapshot") { snapshot(); }
        else { throw std::invalid_argument("Unknown transfer batch test"); }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
