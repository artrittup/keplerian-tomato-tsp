#pragma once

#include <array>
#include <filesystem>
#include <vector>

namespace orbit_view
{
using Vector = std::array<double, 3>;

inline constexpr std::size_t samplesPerOrbit = 1024;
inline constexpr double metersPerUnit = 1e6;
inline constexpr double moonRadiusMeters = 1737400.0;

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

struct Scene
{
    double startDay, endDay;
    std::vector<Orbit> orbits;
};

Scene readScene(const std::filesystem::path &file);
void writeScene(const std::filesystem::path &file, const Scene &scene);
Vector positionAt(const Orbit &orbit, double elapsedDays);
}
