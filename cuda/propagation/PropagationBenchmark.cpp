#include "CudaPropagator.hpp"
#include "PropagationWorkload.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string_view>

namespace
{
using namespace orbit;
using namespace orbit::bench;
using Clock = std::chrono::steady_clock;
constexpr double positionFloor = 1e-4;
constexpr double velocityFloor = 1e-6;
constexpr double relativeGate = 1e-11;

struct Errors
{
    std::vector<double> absolute, relative;
    double largest = -1;
    std::size_t largestRow = 0;

    bool compare(const double *actual, const double *expected, double absoluteGate, std::size_t row)
    {
        double delta[3];
        bool ok = true;
        for (int i = 0; i < 3; ++i)
        {
            delta[i] = actual[i] - expected[i];
            const double scale = std::max(std::abs(actual[i]), std::abs(expected[i]));
            ok &= std::abs(delta[i]) <= std::max(absoluteGate, relativeGate * scale);
        }
        const double absoluteError = std::hypot(delta[0], delta[1], delta[2]);
        const double refNorm = std::hypot(expected[0], expected[1], expected[2]);
        absolute.push_back(absoluteError);
        relative.push_back(absoluteError / refNorm);
        if (absoluteError > largest)
        {
            largest = absoluteError;
            largestRow = row;
        }
        return ok;
    }

    void report(const char *quantity)
    {
        if (absolute.empty()) { return; }
        std::sort(absolute.begin(), absolute.end());
        std::sort(relative.begin(), relative.end());
        const auto percentile = [](const auto &values, double p)
        {
            return values[static_cast<std::size_t>(std::ceil(p * values.size())) - 1];
        };
        std::cout << quantity << " abs_p50=" << percentile(absolute, 0.5)
                  << " abs_p95=" << percentile(absolute, 0.95) << " abs_p99=" << percentile(absolute, 0.99)
                  << " abs_max=" << absolute.back()
                  << " rel_p50=" << percentile(relative, 0.5)
                  << " rel_p95=" << percentile(relative, 0.95) << " rel_p99=" << percentile(relative, 0.99)
                  << " rel_max=" << relative.back() << " worst_row=" << largestRow << '\n';
    }
};

struct GroupErrors
{
    Errors position, velocity;
    std::size_t statusFailures = 0, gateFailures = 0;
};

bool checkStates(CudaPropagator &gpu, const Workload &work)
{
    std::array<GroupErrors, GroupCount> errors;
    constexpr std::size_t capacity = 4096;
    std::vector<State> states(capacity);
    for (std::size_t i = 0; i < work.queries.size(); i += capacity)
    {
        const auto count = std::min(capacity, work.queries.size() - i);
        gpu.evaluate(work.queries.data() + i, states.data(), count);
        for (std::size_t j = 0; j < count; ++j)
        {
            auto &group = errors[work.groups[i + j]];
            const auto &actual = states[j];
            const auto &expected = work.reference[i + j];
            if (actual.status != expected.status)
            {
                if (group.statusFailures++ == 0)
                {
                    std::cerr << "First status mismatch at row " << i + j << " status "
                              << static_cast<unsigned>(actual.status) << '\n';
                }
                continue;
            }
            const bool positionOk = group.position.compare(actual.position, expected.position, positionFloor, i + j);
            const bool velocityOk = group.velocity.compare(actual.velocity, expected.velocity, velocityFloor, i + j);
            if ((!positionOk || !velocityOk) && group.gateFailures++ == 0)
            {
                std::cerr << "First " << groupNames[work.groups[i + j]]
                          << " tolerance failure at row " << i + j << '\n';
            }
        }
    }

    bool passed = true;
    for (std::size_t i = 0; i < errors.size(); ++i)
    {
        auto &group = errors[i];
        std::cout << "group=" << groupNames[i] << " states=" << group.position.absolute.size() + group.statusFailures
                  << " status_failures=" << group.statusFailures << " gate_failures=" << group.gateFailures << '\n';
        group.position.report("position_m");
        group.velocity.report("velocity_mps");
        passed &= group.statusFailures == 0 && group.gateFailures == 0;
    }
    return passed;
}

void timeGpu(CudaPropagator &gpu, const Workload &work)
{
    const auto first = traceStart(work);
    const auto count = work.queries.size() - first;
    for (auto batch : batchSizes)
    {
        std::vector<State> states(batch);
        gpu.evaluate(work.queries.data() + first, states.data(), std::min(batch, count));
        CudaTimes total{};
        double wall = 0, checksum = 0;
        for (std::size_t offset = 0; offset < count; offset += batch)
        {
            const auto size = std::min(batch, count - offset);
            CudaTimes times{};
            const auto before = Clock::now();
            gpu.evaluate(work.queries.data() + first + offset, states.data(), size, &times);
            wall += std::chrono::duration<double, std::milli>(Clock::now() - before).count();
            total.hostToDeviceMs += times.hostToDeviceMs;
            total.kernelMs += times.kernelMs;
            total.deviceToHostMs += times.deviceToHostMs;
            checksum += states[size - 1].position[0];
        }
        std::cout << "gpu," << batch << ',' << count << ',' << wall << ',' << total.hostToDeviceMs
                  << ',' << total.kernelMs << ',' << total.deviceToHostMs << ',' << checksum << '\n';
    }
}
}

int main(int argc, char **argv)
{
    try
    {
        const bool timing = argc == 3 && std::string_view(argv[2]) == "--benchmark";
        if (argc != 2 && !timing)
        {
            std::cerr << "Usage: cuda_propagation_benchmark WORKLOAD [--benchmark]\n";
            return 1;
        }
        std::ifstream input(argv[1], std::ios::binary);
        const auto work = readWorkload(input);
        const auto start = Clock::now();
        CudaPropagator gpu(work.orbits, timing ? batchSizes.back() : 4096);
        std::cout << std::setprecision(9) << "gpu_initialize_ms="
                  << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << '\n';
        if (timing) { timeGpu(gpu, work); }
        else if (!checkStates(gpu, work)) { return 2; }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
