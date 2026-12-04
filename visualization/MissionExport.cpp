#include "MissionExport.hpp"
#include "MissionTimeline.hpp"
#include "OrbitalPropagation.hpp"
#include "Problem.hpp"
#include "Solution.hpp"
#include "SolutionEvaluator.hpp"

#include <keplerian_toolbox/core_functions/propagate_lagrangian.hpp>
#include <keplerian_toolbox/planet/keplerian.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace orbit_view
{
namespace
{
constexpr double fullTurn = 6.28318530717958647693;
constexpr double maxStepAngle = 0.25;
double norm(const Vector &a) { return std::hypot(a[0], a[1], a[2]); }
double dot(const Vector &a, const Vector &b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
Vector minus(const Vector &a, const Vector &b) { return {a[0]-b[0], a[1]-b[1], a[2]-b[2]}; }
Vector cross(const Vector &a, const Vector &b)
{
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
Vector scaled(const Vector &a, double factor) { return {a[0]*factor, a[1]*factor, a[2]*factor}; }

Sample propagate(const Sample &initial, double seconds)
{
    auto sample = initial;
    if (seconds != 0)
    {
        // Always start at the same Cartesian state to avoid accumulated integration error.
        kep_toolbox::propagate_lagrangian(sample.position, sample.velocity, seconds, ::orbit::lunarMu);
    }
    if (!std::isfinite(norm(sample.position)) || !std::isfinite(norm(sample.velocity)))
    {
        throw std::runtime_error("nonfinite propagated state");
    }
    return sample;
}

std::size_t segmentCount(const Sample &initial, const Vector &h, double duration)
{
    const auto e = minus(scaled(cross(initial.velocity, h), 1 / ::orbit::lunarMu),
                        scaled(initial.position, 1 / norm(initial.position)));
    const auto periapsis = std::pow(norm(h), 2) / (::orbit::lunarMu * (1 + norm(e)));
    if (!(periapsis > 0 && std::isfinite(periapsis))) { throw std::runtime_error("invalid two-body periapsis"); }
    // A 1% radius margin makes the acceleration bound conservative for floating-point arithmetic.
    const double minimumRadius = 0.99 * periapsis;
    const double acceleration = ::orbit::lunarMu / minimumRadius / minimumRadius;
    const double angularSpeed = norm(h) / minimumRadius / minimumRadius;
    const double segments = std::ceil(duration * std::max(std::sqrt(acceleration / (8 * chordLimit)),
                                                          angularSpeed / maxStepAngle));
    if (!std::isfinite(segments) || segments >= maxTransferSamples)
    {
        throw std::runtime_error("trajectory exceeds the bounded sampling capacity");
    }
    return static_cast<std::size_t>(std::max(1.0, segments));
}

Transfer reconstructLeg(const Problem &problem, std::size_t source, std::size_t destination, double departure,
                        double flight, double previousArrival, const LegEvaluation &expected, std::size_t remaining)
{
    LambertBranch branch{};
    const auto result = TransferSolver::evaluateWithBranch(problem, source, destination, departure, flight, branch);
    if (result.status != TransferStatus::Ok || result.deltaVMps != expected.deltaVMps ||
        classifyDeltaV(problem, result.deltaVMps, DeltaVPolicy::Strict) != expected.classification)
    {
        throw std::runtime_error("detailed Lambert result disagrees with the strict evaluator");
    }
    Transfer leg{source, destination, departure, departure + flight, flight, departure - previousArrival,
                 result.deltaVMps, expected.classification == DeltaVClassification::Exception,
                 branch.clockwise, branch.slot, 0, 0, 0, {}};
    const Sample initial{branch.departurePosition, branch.departureVelocity};
    const auto burn = [](const Vector &a, const Vector &b)
    {
        const auto d = minus(a, b);
        return std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    };
    if (burn(initial.velocity, branch.sourceVelocity) + burn(branch.arrivalVelocity, branch.destinationVelocity) != leg.deltaVMps)
    {
        throw std::runtime_error("endpoint burn speeds do not reproduce the validated Delta-V");
    }
    const double seconds = flight * ::orbit::secondsPerDay;
    const auto last = propagate(initial, seconds);
    leg.closureMeters = norm(minus(last.position, branch.arrivalPosition));
    leg.closureMps = norm(minus(last.velocity, branch.arrivalVelocity));
    if (!(leg.closureMeters <= closurePositionLimit && leg.closureMps <= closureVelocityLimit))
    {
        throw std::runtime_error("arrival closure failed (meters " + std::to_string(leg.closureMeters) +
                                 ", m/s " + std::to_string(leg.closureMps) + ")");
    }
    const auto h = cross(initial.position, initial.velocity);
    const auto segments = segmentCount(initial, h, seconds);
    if (segments + 1 > remaining) { throw std::runtime_error("mission sample budget exceeded"); }
    const auto planeNormal = scaled(h, 1 / norm(h));
    double sweptAngle = 0;
    leg.samples.reserve(segments + 1);
    leg.samples.push_back(initial);
    for (std::size_t i = 0; i < segments; ++i)
    {
        const auto right = i + 1 == segments ? last : propagate(initial, seconds * ((i + 1.0) / segments));
        const auto mid = propagate(initial, seconds * ((i + 0.5) / segments));
        const auto &left = leg.samples.back().position;
        const Vector chordMid{(left[0] + right.position[0]) / 2, (left[1] + right.position[1]) / 2,
                              (left[2] + right.position[2]) / 2};
        const auto error = norm(minus(mid.position, chordMid));
        if (!(error <= chordLimit)) { throw std::runtime_error("propagated arc exceeds the chord-error limit"); }
        const double angle = std::atan2(dot(planeNormal, cross(left, right.position)), dot(left, right.position));
        if (!(angle > 0 && angle <= maxStepAngle)) { throw std::runtime_error("invalid angular advance between samples"); }
        sweptAngle += angle;
        leg.midpointChordMeters = std::max(leg.midpointChordMeters, error);
        leg.samples.push_back(right);
    }
    if (std::floor(sweptAngle / fullTurn) != static_cast<double>(leg.revolutions()))
    {
        throw std::runtime_error("sampled arc does not reproduce the winning branch's complete revolutions");
    }
    return leg;
}

auto metadata(const Transfer &leg)
{
    return std::tie(leg.source, leg.destination, leg.departureDay, leg.arrivalDay, leg.flightDays, leg.waitDays,
                    leg.deltaVMps, leg.exceptional, leg.clockwise, leg.branchSlot, leg.closureMeters,
                    leg.closureMps, leg.midpointChordMeters);
}
}

Mission reconstructMission(const Problem &problem, const Solution &solution)
{
    const auto strict = SolutionEvaluator::evaluate(problem, solution, DeltaVPolicy::Strict);
    if (!strict.isFeasible())
    {
        const auto &failure = *strict.firstFailure;
        const std::string location = failure.legIndex ? " at leg " + std::to_string(*failure.legIndex + 1) : "";
        throw std::runtime_error("Strict solution validation failed" + location);
    }
    Mission mission{problem.maxDeltaV, problem.maxExceptionDeltaV, static_cast<std::size_t>(problem.maxExceptions),
                    {solution.visitingOrder.begin(), solution.visitingOrder.end()}, {}};
    double previous = problem.startTime;
    std::size_t remaining = maxMissionSamples;
    for (std::size_t i = 0; i < strict.legs.size(); ++i)
    {
        try
        {
            auto leg = reconstructLeg(problem, mission.order[i], mission.order[i+1], solution.departureTimes[i],
                                      solution.timesOfFlight[i], previous, strict.legs[i], remaining);
            previous = leg.arrivalDay;
            remaining -= leg.samples.size();
            mission.transfers.push_back(std::move(leg));
        }
        catch (const std::exception &error)
        {
            throw std::runtime_error("Leg " + std::to_string(i+1) + " reconstruction failed - " + error.what());
        }
    }
    return mission;
}

void verifyMission(const Mission &expected, const Mission &actual)
{
    if (expected.order != actual.order || expected.normalLimit != actual.normalLimit ||
        expected.exceptionLimit != actual.exceptionLimit || expected.exceptionBudget != actual.exceptionBudget ||
        expected.transfers.size() != actual.transfers.size())
    {
        throw std::runtime_error("Exported mission header disagrees with the strict reference");
    }
    for (std::size_t i = 0; i < expected.transfers.size(); ++i)
    {
        const auto &a = expected.transfers[i];
        const auto &b = actual.transfers[i];
        if (metadata(a) != metadata(b) || a.samples.size() != b.samples.size() ||
            !std::equal(a.samples.begin(), a.samples.end(), b.samples.begin(), [](const Sample &x, const Sample &y)
            {
                return x.position == y.position && x.velocity == y.velocity;
            }))
        {
            throw std::runtime_error("Exported transfer differs from the reconstructed reference at leg " + std::to_string(i+1));
        }
    }
}

void verifyMissionMarkers(const Scene &scene)
{
    double maximum = 0;
    for (const auto &leg : scene.mission->transfers)
    {
        const auto source = positionAt(scene.orbits[leg.source], leg.departureDay - scene.startDay);
        const auto destination = positionAt(scene.orbits[leg.destination], leg.arrivalDay - scene.startDay);
        const double start = norm(minus(source, leg.samples.front().position));
        const double end = norm(minus(destination, leg.samples.back().position));
        // Allow the orbit viewer's 1 mm interpolation gate plus measured physical arrival residual.
        if (!(start <= 1e-3 && end <= 1e-3 + leg.closureMeters))
        {
            throw std::runtime_error("Orbit markers disagree with transfer endpoints");
        }
        maximum = std::max({maximum, start, end});
    }
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10)
              << "max_display_endpoint_error_m=" << maximum << '\n';
}

void verifyMissionPlayback(const Problem &problem, const Scene &scene)
{
    const MissionTimeline timeline(scene);
    const auto &mission = *scene.mission;
    double flightPosition = 0, flightVelocity = 0, dockedPosition = 0, dockedVelocity = 0;
    double boundaryPosition = 0;
    std::size_t flightChecks = 0, dockedChecks = 0;
    const auto docked = [&](double epoch, std::size_t id)
    {
        const auto &o = problem.tomatoes.at(id);
        const kep_toolbox::planet::keplerian planet(kep_toolbox::epoch(problem.startTime),
            {o.a, o.e, o.i, o.Omega, o.omega, o.nu}, ::orbit::lunarMu, 0, 0, 0);
        kep_toolbox::array3D r{}, v{};
        planet.eph(epoch, r, v);
        const auto state = timeline.stateAt(epoch);
        const double position = norm(minus(state.spacecraft.position, {r[0], r[1], r[2]}));
        const double velocity = norm(minus(state.spacecraft.velocity, {v[0], v[1], v[2]}));
        if (!(state.tomato == id && position <= 1e-3 && velocity <= 1e-4))
        {
            throw std::runtime_error("Docked playback differs from independent tomato ephemerides");
        }
        dockedPosition = std::max(dockedPosition, position);
        dockedVelocity = std::max(dockedVelocity, velocity);
        ++dockedChecks;
    };
    double previous = scene.startDay;
    for (std::size_t index = 0; index < mission.transfers.size(); ++index)
    {
        const auto &leg = mission.transfers[index];
        if (previous < leg.departureDay)
        {
            docked(previous + (leg.departureDay - previous) / 2, leg.source);
            const auto beforeDeparture = timeline.stateAt(std::nextafter(leg.departureDay, previous));
            boundaryPosition = std::max(boundaryPosition,
                norm(minus(beforeDeparture.spacecraft.position, leg.samples.front().position)));
        }
        const auto departure = timeline.stateAt(leg.departureDay);
        if (departure.activeLeg != index || departure.visited != index + 1 ||
            departure.spacecraft.position != leg.samples.front().position ||
            departure.spacecraft.velocity != leg.samples.front().velocity)
        {
            throw std::runtime_error("Playback did not start at the exact departure state");
        }
        const auto arrived = timeline.stateAt(leg.arrivalDay);
        if (arrived.visited != index + 2)
        {
            throw std::runtime_error("Playback did not record the exact arrival");
        }
        boundaryPosition = std::max(boundaryPosition,
            norm(minus(leg.samples.back().position, arrived.spacecraft.position)));
        if (!(boundaryPosition <= 1e-3 + closurePositionLimit))
        {
            throw std::runtime_error("Playback position discontinuity exceeds the endpoint gates");
        }
        if (arrived.tomato) { docked(leg.arrivalDay, leg.destination); }
        const auto segments = leg.samples.size() - 1;
        for (std::size_t i = 0; i < segments; ++i)
        {
            for (double fraction : {0.2113, 0.5, 0.7887})
            {
                const double day = leg.departureDay + leg.flightDays * ((i + fraction) / segments);
                const auto expected = propagate(leg.samples.front(), (day - leg.departureDay) * ::orbit::secondsPerDay);
                const auto state = timeline.stateAt(day);
                const double position = norm(minus(state.spacecraft.position, expected.position));
                const double velocity = norm(minus(state.spacecraft.velocity, expected.velocity));
                if (!(state.activeLeg == index && position <= 0.05 && velocity <= 1e-4))
                {
                    throw std::runtime_error("Interpolated playback exceeds the CPU propagation gates at leg " +
                                             std::to_string(index + 1));
                }
                flightPosition = std::max(flightPosition, position);
                flightVelocity = std::max(flightVelocity, velocity);
                ++flightChecks;
            }
        }
        previous = leg.arrivalDay;
    }
    if (timeline.stateAt(timeline.endDay()).phase != MissionPhase::Complete)
    {
        throw std::runtime_error("Playback did not complete at final arrival");
    }
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10)
              << "playback_flight_checks=" << flightChecks << " max_position_m=" << flightPosition
              << " max_velocity_mps=" << flightVelocity << '\n'
              << "playback_docked_checks=" << dockedChecks << " max_position_m=" << dockedPosition
              << " max_velocity_mps=" << dockedVelocity << '\n'
              << "playback_max_position_join_m=" << boundaryPosition << '\n';
}

void reportMission(const Mission &mission, bool perLeg)
{
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    std::size_t exceptions = 0, multiple = 0, highestRevs = 0, samples = 0;
    double pos = 0, vel = 0, chord = 0;
    for (std::size_t i = 0; i < mission.transfers.size(); ++i)
    {
        const auto &leg = mission.transfers[i];
        exceptions += leg.exceptional;
        multiple += leg.revolutions() > 0;
        highestRevs = std::max(highestRevs, leg.revolutions());
        samples += leg.samples.size();
        pos = std::max(pos, leg.closureMeters);
        vel = std::max(vel, leg.closureMps);
        chord = std::max(chord, leg.midpointChordMeters);
        if (perLeg)
        {
            std::cout << "leg=" << i+1 << " from=" << leg.source << " to=" << leg.destination << " departure="
                      << leg.departureDay << " arrival=" << leg.arrivalDay << " dv=" << leg.deltaVMps
                      << " exceptional=" << leg.exceptional << " clockwise=" << leg.clockwise
                      << " slot=" << leg.branchSlot << " revs=" << leg.revolutions() << " samples=" << leg.samples.size()
                      << " closure_m=" << leg.closureMeters << " closure_mps=" << leg.closureMps << '\n';
        }
    }
    std::cout << "transfers=" << mission.transfers.size() << " normal=" << mission.transfers.size() - exceptions
              << " exceptional=" << exceptions << " multiple_revolution=" << multiple << " max_revolutions=" << highestRevs
              << " samples=" << samples << "\nmax_closure_m=" << pos << "\nmax_closure_mps=" << vel
              << "\nmax_midpoint_chord_m=" << chord << '\n';
    if (!mission.transfers.empty()) { std::cout << "completion_days=" << mission.transfers.back().arrivalDay << '\n'; }
}
}
