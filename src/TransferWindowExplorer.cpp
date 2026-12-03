#include "TransferWindowExplorer.hpp"
#include "TransferKey.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace
{
constexpr double infinity = std::numeric_limits<double>::infinity();

bool validBound(const std::optional<double> &value)
{
    return !value || (std::isfinite(*value) && *value >= 0.0);
}

struct SearchDomain
{
    double opening;
    double lastDeparture;
    double minimumFlight;
    double maximumFlight;
    double deadline;

    std::optional<TransferQuery> queryAt(std::size_t from, std::size_t to, double u, double v) const
    {
        const double departure = std::min(lastDeparture, opening + u * (lastDeparture - opening));
        if (departure + minimumFlight > deadline)
        {
            return std::nullopt;
        }
        const double upper = std::max(minimumFlight, std::min(maximumFlight, deadline - departure));
        double flight = std::min(upper, minimumFlight + v * (upper - minimumFlight));
        if (departure + flight > deadline)
        {
            flight = std::nextafter(flight, minimumFlight);
        }
        if (departure + flight > deadline)
        {
            return std::nullopt;
        }
        return TransferQuery{from, to, departure, flight};
    }
};

struct Cell
{
    double u;
    double v;
    double halfWidth;
    unsigned depth;
    bool pending = true;
};

template <class Visitor>
void coarsePoints(const SearchDomain &domain, unsigned divisions, Visitor visit)
{
    constexpr std::pair<double, double> anchors[] = {
        {0.5, 0.5}, {0.0, 0.0}, {0.0, 1.0}, {1.0, 0.0}, {1.0, 1.0},
        {0.5, 0.0}, {0.5, 1.0}, {0.0, 0.5}, {1.0, 0.5}
    };
    for (const auto &anchor : anchors)
    {
        if (!visit(anchor.first, anchor.second, 0.0)) { return; }
    }
    if (domain.opening == domain.lastDeparture && domain.minimumFlight == domain.maximumFlight) { return; }
    const double width = 1.0 / divisions;
    for (unsigned diagonal = 0; diagonal < divisions; ++diagonal)
    {
        for (unsigned row = 0; row < divisions; ++row)
        {
            const unsigned column = (row + diagonal) % divisions;
            if (!visit((row + 0.5) * width, (column + 0.5) * width, width / 2.0)) { return; }
        }
    }
}

auto timingKey(double departure, double flight)
{
    return std::make_pair(transfer_detail::timeBits(departure), transfer_detail::timeBits(flight));
}

class Search
{
public:
    Search(TransferCache &cache, std::size_t from, std::size_t to, const TransferWindowConfig &config,
           SearchDomain domain, const PreparedWindowSamples *prepared)
        : cache_(cache), from_(from), to_(to), config_(config), domain_(domain), before_(cache.stats()),
          limit_(before_.solverCalls + std::min(config.maxEvaluations,
                   std::numeric_limits<std::size_t>::max() - before_.solverCalls)), prepared_(prepared)
    {
    }

    TransferWindowResult run()
    {
        coarse();
        if (prepared_ && used_ != prepared_->count) { throw std::logic_error("Unused prepared coarse window queries"); }
        for (std::size_t split = 0; !finished(); ++split)
        {
            const auto next = split % 4 == 3 ? takeCell(shallowest_) : takeCell(best_);
            if (!next)
            {
                break;
            }
            const Cell parent = cells_[*next];
            cells_[*next].pending = false;
            const double offset = parent.halfWidth / 2.0;
            for (const double u : {parent.u - offset, parent.u + offset})
            {
                for (const double v : {parent.v - offset, parent.v + offset})
                {
                    if (finished())
                    {
                        break;
                    }
                    visitCell(u, v, offset, parent.depth + 1);
                }
            }
        }

        const auto after = cache_.stats();
        result_.stats.solverCalls = after.solverCalls - before_.solverCalls;
        result_.stats.cacheHits = after.hits - before_.hits;
        result_.stats.cacheMisses = after.misses - before_.misses;
        result_.stats.budgetDenials = after.budgetDenials - before_.budgetDenials;
        std::sort(result_.opportunities.begin(), result_.opportunities.end(), [](const auto &a, const auto &b)
        {
            return std::tie(a.deltaVMps, a.query.departureDays, a.query.flightDays) <
                   std::tie(b.deltaVMps, b.query.departureDays, b.query.flightDays);
        });
        return std::move(result_);
    }

private:
    bool finished()
    {
        if (result_.stop == TransferWindowStop::EvaluationLimit)
        {
            return true;
        }
        if (result_.stats.coarseSamples + result_.stats.refinementSamples == config_.maxSamples)
        {
            result_.stop = TransferWindowStop::SampleLimit;
            return true;
        }
        return false;
    }

    double sample(double u, double v, unsigned depth)
    {
        auto &stats = result_.stats;
        ++(depth == 0 ? stats.coarseSamples : stats.refinementSamples);
        const auto query = domain_.queryAt(from_, to_, u, v);
        if (!query)
        {
            return infinity;
        }
        const auto key = timingKey(query->departureDays, query->flightDays);
        const auto previous = scores_.find(key);
        if (previous != scores_.end())
        {
            ++stats.duplicateSamples;
            return previous->second;
        }
        const auto transfer = [&]()
        {
            if (depth == 0 && prepared_ && used_ < prepared_->count)
            {
                const auto &expected = prepared_->queries[used_];
                if (expected.source != from_ || expected.destination != to_ ||
                    timingKey(expected.departureDays, expected.flightDays) != key)
                {
                    throw std::logic_error("Prepared window query is out of order");
                }
                return cache_.evaluatePrepared(*query, limit_, prepared_->results[used_++]);
            }
            return cache_.evaluate(*query, limit_);
        }();
        if (!transfer)
        {
            result_.stop = TransferWindowStop::EvaluationLimit;
            return infinity;
        }
        if (transfer->status != TransferStatus::Ok || !std::isfinite(transfer->deltaVMps))
        {
            ++stats.solverFailures;
            scores_.emplace(key, infinity);
            return infinity;
        }

        const double cost = transfer->deltaVMps;
        scores_.emplace(key, cost);
        if (!result_.lowestDeltaVMps || cost < *result_.lowestDeltaVMps)
        {
            result_.lowestDeltaVMps = cost;
        }
        const auto cls = classifyDeltaV(cache_.problem(), cost, config_.policy);
        if (cls != DeltaVClassification::Infeasible)
        {
            result_.opportunities.push_back({*query, query->departureDays + query->flightDays, cost, cls});
        }
        return cost;
    }

    void visitCell(double u, double v, double halfWidth, unsigned depth)
    {
        const double score = sample(u, v, depth);
        if (depth < config_.refinementLevels)
        {
            const auto id = cells_.size();
            cells_.push_back({u, v, halfWidth, depth});
            best_.emplace(score, id);
            shallowest_.emplace(depth, id);
        }
    }

    void coarse()
    {
        coarsePoints(domain_, config_.coarseDivisions, [&](double u, double v, double halfWidth)
        {
            if (finished()) { return false; }
            if (halfWidth == 0.0) { sample(u, v, 0); }
            else { visitCell(u, v, halfWidth, 0); }
            return true;
        });
    }

    template <class Queue>
    std::optional<std::size_t> takeCell(Queue &queue)
    {
        while (!queue.empty())
        {
            const auto id = queue.top().second;
            queue.pop();
            if (cells_[id].pending)
            {
                return id;
            }
        }
        return std::nullopt;
    }

    template <class Rank>
    using CellQueue = std::priority_queue<std::pair<Rank, std::size_t>,
                                          std::vector<std::pair<Rank, std::size_t>>, std::greater<>>;

    TransferCache &cache_;
    std::size_t from_;
    std::size_t to_;
    const TransferWindowConfig &config_;
    SearchDomain domain_;
    TransferCacheStats before_;
    std::size_t limit_;
    const PreparedWindowSamples *prepared_;
    std::size_t used_ = 0;
    TransferWindowResult result_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, double> scores_;
    std::vector<Cell> cells_;
    CellQueue<double> best_;
    CellQueue<unsigned> shallowest_;
};

std::optional<SearchDomain> searchDomain(const Problem &problem, std::size_t source, std::size_t destination,
                                         const TransferWindowConfig &config, const TransferWindowBounds &bounds,
                                         TransferWindowStop &stop)
{
    if (source >= problem.tomatoes.size() || destination >= problem.tomatoes.size() || source == destination ||
        !std::isfinite(problem.startTime) || problem.startTime < 0.0 ||
        !std::isfinite(problem.minTimeOfFlight) || problem.minTimeOfFlight < 0.0 ||
        !std::isfinite(problem.maxTotalTime) || problem.maxTotalTime < problem.startTime ||
        classifyDeltaV(problem, 0.0, config.policy) != DeltaVClassification::Normal ||
        !validBound(bounds.earliestDeparture) || !validBound(bounds.latestDeparture) ||
        !validBound(bounds.minimumFlight) || !validBound(bounds.maximumFlight) ||
        !validBound(bounds.latestArrival) ||
        (bounds.earliestDeparture && bounds.latestDeparture && *bounds.earliestDeparture > *bounds.latestDeparture) ||
        (bounds.minimumFlight && bounds.maximumFlight && *bounds.minimumFlight > *bounds.maximumFlight) ||
        config.coarseDivisions == 0 || config.coarseDivisions > 64 || config.refinementLevels > 24)
    {
        stop = TransferWindowStop::InvalidInput;
        return std::nullopt;
    }

    const double opening = std::max(problem.startTime, bounds.earliestDeparture.value_or(problem.startTime));
    const double lastDeparture = bounds.latestDeparture.value_or(problem.maxTotalTime);
    const double minimum = std::max({problem.minTimeOfFlight, bounds.minimumFlight.value_or(0.0),
                                     std::numeric_limits<double>::min()});
    const double maximum = bounds.maximumFlight.value_or(problem.maxTotalTime);
    const double deadline = std::min(problem.maxTotalTime, bounds.latestArrival.value_or(problem.maxTotalTime));
    if (opening > lastDeparture || minimum > maximum || opening + minimum > deadline)
    {
        return std::nullopt;
    }
    const double last = std::min(lastDeparture, std::max(opening, deadline - minimum));
    const double longest = std::max(minimum, std::min(maximum, deadline - opening));
    return SearchDomain{opening, last, minimum, longest, deadline};
}
}

TransferWindowResult TransferWindowExplorer::explore(TransferCache &cache, std::size_t source,
                                                      std::size_t destination, const TransferWindowConfig &config,
                                                      const TransferWindowBounds &bounds,
                                                      const PreparedWindowSamples *prepared)
{
    TransferWindowResult result;
    const auto domain = searchDomain(cache.problem(), source, destination, config, bounds, result.stop);
    if (!domain) { return result; }
    return Search(cache, source, destination, config, *domain, prepared).run();
}

void TransferWindowExplorer::appendCoarseMisses(const Problem &problem, std::uint32_t source, std::uint32_t destination,
                                               const TransferWindowConfig &config, const TransferWindowBounds &bounds,
                                               std::vector<TransferBatchQuery> &queries)
{
    auto stop = TransferWindowStop::Exhausted;
    const auto domain = searchDomain(problem, source, destination, config, bounds, stop);
    if (stop == TransferWindowStop::InvalidInput) { throw std::invalid_argument("Invalid transfer sampling domain"); }
    if (!domain) { return; }
    std::set<std::pair<std::uint64_t, std::uint64_t>> seen;
    std::size_t samples = 0;
    coarsePoints(*domain, config.coarseDivisions, [&](double u, double v, double)
    {
        if (samples++ == config.maxSamples || seen.size() == config.maxEvaluations) { return false; }
        const auto query = domain->queryAt(source, destination, u, v);
        if (query && seen.insert(timingKey(query->departureDays, query->flightDays)).second)
        {
            queries.push_back({source, destination, query->departureDays, query->flightDays});
        }
        return true;
    });
}
