#include "CudaTransferBatch.hpp"
#include "Fallback.hpp"
#include "LambertBatch.hpp"
#include "OracleClient.hpp"
#include "Problem.hpp"
#include "TransferTraceReader.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string_view>

namespace
{
using namespace cuda_transfer;
using Clock = std::chrono::steady_clock;
using Mode = std::string_view;
constexpr auto unlimited = std::numeric_limits<std::size_t>::max();
constexpr std::array<const char *, 9> reasonNames{
    "endpoint_failure", "lambert_failure", "ill_conditioned", "branch_birth", "reference_risk",
    "close_winner", "near_normal", "near_exception", "outside_qualification"
};

double elapsed(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now()-start).count();
}

std::size_t number(std::string_view text)
{
    auto end = text.data()+text.size();
    std::size_t n;
    const auto value = std::from_chars(text.data(),end,n);
    if (value.ec != std::errc{} || value.ptr != end) { throw std::invalid_argument("Expected an unsigned integer"); }
    return n;
}

std::vector<orbit::Elements> orbitTable(const Problem &problem)
{
    std::vector<orbit::Elements> orbits;
    orbits.reserve(problem.tomatoes.size());
    for (const auto &o : problem.tomatoes)
    {
        orbits.push_back({o.a, o.e, o.i, o.Omega, o.omega, o.nu, problem.startTime});
    }
    return orbits;
}

struct Differences
{
    std::size_t rawStatus = 0, rawGate = 0, counts = 0, winner = 0, failedSlots = 0;
    std::size_t rawStrict = 0, rawPublished = 0, unflagged = 0, referenceBad = 0;
    std::size_t verifiedStatus = 0, verifiedGate = 0, verifiedStrict = 0, verifiedPublished = 0;
    std::size_t cpuAuditCalls = 0, cpuFailed = 0, gpuFailed = 0, finiteCpu = 0, finiteGpu = 0;
    std::size_t worst = 0, logged = 0;
    double maxRelative = 0, maxAbsolute = -1;
    std::vector<double> absolute;

    static bool gate(double a, double b)
    {
        return std::abs(a-b) <= std::max(1e-6, 1e-11*std::max(std::abs(a),std::abs(b)));
    }

    void compare(std::size_t row, const TransferBatchQuery &q, const Summary &raw, const Reference &ref, Limits limits,
                 std::string_view label = {})
    {
        const auto exact = authoritative(ref);
        const auto gpu = raw.transfer;
        const bool both = exact.status == TransferStatus::Ok && gpu.status == TransferStatus::Ok;
        cpuAuditCalls += exact.status == TransferStatus::Ok;
        const bool bd = raw.counts[0] != ref.counts[0] || raw.counts[1] != ref.counts[1];
        const bool wd = raw.winner != ref.winner;
        const bool nd = raw.failedBranches != ref.failedBranches;
        const bool sd = exact.status != gpu.status, gd = both && !gate(gpu.deltaVMps, exact.deltaVMps);
        const bool strict = classification(limits, gpu.deltaVMps, false) != classification(limits, exact.deltaVMps, false);
        const bool published = classification(limits, gpu.deltaVMps, true) != classification(limits, exact.deltaVMps, true);
        rawStatus += sd; rawGate += gd; counts += bd; winner += wd; failedSlots += nd;
        rawStrict += strict; rawPublished += published; referenceBad += ref.auditMismatch != 0;
        cpuFailed += ref.failedBranches; gpuFailed += raw.failedBranches;
        finiteCpu += ref.counts[0]+ref.counts[1]; finiteGpu += raw.counts[0]+raw.counts[1];
        const bool different = sd || gd || bd || wd || nd || strict || published;
        unflagged += different && raw.reasons == 0;
        if (both)
        {
            const double error = std::abs(exact.deltaVMps-gpu.deltaVMps);
            absolute.push_back(error);
            maxRelative = std::max(maxRelative, error/std::max(1.0, std::abs(exact.deltaVMps)));
            if (error > maxAbsolute) { maxAbsolute = error; worst = row; }
        }
        if (!label.empty() || sd || gd || wd || strict || published || ref.auditMismatch ||
            (different && (raw.reasons == 0 || logged++ < 150)))
        {
            std::cout << "case=" << (label.empty() ? "trace" : label) << " row=" << row
                      << " source=" << q.source << " destination=" << q.destination
                      << " departure=" << q.departureDays << " flight=" << q.flightDays
                      << " cpu_dv=" << ref.deltaV << " gpu_dv=" << gpu.deltaVMps
                      << " cpu_status=" << ref.status << " gpu_status=" << static_cast<unsigned>(gpu.status)
                      << " cpu_counts=" << ref.counts[0] << '/' << ref.counts[1]
                      << " gpu_counts=" << raw.counts[0] << '/' << raw.counts[1]
                      << " cpu_winner=" << ref.winner << " gpu_winner=" << raw.winner
                      << " cpu_failed=" << ref.failedBranches << " gpu_failed=" << raw.failedBranches
                      << " reasons=" << raw.reasons << " strict_diff=" << strict << " published_diff=" << published << '\n';
        }
    }

    void verified(TransferResult actual, TransferResult exact, Limits limits)
    {
        verifiedStatus += actual.status != exact.status;
        verifiedGate += actual.status == TransferStatus::Ok && exact.status == TransferStatus::Ok &&
                        !gate(actual.deltaVMps, exact.deltaVMps);
        verifiedStrict += classification(limits, actual.deltaVMps, false) != classification(limits, exact.deltaVMps, false);
        verifiedPublished += classification(limits, actual.deltaVMps, true) != classification(limits, exact.deltaVMps, true);
    }

    void report()
    {
        std::sort(absolute.begin(),absolute.end());
        const auto percentile = [&](double p)
        {
            return absolute.empty() ? 0.0 : absolute[static_cast<std::size_t>(std::ceil(absolute.size()*p))-1];
        };
        std::cout << "raw_status_differences=" << rawStatus << " raw_delta_v_gate_failures=" << rawGate
                  << " candidate_count_differences=" << counts << " winner_differences=" << winner
                  << " failed_slot_count_differences=" << failedSlots << " unflagged_differences=" << unflagged
                  << " cpu_metadata_min_differences=" << referenceBad << '\n'
                  << "cpu_finite_candidates=" << finiteCpu << " gpu_finite_candidates=" << finiteGpu
                  << " cpu_failed_branches=" << cpuFailed << " gpu_failed_branches=" << gpuFailed << '\n'
                  << "raw_strict_differences=" << rawStrict << " raw_published_differences=" << rawPublished
                  << " verified_status_differences=" << verifiedStatus << " verified_delta_v_gate_failures=" << verifiedGate
                  << " verified_strict_differences=" << verifiedStrict << " verified_published_differences=" << verifiedPublished << '\n'
                  << "abs_error_p50=" << percentile(.5) << " abs_error_p95=" << percentile(.95)
                  << " abs_error_p99=" << percentile(.99) << " abs_error_max=" << std::max(0.0,maxAbsolute)
                  << " scaled_error_max=" << maxRelative << " worst_row=" << worst << '\n'
                  << "cpu_metadata_reevaluations=" << cpuAuditCalls << '\n';
    }

    bool failed() const
    {
        return verifiedStatus || verifiedGate || verifiedStrict || verifiedPublished || referenceBad || unflagged;
    }
};

struct Stats
{
    double cpuInit = 0, gpuInit = 0, read = 0, gpuWall = 0, cpu = 0, verify = 0, audit = 0, checksum = 0;
    Times stages{};
    std::array<std::size_t, 4> rawStatuses{}, finalStatuses{};
    std::array<std::size_t, reasonNames.size()> reasons{};
    std::size_t logical = 0, gpuCalls = 0, cpuCalls = 0, flagged = 0, gpuWarmup = 0, cpuWarmup = 0, auditPrimary = 0;
    bool incomplete = false;
    Differences differences;

    void observe(const Summary &raw)
    {
        ++rawStatuses.at(static_cast<unsigned>(raw.transfer.status));
        flagged += raw.reasons != 0;
        for (std::size_t i = 0; i < reasons.size(); ++i) { reasons[i] += (raw.reasons & (1u<<i)) != 0; }
    }

    void add(Times times)
    {
        stages.h2dMs += times.h2dMs; stages.propagationMs += times.propagationMs;
        stages.lambertMs += times.lambertMs; stages.d2hMs += times.d2hMs; stages.syncMs += times.syncMs;
    }

    void report(Mode mode, std::size_t capacity, double wall, double total)
    {
        std::cout << "mode=" << mode << " capacity=" << capacity << " logical=" << logical << " gpu_calls=" << gpuCalls
                  << " cpu_calls=" << cpuCalls << " flagged=" << flagged << " checksum=" << checksum
                  << " gpu_warmup=" << gpuWarmup << " cpu_warmup=" << cpuWarmup
                  << " audit_primary_calls=" << auditPrimary
                  << " total_physical_calls=" << gpuCalls+cpuCalls+auditPrimary+differences.cpuAuditCalls
                  << " fallback_budget_stopped=" << incomplete << '\n'
                  << "cpu_init_ms=" << cpuInit << " gpu_init_ms=" << gpuInit
                  << " read_ms=" << read << " gpu_wall_ms=" << gpuWall
                  << " h2d_ms=" << stages.h2dMs << " propagation_ms=" << stages.propagationMs
                  << " lambert_ms=" << stages.lambertMs << " d2h_ms=" << stages.d2hMs
                  << " host_sync_ms=" << stages.syncMs << " cpu_eval_ms=" << cpu
                  << " fallback_wall_ms=" << verify << " audit_ms=" << audit
                  << " replay_wall_ms=" << wall << " total_ms=" << total << " queries_per_s="
                  << (wall > 0 ? 1000*logical/wall : 0) << '\n';
        for (std::size_t i = 0; i < rawStatuses.size(); ++i)
        {
            std::cout << "status_" << i << "_raw=" << rawStatuses[i] << " status_" << i << "_final=" << finalStatuses[i] << ' ';
        }
        std::cout << '\n';
        for (std::size_t i = 0; i < reasons.size(); ++i) { std::cout << reasonNames[i] << '=' << reasons[i] << ' '; }
        std::cout << '\n';
        if (mode == "validate" || mode == "fixtures") { differences.report(); }
    }
};

int run(Mode mode, const Problem &problem, const char *trace, const char *dll, std::size_t capacity,
        std::size_t limit, std::size_t cpuAllowance, Clock::time_point started)
{
    const auto orbits = orbitTable(problem);
    const Limits limits{problem.startTime, problem.maxDeltaV, problem.maxExceptionDeltaV};
    std::unique_ptr<OracleModule> module;
    std::unique_ptr<OracleClient> cpu;
    std::unique_ptr<Batch> gpu;
    Stats s;
    if (mode != "raw")
    {
        const auto before = Clock::now();
        module = std::make_unique<OracleModule>(dll);
        cpu = std::make_unique<OracleClient>(*module,orbits,limits);
        s.cpuInit = elapsed(before);
    }
    if (mode != "cpu")
    {
        const auto before = Clock::now();
        gpu = std::make_unique<Batch>(orbits,limits,capacity);
        s.gpuInit = elapsed(before);
    }
    std::vector<TransferBatchQuery> input(capacity);
    std::vector<Summary> results(capacity);
    std::vector<Reference> exact(capacity), retry(capacity);
    Fallback fallback(capacity);
    const auto retryCpu = [&](const TransferBatchQuery *queries, TransferResult *answers, std::size_t n)
    {
        const auto before = Clock::now();
        cpu->evaluate(queries,retry.data(),n);
        s.cpu += elapsed(before);
        for (std::size_t i = 0; i < n; ++i) { answers[i] = authoritative(retry[i]); }
    };

    constexpr std::size_t warmup = 8192;
    // Warm the same ordered prefix in each mode. Warm-up work is outside replay accounting.
    if (mode != "validate" && limit == unlimited && cpuAllowance == unlimited)
    {
        std::ifstream warm(trace,std::ios::binary);
        TransferTraceReader reader(warm);
        for (std::size_t warmed = 0; warmed < warmup;)
        {
            const auto n = reader.read(input.data(),std::min(capacity,warmup-warmed));
            if (!n) { break; }
            if (gpu)
            {
                s.gpuWarmup += gpu->evaluate(input.data(),results.data(),n,n).orbitalCalls;
                if (mode == "hybrid")
                {
                    s.cpuWarmup += fallback.verify(input.data(),results.data(),n,unlimited,retryCpu).cpuCalls;
                }
            }
            else
            {
                cpu->evaluate(input.data(),exact.data(),n);
                s.cpuWarmup += n;
            }
            warmed += n;
        }
        s.cpu = 0;
    }

    std::ifstream stream(trace,std::ios::binary);
    TransferTraceReader reader(stream);
    const auto replayStart = Clock::now();
    while (s.logical < limit)
    {
        auto before = Clock::now();
        const auto allowed = mode == "cpu" ? cpuAllowance-s.cpuCalls : unlimited;
        const auto n = reader.read(input.data(),std::min({capacity,limit-s.logical,allowed}));
        s.read += elapsed(before);
        if (!n) { break; }
        std::size_t complete = n;
        if (gpu)
        {
            Times times{};
            before = Clock::now();
            const auto progress = gpu->evaluate(input.data(),results.data(),n,limit-s.gpuCalls,&times);
            s.gpuWall += elapsed(before);
            s.gpuCalls += progress.orbitalCalls;
            if (progress.completed != n) { throw std::logic_error("GPU batch admission changed"); }
            s.add(times);
            for (std::size_t i = 0; i < n; ++i) { s.observe(results[i]); }
            if (mode == "validate")
            {
                before = Clock::now();
                cpu->evaluate(input.data(),exact.data(),n,true);
                s.auditPrimary += n;
                s.audit += elapsed(before);
                for (std::size_t i = 0; i < n; ++i)
                {
                    s.differences.compare(s.logical+i,input[i],results[i],exact[i],limits);
                }
            }
            if (mode != "raw")
            {
                before = Clock::now();
                const auto verified = fallback.verify(input.data(),results.data(),n,cpuAllowance-s.cpuCalls,retryCpu);
                s.verify += elapsed(before);
                complete = verified.completed;
                s.cpuCalls += verified.cpuCalls;
            }
        }
        else
        {
            before = Clock::now();
            cpu->evaluate(input.data(),exact.data(),n);
            s.cpu += elapsed(before);
            s.cpuCalls += n;
        }
        for (std::size_t i = 0; i < complete; ++i)
        {
            const auto answer = gpu ? results[i].transfer : authoritative(exact[i]);
            ++s.finalStatuses.at(static_cast<unsigned>(answer.status));
            if (answer.status == TransferStatus::Ok) { s.checksum += answer.deltaVMps; }
            if (mode == "validate") { s.differences.verified(answer,authoritative(exact[i]),limits); }
        }
        s.logical += complete;
        if (complete != n) { s.incomplete = true; break; }
    }
    s.report(mode,capacity,elapsed(replayStart),elapsed(started));
    return s.differences.failed() ? 2 : 0;
}

int fixtures(const Problem &problem, const char *path, const char *dll)
{
    const auto started = Clock::now();
    const OracleModule module(dll);
    std::ifstream input(path);
    std::string line;
    Stats s;
    Fallback fallback(1);
    while (std::getline(input,line))
    {
        if (line.empty() || line.front() == '#') { continue; }
        std::istringstream row(line);
        std::string label, dv, strict, published;
        Limits limits{0,problem.maxDeltaV,problem.maxExceptionDeltaV};
        TransferBatchQuery q{0,1,0,0};
        if (!(row >> label >> limits.startDays >> q.departureDays >> q.flightDays >> dv >> strict >> published))
        {
            throw std::runtime_error("Malformed transfer fixture");
        }
        std::vector<orbit::Elements> orbits(2);
        for (auto &o : orbits)
        {
            o.referenceDays = limits.startDays;
            if (!(row >> o.semiMajorAxis >> o.eccentricity >> o.inclination >> o.ascendingNode >>
                  o.periapsis >> o.meanAnomaly))
            {
                throw std::runtime_error("Malformed fixture orbit");
            }
        }
        OracleClient cpu(module,orbits,limits);
        Batch gpu(orbits,limits,1);
        Reference ref;
        Summary result;
        cpu.evaluate(&q,&ref,1,true);
        ++s.auditPrimary;
        s.gpuCalls += gpu.evaluate(&q,&result,1,1).orbitalCalls;
        s.observe(result);
        s.differences.compare(s.logical,q,result,ref,limits,label);
        const auto rerun = [&](const TransferBatchQuery *query, TransferResult *answer, std::size_t n)
        {
            Reference retry;
            cpu.evaluate(query,&retry,n);
            *answer = authoritative(retry);
        };
        const auto progress = fallback.verify(&q,&result,1,1,rerun);
        s.cpuCalls += progress.cpuCalls;
        s.logical += progress.completed;
        ++s.finalStatuses.at(static_cast<unsigned>(result.transfer.status));
        s.differences.verified(result.transfer,authoritative(ref),limits);
    }
    if (!input.eof() || s.logical == 0) { throw std::runtime_error("Missing transfer fixtures"); }
    s.report("fixtures",1,elapsed(started),elapsed(started));
    return s.differences.failed() ? 2 : 0;
}
}

int main(int argc, char **argv)
{
    try
    {
        const auto started = Clock::now();
        const Mode mode = argc > 1 ? argv[1] : "";
        const bool raw = mode == "raw";
        const bool fixture = mode == "fixtures" && argc == 5;
        const bool replay = (raw || mode == "hybrid" || mode == "cpu" || mode == "validate") &&
                            argc >= (raw ? 5 : 6) && argc <= (raw ? 6 : 8);
        if (!fixture && !replay)
        {
            std::cerr << "Usage: cuda_transfer_replay raw INSTANCE TRACE CAPACITY [LIMIT]\n"
                         "       cuda_transfer_replay cpu|hybrid|validate INSTANCE TRACE CAPACITY ORACLE [LIMIT [CPU_ALLOWANCE]]\n"
                         "       cuda_transfer_replay fixtures INSTANCE FIXTURES ORACLE\n";
            return 1;
        }
        std::cout << std::setprecision(17);
        Problem problem;
        if (!problem.loadFromFile(argv[2])) { return 1; }
        if (fixture) { return fixtures(problem,argv[3],argv[4]); }
        const auto capacity = number(argv[4]);
        if (capacity == 0 || capacity > 262144) { throw std::invalid_argument("Replay capacity must be 1..262144"); }
        const int firstOptional = raw ? 5 : 6;
        return run(mode,problem,argv[3],raw ? nullptr : argv[5],capacity,
                   argc > firstOptional ? number(argv[firstOptional]) : unlimited,
                   argc > firstOptional+1 ? number(argv[firstOptional+1]) : unlimited,started);
    }
    catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
