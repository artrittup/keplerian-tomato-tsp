#include "OrbitScene.hpp"
#include "OrbitalPropagation.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <stdexcept>
#include <string>

namespace orbit_view
{
Scene readScene(const std::filesystem::path &file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) { throw std::runtime_error("Cannot open orbit scene"); }
    input.imbue(std::locale::classic());
    Scene scene{};
    std::string magic;
    std::size_t count = 0, samples = 0;
    if (!(input >> magic >> scene.startDay >> scene.endDay >> count >> samples) || magic != "KTTSP_ORBIT_SCENE_V1" ||
        !std::isfinite(scene.startDay) || !std::isfinite(scene.endDay - scene.startDay) ||
        scene.endDay <= scene.startDay || count == 0 || count > 1024 || samples != samplesPerOrbit)
    {
        throw std::runtime_error("Malformed or unsupported orbit scene header");
    }
    scene.orbits.resize(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        auto &orbit = scene.orbits[i];
        std::size_t id = 0;
        if (!(input >> id >> orbit.periodDays) || id != i || orbit.periodDays <= 0 ||
            !std::isfinite(orbit.periodDays * ::orbit::secondsPerDay) ||
            orbit.periodDays / samplesPerOrbit == 0)
        {
            throw std::runtime_error("Malformed orbit index or period");
        }
        orbit.samples.resize(samples);
        for (auto &point : orbit.samples)
        {
            for (auto *values : {&point.position, &point.velocity})
            {
                for (double &value : *values)
                {
                    if (!(input >> value) || !std::isfinite(value))
                    {
                        throw std::runtime_error("Malformed or nonfinite orbital sample");
                    }
                }
            }
        }
    }
    input >> std::ws;
    if (!input.eof() || input.bad()) { throw std::runtime_error("Trailing data in orbit scene"); }
    return scene;
}

void writeScene(const std::filesystem::path &file, const Scene &scene)
{
    if (std::filesystem::exists(std::filesystem::symlink_status(file)))
    {
        throw std::runtime_error("Scene output already exists. Use a fresh path");
    }
    std::ofstream output(file, std::ios::binary);
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<double>::max_digits10)
           << "KTTSP_ORBIT_SCENE_V1 " << scene.startDay << ' ' << scene.endDay << ' '
           << scene.orbits.size() << ' ' << samplesPerOrbit << '\n';
    for (std::size_t i = 0; i < scene.orbits.size(); ++i)
    {
        const auto &orbit = scene.orbits[i];
        output << i << ' ' << orbit.periodDays << '\n';
        for (const auto &point : orbit.samples)
        {
            for (double x : point.position) { output << x << ' '; }
            output << point.velocity[0] << ' ' << point.velocity[1] << ' ' << point.velocity[2] << '\n';
        }
    }
    output.close();
    if (!output) { throw std::runtime_error("Could not write complete orbit scene"); }
}

Vector positionAt(const Orbit &orbit, double elapsedDays)
{
    const double interval = orbit.periodDays / orbit.samples.size();
    const double phase = std::fmod(elapsedDays, orbit.periodDays);
    const double slot = (phase < 0.0 ? phase + orbit.periodDays : phase) / interval;
    const auto i = std::min(static_cast<std::size_t>(slot), orbit.samples.size() - 1);
    const auto &a = orbit.samples[i];
    const auto &b = orbit.samples[(i + 1) % orbit.samples.size()];
    const double u = slot - i;
    const double v = 1.0 - u;
    const double seconds = interval * ::orbit::secondsPerDay;
    Vector output{};
    for (std::size_t j = 0; j < output.size(); ++j)
    {
        output[j] = v * v * ((1.0 + 2.0 * u) * a.position[j] + u * seconds * a.velocity[j]) +
                    u * u * ((3.0 - 2.0 * u) * b.position[j] - v * seconds * b.velocity[j]);
    }
    return output;
}
}
