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
    Search(const Problem &problem, std::size_t from, std::size_t to, const TransferWindowConfig &config,
           SearchDomain domain) : problem_(problem), from_(from), to_(to), config_(config), domain_(domain) {}

    TransferWindowResult run(TransferCache &cache, const PreparedWindowSamples *prepared)
    {
        const auto before = cache.stats();
        const auto limit = callLimit(before.solverCalls);
        std::size_t used = 0;
        const auto evaluate = [&](const TransferQuery &query, unsigned depth)
        {
            if (depth == 0 && prepared && used < prepared->count)
            {
                if (!matches(query, prepared->queries[used])) { throw std::logic_error("Out-of-order coarse query"); }
                return cache.evaluatePrepared(query, limit, prepared->results[used++]);
            }
            return cache.evaluate(query, limit);
        };
        const auto visit = [&](const Cell &cell)
        {
            if (finished()) { return false; }
            visitCell(cell, evaluate);
            return true;
        };
        visitCoarse(visit);
        if (prepared && used != prepared->count) { throw std::logic_error("Unused prepared coarse window queries"); }
        while (!finished() && visitSplit(visit)) {}
        return complete(before, cache.stats());
    }

    void prepareWave(std::vector<TransferBatchQuery> &wave, bool coarse)
    {
        if (exhausted_ || finished()) { return; }
        first_ = wave.size();
        auto attempts = result_.stats.coarseSamples + result_.stats.refinementSamples;
        const auto visit = [&](const Cell &cell)
        {
            if (attempts == config_.maxSamples) { return false; }
            ++attempts;
            ready_.push_back(cell);
            const auto query = domain_.queryAt(from_, to_, cell.u, cell.v);
            if (!query) { return true; }
            const auto key = timingKey(query->departureDays, query->flightDays);
            if (scores_.find(key) != scores_.end() ||
                std::any_of(wave.begin() + first_, wave.end(), [&](const auto &other) { return matches(*query, other); }))
            {
                return true;
            }
            // Keep the attempted request for the original budget-denial bookkeeping.
            if (tape_.size() + (wave.size() - first_) == config_.maxEvaluations) { return false; }
            wave.push_back({static_cast<std::uint32_t>(from_), static_cast<std::uint32_t>(to_),
                            query->departureDays, query->flightDays});
            return true;
        };
        if (coarse) { visitCoarse(visit); }
        else { exhausted_ = !visitSplit(visit); }
        last_ = wave.size();
    }

    bool acceptWave(const std::vector<TransferBatchQuery> &wave, const std::vector<TransferResult> &results)
    {
        auto slot = first_;
        const auto evaluate = [&](const TransferQuery &query, unsigned) -> std::optional<TransferResult>
        {
            if (slot == last_)
            {
                if (tape_.size() != config_.maxEvaluations) { throw std::logic_error("Missing planned window query"); }
                denied_ = query;
                return std::nullopt;
            }
            if (!matches(query, wave[slot])) { throw std::logic_error("Out-of-order window wave query"); }
            tape_.push_back({wave[slot], results[slot]});
            return results[slot++];
        };
        if (ready_.empty()) { return !exhausted_ && !finished(); }
        for (const auto &cell : ready_) { visitCell(cell, evaluate); }
        ready_.clear();
        if (slot != last_) { throw std::logic_error("Unused window wave query"); }
        return !exhausted_ && !finished();
    }

    TransferWindowResult commit(TransferCache &cache)
    {
        const auto before = cache.stats();
        const auto limit = callLimit(before.solverCalls);
        for (const auto &entry : tape_)
        {
            const auto &q = entry.query;
            if (!cache.evaluatePrepared({q.source, q.destination, q.departureDays, q.flightDays}, limit, entry.result))
            {
                throw std::logic_error("Window wave exceeded its original budget");
            }
        }
        if (denied_ && cache.evaluate(*denied_, limit)) { throw std::logic_error("Missing window wave budget denial"); }
        const auto after = cache.stats();
        if (after.solverCalls - before.solverCalls != tape_.size() || after.hits != before.hits)
        {
            throw std::logic_error("Window waves require untouched directed pairs");
        }
        return complete(before, after);
    }

private:
    static bool matches(const TransferQuery &query, const TransferBatchQuery &expected)
    {
        return query.source == expected.source && query.destination == expected.destination &&
               timingKey(query.departureDays, query.flightDays) == timingKey(expected.departureDays, expected.flightDays);
    }

    std::size_t callLimit(std::size_t alreadyUsed) const
    {
        return alreadyUsed + std::min(config_.maxEvaluations, std::numeric_limits<std::size_t>::max() - alreadyUsed);
    }

    TransferWindowResult complete(const TransferCacheStats &before, const TransferCacheStats &after)
    {
        result_.stats.solverCalls = after.solverCalls - before.solverCalls;
        result_.stats.cacheHits = after.hits - before.hits;
        result_.stats.cacheMisses = after.misses - before.misses;
        result_.stats.budgetDenials = after.budgetDenials - before.budgetDenials;
        std::sort(result_.opportunities.begin(), result_.opportunities.end(), [](const auto &a, const auto &b)
        {
            return std::tie(a.deltaVMps, a.query.departureDays, a.query.flightDays) <
                   std::tie(b.deltaVMps, b.query.departureDays, b.query.flightDays);
        });
        return std::move(result_);
    }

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

    template <class Evaluate>
    double sample(double u, double v, unsigned depth, const Evaluate &evaluate)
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
        const auto transfer = evaluate(*query, depth);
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
        const auto cls = classifyDeltaV(problem_, cost, config_.policy);
        if (cls != DeltaVClassification::Infeasible)
        {
            result_.opportunities.push_back({*query, query->departureDays + query->flightDays, cost, cls});
        }
        return cost;
    }

    template <class Evaluate>
    void visitCell(const Cell &cell, const Evaluate &evaluate)
    {
        const double score = sample(cell.u, cell.v, cell.depth, evaluate);
        if (cell.halfWidth != 0.0 && cell.depth < config_.refinementLevels)
        {
            const auto id = cells_.size();
            cells_.push_back(cell);
            best_.emplace(score, id);
            shallowest_.emplace(cell.depth, id);
        }
    }

    template <class Visitor>
    void visitCoarse(const Visitor &visit)
    {
        coarsePoints(domain_, config_.coarseDivisions, [&](double u, double v, double halfWidth)
        {
            return visit(Cell{u, v, halfWidth, 0});
        });
    }

    template <class Visitor>
    bool visitSplit(const Visitor &visit)
    {
        const auto next = split_++ % 4 == 3 ? takeCell(shallowest_) : takeCell(best_);
        if (!next) { return false; }
        const Cell parent = cells_[*next];
        cells_[*next].pending = false;
        const double offset = parent.halfWidth / 2.0;
        for (const double u : {parent.u - offset, parent.u + offset})
        {
            for (const double v : {parent.v - offset, parent.v + offset})
            {
                if (!visit(Cell{u, v, offset, parent.depth + 1})) { return true; }
            }
        }
        return true;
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

    const Problem &problem_;
    std::size_t from_;
    std::size_t to_;
    const TransferWindowConfig config_;
    SearchDomain domain_;
    std::size_t split_ = 0;
    TransferWindowResult result_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, double> scores_;
    std::vector<Cell> cells_;
    CellQueue<double> best_;
    CellQueue<unsigned> shallowest_;
    struct Evaluation { TransferBatchQuery query; TransferResult result; };
    std::vector<Evaluation> tape_;
    std::vector<Cell> ready_;
    std::optional<TransferQuery> denied_;
    std::size_t first_ = 0, last_ = 0;
    bool exhausted_ = false;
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
    return Search(cache.problem(), source, destination, config, *domain).run(cache, prepared);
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

std::vector<TransferWindowResult> TransferWindowExplorer::exploreIndependent(TransferCache &cache,
    const std::vector<TransferWindowPair> &pairs, const TransferWindowBounds &bounds,
    const TransferBatchEvaluator &backend, std::size_t capacity)
{
    if (capacity == 0) { throw std::invalid_argument("Window wave capacity must be positive"); }
    std::vector<TransferWindowResult> output(pairs.size());
    std::vector<std::optional<Search>> searches(pairs.size());
    std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
    for (std::size_t i = 0; i < pairs.size(); ++i)
    {
        const auto &p = pairs[i];
        if (!seen.emplace(p.source, p.destination).second)
        {
            throw std::invalid_argument("Window waves require distinct directed pairs");
        }
        const auto domain = searchDomain(cache.problem(), p.source, p.destination, p.config, bounds, output[i].stop);
        if (output[i].stop == TransferWindowStop::InvalidInput)
        {
            throw std::invalid_argument("Invalid transfer sampling domain");
        }
        if (domain) { searches[i].emplace(cache.problem(), p.source, p.destination, p.config, *domain); }
    }
    std::vector<TransferBatchQuery> wave;
    std::vector<TransferResult> results;
    bool active;
    bool coarse = true;
    do
    {
        wave.clear();
        for (auto &search : searches)
        {
            if (search) { search->prepareWave(wave, coarse); }
        }
        results.resize(wave.size());
        for (std::size_t at = 0; at < wave.size();)
        {
            const auto count = std::min(wave.size() - at, capacity);
            const auto progress = backend.evaluate(wave.data() + at, results.data() + at, count, count);
            if (progress.completed != count || progress.orbitalCalls != count)
            {
                throw std::runtime_error("Window wave did not return every planned result");
            }
            at += count;
        }
        active = false;
        for (auto &search : searches)
        {
            if (search && search->acceptWave(wave, results)) { active = true; }
        }
        coarse = false;
    }
    while (active);
    for (std::size_t i = 0; i < searches.size(); ++i)
    {
        if (searches[i]) { output[i] = searches[i]->commit(cache); }
    }
    return output;
}
