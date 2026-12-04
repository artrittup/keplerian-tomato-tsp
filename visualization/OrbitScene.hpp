#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <vector>

namespace orbit_view
{
using Vector = std::array<double, 3>;

inline constexpr std::size_t samplesPerOrbit = 1024;
inline constexpr double metersPerUnit = 1e6;
inline constexpr double moonRadiusMeters = 1737400.0;
inline constexpr double closurePositionLimit = 0.1; // Meters.
inline constexpr double closureVelocityLimit = 1e-4; // Meters per second.
inline constexpr double chordLimit = 100.0; // Meters.
inline constexpr std::size_t maxTransferSamples = 65537;
inline constexpr std::size_t maxMissionSamples = 1000000;

struct Sample
{
    Vector position;
    Vector velocity;
};

struct Orbit
{
    double periodDays;
    std::vector<Sample> samples;
};

struct Transfer
{
    std::size_t source, destination;
    double departureDay, arrivalDay, flightDays, waitDays, deltaVMps;
    bool exceptional, clockwise;
    std::size_t branchSlot;
    double closureMeters, closureMps, midpointChordMeters;
    std::vector<Sample> samples; // Uniform elapsed seconds, inclusive endpoints.

    std::size_t revolutions() const { return (branchSlot + 1) / 2; }
};

struct Mission
{
    double normalLimit, exceptionLimit;
    std::size_t exceptionBudget;
    std::vector<std::size_t> order;
    std::vector<Transfer> transfers;
};

struct Scene
{
    double startDay, endDay;
    std::vector<Orbit> orbits;
    std::optional<Mission> mission;
};

Scene readScene(const std::filesystem::path &file);
void writeScene(const std::filesystem::path &file, const Scene &scene);
Sample interpolateState(const Sample &start, const Sample &end, double fraction, double seconds);
Sample orbitStateAt(const Orbit &orbit, double elapsedDays);
Vector positionAt(const Orbit &orbit, double elapsedDays);
}
