#include "TransferTraceReader.hpp"

#include <algorithm>
#include <climits>
#include <cstring>
#include <exception>
#include <istream>
#include <limits>
#include <stdexcept>

namespace
{
constexpr char magic[] = "KTTSPQ1\n";
constexpr std::size_t recordBytes = 24;
constexpr std::size_t blockRecords = 1024;
static_assert(CHAR_BIT == 8 && sizeof(double) == sizeof(std::uint64_t) &&
              std::numeric_limits<double>::is_iec559 && std::numeric_limits<double>::digits == 53,
              "KTTSPQ1 requires 8-bit bytes and IEEE binary64 doubles");

template <class UInt>
UInt readLittleEndian(const unsigned char *bytes)
{
    UInt value = 0;
    for (std::size_t i = 0; i < sizeof(UInt); ++i)
    {
        value |= static_cast<UInt>(bytes[i]) << (8 * i);
    }
    return value;
}

void readDouble(const unsigned char *bytes, double &value)
{
    const auto bits = readLittleEndian<std::uint64_t>(bytes);
    std::memcpy(&value, &bits, sizeof(value));
}
}

TransferTraceReader::TransferTraceReader(std::istream &input) : input_(input)
{
    char header[sizeof(magic) - 1];
    if (!input_.read(header, sizeof(header)) || std::memcmp(header, magic, sizeof(header)) != 0)
    {
        throw std::runtime_error("Invalid or unreadable KTTSPQ1 header");
    }
}

std::size_t TransferTraceReader::read(TransferBatchQuery *queries, std::size_t capacity)
{
    if (capacity == 0) { return 0; }
    if (!queries) { throw std::invalid_argument("Trace read requires a query buffer"); }

    unsigned char bytes[blockRecords * recordBytes];
    std::size_t decoded = 0;
    while (decoded < capacity)
    {
        const auto requested = std::min(blockRecords, capacity - decoded) * recordBytes;
        try
        {
            input_.read(reinterpret_cast<char *>(bytes), static_cast<std::streamsize>(requested));
        }
        catch (const std::exception &)
        {
            if (input_.bad() || !input_.eof()) { throw; }
        }
        const auto received = static_cast<std::size_t>(input_.gcount());
        if (input_.bad() || (input_.fail() && !input_.eof()))
        {
            throw std::runtime_error("Could not read KTTSPQ1 records");
        }
        if (received % recordBytes != 0)
        {
            throw std::runtime_error("Truncated KTTSPQ1 record");
        }

        for (std::size_t offset = 0; offset < received; offset += recordBytes)
        {
            const auto *record = bytes + offset;
            auto &query = queries[decoded++];
            query.source = readLittleEndian<std::uint32_t>(record);
            query.destination = readLittleEndian<std::uint32_t>(record + 4);
            readDouble(record + 8, query.departureDays);
            readDouble(record + 16, query.flightDays);
        }
        if (received < requested) { break; }
    }
    return decoded;
}
