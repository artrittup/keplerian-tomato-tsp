#include "CpuOracleAbi.hpp"
#include "LambertBatch.hpp"
#include "Problem.hpp"

#include <keplerian_toolbox/exceptions.hpp>
#include <keplerian_toolbox/lambert_problem.hpp>
#include <keplerian_toolbox/planet/keplerian.hpp>

#include <cmath>
#include <memory>
#include <limits>

namespace
{
using namespace cuda_transfer;
using kep_toolbox::array3D;
using Planet = kep_toolbox::planet::keplerian;
constexpr double infinity = std::numeric_limits<double>::infinity();

double distance(const array3D &a, const array3D &b)
{
    const double x = a[0]-b[0], y = a[1]-b[1], z = a[2]-b[2];
    return std::sqrt(x*x+y*y+z*z);
}

struct Oracle
{
    Problem problem;
    std::vector<Planet> planets;

    void prepareAudit()
    {
        if (!planets.empty()) { return; }
        std::vector<Planet> prepared;
        prepared.reserve(problem.tomatoes.size());
        for (const auto &o : problem.tomatoes)
        {
            const kep_toolbox::array6D elements{{o.a, o.e, o.i, o.Omega, o.omega, o.nu}};
            prepared.emplace_back(kep_toolbox::epoch(problem.startTime), elements, orbit::lunarMu, 0.0, 0.0, 0.0);
        }
        planets.swap(prepared);
    }

    Reference evaluate(TransferBatchQuery q, bool detailed)
    {
        const auto exact = TransferSolver::evaluate(problem, q.source, q.destination, q.departureDays, q.flightDays);
        Reference answer{exact.deltaVMps, static_cast<std::uint32_t>(exact.status), lambert::noWinner, {}, 0, 0};
        if (!detailed || exact.status != TransferStatus::Ok) { return answer; }
        prepareAudit();
        array3D r1{}, r2{}, v1{}, v2{};
        planets.at(q.source).eph(q.departureDays, r1, v1);
        planets.at(q.destination).eph(q.departureDays + q.flightDays, r2, v2);
        double best = infinity;
        for (int direction = 0; direction < 2; ++direction)
        {
            try
            {
                const kep_toolbox::lambert_problem l(r1,r2,q.flightDays*orbit::secondsPerDay,
                                                     orbit::lunarMu,direction,lambert::revolutionCap);
                for (std::size_t i = 0; i < l.get_v1().size(); ++i)
                {
                    const double dv = distance(l.get_v1()[i],v1)+distance(l.get_v2()[i],v2);
                    if (!std::isfinite(dv)) { ++answer.failedBranches; continue; }
                    ++answer.counts[direction];
                    if (dv < best)
                    {
                        best = dv;
                        answer.winner = direction*lambert::slotsPerDirection + static_cast<int>(i);
                    }
                }
            }
            catch (const kep_toolbox_error &)
            {
                // The authoritative solver also proceeds with the other direction.
            }
        }
        answer.auditMismatch = best != exact.deltaVMps;
        return answer;
    }
};
}

extern "C" __declspec(dllexport) int kttsp_open_v1(const orbit::Elements *orbits, std::uint32_t count,
                                                   const Limits *limits, void **out) noexcept
{
    if (!out) { return 1; }
    *out = nullptr;
    if (!orbits || !count || !limits) { return 1; }
    try
    {
        auto oracle = std::make_unique<Oracle>();
        oracle->problem.startTime = limits->startDays;
        oracle->problem.maxDeltaV = limits->normalMps;
        oracle->problem.maxExceptionDeltaV = limits->exceptionMps;
        oracle->problem.tomatoes.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const auto &o = orbits[i];
            if (o.referenceDays != limits->startDays) { return 1; }
            oracle->problem.tomatoes.push_back({o.semiMajorAxis, o.eccentricity, o.inclination,
                o.ascendingNode, o.periapsis, o.meanAnomaly});
        }
        *out = oracle.release();
        return 0;
    }
    catch (...) { return 2; }
}

extern "C" __declspec(dllexport) void kttsp_close_v1(void *opaque) noexcept
{
    delete static_cast<Oracle *>(opaque);
}

extern "C" __declspec(dllexport) int kttsp_evaluate_v1(void *opaque, const TransferBatchQuery *queries,
    Reference *out, std::uint32_t count, std::uint32_t detailed) noexcept
{
    if (!opaque || (count && (!queries || !out))) { return 1; }
    try
    {
        auto &oracle = *static_cast<Oracle *>(opaque);
        for (std::uint32_t i = 0; i < count; ++i) { out[i] = oracle.evaluate(queries[i], detailed != 0); }
        return 0;
    }
    catch (...) { return 2; }
}
