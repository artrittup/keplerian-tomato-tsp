#include "CudaTransferBatch.hpp"
#include "Fallback.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace cuda_transfer;

void require(bool pass, const char *why)
{
    if (!pass) { throw std::runtime_error(why); }
}

void pipeline()
{
    constexpr double a = 1e7, pi = 3.14159265358979323846;
    constexpr double start = 7.25;
    const double period = (2*pi)*std::sqrt(a*a*a/orbit::lunarMu)/orbit::secondsPerDay;
    const std::vector<orbit::Elements> orbits{{a,0,0,0,0,0,start}, {a,0,pi,0,0,0,start}};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::array<TransferBatchQuery,7> queries{{
        {0,0,start,period/4}, {1,1,start,3.25*period}, {0,0,start,period/4},
        {2,0,start,period/4}, {0,0,nan,period/4}, {0,0,start,-0.0}, {0,0,start,0.0}
    }};
    Batch gpu(orbits,{start,100,600},queries.size());
    std::array<Summary,queries.size()> results{};
    results.back().winner = 422;
    const auto done = gpu.evaluate(queries.data(),results.data(),queries.size(),6);
    require(done.completed == 6 && done.orbitalCalls == 6 && results.back().winner == 422,
            "GPU changed the budgeted prefix or untouched suffix");
    require(results[0].transfer.status == TransferStatus::Ok && results[0].winner == 0 &&
            results[0].transfer.deltaVMps < 1e-6, "Prograde circular transfer failed");
    require(results[1].transfer.status == TransferStatus::Ok && results[1].winner >= 41 &&
            results[1].transfer.deltaVMps < 1e-6, "Retrograde multirevolution transfer failed");
    require(results[0].transfer.deltaVMps == results[2].transfer.deltaVMps &&
            results[0].winner == results[2].winner && results[0].reasons == results[2].reasons,
            "Duplicate changed its result");
    for (std::size_t i = 3; i < 6; ++i)
    {
        require(results[i].transfer.status == TransferStatus::InvalidInput && results[i].reasons == 0,
                "Definite input error should have no reevaluation flag");
    }
    require(gpu.evaluate(nullptr,nullptr,10,0).orbitalCalls == 0, "Zero budget consumed a GPU call");

    Batch sensitive(orbits,{start,0,600},1);
    Summary result;
    sensitive.evaluate(queries.data(),&result,1,1);
    require((result.reasons & NearNormal) != 0, "Threshold uncertainty was lost");
}

void sensitiveGeometry()
{
    constexpr double a = 1e7, pi = 3.14159265358979323846;
    // Minimum prograde one-turn time for equal-radius quarter-circle endpoints.
    constexpr double seconds = 101713.68578875346;
    const double motion = std::sqrt(orbit::lunarMu/(a*a*a));
    const std::vector<orbit::Elements> orbits{{a,0,0,0,0,0,0},
        {a,0,0,0,0,pi/2-motion*seconds,0}, {1e-150,0,0,0,0,0,0}};
    const std::array<TransferBatchQuery,5> q{{
        {0,1,0,seconds/orbit::secondsPerDay}, {0,1,201,0.25}, {2,0,0,0.25},
        {0,0,0,30/orbit::secondsPerDay}, {0,0,1,1e-18}
    }};
    std::array<Summary,q.size()> result;
    Batch gpu(orbits,{0,100,600},q.size());
    gpu.evaluate(q.data(),result.data(),q.size(),q.size());
    require((result[0].reasons & BranchBirth) != 0, "Ambiguous one-turn availability lacks a flag");
    require((result[1].reasons & OutsideQualification) != 0, "Unqualified epoch lacks a flag");
    require(result[2].transfer.status == TransferStatus::NumericalFailure &&
            (result[2].reasons & EndpointFailure) != 0, "Propagation overflow lacks a flag");
    require(result[3].transfer.status == TransferStatus::Ok &&
            (result[3].reasons & IllConditioned) != 0, "Near-collinear transfer lacks a flag");
    require(result[4].transfer.status == TransferStatus::NoFiniteCandidate &&
            (result[4].reasons & LambertFailure) != 0, "Coincident endpoints lack a Lambert failure flag");
}

void verification()
{
    Fallback fallback(5);
    std::array<TransferBatchQuery, 5> queries{{{0,1,0,4},{1,2,1,4},{0,1,0,4},{3,4,3,4},{1,0,0,4}}};
    std::array<Summary, 5> results{};
    for (auto &r : results) { r.transfer = {TransferStatus::Ok,101}; }
    results[0].reasons = NearNormal;
    results[2].reasons = NearNormal | ReferenceRisk;
    results[4].reasons = LambertFailure;
    const auto cpu = [&](const TransferBatchQuery *input, TransferResult *output, std::size_t count)
    {
        require(count == 2 && input[0].source == 0 && input[1].source == 0 &&
                input[0].flightDays == input[1].flightDays, "Duplicate or pending order was lost");
        output[0] = {TransferStatus::Ok,100};
        output[1] = {TransferStatus::Ok,100};
    };
    const auto progress = fallback.verify(queries.data(),results.data(),results.size(),2,cpu);
    require(progress.completed == 4 && progress.cpuCalls == 2, "Unexpected verified prefix or CPU budget");
    require(results[0].transfer.deltaVMps == 100 && results[1].transfer.deltaVMps == 101 &&
            results[2].transfer.deltaVMps == 100 && results[4].transfer.deltaVMps == 101,
            "CPU replacement changed a nonselected slot");
    const auto empty = fallback.verify(queries.data(),results.data(),results.size(),0,cpu);
    require(empty.completed == 0 && empty.cpuCalls == 0, "Budget exhaustion should stop before first uncertain slot");
    const Limits limits{0,100,600};
    require(classification(limits,100,false) == DeltaVClassification::Normal &&
            classification(limits,std::nextafter(100.0,101.0),false) == DeltaVClassification::Exception &&
            classification(limits,std::nextafter(600.0,601.0),false) == DeltaVClassification::Infeasible &&
            classification(limits,std::nextafter(600.0,601.0),true) == DeltaVClassification::Exception,
            "Uncertainty changed exact feasibility limits");
}
}

int main()
{
    try
    {
        pipeline();
        sensitiveGeometry();
        verification();
        std::cout << "Combined CUDA, budget, duplicate, fallback and threshold checks passed\n";
        return 0;
    }
    catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
