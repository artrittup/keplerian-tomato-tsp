#include "HybridTransferBatch.hpp"
#include "CudaOptimizerAbi.hpp"
#include "Fallback.hpp"
#include "OrbitalDiagnostics.hpp"
#include "Problem.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <map>
#include <ostream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

struct Measurements
{
    std::size_t gpuQueries = 0, cpuDispatch = 0, cpuFallback = 0;
    std::map<std::size_t, std::size_t> gpuSizes, cpuSizes;
    std::array<std::size_t, 9> reasons{};
    cuda_optimizer_abi::Timing device{};
    double worker = 0, fallback = 0, dispatch = 0;
};

// Record the original logical request when it is replayed through the cache.
class PhysicalCalls
{
public:
    PhysicalCalls() : saved_(OrbitalDiagnostics::active) { OrbitalDiagnostics::active = nullptr; }
    ~PhysicalCalls() { OrbitalDiagnostics::active = saved_; }
private:
    OrbitalDiagnostics *const saved_;
};
}

struct HybridTransferBatch::Impl
{
    Impl(const Problem &p, std::size_t batchCapacity, std::size_t cutoff, std::size_t matrixCutoff)
        : problem(p), capacity(batchCapacity), minimum{matrixCutoff, cutoff}, summaries(batchCapacity), verify(batchCapacity)
    {}
    ~Impl()
    {
#ifdef _WIN32
        if (context) { close(context); }
        if (module) { FreeLibrary(module); }
#endif
    }

    const Problem problem;
    const std::size_t capacity;
    const std::array<std::size_t, 2> minimum;
    std::vector<cuda_transfer::Summary> summaries;
    cuda_transfer::Fallback verify;
    Measurements stages[2];
    std::size_t stage = 0;
    double init = 0;
#ifdef _WIN32
    HMODULE module = nullptr;
    void *context = nullptr;
    cuda_optimizer_abi::Run run = nullptr;
    cuda_optimizer_abi::Close close = nullptr;
#endif
};

HybridTransferBatch::HybridTransferBatch(const Problem &problem, const std::filesystem::path &worker,
                                         std::size_t capacity, std::size_t minimumGpuQueries, std::size_t matrixMinimumGpuQueries)
{
    const auto start = Clock::now();
    if (capacity == 0 || capacity > 262144 ||
        minimumGpuQueries == 0 || minimumGpuQueries > capacity ||
        matrixMinimumGpuQueries == 0 || matrixMinimumGpuQueries > capacity ||
        problem.tomatoes.size() > std::numeric_limits<std::uint32_t>::max())
    {
        throw std::invalid_argument("Invalid CUDA optimizer batch configuration");
    }
#ifdef _WIN32
    impl_ = std::make_unique<Impl>(problem, capacity, minimumGpuQueries, matrixMinimumGpuQueries);
    auto &p = *impl_;
    p.module = LoadLibraryExW(std::filesystem::absolute(worker).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!p.module)
    {
        throw std::runtime_error("Cannot load CUDA optimizer worker (Windows error " +
                                 std::to_string(GetLastError()) + "). Check the DLL path and runtime dependencies.");
    }
    const auto open = reinterpret_cast<cuda_optimizer_abi::Open>(GetProcAddress(p.module, "kttsp_cuda_open_v1"));
    p.run = reinterpret_cast<cuda_optimizer_abi::Run>(GetProcAddress(p.module, "kttsp_cuda_run_v1"));
    p.close = reinterpret_cast<cuda_optimizer_abi::Close>(GetProcAddress(p.module, "kttsp_cuda_close_v1"));
    if (!open || !p.run || !p.close) { throw std::runtime_error("CUDA worker does not export the v1 optimizer API"); }

    std::vector<orbit::Elements> orbits;
    orbits.reserve(problem.tomatoes.size());
    for (const auto &o : problem.tomatoes)
    {
        orbits.push_back({o.a, o.e, o.i, o.Omega, o.omega, o.nu, problem.startTime});
    }
    p.context = open(orbits.data(), static_cast<std::uint32_t>(orbits.size()),
                     {problem.startTime, problem.maxDeltaV, problem.maxExceptionDeltaV}, static_cast<std::uint32_t>(capacity));
    if (!p.context) { throw std::runtime_error("CUDA worker could not initialize the device and reusable buffers"); }
    p.init = elapsed(start);
#else
    (void)worker;
    (void)start;
    throw std::runtime_error("The CUDA optimizer worker is currently supported on Windows x64");
#endif
}

HybridTransferBatch::~HybridTransferBatch() = default;

std::size_t HybridTransferBatch::minimumPreferredBatch() const noexcept { return impl_->minimum[impl_->stage]; }

TransferBatchProgress HybridTransferBatch::evaluate(const TransferBatchQuery *queries, TransferResult *results,
                                                     std::size_t count, std::size_t callAllowance) const
{
    const std::size_t total = std::min(count, callAllowance);
    if (total && (!queries || !results)) { throw std::invalid_argument("Missing hybrid transfer buffers"); }
    auto &p = *impl_;
    auto &stats = p.stages[p.stage];
    const PhysicalCalls suppressTrace;
    const auto cpu = [&](const TransferBatchQuery *q, TransferResult *r, std::size_t n)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            r[i] = TransferSolver::evaluate(p.problem, q[i].source, q[i].destination, q[i].departureDays, q[i].flightDays);
        }
    };
    for (std::size_t offset = 0; offset < total;)
    {
        const auto n = std::min(total - offset, p.capacity);
        const auto start = Clock::now();
        if (n < minimumPreferredBatch())
        {
            cpu(queries + offset, results + offset, n);
            stats.cpuDispatch += n;
            ++stats.cpuSizes[n];
            stats.dispatch += elapsed(start);
        }
        else
        {
#ifdef _WIN32
            cuda_optimizer_abi::Timing times{};
            if (!p.run(p.context, queries + offset, p.summaries.data(), static_cast<std::uint32_t>(n), &times))
            {
                throw std::runtime_error("CUDA optimizer worker failed to complete a batch");
            }
            stats.worker += elapsed(start);
            stats.device.h2dMs += times.h2dMs;
            stats.device.propagationMs += times.propagationMs;
            stats.device.lambertMs += times.lambertMs;
            stats.device.d2hMs += times.d2hMs;
            stats.device.syncMs += times.syncMs;
            stats.gpuQueries += n;
            ++stats.gpuSizes[n];
            const auto retry = Clock::now();
            stats.cpuFallback += p.verify.verify(queries + offset, p.summaries.data(), n, n, cpu).cpuCalls;
            stats.fallback += elapsed(retry);
            for (std::size_t i = 0; i < n; ++i)
            {
                results[offset + i] = p.summaries[i].transfer;
                const auto mask = p.summaries[i].reasons;
                for (std::size_t bit = 0; mask && bit < stats.reasons.size(); ++bit)
                {
                    stats.reasons[bit] += (mask >> bit) & 1u;
                }
            }
#endif
        }
        offset += n;
    }
    return {total, total};
}

void HybridTransferBatch::stage(bool scheduling) { impl_->stage = scheduling ? 1 : 0; }

void HybridTransferBatch::report(std::ostream &out, std::size_t logicalCalls) const
{
    const auto gpu = impl_->stages[0].gpuQueries + impl_->stages[1].gpuQueries;
    const auto fallback = impl_->stages[0].cpuFallback + impl_->stages[1].cpuFallback;
    out << "seconds.cuda_init=" << impl_->init << '\n'
        << "orbital.gpu=" << gpu << '\n'
        << "orbital.cpu=" << logicalCalls - gpu + fallback << '\n'
        << "orbital.physical_total=" << logicalCalls + fallback << '\n';
    constexpr const char *reason[] = {"endpoint", "lambert", "geometry", "branch_birth", "reference",
                                      "close_winner", "normal_threshold", "exception_threshold", "outside_domain"};
    const auto histogram = [&](const std::string &name, const auto &sizes)
    {
        std::size_t count = 0;
        for (const auto &[size, batches] : sizes) { count += batches; }
        out << name << ".count=" << count << '\n' << name << ".sizes=";
        for (const auto &[size, batches] : sizes) { out << ' ' << size << ':' << batches; }
        out << '\n';
    };
    for (std::size_t i = 0; i < 2; ++i)
    {
        const auto &s = impl_->stages[i];
        const auto prefix = i == 0 ? std::string("cuda.matrix.") : std::string("cuda.schedule.");
        out << prefix << "gpu_queries=" << s.gpuQueries << '\n'
            << prefix << "cpu_dispatch=" << s.cpuDispatch << '\n'
            << prefix << "cpu_fallback=" << s.cpuFallback << '\n'
            << prefix << "worker_seconds=" << s.worker << '\n'
            << prefix << "fallback_seconds=" << s.fallback << '\n'
            << prefix << "cpu_dispatch_seconds=" << s.dispatch << '\n'
            << prefix << "h2d_ms=" << s.device.h2dMs << '\n'
            << prefix << "propagation_ms=" << s.device.propagationMs << '\n'
            << prefix << "lambert_ms=" << s.device.lambertMs << '\n'
            << prefix << "d2h_ms=" << s.device.d2hMs << '\n'
            << prefix << "sync_ms=" << s.device.syncMs << '\n';
        histogram(prefix + "gpu_batches", s.gpuSizes);
        histogram(prefix + "cpu_batches", s.cpuSizes);
        for (std::size_t bit = 0; bit < s.reasons.size(); ++bit)
        {
            out << prefix << "fallback." << reason[bit] << '=' << s.reasons[bit] << '\n';
        }
    }
}
