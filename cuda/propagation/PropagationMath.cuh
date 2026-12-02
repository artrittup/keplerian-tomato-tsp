#pragma once

#include "OrbitalPropagation.hpp"

#include <cmath>

namespace orbit::detail
{
constexpr double pi = 3.14159265358979323846;
constexpr int maxIterations = 96;

struct PreparedOrbit
{
    Status status;
    double a, e, bRatio, meanMotion, speedScale, meanAtEpoch, referenceDays;
    double p[3], q[3]; // Perifocal x and y unit vectors in the inertial frame.
};

__device__ inline PreparedOrbit prepare(const Elements &input)
{
    PreparedOrbit result{};
    result.status = Status::InvalidInput;
    const double a = input.semiMajorAxis, e = input.eccentricity;
    if (!isfinite(a) || a <= 0 || !isfinite(e) || e < 0 || e >= 1 ||
        !isfinite(input.inclination) || !isfinite(input.ascendingNode) ||
        !isfinite(input.periapsis) || !isfinite(input.meanAnomaly) || !isfinite(input.referenceDays))
    {
        return result;
    }

    result.a = a;
    result.e = e;
    result.bRatio = sqrt((1 - e) * (1 + e));
    result.meanMotion = sqrt(lunarMu / pow(a, 3.0));
    result.speedScale = sqrt(lunarMu / a);
    result.meanAtEpoch = input.meanAnomaly;
    result.referenceDays = input.referenceDays;
    if (!isfinite(result.meanMotion) || result.meanMotion <= 0 || !isfinite(result.speedScale))
    {
        result.status = Status::NonFinite;
        return result;
    }

    double si, ci, sn, cn, sw, cw;
    sincos(input.inclination, &si, &ci);
    sincos(input.ascendingNode, &sn, &cn);
    sincos(input.periapsis, &sw, &cw);
    const double u[] = {cn, sn, 0.0};
    const double v[] = {-sn * ci, cn * ci, si};
    for (int axis = 0; axis < 3; ++axis)
    {
        result.p[axis] = u[axis] * cw + v[axis] * sw;
        result.q[axis] = v[axis] * cw - u[axis] * sw;
    }
    result.status = Status::Ok;
    return result;
}

__device__ inline double angleMinusSin(double angle)
{
    if (angle >= 0.125) { return angle - sin(angle); }
    // Evaluate the odd Taylor terms through x^11 to avoid cancellation near zero.
    const double x2 = angle * angle;
    return angle * x2 * (1.0 / 6 - x2 * (1.0 / 120 - x2 *
        (1.0 / 5040 - x2 * (1.0 / 362880 - x2 / 39916800))));
}

__device__ inline bool solveKepler(double mean, double e, double &answer, int limit = maxIterations)
{
    const double reduced = remainder(mean, 2 * pi);
    const double m = fabs(reduced);
    if (m == 0 || e == 0)
    {
        answer = reduced;
        return true;
    }

    // Symmetry reduces the monotone elliptic root to [m, pi].
    double lo = m;
    double hi = pi;
    double x = e < 0.8 ? m + e * sin(m) : fmax(m, fmin(pi, fmin(m / (1 - e), cbrt(6 * m / e))));
    for (int i = 0; i < limit; ++i)
    {
        const double f = e < 0.8 ? (x - m) - e * sin(x) : ((1 - e) * x - m) + e * angleMinusSin(x);
        if (f > 0) { hi = x; }
        else { lo = x; }
        const double halfSin = sin(x * 0.5);
        const double derivative = (1 - e) + 2 * e * halfSin * halfSin;
        const double next = x - f / derivative;
        if (next == x)
        {
            answer = copysign(x, reduced);
            return true;
        }
        x = next > lo && next < hi ? next : lo + (hi - lo) * 0.5;
        if (x == lo || x == hi)
        {
            answer = copysign(x, reduced);
            return true;
        }
    }
    return false;
}

__device__ inline State propagate(const PreparedOrbit &o, double epochDays)
{
    if (!isfinite(epochDays)) { return {Status::InvalidInput, {}, {}}; }
    if (o.status != Status::Ok) { return {o.status, {}, {}}; }
    const double seconds = (epochDays - o.referenceDays) * secondsPerDay;
    const double mean = o.meanAtEpoch + o.meanMotion * seconds;
    if (!isfinite(mean)) { return {Status::NonFinite, {}, {}}; }
    double E;
    if (!solveKepler(mean, o.e, E)) { return {Status::NoConvergence, {}, {}}; }

    double sinE, cosE;
    sincos(E, &sinE, &cosE);
    const double sinHalf = sin(E * 0.5);
    const double twoSinSquared = 2 * sinHalf * sinHalf;
    const double radiusOverA = (1 - o.e) + o.e * twoSinSquared;
    const double x = o.a * ((1 - o.e) - twoSinSquared);
    const double y = o.a * o.bRatio * sinE;
    const double vx = -o.speedScale * sinE / radiusOverA;
    const double vy = o.speedScale * o.bRatio * cosE / radiusOverA;
    State result{Status::Ok, {}, {}};
    for (int axis = 0; axis < 3; ++axis)
    {
        result.position[axis] = o.p[axis] * x + o.q[axis] * y;
        result.velocity[axis] = o.p[axis] * vx + o.q[axis] * vy;
        if (!isfinite(result.position[axis]) || !isfinite(result.velocity[axis]))
        {
            return {Status::NonFinite, {}, {}};
        }
    }
    return result;
}
}
