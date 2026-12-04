#include "MissionTimeline.hpp"
#include "OrbitalPropagation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace orbit_view
{
namespace
{
double separation(const Vector &a, const Vector &b)
{
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}
}

Sample transferStateAt(const Transfer &leg, double day)
{
    if (!std::isfinite(day)) { throw std::invalid_argument("Nonfinite transfer epoch"); }
    if (day <= leg.departureDay) { return leg.samples.front(); }
    if (day >= leg.arrivalDay) { return leg.samples.back(); }
    const auto segments = leg.samples.size() - 1;
    // Preserve increasing elapsed time over every revolution of the exported trajectory.
    const double slot = (day - leg.departureDay) / leg.flightDays * segments;
    const auto i = std::min(static_cast<std::size_t>(slot), segments - 1);
    return interpolateState(leg.samples[i], leg.samples[i+1], slot - i,
                            leg.flightDays * ::orbit::secondsPerDay / segments);
}

MissionTimeline::MissionTimeline(const Scene &scene)
    : scene_(scene), endDay_(scene.startDay), exceptions_{0}, visitRank_(scene.orbits.size())
{
    if (!scene.mission) { throw std::invalid_argument("Playback requires a mission scene"); }
    const auto &mission = *scene.mission;
    for (std::size_t i = 0; i < mission.order.size(); ++i) { visitRank_.at(mission.order[i]) = i; }
    for (const auto &leg : mission.transfers)
    {
        const auto from = positionAt(scene.orbits.at(leg.source), leg.departureDay - scene.startDay);
        const auto to = positionAt(scene.orbits.at(leg.destination), leg.arrivalDay - scene.startDay);
        if (!(leg.arrivalDay > leg.departureDay &&
              separation(from, leg.samples.front().position) <= 1e-3 &&
              separation(to, leg.samples.back().position) <= 1e-3 + leg.closureMeters))
        {
            throw std::runtime_error("Spacecraft and tomato positions do not join at a transfer endpoint");
        }
        exceptions_.push_back(exceptions_.back() + leg.exceptional);
        endDay_ = leg.arrivalDay;
    }
}

MissionState MissionTimeline::stateAt(double day) const
{
    if (!std::isfinite(day)) { throw std::invalid_argument("Nonfinite mission epoch"); }
    day = std::clamp(day, scene_.startDay, endDay_);
    const auto &mission = *scene_.mission;
    const auto next = std::upper_bound(mission.transfers.begin(), mission.transfers.end(), day,
        [](double epoch, const Transfer &leg) { return epoch < leg.arrivalDay; });
    const auto completed = static_cast<std::size_t>(next - mission.transfers.begin());
    const double fraction = endDay_ == scene_.startDay ? 1 : (day - scene_.startDay) / (endDay_ - scene_.startDay);
    if (next != mission.transfers.end() && day >= next->departureDay)
    {
        return {MissionPhase::InFlight, transferStateAt(*next, day), completed + 1,
                exceptions_[completed] + next->exceptional, fraction, std::nullopt, completed};
    }
    const auto tomato = mission.order.at(completed);
    const auto phase = next == mission.transfers.end() ? MissionPhase::Complete :
                       completed != 0 && day == mission.transfers[completed - 1].arrivalDay ?
                       MissionPhase::Arrived : MissionPhase::Waiting;
    return {phase, orbitStateAt(scene_.orbits[tomato], day - scene_.startDay), completed + 1,
            exceptions_[completed], fraction, tomato, std::nullopt};
}

void Playback::reset() { day = start; }

void Playback::seek(double epoch)
{
    if (!std::isfinite(epoch)) { throw std::invalid_argument("Nonfinite playback seek"); }
    day = std::clamp(epoch, start, end);
    playing = false;
}

void Playback::toggle()
{
    if (day < end) { playing = !playing; }
}

void Playback::changeSpeed(double factor)
{
    speed = std::clamp(speed * factor, 0.001, 8.0);
}

void Playback::advance(double seconds)
{
    if (!playing || !(seconds > 0)) { return; }
    if (seconds >= (end - day) / speed)
    {
        day = end;
        playing = false;
    }
    else { day += seconds * speed; }
}
}
