#include "TransferTraceReader.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
const char magic[] = "KTTSPQ1\n";
const char first[] =
    "\x78\x56\x34\x12" "\xff\xff\xff\xff"
    "\x00\x00\x00\x00\x00\x00\x00\x80" // Negative zero.
    "\x01\x00\x00\x00\x00\x00\x00\x00"; // Smallest positive subnormal.
const char second[] =
    "\x00\x00\x00\x00" "\x30\x20\x10\x00"
    "\x42\x00\x00\x00\x00\x00\xf8\x7f" // A quiet NaN with a payload.
    "\x00\x00\x00\x00\x00\x00\xf0\x7f"; // Positive infinity.

void require(bool condition, const char *message)
{
    if (!condition) { throw std::runtime_error(message); }
}

std::uint64_t bits(const double &value)
{
    std::uint64_t raw;
    std::memcpy(&raw, &value, sizeof(raw));
    return raw;
}

void bitPatterns()
{
    std::string data = magic;
    data.append(first, sizeof(first) - 1).append(second, sizeof(second) - 1).append(first, sizeof(first) - 1);
    std::istringstream input(data);
    TransferTraceReader reader(input);
    std::array<TransferBatchQuery, 4> output{};
    output.back().source = 42;
    require(reader.read(nullptr, 0) == 0, "Zero-capacity read must return zero");
    require(reader.read(output.data(), 1) == 1 && reader.read(output.data() + 1, 3) == 2,
            "Unexpected count for full and partial reads");
    for (std::size_t i : {0u, 2u})
    {
        require(output[i].source == 0x12345678 && output[i].destination == 0xffffffff &&
                bits(output[i].departureDays) == 0x8000000000000000ull && bits(output[i].flightDays) == 1,
                "Index decoding, signed zero, subnormal, or duplicate changed");
    }
    require(output[1].source == 0 && output[1].destination == 0x00102030 &&
            bits(output[1].departureDays) == 0x7ff8000000000042ull &&
            bits(output[1].flightDays) == 0x7ff0000000000000ull, "Non-finite payload changed");
    require(output.back().source == 42 && reader.read(output.data(), 1) == 0,
            "Read wrote past the decoded query count or failed to reach clean EOF");
}

void blockBoundary()
{
    std::string data = magic;
    for (std::size_t i = 0; i < 1024; ++i) { data.append(first, sizeof(first) - 1); }
    data.append(second, sizeof(second) - 1);
    std::istringstream input(data);
    input.exceptions(std::ios::failbit | std::ios::badbit);
    TransferTraceReader reader(input);
    std::vector<TransferBatchQuery> output(2048);
    require(reader.read(output.data(), output.size()) == 1025, "Reader lost a record crossing blocks");
    require(output[1023].source == 0x12345678 && output[1024].destination == 0x00102030,
            "Unexpected ordering across blocks");
}

void invalidHeader()
{
    for (const auto *header : {"", "KTTSPQ1", "KTTSPQ2\n"})
    {
        std::istringstream input(header);
        bool rejected = false;
        try { TransferTraceReader reader(input); }
        catch (const std::runtime_error &) { rejected = true; }
        require(rejected, "Malformed header was accepted");
    }
}

void truncated()
{
    std::string data = magic;
    data.append(first, sizeof(first) - 1).append(second, sizeof(second) - 2);
    std::istringstream input(data);
    TransferTraceReader reader(input);
    TransferBatchQuery output{};
    require(reader.read(&output, 1) == 1, "Complete first record should be readable");
    bool rejected = false;
    try { reader.read(&output, 1); }
    catch (const std::runtime_error &) { rejected = true; }
    require(rejected, "Partial final record was accepted");
}

void emptyAndIoFailure()
{
    std::istringstream input(magic);
    TransferTraceReader reader(input);
    TransferBatchQuery output{};
    require(reader.read(&output, 1) == 0, "A header-only trace must be valid");
    input.setstate(std::ios::badbit);
    bool rejected = false;
    try { reader.read(&output, 1); }
    catch (const std::runtime_error &) { rejected = true; }
    require(rejected, "Stream failure must not be treated as clean EOF");
}
}

int main(int argc, char **argv)
{
    try
    {
        const std::string test = argc == 2 ? argv[1] : "";
        if (test == "bit_patterns") { bitPatterns(); }
        else if (test == "block_boundary") { blockBoundary(); }
        else if (test == "invalid_header") { invalidHeader(); }
        else if (test == "truncated") { truncated(); }
        else if (test == "empty_and_io_failure") { emptyAndIoFailure(); }
        else { throw std::invalid_argument("Unknown transfer trace test"); }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
