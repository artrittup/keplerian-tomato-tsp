#pragma once

#include "TransferBatch.hpp"

#include <iosfwd>

// Reads KTTSPQ1 from a binary stream positioned at its header.
class TransferTraceReader
{
public:
    explicit TransferTraceReader(std::istream &input);
    TransferTraceReader(const TransferTraceReader &) = delete;
    TransferTraceReader &operator=(const TransferTraceReader &) = delete;

    // Returns up to capacity records. A short read at a record boundary is clean EOF.
    // Malformed input and I/O failures throw. A zero-capacity read does not consume input.
    std::size_t read(TransferBatchQuery *queries, std::size_t capacity);

private:
    std::istream &input_;
};
