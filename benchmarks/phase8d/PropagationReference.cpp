#include "Problem.hpp"
#include "PropagationWorkload.hpp"
#include "TransferTraceReader.hpp"

#include <keplerian_toolbox/planet/keplerian.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <deque>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string_view>
#include <utility>

namespace
{
using namespace orbit;
using namespace orbit::bench;
using Clock = std::chrono::steady_clock;

class Oracle
{
public:
    explicit Oracle(const std::vector<Elements> &orbits)
    {
        planets_.reserve(orbits.size());
        for (const auto &o : orbits)
        {
            const kep_toolbox::array6D elements{{o.semiMajorAxis, o.eccentricity, o.inclination,
                o.ascendingNode, o.periapsis, o.meanAnomaly}};
            planets_.emplace_back(kep_toolbox::epoch(o.referenceDays), elements, lunarMu, 0.0, 0.0, 0.0);
        }
    }

    State evaluate(const Query &query) const
    {
        kep_toolbox::array3D r{}, v{};
        planets_.at(query.orbitIndex).eph(query.epochDays, r, v);
        return {Status::Ok, {r[0], r[1], r[2]}, {v[0], v[1], v[2]}};
    }

private:
    std::vector<kep_toolbox::planet::keplerian> planets_;
};

void append(Workload &work, std::uint32_t orbitIndex, double epoch, Group group)
{
    work.queries.push_back({orbitIndex, epoch});
    work.groups.push_back(group);
}

void appendFixtures(Workload &work, std::istream &input)
{
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty() || line.front() == '#') { continue; }
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string name, deltaV, strict, published;
        double reference, departure, flight;
        if (!(row >> name >> reference >> departure >> flight >> deltaV >> strict >> published))
        {
            throw std::runtime_error("Malformed transfer fixture row");
        }
        for (double epoch : {departure, departure + flight})
        {
            Elements o{};
            o.referenceDays = reference;
            if (!(row >> o.semiMajorAxis >> o.eccentricity >> o.inclination >> o.ascendingNode >>
                  o.periapsis >> o.meanAnomaly))
            {
                throw std::runtime_error("Malformed transfer fixture orbit");
            }
            append(work, static_cast<std::uint32_t>(work.orbits.size()), epoch, Fixture);
            work.orbits.push_back(o);
        }
    }
    if (!input.eof() || work.queries.empty()) { throw std::runtime_error("Could not read transfer fixtures"); }
}

void appendDifficult(Workload &work)
{
    constexpr double cut = 0.001;
    constexpr double pi = 3.14159265358979323846;
    const double low = std::nextafter(cut, 0.0), high = std::nextafter(cut, 1.0);
    const Elements cases[] = {
        {1e7, 0.0, 0.0, 1.3, 0.7, 0.25, 23.5},
        {1e7, 0.0, pi, 0.7, 2.0, -pi, -4.25},
        {1e7, low, 0.6, 1.2, 0.7, 2.9, 23.5},
        {1e7, cut, 0.6, 1.2, 0.7, 2.9, 23.5},
        {1e7, high, 0.6, 1.2, 0.7, 2.9, 23.5},
        {1e7, 0.25, low, 1.2, 0.7, -0.75, 23.5},
        {1e7, 0.25, cut, 1.2, 0.7, -0.75, 23.5},
        {1e7, 0.25, high, 1.2, 0.7, -0.75, 23.5},
        {1e7, 0.95, 0.4, 0.2, 0.3, 0.0, 0.0},
        {1e7, 0.999, 0.4, 0.2, 0.3, 1e-6, 0.0},
        {1e7, 0.2, -0.2, 0.5, 1.1, 3 * pi, -7.25}
    };
    for (const auto &o : cases)
    {
        const auto index = static_cast<std::uint32_t>(work.orbits.size());
        work.orbits.push_back(o);
        for (double dt : {-200.0, -0.5, -1e-8, 0.0, 1e-8, 0.5, 200.0})
        {
            append(work, index, o.referenceDays + dt, Difficult);
        }
    }
}

void appendTrace(Workload &work, std::istream &input, std::size_t stride, std::size_t tomatoCount)
{
    TransferTraceReader trace(input);
    std::vector<TransferBatchQuery> buffer(4096);
    std::deque<TransferBatchQuery> tail;
    const auto appendEndpoints = [&](const TransferBatchQuery &query)
    {
        if (query.source >= tomatoCount || query.destination >= tomatoCount ||
            !std::isfinite(query.departureDays) || !std::isfinite(query.flightDays) || query.flightDays <= 0 ||
            !std::isfinite(query.departureDays + query.flightDays))
        {
            throw std::runtime_error("Invalid endpoint in sampled transfer trace");
        }
        append(work, query.source, query.departureDays, Trace);
        append(work, query.destination, query.departureDays + query.flightDays, Trace);
    };
    std::size_t index = 0;
    while (const auto count = trace.read(buffer.data(), buffer.size()))
    {
        for (std::size_t i = 0; i < count; ++i, ++index)
        {
            tail.push_back(buffer[i]);
            if (tail.size() > 48)
            {
                if ((index - 48) % stride == 0) { appendEndpoints(tail.front()); }
                tail.pop_front();
            }
        }
    }
    if (index == 0) { throw std::runtime_error("Empty transfer trace"); }
    for (const auto &query : tail) { appendEndpoints(query); }
    std::cout << "trace_records=" << index << " stride=" << stride << '\n';
}

Workload prepare(const Problem &problem, std::istream &fixtures, std::istream &trace, std::size_t stride)
{
    Workload work;
    for (const auto &o : problem.tomatoes)
    {
        // The file column named nu is the MJD2000 reference mean anomaly in KTTSP.
        work.orbits.push_back({o.a, o.e, o.i, o.Omega, o.omega, o.nu, problem.startTime});
    }
    appendFixtures(work, fixtures);
    for (std::uint32_t i = 0; i < problem.tomatoes.size(); ++i)
    {
        for (double dt : {-1.0, 0.0, 0.001, 0.125, 1.0, 10.0, 50.0, problem.maxTotalTime})
        {
            append(work, i, problem.startTime + dt, EasyGrid);
        }
    }
    appendDifficult(work);
    appendTrace(work, trace, stride, problem.tomatoes.size());

    const Oracle reference(work.orbits);
    work.reference.reserve(work.queries.size());
    for (const auto &query : work.queries)
    {
        const auto state = reference.evaluate(query);
        for (int i = 0; i < 3; ++i)
        {
            if (!std::isfinite(state.position[i]) || !std::isfinite(state.velocity[i]))
            {
                throw std::runtime_error("Nonfinite PyKEP reference at row " + std::to_string(work.reference.size()));
            }
        }
        work.reference.push_back(state);
    }
    return work;
}

void timeCpu(const Workload &work)
{
    const auto start = Clock::now();
    const Oracle reference(work.orbits);
    std::cout << std::setprecision(9) << "cpu_initialize_ms="
              << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << '\n';
    const auto first = traceStart(work);
    const auto count = work.queries.size() - first;
    // Report results to make the measured state computations observable.
    for (auto batch : batchSizes)
    {
        std::vector<State> states(batch);
        const auto evaluate = [&](std::size_t offset, std::size_t size)
        {
            for (std::size_t j = 0; j < size; ++j) { states[j] = reference.evaluate(work.queries[first + offset + j]); }
        };
        evaluate(0, std::min(batch, count));
        double elapsed = 0, checksum = 0;
        for (std::size_t offset = 0; offset < count; offset += batch)
        {
            const auto size = std::min(batch, count - offset);
            const auto before = Clock::now();
            evaluate(offset, size);
            elapsed += std::chrono::duration<double, std::milli>(Clock::now() - before).count();
            checksum += states[size - 1].position[0];
        }
        std::cout << "cpu," << batch << ',' << count << ',' << elapsed << ',' << checksum << '\n';
    }
}

std::size_t parseStride(std::string_view input)
{
    std::size_t stride = 0;
    const auto end = input.data() + input.size();
    const auto parsed = std::from_chars(input.data(), end, stride);
    if (parsed.ec != std::errc{} || parsed.ptr != end || stride == 0)
    {
        throw std::invalid_argument("Trace stride must be a positive integer");
    }
    return stride;
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if (mode == "benchmark" && argc == 3)
        {
            std::ifstream input(argv[2], std::ios::binary);
            timeCpu(readWorkload(input));
            return 0;
        }
        if (mode == "generate" && (argc == 6 || argc == 7))
        {
            Problem problem;
            if (!problem.loadFromFile(argv[2])) { return 1; }
            std::ifstream fixtures(argv[3]), trace(argv[4], std::ios::binary);
            const auto work = prepare(problem, fixtures, trace, argc == 7 ? parseStride(argv[6]) : 64);
            std::ofstream output(argv[5], std::ios::binary);
            writeWorkload(output, work);
            output.close();
            if (!output) { throw std::runtime_error("Could not finalize ephemeris workload"); }
            std::cout << "endpoint_states=" << work.queries.size() << '\n';
            return 0;
        }
        std::cerr << "Usage: orbital_propagation_reference generate INSTANCE FIXTURES TRACE WORKLOAD [STRIDE]\n"
                     "       orbital_propagation_reference benchmark WORKLOAD\n";
        return 1;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
