#include "CudaLambert.hpp"
#include "LambertWorkload.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace
{
using namespace lambert;
using namespace lambert::bench;
using Clock = std::chrono::steady_clock;

struct Stats
{
    std::size_t cases = 0, candidates = 0, multi = 0, cpuFailures = 0, gpuFailures = 0;
    std::size_t statuses = 0, counts = 0, slots = 0, winners = 0, velocityGates = 0, deltaVGates = 0;
    std::size_t strictDisagreements = 0, publishedDisagreements = 0;
    double maxVelocityError = 0, maxBranchDeltaVError = 0;
    std::vector<double> errors;

    bool numericPass() const
    {
        return statuses + counts + slots + winners + velocityGates + deltaVGates == 0;
    }
};

bool close(double a, double b)
{
    return std::abs(a-b) <= std::max(1e-6, 1e-11*std::max(std::abs(a),std::abs(b)));
}

bool compareVelocity(Vector actual, Vector expected, Stats &stats)
{
    stats.maxVelocityError = std::max({stats.maxVelocityError, std::abs(actual.x-expected.x),
        std::abs(actual.y-expected.y), std::abs(actual.z-expected.z)});
    return close(actual.x, expected.x) && close(actual.y, expected.y) && close(actual.z, expected.z);
}

const char *classify(double dv, const Workload &work, bool scorer)
{
    if (!std::isfinite(dv) || dv < 0) { return "rejected"; }
    if (dv <= work.normalLimit) { return "normal"; }
    return dv <= work.exceptionLimit + (scorer ? 1e-6 : 0) ? "exception" : "rejected";
}

void readReference(std::istream &in, Result &r, std::array<Candidate, slotCount> &candidates)
{
    unsigned code;
    if (!(in >> code >> r.counts[0] >> r.counts[1] >> r.failedBranches >> r.winner >> r.deltaV) ||
        code > static_cast<unsigned>(Status::NumericalFailure) ||
        r.counts[0] < 0 || r.counts[0] > slotsPerDirection ||
        r.counts[1] < 0 || r.counts[1] > slotsPerDirection ||
        r.failedBranches < 0 || r.failedBranches > slotCount-r.counts[0]-r.counts[1])
    {
        throw std::runtime_error("Invalid Lambert reference result");
    }
    r.status = static_cast<Status>(code);
    if (r.winner == noWinner) { r.deltaV = std::numeric_limits<double>::infinity(); }
    candidates.fill({});
    for (int n = 0; n < r.counts[0]+r.counts[1]+r.failedBranches; ++n)
    {
        int slot;
        Candidate candidate;
        if (!(in >> slot >> code) || slot < 0 || slot >= slotCount ||
            (code != static_cast<unsigned>(BranchStatus::Ok) && code != static_cast<unsigned>(BranchStatus::NumericalFailure)) ||
            candidates[slot].status != BranchStatus::Unavailable ||
            !readVector(in, candidate.launch) || !readVector(in, candidate.arrival) || !(in >> candidate.deltaV))
        {
            throw std::runtime_error("Invalid Lambert reference candidate");
        }
        candidate.status = static_cast<BranchStatus>(code);
        candidates[slot] = candidate;
    }
}

void compareOne(Stats &stats, const Workload &work, std::size_t row, Result gpu, Result cpu,
                const Candidate *actual, const std::array<Candidate, slotCount> &reference)
{
    ++stats.cases;
    stats.cpuFailures += cpu.failedBranches;
    stats.gpuFailures += gpu.failedBranches;
    std::size_t velocityFailures = 0, deltaVFailures = 0, slotFailures = 0;
    for (int k = 0; k < slotCount; ++k)
    {
        if (reference[k].status != actual[k].status)
        {
            ++slotFailures;
            std::cout << "branch_mismatch row=" << row << " slot=" << k
                      << " cpu=" << static_cast<unsigned>(reference[k].status)
                      << " gpu=" << static_cast<unsigned>(actual[k].status) << " cpu_launch=";
            writeVector(std::cout, reference[k].launch) << " cpu_arrival=";
            writeVector(std::cout, reference[k].arrival) << " gpu_launch=";
            writeVector(std::cout, actual[k].launch) << " gpu_arrival=";
            writeVector(std::cout, actual[k].arrival) << '\n';
            continue;
        }
        if (reference[k].status != BranchStatus::Ok) { continue; }
        ++stats.candidates;
        stats.multi += k % slotsPerDirection != 0;
        const bool launch = compareVelocity(actual[k].launch, reference[k].launch, stats);
        const bool arrival = compareVelocity(actual[k].arrival, reference[k].arrival, stats);
        velocityFailures += !(launch && arrival);
        deltaVFailures += !close(actual[k].deltaV, reference[k].deltaV);
        stats.maxBranchDeltaVError = std::max(stats.maxBranchDeltaVError, std::abs(actual[k].deltaV-reference[k].deltaV));
    }

    const bool hasMinima = cpu.winner != noWinner && gpu.winner != noWinner;
    if (hasMinima)
    {
        stats.errors.push_back(std::abs(gpu.deltaV-cpu.deltaV));
        deltaVFailures += !close(gpu.deltaV, cpu.deltaV);
    }
    const bool statusMismatch = gpu.status != cpu.status;
    const bool countMismatch = cpu.counts[0] != gpu.counts[0] || cpu.counts[1] != gpu.counts[1];
    const bool winnerMismatch = cpu.winner != gpu.winner;
    const std::string_view strictCpu = classify(cpu.deltaV, work, false), strictGpu = classify(gpu.deltaV, work, false);
    const std::string_view scorerCpu = classify(cpu.deltaV, work, true), scorerGpu = classify(gpu.deltaV, work, true);
    const bool strict = strictCpu != strictGpu, scorer = scorerCpu != scorerGpu;
    const bool discrepancy = statusMismatch || countMismatch || winnerMismatch || velocityFailures || deltaVFailures || slotFailures;
    if (row < work.traceStart || strict || scorer || discrepancy)
    {
        std::cout << "case=" << work.labels[row] << " row=" << row
                  << " cpu_counts=" << cpu.counts[0] << '/' << cpu.counts[1]
                  << " gpu_counts=" << gpu.counts[0] << '/' << gpu.counts[1]
                  << " cpu_status=" << static_cast<unsigned>(cpu.status)
                  << " gpu_status=" << static_cast<unsigned>(gpu.status)
                  << " cpu_winner=" << cpu.winner << " gpu_winner=" << gpu.winner
                  << " cpu_dv=" << cpu.deltaV << " gpu_dv=" << gpu.deltaV
                  << " strict=" << strictCpu << '/' << strictGpu << " published=" << scorerCpu << '/' << scorerGpu
                  << " slots=" << slotFailures << " velocity_gates=" << velocityFailures
                  << " dv_gates=" << deltaVFailures << '\n';
    }
    stats.statuses += statusMismatch;
    stats.counts += countMismatch;
    stats.slots += slotFailures;
    stats.winners += winnerMismatch;
    stats.velocityGates += velocityFailures;
    stats.deltaVGates += deltaVFailures;
    stats.strictDisagreements += strict;
    stats.publishedDisagreements += scorer;
}

void report(Stats &s, const char *name)
{
    std::sort(s.errors.begin(), s.errors.end());
    const auto error = [&](double p)
    {
        return s.errors.empty() ? 0.0 : s.errors[static_cast<std::size_t>(std::ceil(p*s.errors.size()))-1];
    };
    std::cout << "group=" << name << " cases=" << s.cases << " matched_candidates=" << s.candidates
              << " multi_candidates=" << s.multi << " cpu_failed_branches=" << s.cpuFailures
              << " gpu_failed_branches=" << s.gpuFailures << " status_mismatches=" << s.statuses
              << " count_mismatches=" << s.counts << " slot_mismatches=" << s.slots
              << " winner_mismatches=" << s.winners << " velocity_gate_failures=" << s.velocityGates
              << " dv_gate_failures=" << s.deltaVGates << " strict_disagreements=" << s.strictDisagreements
              << " published_disagreements=" << s.publishedDisagreements
              << " maximum_velocity_component_error=" << s.maxVelocityError
              << " maximum_candidate_dv_error=" << s.maxBranchDeltaVError
              << " minimum_dv_error_p50=" << error(.5) << " minimum_dv_error_p95=" << error(.95)
              << " minimum_dv_error_p99=" << error(.99) << " minimum_dv_error_max=" << error(1) << '\n';
}

bool compare(const Workload &work, std::istream &in)
{
    in.imbue(std::locale::classic());
    std::string magic;
    std::size_t count;
    if (!(in >> magic >> count) || magic != referenceMagic || count != work.queries.size())
    {
        throw std::runtime_error("Lambert reference header or workload count mismatch");
    }
    constexpr std::size_t capacity = 256;
    CudaLambert gpu(capacity, true);
    std::vector<Candidate> actual(capacity*slotCount);
    std::vector<Result> results(capacity);
    std::array<Candidate, slotCount> reference;
    Stats fixtures, trace;
    for (std::size_t offset = 0; offset < count; offset += capacity)
    {
        const auto n = std::min(capacity, count-offset);
        gpu.evaluate(work.queries.data()+offset, results.data(), n, actual.data());
        for (std::size_t i = 0; i < n; ++i)
        {
            Result expected;
            readReference(in, expected, reference);
            const auto row = offset+i;
            compareOne(row < work.traceStart ? fixtures : trace, work, row, results[i], expected,
                       actual.data()+i*slotCount, reference);
        }
    }
    if (in >> magic || !in.eof()) { throw std::runtime_error("Unexpected Lambert reference tail"); }
    report(fixtures, "fixtures");
    report(trace, "trace");
    // Classification is reported separately using the unchanged comparisons, with no tolerance band.
    return fixtures.numericPass() && trace.numericPass();
}

void benchmark(const Workload &work, const std::vector<std::size_t> &plan)
{
    const auto start = Clock::now();
    CudaLambert gpu(plan.back());
    std::cout << "gpu_initialize_ms=" << std::chrono::duration<double, std::milli>(Clock::now()-start).count() << '\n';
    const auto first = work.traceStart, count = work.queries.size()-first;
    for (const auto cap : plan)
    {
        std::vector<Result> results(cap);
        const auto warm = std::min(warmupQueries, count);
        for (std::size_t offset = 0; offset < warm; offset += cap)
        {
            gpu.evaluate(work.queries.data()+first+offset, results.data(), std::min(cap, warm-offset));
        }
        Times total{};
        double wall = 0, checksum = 0;
        for (std::size_t offset = 0; offset < count; offset += cap)
        {
            const auto n = std::min(cap,count-offset);
            Times times{};
            const auto before = Clock::now();
            gpu.evaluate(work.queries.data()+first+offset, results.data(), n, nullptr, &times);
            wall += std::chrono::duration<double, std::milli>(Clock::now()-before).count();
            total.h2dMs += times.h2dMs;
            total.kernelMs += times.kernelMs;
            total.d2hMs += times.d2hMs;
            checksum += results[n-1].deltaV;
        }
        std::cout << "gpu," << cap << ',' << count << ',' << wall << ',' << total.h2dMs << ','
                  << total.kernelMs << ',' << total.d2hMs << ',' << checksum << '\n';
    }
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        const bool check = mode == "compare" && argc == 4;
        if (!check && !(mode == "benchmark" && (argc == 3 || argc == 4)))
        {
            std::cerr << "Usage: cuda_lambert_benchmark compare INPUT REFERENCE\n"
                         "       cuda_lambert_benchmark benchmark INPUT [CAPACITY]\n";
            return 1;
        }
        std::ifstream input(argv[2], std::ios::binary);
        const auto work = readWorkload(input);
        std::cout << std::setprecision(17);
        if (check)
        {
            std::ifstream reference(argv[3], std::ios::binary);
            return compare(work, reference) ? 0 : 2;
        }
        benchmark(work, capacities(argc == 4 ? argv[3] : ""));
        return 0;
    }
    catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
