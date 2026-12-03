#pragma once

#include "LambertBatch.hpp"

#include <cstddef>
#include <memory>

namespace lambert
{
struct Times { double h2dMs, kernelMs, d2hMs; };

class CudaLambert
{
public:
    // Diagnostic contexts accept at most 1024 queries to bound candidate storage.
    explicit CudaLambert(std::size_t capacity, bool diagnostics = false);
    ~CudaLambert();

    // Synchronous. Use a single caller and keep the construction device current.
    // Provide count summary slots and, in diagnostic mode, count*slotCount candidate slots.
    void evaluate(const Query *queries, Result *results, std::size_t count,
                  Candidate *candidates = nullptr, Times *times = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
