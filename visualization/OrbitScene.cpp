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
namespace
{
bool readSample(std::istream &in, Sample &sample)
{
    for (auto *values : {&sample.position, &sample.velocity})
    {
        for (double &x : *values)
        {
            if (!(in >> x) || !std::isfinite(x)) { return false; }
        }
    }
    return true;
}

void writeSample(std::ostream &out, const Sample &sample)
{
    for (double x : sample.position) { out << x << ' '; }
    out << sample.velocity[0] << ' ' << sample.velocity[1] << ' ' << sample.velocity[2] << '\n';
}

bool range(double value, double limit)
{
    return std::isfinite(value) && value >= 0 && value <= limit;
}

Mission readMission(std::istream &input, std::size_t count, double start, double end)
{
    Mission mission{};
    std::string section;
    if (!(input >> section >> mission.normalLimit >> mission.exceptionLimit >> mission.exceptionBudget) ||
        section != "MISSION" || !std::isfinite(mission.exceptionLimit) ||
        !range(mission.normalLimit, mission.exceptionLimit) || mission.exceptionBudget > std::numeric_limits<int>::max())
    {
        throw std::runtime_error("Malformed mission header");
    }
    std::vector<bool> seen(count);
    mission.order.resize(count);
    for (auto &id : mission.order)
    {
        if (!(input >> id) || id >= count || seen[id]) { throw std::runtime_error("Malformed mission visit order"); }
        seen[id] = true;
    }
    mission.transfers.resize(count - 1);
    double previous = start;
    std::size_t used = 0, totalSamples = 0;
    for (std::size_t i = 0; i < mission.transfers.size(); ++i)
    {
        auto &leg = mission.transfers[i];
        int exceptional = 0, clockwise = 0;
        std::size_t samples = 0;
        if (!(input >> section >> leg.source >> leg.destination >> leg.departureDay >> leg.arrivalDay
              >> leg.flightDays >> leg.waitDays >> leg.deltaVMps >> exceptional >> clockwise >> leg.branchSlot
              >> leg.closureMeters >> leg.closureMps >> leg.midpointChordMeters >> samples) || section != "LEG" ||
            leg.source != mission.order[i] || leg.destination != mission.order[i+1] ||
            !std::isfinite(leg.departureDay) || !std::isfinite(leg.arrivalDay) ||
            leg.departureDay < previous || leg.arrivalDay > end || leg.flightDays <= 0 ||
            leg.arrivalDay != leg.departureDay + leg.flightDays || leg.waitDays != leg.departureDay - previous ||
            !range(leg.deltaVMps, mission.exceptionLimit) || exceptional != (leg.deltaVMps > mission.normalLimit) ||
            (clockwise != 0 && clockwise != 1) || leg.branchSlot > 40 ||
            !range(leg.closureMeters, closurePositionLimit) || !range(leg.closureMps, closureVelocityLimit) ||
            !range(leg.midpointChordMeters, chordLimit) ||
            samples < 2 || samples > maxTransferSamples || samples > maxMissionSamples - totalSamples)
        {
            throw std::runtime_error("Malformed mission transfer record");
        }
        previous = leg.arrivalDay;
        leg.exceptional = exceptional != 0;
        leg.clockwise = clockwise != 0;
        used += leg.exceptional;
        if (used > mission.exceptionBudget) { throw std::runtime_error("Mission scene exceeds its exception budget"); }
        totalSamples += samples;
        leg.samples.resize(samples);
        for (auto &sample : leg.samples)
        {
            if (!readSample(input, sample)) { throw std::runtime_error("Malformed or nonfinite transfer sample"); }
        }
    }
    return mission;
}

void writeMission(std::ostream &out, const Mission &mission)
{
    out << "MISSION " << mission.normalLimit << ' ' << mission.exceptionLimit << ' ' << mission.exceptionBudget << '\n';
    for (auto id : mission.order) { out << id << ' '; }
    out << '\n';
    for (const auto &leg : mission.transfers)
    {
        out << "LEG " << leg.source << ' ' << leg.destination << ' ' << leg.departureDay << ' ' << leg.arrivalDay << ' '
            << leg.flightDays << ' ' << leg.waitDays << ' ' << leg.deltaVMps << ' ' << leg.exceptional << ' '
            << leg.clockwise << ' ' << leg.branchSlot << ' ' << leg.closureMeters << ' ' << leg.closureMps << ' '
            << leg.midpointChordMeters << ' ' << leg.samples.size() << '\n';
        for (const auto &sample : leg.samples) { writeSample(out, sample); }
    }
}
}

Scene readScene(const std::filesystem::path &file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input) { throw std::runtime_error("Cannot open orbit scene"); }
    input.imbue(std::locale::classic());
    Scene scene{};
    std::string magic;
    std::size_t count = 0, samples = 0;
    if (!(input >> magic >> scene.startDay >> scene.endDay >> count >> samples) ||
        (magic != "KTTSP_ORBIT_SCENE_V1" && magic != "KTTSP_ORBIT_SCENE_V2") ||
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
            if (!readSample(input, point)) { throw std::runtime_error("Malformed or nonfinite orbital sample"); }
        }
    }
    if (magic == "KTTSP_ORBIT_SCENE_V2") { scene.mission = readMission(input, count, scene.startDay, scene.endDay); }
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
           << (scene.mission ? "KTTSP_ORBIT_SCENE_V2 " : "KTTSP_ORBIT_SCENE_V1 ") << scene.startDay << ' ' << scene.endDay << ' '
           << scene.orbits.size() << ' ' << samplesPerOrbit << '\n';
    for (std::size_t i = 0; i < scene.orbits.size(); ++i)
    {
        const auto &orbit = scene.orbits[i];
        output << i << ' ' << orbit.periodDays << '\n';
        for (const auto &point : orbit.samples) { writeSample(output, point); }
    }
    if (scene.mission) { writeMission(output, *scene.mission); }
    output.close();
    if (!output) { throw std::runtime_error("Could not write complete orbit scene"); }
}

Sample interpolateState(const Sample &a, const Sample &b, double u, double seconds)
{
    if (u <= 0) { return a; }
    if (u >= 1) { return b; }
    const double v = 1.0 - u;
    Sample output{};
    for (std::size_t j = 0; j < output.position.size(); ++j)
    {
        output.position[j] = v * v * ((1.0 + 2.0 * u) * a.position[j] + u * seconds * a.velocity[j]) +
                             u * u * ((3.0 - 2.0 * u) * b.position[j] - v * seconds * b.velocity[j]);
        // Differentiate the Hermite polynomial. Subtract the positions before scaling.
        output.velocity[j] = 6 * u * v * (b.position[j] - a.position[j]) / seconds +
                             v * (1 - 3 * u) * a.velocity[j] + u * (3 * u - 2) * b.velocity[j];
    }
    return output;
}

Sample orbitStateAt(const Orbit &orbit, double elapsedDays)
{
    const double interval = orbit.periodDays / orbit.samples.size();
    const double phase = std::fmod(elapsedDays, orbit.periodDays);
    const double slot = (phase < 0.0 ? phase + orbit.periodDays : phase) / interval;
    const auto i = std::min(static_cast<std::size_t>(slot), orbit.samples.size() - 1);
    const auto &a = orbit.samples[i];
    const auto &b = orbit.samples[(i + 1) % orbit.samples.size()];
    return interpolateState(a, b, slot - i, interval * ::orbit::secondsPerDay);
}

Vector positionAt(const Orbit &orbit, double elapsedDays)
{
    return orbitStateAt(orbit, elapsedDays).position;
}
}
