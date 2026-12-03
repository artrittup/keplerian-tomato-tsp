#include "LambertWorkload.hpp"
#include "OrbitalPropagation.hpp"
#include "Problem.hpp"
#include "TransferTraceReader.hpp"

#include <keplerian_toolbox/exceptions.hpp>
#include <keplerian_toolbox/lambert_problem.hpp>
#include <keplerian_toolbox/planet/keplerian.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string_view>

namespace
{
using namespace lambert;
using namespace lambert::bench;
using Planet = kep_toolbox::planet::keplerian;
using Clock = std::chrono::steady_clock;
constexpr double pi = 3.14159265358979323846;

Vector vector(const kep_toolbox::array3D &a) { return {a[0], a[1], a[2]}; }
kep_toolbox::array3D array(Vector a) { return {{a.x, a.y, a.z}}; }
double distance(Vector a, Vector b)
{
    const double x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return std::sqrt(x*x+y*y+z*z);
}

Result solve(const Query &q, Candidate *branches = nullptr)
{
    if (branches) { std::fill_n(branches, slotCount, Candidate{}); }
    if (q.flightSeconds <= 0 || !std::isfinite(q.flightSeconds)) { return emptyResult(Status::InvalidInput); }
    const Vector p1 = q.startPosition, p2 = q.endPosition;
    const double c = distance(p1, p2), r1 = distance(p1, {}), r2 = distance(p2, {});
    const double s = (c+r1+r2)/2;
    const double t = std::sqrt(2*orbit::lunarMu/s/s/s)*q.flightSeconds;
    if (!(r1 > 0 && r2 > 0 && std::isfinite(t) && t > 0 &&
          t/pi < std::numeric_limits<int>::max() + 1.0))
    {
        return emptyResult(Status::NumericalFailure);
    }
    auto result = emptyResult(Status::NoFiniteCandidate);
    // PyKEP's direction convention requires a nonzero z component of the plane normal.
    if (c == 0 || (p1.x/r1)*(p2.y/r2) - (p1.y/r1)*(p2.x/r2) == 0) { return result; }
    for (int direction = 0; direction < 2; ++direction)
    {
        try
        {
            const kep_toolbox::lambert_problem transfer(array(p1), array(p2), q.flightSeconds,
                                                        orbit::lunarMu, direction, revolutionCap);
            for (std::size_t i = 0; i < transfer.get_v1().size(); ++i)
            {
                const auto launch = vector(transfer.get_v1()[i]), arrival = vector(transfer.get_v2()[i]);
                const auto dv = distance(launch, q.startVelocity) + distance(arrival, q.endVelocity);
                const int slot = direction*slotsPerDirection + static_cast<int>(i);
                if (!std::isfinite(dv))
                {
                    if (branches) { branches[slot].status = BranchStatus::NumericalFailure; }
                    ++result.failedBranches;
                    continue;
                }
                if (branches) { branches[slot] = {BranchStatus::Ok, launch, arrival, dv}; }
                ++result.counts[direction];
                if (dv < result.deltaV) { result.winner = slot; result.deltaV = dv; }
            }
        }
        catch (const kep_toolbox_error &)
        {
            // TransferSolver likewise tries the other direction after a PyKEP exception.
        }
    }
    if (result.winner != noWinner) { result.status = Status::Ok; }
    return result;
}

void writeQuery(std::ostream &out, const std::string &label, const Query &q)
{
    out << label << ' ' << q.flightSeconds << ' ';
    writeVector(out, q.startPosition) << ' ';
    writeVector(out, q.endPosition) << ' ';
    writeVector(out, q.startVelocity) << ' ';
    writeVector(out, q.endVelocity) << '\n';
}

Query endpoints(const Planet &source, const Planet &dest, double departure, double flight)
{
    kep_toolbox::array3D r1{}, r2{}, v1{}, v2{};
    source.eph(departure, r1, v1);
    dest.eph(departure + flight, r2, v2);
    return {vector(r1), vector(r2), vector(v1), vector(v2), flight * orbit::secondsPerDay};
}

Planet planet(double epoch, const kep_toolbox::array6D &elements)
{
    return Planet(kep_toolbox::epoch(epoch), elements, orbit::lunarMu, 0.0, 0.0, 0.0);
}

void fixtures(std::istream &in, std::ostream &out)
{
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line.front() == '#') { continue; }
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string label, deltaV, strict, published;
        double epoch, departure, flight;
        kep_toolbox::array6D source{}, dest{};
        if (!(row >> label >> epoch >> departure >> flight >> deltaV >> strict >> published))
        {
            throw std::runtime_error("Invalid transfer fixture");
        }
        for (auto *orbit : {&source, &dest})
        {
            for (auto &value : *orbit)
            {
                if (!(row >> value)) { throw std::runtime_error("Invalid fixture elements"); }
            }
        }
        writeQuery(out, label, endpoints(planet(epoch, source), planet(epoch, dest), departure, flight));
    }
    if (in.bad()) { throw std::runtime_error("Could not read Lambert fixtures"); }

    constexpr double a = 1e7;
    const double v = std::sqrt(orbit::lunarMu/a), period = 2*pi*a/v;
    const Query quarter{{a,0,0}, {0,a,0}, {0,v,0}, {-v,0,0}, period/4};
    auto test = quarter;
    test.flightSeconds += period*30;
    writeQuery(out, "twenty_cap", test);
    test.flightSeconds = quarter.flightSeconds + period*3;
    writeQuery(out, "circular_three_turns", test);
    test = quarter;
    test.flightSeconds = 5;
    writeQuery(out, "very_short_hyperbolic", test);
    test.flightSeconds = std::sqrt(std::pow((2*a + std::sqrt(2)*a)/2, 3)/(2*orbit::lunarMu))
        * 2/3 * (1 - std::pow(std::sqrt(1 - std::sqrt(2)*a/((2*a + std::sqrt(2)*a)/2)), 3));
    writeQuery(out, "near_parabolic", test);
    test = quarter;
    test.endPosition = {-a, 0.01, 0};
    writeQuery(out, "almost_antipodal", test);
    test = quarter;
    test.endPosition = {0, 0, a};
    writeQuery(out, "undefined_polar_direction", test);
    test.endPosition = test.startPosition;
    writeQuery(out, "coincident", test);
}

void appendTrace(const Problem &problem, std::istream &in, std::ostream &out, std::size_t stride)
{
    std::vector<Planet> planets;
    planets.reserve(problem.tomatoes.size());
    for (const auto &o : problem.tomatoes)
    {
        planets.push_back(planet(problem.startTime, {{o.a, o.e, o.i, o.Omega, o.omega, o.nu}}));
    }
    TransferTraceReader trace(in);
    std::vector<TransferBatchQuery> buffer(4096);
    std::deque<TransferBatchQuery> tail;
    const auto write = [&](const TransferBatchQuery &q)
    {
        writeQuery(out, "trace", endpoints(planets.at(q.source), planets.at(q.destination),
                                          q.departureDays, q.flightDays));
    };
    std::size_t index = 0;
    while (const auto size = trace.read(buffer.data(), buffer.size()))
    {
        for (std::size_t i = 0; i < size; ++i, ++index)
        {
            tail.push_back(buffer[i]);
            if (tail.size() <= 48) { continue; }
            if ((index-48)%stride == 0) { write(tail.front()); }
            tail.pop_front();
        }
    }
    for (const auto &q : tail) { write(q); }
    std::cout << "trace_records=" << index << " stride=" << stride << '\n';
}

void reference(std::ostream &out, const Workload &work)
{
    out << referenceMagic << ' ' << work.queries.size() << '\n';
    std::array<Candidate, slotCount> branches;
    for (const auto &q : work.queries)
    {
        const auto r = solve(q, branches.data());
        out << static_cast<unsigned>(r.status) << ' ' << r.counts[0] << ' ' << r.counts[1] << ' '
            << r.failedBranches << ' ' << r.winner << ' ' << (r.winner == noWinner ? 0 : r.deltaV) << '\n';
        for (int i = 0; i < slotCount; ++i)
        {
            const auto &b = branches[i];
            if (b.status == BranchStatus::Unavailable) { continue; }
            out << i << ' ' << static_cast<unsigned>(b.status) << ' ';
            writeVector(out, b.launch) << ' ';
            writeVector(out, b.arrival) << ' ' << b.deltaV << '\n';
        }
    }
}

void benchmark(const Workload &work, const std::vector<std::size_t> &plan)
{
    const auto first = work.traceStart, count = work.queries.size() - first;
    const auto setup = Clock::now();
    std::vector<Result> results(plan.back());
    const double initialized = std::chrono::duration<double, std::milli>(Clock::now()-setup).count();
    std::cout << std::setprecision(9) << "cpu_initialize_ms=" << initialized << '\n';
    for (const auto cap : plan)
    {
        const auto run = [&](std::size_t offset, std::size_t n)
        {
            for (std::size_t i = 0; i < n; ++i) { results[i] = solve(work.queries[first + offset + i]); }
        };
        const auto warm = std::min(warmupQueries, count);
        for (std::size_t offset = 0; offset < warm; offset += cap)
        {
            run(offset, std::min(cap, warm-offset));
        }
        double ms = 0, checksum = 0;
        for (std::size_t offset = 0; offset < count; offset += cap)
        {
            const auto n = std::min(cap, count-offset);
            const auto start = Clock::now();
            run(offset, n);
            ms += std::chrono::duration<double, std::milli>(Clock::now()-start).count();
            checksum += results[n-1].deltaV;
        }
        std::cout << "cpu," << cap << ',' << count << ',' << ms << ',' << checksum << '\n';
    }
}

std::size_t parseStride(std::string_view text)
{
    std::size_t stride = 0;
    const auto last = text.data() + text.size();
    const auto value = std::from_chars(text.data(), last, stride);
    if (value.ec != std::errc{} || value.ptr != last || stride == 0)
    {
        throw std::invalid_argument("Trace stride must be positive");
    }
    return stride;
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if (mode == "generate" && (argc == 6 || argc == 7))
        {
            Problem problem;
            if (!problem.loadFromFile(argv[2])) { return 1; }
            std::ifstream input(argv[3]), trace(argv[4], std::ios::binary);
            std::ofstream output(argv[5], std::ios::binary);
            if (!input || !trace || !output) { throw std::runtime_error("Could not open Lambert workload files"); }
            output.imbue(std::locale::classic());
            output << std::setprecision(std::numeric_limits<double>::max_digits10)
                   << inputMagic << ' ' << problem.maxDeltaV << ' ' << problem.maxExceptionDeltaV << '\n';
            fixtures(input, output);
            appendTrace(problem, trace, output, argc == 7 ? parseStride(argv[6]) : 64);
            output.close();
            return output ? 0 : 1;
        }
        if ((mode == "reference" && argc == 4) || (mode == "benchmark" && (argc == 3 || argc == 4)))
        {
            std::ifstream input(argv[2], std::ios::binary);
            const auto work = readWorkload(input);
            if (mode == "benchmark") { benchmark(work, capacities(argc == 4 ? argv[3] : "")); return 0; }
            std::ofstream output(argv[3], std::ios::binary);
            output.imbue(std::locale::classic());
            output << std::setprecision(std::numeric_limits<double>::max_digits10);
            reference(output, work);
            output.close();
            return output ? 0 : 1;
        }
        std::cerr << "Usage: lambert_reference generate INSTANCE FIXTURES TRACE INPUT [STRIDE]\n"
                     "       lambert_reference reference INPUT OUTPUT\n"
                     "       lambert_reference benchmark INPUT [CAPACITY]\n";
        return 1;
    }
    catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
