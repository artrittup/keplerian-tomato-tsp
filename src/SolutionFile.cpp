#include "SolutionFile.hpp"

#include <fstream>
#include <locale>
#include <stdexcept>

namespace
{
template <class T>
void readValues(std::istream &input, std::vector<T> &values, std::size_t count)
{
    values.resize(count);
    for (auto &value : values)
    {
        if (!(input >> value)) { throw std::runtime_error("Malformed or truncated schedule"); }
    }
}
}

Solution readSolutionFile(const std::filesystem::path &path, std::size_t tomatoCount)
{
    if (!tomatoCount) { throw std::invalid_argument("A schedule requires at least one tomato"); }
    std::ifstream input(path);
    input.imbue(std::locale::classic());
    if (!input) { throw std::runtime_error("Cannot open schedule for validation"); }
    Solution result;
    readValues(input, result.departureTimes, tomatoCount - 1);
    readValues(input, result.timesOfFlight, tomatoCount - 1);
    readValues(input, result.visitingOrder, tomatoCount);
    input >> std::ws;
    if (!input.eof() || input.bad()) { throw std::runtime_error("Unexpected trailing data in schedule"); }
    return result;
}
