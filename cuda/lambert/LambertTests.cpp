#include "CudaLambert.hpp"
#include "OrbitalPropagation.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace lambert;

void require(bool pass, const char *reason)
{
    if (!pass) { throw std::runtime_error(reason); }
}

void testBranches()
{
    constexpr double pi = 3.14159265358979323846, a = 1e7;
    const double speed = std::sqrt(orbit::lunarMu/a), period = 2*pi*a/speed;
    const Query quarter{{a,0,0}, {0,a,0}, {0,speed,0}, {-speed,0,0}, period/4};
    const Query retro{{a,0,0}, {0,-a,0}, {0,-speed,0}, {-speed,0,0}, period/4};
    std::array<Query, 9> q{quarter, retro, quarter, quarter, quarter, quarter, quarter, quarter, quarter};
    q[2].flightSeconds += 3*period;
    q[3].flightSeconds += 30*period;
    q[4].flightSeconds = 0;
    q[5].startPosition.z = std::numeric_limits<double>::quiet_NaN();
    q[6].endPosition = q[6].startPosition;
    q[7].endPosition = {0,0,a};
    q[8].flightSeconds = 1e100;

    CudaLambert gpu(q.size(), true);
    std::array<Result, q.size()> results;
    std::array<Candidate, q.size()*slotCount> branches;
    gpu.evaluate(q.data(), results.data(), q.size(), branches.data());
    require(results[0].status == Status::Ok && results[0].winner == 0 && results[0].deltaV < 1e-6,
            "Prograde quarter circle failed");
    require(results[1].status == Status::Ok && results[1].winner == slotsPerDirection && results[1].deltaV < 1e-6,
            "Retrograde quarter circle failed");
    require(results[2].status == Status::Ok && results[2].winner % slotsPerDirection >= 5 &&
            results[2].winner % slotsPerDirection <= 6 && results[2].deltaV < 1e-6,
            "Known three-revolution circular transfer failed");
    require(results[3].status == Status::Ok && results[3].counts[0] == 41 && results[3].counts[1] == 41,
            "Both directions must expose all branches through the 20-revolution cap");
    require(results[4].status == Status::InvalidInput && results[5].status == Status::InvalidInput,
            "Bad time or nonfinite input was accepted");
    require(results[6].status == Status::NoFiniteCandidate && results[7].status == Status::NoFiniteCandidate,
            "Undefined endpoint geometry should have no candidate");
    require(results[8].status == Status::NumericalFailure, "Scaled time overflow was not reported");
    require(branches[4*slotCount].status == BranchStatus::Unavailable, "Invalid case left stale branch data");

    CudaLambert compact(2);
    std::array<Result, 2> repeat{};
    const Query repeats[]{quarter, quarter};
    compact.evaluate(repeats, repeat.data(), repeat.size());
    require(repeat[0].winner == results[0].winner && repeat[0].deltaV == results[0].deltaV &&
            repeat[0].deltaV == repeat[1].deltaV, "Compact or duplicate slots changed evaluation");
    compact.evaluate(nullptr, nullptr, 0);
}

void testUnavailableRevolution()
{
    // Phase 7C trace record 1,660,480. PyKEP v2.6 reports two spurious retrograde
    // slots. The 80-digit minimum flight time is about 107,778.14 seconds.
    const Query below{
        {10489821.710765619, -10702143.558756247, -0.0044164732233270085},
        {10525898.035222877, -10595004.836837146, 316362.50919735536},
        {-408.40395271937217, -400.89337974967356, -1.634157875698384e-7},
        {-406.35360544994597, -405.26806341153508, 12.07510444797448},
        72557.684324166534
    };
    std::array<Query, 2> input{below, below};
    input[1].flightSeconds = 108000;
    std::array<Result, 2> result;
    std::array<Candidate, 2*slotCount> branches;
    CudaLambert gpu(input.size(), true);
    gpu.evaluate(input.data(), result.data(), input.size(), branches.data());
    require(result[0].status == Status::Ok && result[0].counts[1] == 1 &&
            branches[slotsPerDirection+1].status == BranchStatus::Unavailable &&
            branches[slotsPerDirection+2].status == BranchStatus::Unavailable,
            "A one-revolution pair was returned below minimum time");
    require(result[1].status == Status::Ok && result[1].counts[1] == 3 &&
            branches[slotCount+slotsPerDirection+1].status == BranchStatus::Ok &&
            branches[slotCount+slotsPerDirection+2].status == BranchStatus::Ok,
            "A one-revolution pair was lost above minimum time");
}
}

int main()
{
    try
    {
        testBranches();
        testUnavailableRevolution();
        std::cout << "CUDA Lambert direction, revolution cap, circular and failure tests passed\n";
        return 0;
    }
    catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
