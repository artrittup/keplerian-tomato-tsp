#pragma once

#include "CudaTransferResult.hpp"
#include "LambertMath.cuh"
#include "PropagationMath.cuh"

namespace cuda_transfer::detail
{
constexpr double infinity = std::numeric_limits<double>::infinity();

struct Endpoints
{
    lambert::Query query;
    TransferStatus status;
    std::uint32_t reasons;
};

__device__ inline lambert::Vector vector(const double *v) { return {v[0], v[1], v[2]}; }

__device__ inline Endpoints endpoints(TransferBatchQuery q, const orbit::detail::PreparedOrbit *table,
                                      std::size_t count, double start)
{
    const double arrival = q.departureDays + q.flightDays;
    const double seconds = q.flightDays * orbit::secondsPerDay;
    const double fromOffset = q.departureDays - start, toOffset = arrival - start;
    if (q.source >= count || q.destination >= count || !isfinite(start) ||
        !isfinite(q.departureDays) || !isfinite(arrival) || !isfinite(seconds) || seconds <= 0 ||
        !isfinite(fromOffset * orbit::secondsPerDay) || !isfinite(toOffset * orbit::secondsPerDay))
    {
        return {{}, TransferStatus::InvalidInput, 0};
    }
    const auto &source = table[q.source], &destination = table[q.destination];
    if (source.status == orbit::Status::InvalidInput || destination.status == orbit::Status::InvalidInput)
    {
        return {{}, TransferStatus::InvalidInput, 0};
    }
    const auto from = orbit::detail::propagate(source, q.departureDays);
    const auto to = orbit::detail::propagate(destination, arrival);
    if (from.status != orbit::Status::Ok || to.status != orbit::Status::Ok)
    {
        return {{}, TransferStatus::NumericalFailure, EndpointFailure};
    }
    const bool outside = fabs(fromOffset) > 200 || fabs(toOffset) > 200 ||
                         source.e > 0.999 || destination.e > 0.999;
    return {{vector(from.position), vector(to.position), vector(from.velocity), vector(to.velocity), seconds},
            TransferStatus::Ok, outside ? OutsideQualification : 0u};
}

__device__ inline Summary transfer(const Endpoints &e, Limits limits)
{
    Summary result{{e.status, infinity}, e.reasons, lambert::noWinner, {}, 0};
    if (e.status != TransferStatus::Ok) { return result; }
    using namespace lambert::detail;
    const auto &q = e.query;
    const double r1 = norm(q.startPosition), r2 = norm(q.endPosition);
    const double chord = norm(sub(q.endPosition, q.startPosition)), s = (r1+r2+chord)/2;
    // Norm envelopes obtained from the existing componentwise propagation qualification gates.
    constexpr double sqrt3 = 1.7320508075688773;
    const double e1 = sqrt3 * fmax(1e-4, 1e-11*r1), e2 = sqrt3 * fmax(1e-4, 1e-11*r2);
    const double error = e1+e2;
    const auto p = divide(q.startPosition, r1), a = divide(q.endPosition, r2);
    const auto plane = cross(p,a);
    const double z = fabs(plane.z), planeNorm = norm(plane);
    constexpr double sqrt2 = 1.4142135623730951;
    const double geometricSpread = sqrt2*(e1/fmax(r1-e1, DBL_MIN)+e2/fmax(r2-e2, DBL_MIN));
    const double rhoMargin = chord - fabs(r1-r2);
    if (!(z > geometricSpread && chord > 4*error && rhoMargin > 4*error))
    {
        result.reasons |= IllConditioned;
    }
    const double t = sqrt(2*orbit::lunarMu/s/s/s)*q.flightSeconds;
    lambert::detail::SearchInfo info{(1+chord/s)*error/(s-error), 3*t*error/s};
    const auto evaluated = lambert::detail::evaluate(q, nullptr, &info);
    result.winner = evaluated.winner;
    result.counts[0] = evaluated.counts[0];
    result.counts[1] = evaluated.counts[1];
    result.failedBranches = evaluated.failedBranches;
    if (evaluated.status != lambert::Status::Ok)
    {
        result.transfer.status = evaluated.status == lambert::Status::NoFiniteCandidate
            ? TransferStatus::NoFiniteCandidate : TransferStatus::NumericalFailure;
        result.reasons |= LambertFailure;
        return result;
    }
    result.transfer = {TransferStatus::Ok, evaluated.deltaV};
    if (info.nearBirth) { result.reasons |= BranchBirth; }
    if (info.referenceRisk) { result.reasons |= ReferenceRisk; }

    const double v1 = norm(q.startVelocity), v2 = norm(q.endVelocity);
    const double transferSpeed = v1+v2+evaluated.deltaV;
    const double velocityGate = fmax(1e-6, 1e-11*evaluated.deltaV);
    const double rho = fabs(r1-r2)/chord;
    const double rhoSpread = (1+rho)*error/fmax(chord-error, DBL_MIN);
    const double rhoHigh = rho+rhoSpread;
    double geometry = cuda_transfer::detail::infinity;
    if (planeNorm > geometricSpread && rhoHigh < 1)
    {
        const double normalSpread = sqrt2*geometricSpread/(planeNorm-geometricSpread);
        const double sigmaSpread = rhoHigh*rhoSpread/sqrt((1-rhoHigh)*(1+rhoHigh));
        geometry = transferSpeed*(normalSpread+rhoSpread+sigmaSpread);
    }
    if (geometry > velocityGate) { result.reasons |= IllConditioned; }

    const double ephemeris = sqrt3*(fmax(1e-6, 1e-11*v1)+fmax(1e-6, 1e-11*v2));
    const double arc = error/q.flightSeconds;
    if (isfinite(geometry))
    {
        const double budget = ephemeris + 4*arc + velocityGate + geometry;
        if (info.secondBest - evaluated.deltaV <= 2*budget) { result.reasons |= CloseWinner; }
        if (fabs(evaluated.deltaV - limits.normalMps) <= budget) { result.reasons |= NearNormal; }
        if (fabs(evaluated.deltaV - limits.exceptionMps) <= budget ||
            fabs(evaluated.deltaV - (limits.exceptionMps + 1e-6)) <= budget) { result.reasons |= NearException; }
    }
    return result;
}
}
