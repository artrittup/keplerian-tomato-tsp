#include "MissionExport.hpp"
#include "OrbitScene.hpp"
#include "OrbitalPropagation.hpp"
#include "Problem.hpp"
#include "SolutionFile.hpp"

#include <keplerian_toolbox/planet/keplerian.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
using namespace orbit_view;
using Planet = kep_toolbox::planet::keplerian;
constexpr double pi = 3.14159265358979323846;

Planet makePlanet(const Problem &problem, const Tomato &o)
{
    if (o.a <= 0 || o.e < 0 || o.e >= 1) { throw std::runtime_error("Expected a bound elliptic tomato orbit"); }
    return Planet(kep_toolbox::epoch(problem.startTime), {o.a, o.e, o.i, o.Omega, o.omega, o.nu},
                  orbit::lunarMu, 0.0, 0.0, 0.0);
}

double periodDays(const Tomato &o)
{
    return 2.0 * pi * std::sqrt(o.a * o.a * o.a / orbit::lunarMu) / orbit::secondsPerDay;
}

Sample stateAt(const Planet &planet, double day)
{
    kep_toolbox::array3D r{}, v{};
    planet.eph(day, r, v);
    Sample sample{{r[0], r[1], r[2]}, {v[0], v[1], v[2]}};
    for (const auto *values : {&sample.position, &sample.velocity})
    {
        for (double value : *values)
        {
            if (!std::isfinite(value)) { throw std::runtime_error("PyKEP returned a nonfinite state"); }
        }
    }
    return sample;
}

Scene exportScene(const Problem &problem)
{
    if (problem.maxTotalTime <= problem.startTime || problem.tomatoes.size() > 1024)
    {
        throw std::runtime_error("Invalid mission epoch range or scene body count");
    }
    Scene scene{problem.startTime, problem.maxTotalTime, {}};
    for (const auto &body : problem.tomatoes)
    {
        const auto planet = makePlanet(problem, body);
        const double period = periodDays(body);
        if (!std::isfinite(period) || period <= 0 || problem.startTime + period / samplesPerOrbit == problem.startTime)
        {
            throw std::runtime_error("Orbit period cannot be sampled at the mission epoch");
        }
        Orbit orbit{period, {}};
        orbit.samples.reserve(samplesPerOrbit);
        for (std::size_t i = 0; i < samplesPerOrbit; ++i)
        {
            orbit.samples.push_back(stateAt(planet, problem.startTime + i * period / samplesPerOrbit));
        }
        scene.orbits.push_back(std::move(orbit));
    }
    return scene;
}

void verifyScene(const Problem &problem, const Scene &scene)
{
    if (scene.orbits.size() != problem.tomatoes.size() || scene.startDay != problem.startTime ||
        scene.endDay != problem.maxTotalTime)
    {
        throw std::runtime_error("Orbit scene does not match the reference instance");
    }
    double maximum = 0;
    std::size_t offGrid = 0;
    for (std::size_t id = 0; id < scene.orbits.size(); ++id)
    {
        const auto &body = problem.tomatoes[id];
        const auto planet = makePlanet(problem, body);
        const auto &orbit = scene.orbits[id];
        if (orbit.periodDays != periodDays(body)) { throw std::runtime_error("Orbit period changed"); }
        const auto check = [&](double day)
        {
            const auto ref = stateAt(planet, day).position;
            const auto p = positionAt(orbit, day - scene.startDay);
            const double error = std::hypot(p[0] - ref[0], p[1] - ref[1], p[2] - ref[2]);
            if (!std::isfinite(error) || error > 1e-3) { throw std::runtime_error("Position exceeded the 1 mm playback gate"); }
            maximum = std::max(maximum, error);
            ++offGrid;
        };
        for (std::size_t i = 0; i < samplesPerOrbit; ++i)
        {
            const auto expected = stateAt(planet, scene.startDay + i * orbit.periodDays / samplesPerOrbit);
            const auto &sample = orbit.samples[i];
            if (sample.position != expected.position || sample.velocity != expected.velocity)
            {
                throw std::runtime_error("Exported binary64 state differs from direct PyKEP");
            }
            check(scene.startDay + (i + 0.5) * orbit.periodDays / samplesPerOrbit);
        }
        for (double fraction : {0.0, 0.00041, 0.0279, 0.2417, 0.5, 0.8881, 0.999999, 1.0})
        {
            check(scene.startDay + fraction * (scene.endDay - scene.startDay));
        }
    }
    std::cout << "Exact PyKEP states: " << scene.orbits.size() * samplesPerOrbit
              << "\nPlayback checks: " << offGrid << "\nMaximum position error (m): " << maximum << '\n';
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        const bool mission = mode == "export-mission" || mode == "verify-mission";
        if (argc != (mission ? 5 : 4))
        {
            throw std::invalid_argument("Usage: kttsp_export_orbits export|verify INSTANCE SCENE\n"
                                        "       kttsp_export_orbits export-mission|verify-mission INSTANCE SOLUTION SCENE");
        }
        Problem problem;
        if (!problem.loadFromFile(argv[2])) { return 1; }
        if (mode == "export")
        {
            writeScene(argv[3], exportScene(problem));
            std::cout << "Exported " << problem.tomatoes.size() << " tomato orbits\n";
        }
        else if (mode == "verify") { verifyScene(problem, readScene(argv[3])); }
        else if (mission)
        {
            auto reference = reconstructMission(problem, readSolutionFile(argv[3], problem.tomatoes.size()));
            if (mode == "export-mission")
            {
                auto scene = exportScene(problem);
                scene.mission = std::move(reference);
                verifyMissionMarkers(scene);
                writeScene(argv[4], scene);
                reportMission(*scene.mission, false);
            }
            else
            {
                const auto scene = readScene(argv[4]);
                if (!scene.mission) { throw std::runtime_error("Expected a mission scene"); }
                verifyMission(reference, *scene.mission);
                verifyScene(problem, scene);
                verifyMissionMarkers(scene);
                verifyMissionPlayback(problem, scene);
                reportMission(*scene.mission, true);
            }
        }
        else { throw std::invalid_argument("Expected export, verify, export-mission or verify-mission"); }
    }
    catch (const std::exception &error)
    {
        std::cerr << "Orbit exporter - " << error.what() << '\n';
        return 1;
    }
}
