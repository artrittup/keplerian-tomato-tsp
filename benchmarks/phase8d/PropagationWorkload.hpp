#pragma once

#include "OrbitalPropagation.hpp"

#include <array>
#include <cstddef>
#include <iomanip>
#include <istream>
#include <limits>
#include <locale>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace orbit::bench
{
enum Group : std::size_t { Fixture, EasyGrid, Difficult, Trace, GroupCount };
inline constexpr std::array<const char *, GroupCount> groupNames{"fixture", "easy_grid", "difficult", "trace"};
inline constexpr std::array<std::size_t, 3> batchSizes{256, 4096, 65536};

struct Workload
{
    std::vector<Elements> orbits;
    std::vector<Query> queries;
    std::vector<std::size_t> groups;
    std::vector<State> reference;
};

inline void writeWorkload(std::ostream &out, const Workload &work)
{
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10)
        << "KTTSP_EPHEMERIS_V1 " << work.orbits.size() << ' ' << work.queries.size() << '\n';
    for (const auto &o : work.orbits)
    {
        out << o.semiMajorAxis << ' ' << o.eccentricity << ' ' << o.inclination << ' ' << o.ascendingNode
            << ' ' << o.periapsis << ' ' << o.meanAnomaly << ' ' << o.referenceDays << '\n';
    }
    for (std::size_t i = 0; i < work.queries.size(); ++i)
    {
        const auto &q = work.queries[i];
        const auto &s = work.reference[i];
        out << work.groups[i] << ' ' << q.orbitIndex << ' ' << q.epochDays;
        for (double component : s.position) { out << ' ' << component; }
        for (double component : s.velocity) { out << ' ' << component; }
        out << '\n';
    }
    if (!out) { throw std::runtime_error("Could not write ephemeris workload"); }
}

inline Workload readWorkload(std::istream &in)
{
    in.imbue(std::locale::classic());
    std::string magic;
    std::size_t orbitCount = 0, count = 0;
    if (!(in >> magic >> orbitCount >> count) || magic != "KTTSP_EPHEMERIS_V1" ||
        orbitCount == 0 || orbitCount > 1000000 || count == 0 || count > 20000000)
    {
        throw std::runtime_error("Invalid ephemeris workload header");
    }

    Workload work;
    work.orbits.resize(orbitCount);
    for (auto &o : work.orbits)
    {
        if (!(in >> o.semiMajorAxis >> o.eccentricity >> o.inclination >> o.ascendingNode >>
              o.periapsis >> o.meanAnomaly >> o.referenceDays))
        {
            throw std::runtime_error("Invalid ephemeris orbit row");
        }
    }
    work.queries.resize(count);
    work.groups.resize(count);
    work.reference.resize(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        auto &q = work.queries[i];
        auto &s = work.reference[i];
        s.status = Status::Ok;
        if (!(in >> work.groups[i] >> q.orbitIndex >> q.epochDays >>
              s.position[0] >> s.position[1] >> s.position[2] >>
              s.velocity[0] >> s.velocity[1] >> s.velocity[2]) ||
            work.groups[i] >= GroupCount || q.orbitIndex >= orbitCount ||
            (i > 0 && work.groups[i] < work.groups[i - 1]))
        {
            throw std::runtime_error("Invalid ephemeris query row " + std::to_string(i));
        }
    }
    if (in >> magic || !in.eof()) { throw std::runtime_error("Unexpected ephemeris workload tail"); }
    return work;
}

inline std::size_t traceStart(const Workload &work)
{
    std::size_t start = 0;
    while (start < work.groups.size() && work.groups[start] != Trace) { ++start; }
    if (start == work.groups.size()) { throw std::runtime_error("Benchmark requires trace endpoints"); }
    return start;
}
}
