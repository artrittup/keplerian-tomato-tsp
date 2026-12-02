#pragma once

#include <cstdint>

namespace orbit
{
inline constexpr double lunarMu = 4.9048695e12; // m^3/s^2
inline constexpr double secondsPerDay = 86400.0;

struct Elements
{
    double semiMajorAxis;
    double eccentricity;
    double inclination;
    double ascendingNode;
    double periapsis;
    double meanAnomaly;
    double referenceDays;
};

struct Query
{
    std::uint32_t orbitIndex;
    double epochDays; // Absolute MJD2000.
};

enum class Status : std::uint32_t { Ok, InvalidInput, NoConvergence, NonFinite };

struct State
{
    Status status;
    double position[3]; // Moon-centered inertial meters.
    double velocity[3]; // Inertial meters per second.
};
}
