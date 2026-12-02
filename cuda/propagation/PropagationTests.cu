#include "CudaPropagator.hpp"
#include "PropagationMath.cuh"

#include <cuda_runtime.h>

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace orbit;

void require(bool ok, const char *message)
{
    if (!ok) { throw std::runtime_error(message); }
}

void near(double actual, double expected, double tolerance)
{
    require(std::abs(actual - expected) <= tolerance, "Unexpected analytic position or velocity component");
}

__global__ void iterationProbe(bool *result)
{
    double answer;
    *result = !detail::solveKepler(0.5, 0.9, answer, 0);
}

void checkIterationLimit()
{
    bool *device = nullptr;
    require(cudaMalloc(&device, sizeof(bool)) == cudaSuccess, "Iteration probe allocation failed");
    iterationProbe<<<1, 1>>>(device);
    bool capped = false;
    const auto launch = cudaGetLastError();
    const auto copy = cudaMemcpy(&capped, device, sizeof(bool), cudaMemcpyDeviceToHost);
    cudaFree(device);
    require(launch == cudaSuccess && copy == cudaSuccess && capped, "Iteration exhaustion was not detected");
}

void checkBatch()
{
    constexpr double a = 1e7, t0 = 7.25;
    constexpr double high = 0.999999999999;
    const double quarter = (detail::pi * 0.5) * std::sqrt(a * a * a / lunarMu) / secondsPerDay;
    const double v = std::sqrt(lunarMu / a);
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<Elements> orbits{
        {a, 0, 0, 0, 0, 0, t0},
        {a, 0, detail::pi / 2, detail::pi / 2, 0, 0, t0},
        {a, high, 0, 0, 0, 0, t0},
        {a, 1, 0, 0, 0, 0, t0},
        {1e-150, 0, 0, 0, 0, 0, t0},
        {a, 0, 0, 0, 0, 0, nan}
    };
    const std::array<Query, 10> queries{{
        {0, t0 + quarter}, {1, t0}, {0, t0 - quarter}, {0, t0 + quarter}, {2, t0},
        {3, t0}, {4, t0}, {5, t0}, {0, nan}, {0, std::numeric_limits<double>::max()}
    }};
    std::array<State, queries.size()> states{};
    CudaPropagator gpu(orbits, queries.size());
    CudaTimes times{};
    gpu.evaluate(queries.data(), states.data(), queries.size(), &times);
    for (std::size_t i = 0; i < 5; ++i) { require(states[i].status == Status::Ok, "Valid orbit failed"); }
    near(states[0].position[0], 0, 1e-5);
    near(states[0].position[1], a, 1e-5);
    near(states[0].velocity[0], -v, 1e-9);
    near(states[1].position[1], a, 1e-5);
    near(states[1].velocity[2], v, 1e-9);
    near(states[2].position[1], -a, 1e-5);
    near(states[2].velocity[0], v, 1e-9);
    for (int axis = 0; axis < 3; ++axis)
    {
        near(states[0].position[axis], states[3].position[axis], 0);
        near(states[0].velocity[axis], states[3].velocity[axis], 0);
    }
    near(states[4].position[0], a * (1 - high), 1e-15);
    near(states[4].velocity[1], v * std::sqrt((1 + high) / (1 - high)), 1e-6);
    require(states[5].status == Status::InvalidInput && states[7].status == Status::InvalidInput &&
            states[8].status == Status::InvalidInput, "Invalid orbital inputs were accepted");
    require(states[6].status == Status::NonFinite && states[9].status == Status::NonFinite,
            "Overflow status was lost");
    for (std::size_t i = 5; i < states.size(); ++i)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            require(states[i].position[axis] == 0.0 && states[i].velocity[axis] == 0.0,
                    "Failed slots must have zero vectors");
        }
    }

    const Query missing{100, t0};
    gpu.evaluate(&missing, states.data(), 1);
    require(states[0].status == Status::InvalidInput, "Invalid orbit index was accepted");
    require(states[1].status == Status::Ok, "Short batch modified another slot");
    gpu.evaluate(nullptr, nullptr, 0, &times);
    require(times.hostToDeviceMs == 0 && times.kernelMs == 0 && times.deviceToHostMs == 0,
            "Empty batch was timed as device work");
    bool rejected = false;
    try { gpu.evaluate(queries.data(), states.data(), queries.size() + 1); }
    catch (const std::invalid_argument &) { rejected = true; }
    require(rejected, "Oversized batch was accepted");
}
}

int main()
{
    try
    {
        checkBatch();
        checkIterationLimit();
        std::cout << "CUDA propagation analytic, failure and batch checks passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
