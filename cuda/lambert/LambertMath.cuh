#pragma once

#include "LambertBatch.hpp"
#include "OrbitalPropagation.hpp"

#include <cmath>
#include <cfloat>
#include <climits>
#include <limits>

namespace lambert::detail
{
constexpr double pi = 3.14159265358979323846;
constexpr double infinity = std::numeric_limits<double>::infinity();

__device__ inline Vector sub(Vector a, Vector b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
__device__ inline Vector mul(Vector a, double s) { return {a.x*s, a.y*s, a.z*s}; }
__device__ inline Vector divide(Vector a, double s) { return {a.x/s, a.y/s, a.z/s}; }
__device__ inline Vector add(Vector a, Vector b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
__device__ inline Vector cross(Vector a, Vector b)
{
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
__device__ inline double norm(Vector a) { return sqrt(a.x*a.x + a.y*a.y + a.z*a.z); }
__device__ inline bool finite(Vector a) { return isfinite(a.x) && isfinite(a.y) && isfinite(a.z); }

// Izzo, Revisiting Lambert's Problem (2015), doi:10.1007/s10569-014-9587-y.
// Retain c/s separately to avoid subtracting nearly equal numbers for small chords.
struct Curve
{
    double lambda, chordRatio;

    __device__ double y(double x) const
    {
        const double lx = lambda * x;
        return sqrt(chordRatio + lx * lx);
    }

    __device__ double time(double x, int turns) const
    {
        const double e = (1 - x) * (1 + x);
        const double yy = y(x);
        const double lx = lambda * x;
        const double eta = lx > 0 ? chordRatio / (yy + lx) : yy - lx;
        // Equivalent to (1 - lambda - x*eta)/2 without cancellation near lambda=1.
        const double z = 0.5 * ((lambda > 0 ? chordRatio / (1 + lambda) : 1 - lambda) - x * eta);
        const double multi = turns != 0 ? turns * pi / (e * sqrt(e)) : 0;
        if ((fabs(x - 1) < 0.15 || (lambda > 0.9 && x > 0)) && fabs(z) < 0.5)
        {
            // Battin's 2F1(3,1;5/2;z), summed to binary64 precision with a finite cap.
            double sum = 1, term = 1;
            for (int k = 0; k < 96; ++k)
            {
                term *= z * (k + 3.0) / (k + 2.5);
                sum += term;
                if (fabs(term) <= DBL_EPSILON * fabs(sum))
                {
                    return 0.5 * eta * (eta * eta * (4.0 / 3 * sum) + 4 * lambda) + multi;
                }
            }
            return nan("");
        }
        const double root = sqrt(fabs(e));
        const double psi = e > 0 ? atan2(eta * root, x * yy + lambda * e) : asinh(eta * root);
        return (psi / root - x + lambda * yy) / e + multi;
    }

    __device__ double derivative(double x, double t) const
    {
        const double e = (1 - x) * (1 + x);
        const double l3 = lambda * lambda * lambda;
        return (3 * t * x - 2 + 2 * l3 * x / y(x)) / e;
    }

    __device__ double minimum(int turns) const
    {
        // T'(0)=-2 and T' becomes positive at the right elliptic asymptote.
        double lo = 0, hi = 1, x = 0.15;
        for (int i = 0; i < 64; ++i)
        {
            const double t = time(x, turns);
            const double d = derivative(x, t);
            if (!isfinite(d)) { return nan(""); }
            if (d > 0) { hi = x; } else { lo = x; }
            const double dc = second(x, t, d);
            const double next = x - d / dc;
            if (fabs(d) < 8 * DBL_EPSILON || next == x) { return x; }
            x = next > lo && next < hi ? next : lo + (hi - lo) * 0.5;
            if (x == lo || x == hi) { return x; }
        }
        return nan("");
    }

    __device__ double second(double x, double t, double d) const
    {
        const double yy = y(x);
        const double l3 = lambda * lambda * lambda;
        return (3*t + 5*x*d + 2*chordRatio*l3/(yy*yy*yy)) / ((1-x)*(1+x));
    }

    __device__ bool root(double target, int turns, double lo, double hi,
                         double x, bool decreasing, double &answer) const
    {
        if (!(x > lo && x < hi)) { x = lo + (hi - lo) * 0.5; }
        for (int i = 0; i < 72; ++i)
        {
            const double t = time(x, turns), f = t - target;
            if (!isfinite(t)) { return false; }
            if (fabs(f) <= 8 * DBL_EPSILON * target) { answer = x; return true; }
            if ((f > 0) == decreasing) { lo = x; } else { hi = x; }

            const double d = derivative(x, t), dd = second(x, t, d);
            const double l2 = lambda * lambda, yy = y(x), yy2 = yy*yy;
            const double ddd = (7*x*dd + 8*d - 6*chordRatio*l2*l2*lambda*x/(yy2*yy2*yy))
                / ((1-x)*(1+x));
            const double next = x - f * (d*d - 0.5*f*dd) / (d*(d*d - f*dd) + f*f*ddd/6);
            x = next > lo && next < hi ? next : lo + (hi - lo) * 0.5;
            if (x == lo || x == hi)
            {
                answer = fabs(f) <= fabs(time(x, turns) - target) ? ((f > 0) == decreasing ? lo : hi) : x;
                return fabs(time(answer, turns) - target) <= 2e-12 * target;
            }
        }
        return false;
    }
};

struct Geometry
{
    Vector radial1, radial2, tangent1, tangent2;
    double radius1, radius2, gamma, rho, sigma, target;

    __device__ Candidate velocities(const Curve &curve, double x, int direction, const Query &query) const
    {
        const double y = curve.y(x), lambda = curve.lambda;
        const double a = lambda*y - x, b = lambda*y + x;
        const double v1r = gamma*(a - rho*b)/radius1;
        const double v2r = -gamma*(a + rho*b)/radius2;
        const double transverse = (direction ? -1 : 1) * gamma * sigma * (y + lambda*x);
        const auto v1 = add(mul(radial1, v1r), mul(tangent1, transverse/radius1));
        const auto v2 = add(mul(radial2, v2r), mul(tangent2, transverse/radius2));
        const double dv = norm(sub(v1, query.startVelocity)) + norm(sub(v2, query.endVelocity));
        if (!isfinite(dv)) { return {BranchStatus::NumericalFailure, {}, {}, infinity}; }
        return {BranchStatus::Ok, v1, v2, dv};
    }
};

// Optional combined-transfer diagnostics. Standalone Lambert need not collect them.
struct SearchInfo
{
    double ratioUncertainty;
    double timeUncertainty;
    double secondBest = infinity;
    bool nearBirth = false;
    bool referenceRisk = false;
};

__device__ inline bool riskyReferenceBound(const Curve &curve, double t0, int turns)
{
    // Follow the unbracketed stationarity iteration only while it stays in the
    // physically relevant half interval. The prediction never supplies a root.
    double x = 0, t = t0;
    for (int i = 0; i < 14; ++i)
    {
        const double d = curve.derivative(x,t);
        const double dd = curve.second(x,t,d);
        const double y = curve.y(x), y2 = y*y;
        const double l2 = curve.lambda*curve.lambda;
        const double ddd = (7*x*dd + 8*d - 6*curve.chordRatio*l2*l2*curve.lambda*x/(y2*y2*y))
            / ((1-x)*(1+x));
        const double next = x - d*dd/(dd*dd - d*ddd/2);
        if (!(next >= 0 && next < 1)) { return true; }
        if (fabs(next-x) < 1e-13) { return fabs(d) > 1e-9; }
        x = next;
        t = curve.time(x,turns);
        if (!isfinite(t)) { return true; }
    }
    return true;
}

__device__ inline void record(const Geometry &g, const Curve &curve, bool solved, double x,
                              int direction, int branch, const Query &q, Result &r, Candidate *diagnostics,
                              SearchInfo *info)
{
    const auto c = solved ? g.velocities(curve, x, direction, q)
                          : Candidate{BranchStatus::NumericalFailure, {}, {}, infinity};
    const int index = direction * slotsPerDirection + branch;
    if (diagnostics) { diagnostics[index] = c; }
    if (c.status != BranchStatus::Ok) { ++r.failedBranches; return; }
    ++r.counts[direction];
    if (c.deltaV < r.deltaV)
    {
        if (info) { info->secondBest = r.deltaV; }
        r.deltaV = c.deltaV;
        r.winner = index;
    }
    else if (info && c.deltaV < info->secondBest) { info->secondBest = c.deltaV; }
}

__device__ inline void solveDirection(const Geometry &g, Curve curve, int direction, const Query &q,
                                      Result &result, Candidate *diagnostics, SearchInfo *info)
{
    const double t = g.target;
    const double t00 = acos(curve.lambda) + curve.lambda * sqrt(curve.chordRatio);
    const double t1 = 2.0 / 3 * (1 - curve.lambda*curve.lambda*curve.lambda);
    double guess = 1, hi = 1;
    if (t >= t00) { guess = -(t-t00) / (t-t00+4); }
    else if (t > t1) { guess = exp(log(2.0)*log(t/t00)/log(t1/t00)) - 1; }
    else
    {
        guess = 1 + t1 * (t1 - t) / (0.4 * (1 - pow(curve.lambda, 5)) * t);
        hi = fmax(2.0, 2*guess);
        for (int i = 0; i < 48 && curve.time(hi, 0) > t; ++i) { hi *= 2; }
    }
    double x = 0;
    bool solved = curve.root(t, 0, -1, hi, guess, true, x);
    record(g, curve, solved, x, direction, 0, q, result, diagnostics, info);
    const int uncapped = static_cast<int>(t/pi);
    const int possibleTurns = min(revolutionCap, uncapped);
    if (info && uncapped > 0 && uncapped <= revolutionCap && t < t00 + uncapped*pi)
    {
        info->referenceRisk |= riskyReferenceBound(curve,t00 + uncapped*pi,uncapped);
    }
    for (int turns = 1; turns <= possibleTurns; ++turns)
    {
        const double middle = curve.minimum(turns);
        const double minTime = curve.time(middle, turns);
        if (!isfinite(minTime))
        {
            record(g, curve, false, 0, direction, 2*turns-1, q, result, diagnostics, info);
            record(g, curve, false, 0, direction, 2*turns, q, result, diagnostics, info);
            continue;
        }
        if (info)
        {
            const double safeRatio = curve.chordRatio - info->ratioUncertainty;
            info->nearBirth |= safeRatio <= 0 ||
                fabs(minTime-t) <= info->timeUncertainty + info->ratioUncertainty/sqrt(safeRatio)
                + 8e-12*t;
        }
        if (minTime > t) { break; }
        const double left = pow((turns + 1)*pi/(8*t), 2.0/3);
        const double right = pow(8*t/(turns*pi), 2.0/3);
        if (t == minTime)
        {
            record(g, curve, true, middle, direction, 2*turns-1, q, result, diagnostics, info);
            record(g, curve, true, middle, direction, 2*turns, q, result, diagnostics, info);
            continue;
        }
        solved = curve.root(t, turns, -1, middle, (left-1)/(left+1), true, x);
        record(g, curve, solved, x, direction, 2*turns-1, q, result, diagnostics, info);
        solved = curve.root(t, turns, middle, 1, (right-1)/(right+1), false, x);
        record(g, curve, solved, x, direction, 2*turns, q, result, diagnostics, info);
    }
}

__device__ inline Result evaluate(const Query &q, Candidate *diagnostics, SearchInfo *info = nullptr)
{
    Result result{Status::InvalidInput, {}, 0, noWinner, infinity};
    if (diagnostics)
    {
        for (int slot = 0; slot < slotCount; ++slot) { diagnostics[slot] = {}; }
    }
    if (!isfinite(q.flightSeconds) || q.flightSeconds <= 0 || !finite(q.startPosition) ||
        !finite(q.endPosition) || !finite(q.startVelocity) || !finite(q.endVelocity)) { return result; }

    constexpr double mu = orbit::lunarMu;
    const double chord = norm(sub(q.endPosition, q.startPosition));
    const double r1 = norm(q.startPosition), r2 = norm(q.endPosition);
    const double s = (chord + r1 + r2) / 2;
    const double time = sqrt(2*mu/s/s/s) * q.flightSeconds;
    result.status = Status::NumericalFailure;
    if (!(r1 > 0 && r2 > 0 && isfinite(s) && isfinite(time) && time > 0 && time/pi < INT_MAX + 1.0))
    {
        return result;
    }
    result.status = Status::NoFiniteCandidate;
    if (chord == 0) { return result; }
    const auto radial1 = divide(q.startPosition, r1), radial2 = divide(q.endPosition, r2);
    const auto plane = cross(radial1, radial2);
    if (plane.z == 0) { return result; }
    const auto normal = divide(plane, copysign(norm(plane), plane.z));
    auto tangent1 = cross(normal, radial1), tangent2 = cross(normal, radial2);
    tangent1 = divide(tangent1, norm(tangent1));
    tangent2 = divide(tangent2, norm(tangent2));
    const double rho = (r1-r2) / chord;
    const double ratio = chord/s;
    const Geometry g{radial1, radial2, tangent1, tangent2, r1, r2,
                     sqrt(mu*s/2), rho, sqrt((1-rho)*(1+rho)), time};
    const double lambda = copysign(sqrt(fmax(0.0, 1-ratio)), plane.z);
    solveDirection(g, {lambda, ratio}, 0, q, result, diagnostics, info);
    solveDirection(g, {-lambda, ratio}, 1, q, result, diagnostics, info);
    if (result.failedBranches) { result.status = Status::NumericalFailure; }
    else if (result.winner != noWinner) { result.status = Status::Ok; }
    return result;
}
}
