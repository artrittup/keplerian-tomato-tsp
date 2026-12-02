#pragma once

#include "OrbitalPropagation.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace orbit
{
struct CudaTimes
{
    double hostToDeviceMs;
    double kernelMs;
    double deviceToHostMs;
};

class CudaPropagator
{
public:
    CudaPropagator(const std::vector<Elements> &orbits, std::size_t capacity);
    ~CudaPropagator();

    // Synchronous on one stream. Call on the device current at construction.
    // Inputs and outputs each contain count slots. Failures have zeroed vectors.
    void evaluate(const Query *queries, State *states, std::size_t count, CudaTimes *times = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
