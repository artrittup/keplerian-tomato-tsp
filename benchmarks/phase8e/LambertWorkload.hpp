#pragma once

#include "LambertBatch.hpp"

#include <array>
#include <charconv>
#include <istream>
#include <limits>
#include <locale>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lambert::bench
{
inline constexpr char inputMagic[] = "KTTSP_LAMBERT_INPUT_V1";
inline constexpr char referenceMagic[] = "KTTSP_LAMBERT_REFERENCE_V1";
inline constexpr std::array<std::size_t, 3> batchSizes{256, 4096, 65536};
inline constexpr std::size_t warmupQueries = 8192;

inline std::vector<std::size_t> capacities(std::string_view selected)
{
    if (selected.empty()) { return {batchSizes.begin(), batchSizes.end()}; }
    std::size_t value = 0;
    const auto end = selected.data() + selected.size();
    const auto parsed = std::from_chars(selected.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value == 0 || value > batchSizes.back())
    {
        throw std::invalid_argument("Benchmark capacity must be between 1 and 65536");
    }
    return {value};
}

inline std::ostream &writeVector(std::ostream &out, Vector v) { return out << v.x << ' ' << v.y << ' ' << v.z; }
inline std::istream &readVector(std::istream &in, Vector &v) { return in >> v.x >> v.y >> v.z; }

inline Result emptyResult(Status status)
{
    return {status, {}, 0, noWinner, std::numeric_limits<double>::infinity()};
}

struct Workload
{
    std::vector<Query> queries;
    std::vector<std::string> labels;
    std::size_t traceStart = 0;
    double normalLimit = 0, exceptionLimit = 0;
};

inline Workload readWorkload(std::istream &in)
{
    in.imbue(std::locale::classic());
    Workload work;
    std::string label;
    if (!(in >> label >> work.normalLimit >> work.exceptionLimit) || label != inputMagic)
    {
        throw std::runtime_error("Invalid Lambert input header");
    }
    bool trace = false;
    while (in >> label)
    {
        Query q;
        if (!(in >> q.flightSeconds) || !readVector(in, q.startPosition) || !readVector(in, q.endPosition) ||
            !readVector(in, q.startVelocity) || !readVector(in, q.endVelocity))
        {
            throw std::runtime_error("Malformed Lambert input row " + std::to_string(work.queries.size()));
        }
        if (!trace && label == "trace")
        {
            work.traceStart = work.queries.size();
            trace = true;
        }
        if (trace && label != "trace") { throw std::runtime_error("Lambert trace rows must be contiguous"); }
        work.labels.push_back(label);
        work.queries.push_back(q);
    }
    if (!in.eof() || in.bad() || !trace) { throw std::runtime_error("Incomplete Lambert input"); }
    return work;
}
}
