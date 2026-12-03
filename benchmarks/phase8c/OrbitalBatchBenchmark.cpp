#include "CpuTransferBatch.hpp"
#include "TransferTraceReader.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;

enum class Mode { Batch, Scalar, Verify };

struct Options
{
    std::size_t batchSize = 4096;
    std::size_t maxCalls = std::numeric_limits<std::size_t>::max();
    Mode mode = Mode::Batch;
};

std::size_t parseSize(std::string_view input)
{
    std::size_t value = 0;
    const auto end = input.data() + input.size();
    const auto parsed = std::from_chars(input.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
    {
        throw std::invalid_argument("Expected an unsigned integer, got " + std::string(input));
    }
    return value;
}

Options parseOptions(int argc, char **argv)
{
    Options options;
    for (int i = 3; i < argc; ++i)
    {
        const std::string_view flag = argv[i];
        if (options.mode == Mode::Batch && (flag == "--scalar" || flag == "--verify"))
        {
            options.mode = flag == "--scalar" ? Mode::Scalar : Mode::Verify;
        }
        else if ((flag == "--batch-size" || flag == "--max-calls") && i + 1 < argc)
        {
            const auto value = parseSize(argv[++i]);
            if (flag == "--batch-size") { options.batchSize = value; }
            else { options.maxCalls = value; }
        }
        else { throw std::invalid_argument("Unexpected or incomplete option " + std::string(flag)); }
    }
    if (options.batchSize == 0) { throw std::invalid_argument("Batch size must be positive"); }
    return options;
}

TransferResult evaluateScalar(const Problem &problem, const TransferBatchQuery &query)
{
    return TransferSolver::evaluate(problem, query.source, query.destination, query.departureDays, query.flightDays);
}

std::uint64_t resultBits(const TransferResult &result)
{
    std::uint64_t bits;
    static_assert(sizeof(bits) == sizeof(result.deltaVMps), "Benchmark requires binary64 results");
    std::memcpy(&bits, &result.deltaVMps, sizeof(bits));
    return bits;
}

struct ReplayStats
{
    std::size_t batches = 0;
    std::size_t solverCalls = 0;
    std::size_t verificationCalls = 0;
    std::array<std::size_t, 4> statuses{};
    std::uint64_t digest = 14695981039346656037ull;
    Clock::duration read{};
    Clock::duration evaluate{};
    Clock::duration verify{};
    Clock::duration wall{};

    void record(const TransferResult &result)
    {
        const auto status = static_cast<std::size_t>(result.status);
        ++statuses.at(status);
        digest = (digest ^ status) * 1099511628211ull;
        const auto bits = resultBits(result);
        for (int shift = 0; shift < 64; shift += 8)
        {
            digest = (digest ^ static_cast<std::uint8_t>(bits >> shift)) * 1099511628211ull;
        }
    }
};

ReplayStats replay(TransferTraceReader &trace, const Problem &problem, const Options &options)
{
    const std::size_t callsPerRecord = options.mode == Mode::Verify ? 2 : 1;
    const auto capacity = std::min(options.batchSize, options.maxCalls / callsPerRecord);
    std::vector<TransferBatchQuery> queries(capacity);
    std::vector<TransferResult> results(capacity);
    const CpuTransferBatch batch(problem);
    ReplayStats stats;
    std::size_t remaining = options.maxCalls;
    const auto start = Clock::now();

    while (remaining >= callsPerRecord)
    {
        const auto readStart = Clock::now();
        const auto count = trace.read(queries.data(), std::min(capacity, remaining / callsPerRecord));
        stats.read += Clock::now() - readStart;
        if (count == 0) { break; }

        const auto evaluateStart = Clock::now();
        if (options.mode == Mode::Scalar)
        {
            for (std::size_t i = 0; i < count; ++i) { results[i] = evaluateScalar(problem, queries[i]); }
        }
        else
        {
            const auto progress = batch.evaluate(queries.data(), results.data(), count, remaining);
            if (progress.completed != count || progress.orbitalCalls != count)
            {
                throw std::logic_error("Unexpected CPU batch accounting");
            }
        }
        stats.evaluate += Clock::now() - evaluateStart;

        if (options.mode == Mode::Verify)
        {
            const auto verifyStart = Clock::now();
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto scalar = evaluateScalar(problem, queries[i]);
                if (scalar.status != results[i].status || resultBits(scalar) != resultBits(results[i]))
                {
                    throw std::runtime_error("Scalar mismatch at trace record " + std::to_string(stats.solverCalls + i));
                }
            }
            stats.verify += Clock::now() - verifyStart;
            stats.verificationCalls += count;
        }
        ++stats.batches;
        stats.solverCalls += count;
        remaining -= callsPerRecord * count;
        for (std::size_t i = 0; i < count; ++i) { stats.record(results[i]); }
    }
    stats.wall = Clock::now() - start;
    return stats;
}

void print(const ReplayStats &stats, const Options &options)
{
    const double read = std::chrono::duration<double>(stats.read).count();
    const double evaluate = std::chrono::duration<double>(stats.evaluate).count();
    const double verify = std::chrono::duration<double>(stats.verify).count();
    const double wall = std::chrono::duration<double>(stats.wall).count();
    const char *mode = options.mode == Mode::Verify ? "verify" : options.mode == Mode::Scalar ? "scalar" : "batch";
    std::cout << std::fixed << std::setprecision(6)
              << "mode=" << mode << '\n'
              << "batch.size=" << options.batchSize << '\n'
              << "batch.count=" << stats.batches << '\n'
              << "orbital.calls=" << stats.solverCalls << '\n'
              << "verification.calls=" << stats.verificationCalls << '\n'
              << "orbital.total=" << stats.solverCalls + stats.verificationCalls << '\n'
              << "status.ok=" << stats.statuses[0] << '\n'
              << "status.invalid_input=" << stats.statuses[1] << '\n'
              << "status.no_finite_candidate=" << stats.statuses[2] << '\n'
              << "status.numerical_failure=" << stats.statuses[3] << '\n'
              << "result.fnv1a64=" << std::hex << std::setw(16) << std::setfill('0') << stats.digest << std::dec << '\n'
              << "read.seconds=" << read << '\n'
              << "evaluate.seconds=" << evaluate << '\n'
              << "verify.seconds=" << verify << '\n'
              << "wall.seconds=" << wall << '\n'
              << "other.seconds=" << wall - read - evaluate - verify << '\n'
              << "evaluate.queries_per_second=" << (evaluate > 0 ? stats.solverCalls / evaluate : 0.0) << '\n'
              << "replay.queries_per_second=" << (wall - verify > 0 ? stats.solverCalls / (wall - verify) : 0.0) << '\n';
}
}

int main(int argc, char **argv)
{
    try
    {
        if (argc < 3)
        {
            std::cerr << "Usage: orbital_batch_benchmark INSTANCE TRACE [--batch-size N] "
                         "[--max-calls N] [--scalar | --verify]\n";
            return 1;
        }
        const auto options = parseOptions(argc, argv);
        Problem problem;
        if (!problem.loadFromFile(argv[1])) { return 1; }

        std::ifstream input(argv[2], std::ios::binary);
        if (!input) { throw std::runtime_error("Could not open trace " + std::string(argv[2])); }
        TransferTraceReader trace(input);
        print(replay(trace, problem, options), options);
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
