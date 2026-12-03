#pragma once

#include <cstdint>

namespace lambert
{
inline constexpr int revolutionCap = 20;
inline constexpr int slotsPerDirection = 1 + 2 * revolutionCap;
inline constexpr int slotCount = 2 * slotsPerDirection;
inline constexpr int noWinner = -1;

struct Vector { double x, y, z; };

struct Query
{
    Vector startPosition, endPosition; // Meters, lunar inertial frame.
    Vector startVelocity, endVelocity; // Orbital velocities, m/s.
    double flightSeconds;
};

enum class Status : std::uint32_t { Ok, InvalidInput, NoFiniteCandidate, NumericalFailure };
enum class BranchStatus : std::uint32_t { Unavailable, Ok, NumericalFailure };

struct Candidate
{
    BranchStatus status;
    Vector launch, arrival; // Transfer velocities, m/s.
    double deltaV;
};

struct Result
{
    Status status;
    int counts[2]; // Finite candidates in prograde and retrograde order.
    int failedBranches;
    int winner;
    double deltaV; // Infinity when no usable candidate was found.
};

// Each direction stores zero-revolution, then left/right branches in increasing revolution order.
}
