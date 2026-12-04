#include "MissionTimeline.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace orbit_view;

void require(bool ok, const char *message)
{
    if (!ok) { throw std::runtime_error(message); }
}

Scene example(bool touching = false)
{
    Scene scene{10, 100, {}, Mission{100, 600, 1, {2, 0, 1}, {}}};
    for (double x : {0., 1000., 2000.})
    {
        scene.orbits.push_back({1, {{{x, 0, 0}, {}}, {{x, 0, 0}, {}}}});
    }
    // Synthetic endpoints isolate the timeline and impulse semantics from PyKEP.
    const double nextDeparture = touching ? 13 : 15;
    scene.mission->transfers = {
        {2, 0, 11, 13, 2, 1, 50, false, false, 0, 0, 0, 0, {{{2000, 0, 0}, {-1, 0, 0}}, {{0, 0, 0}, {-3, 0, 0}}}},
        {0, 1, nextDeparture, nextDeparture + 1, 1, nextDeparture - 13, 125, true, false, 0, 0, 0, 0,
            {{{0, 0, 0}, {4, 0, 0}}, {{1000, 0, 0}, {5, 0, 0}}}}
    };
    return scene;
}

void transitions()
{
    const auto scene = example();
    const MissionTimeline timeline(scene);
    const auto start = timeline.stateAt(10);
    require(start.phase == MissionPhase::Waiting && start.tomato == 2 && start.visited == 1 &&
            timeline.visited(2, start) && !timeline.visited(0, start), "Initial waiting or visit order");
    const auto departure = timeline.stateAt(11);
    require(departure.phase == MissionPhase::InFlight && departure.activeLeg == 0 &&
            departure.spacecraft.position == start.spacecraft.position &&
            departure.spacecraft.velocity != start.spacecraft.velocity, "Departure impulse or exact boundary");
    const auto nearArrival = timeline.stateAt(std::nextafter(13., 0.));
    const auto arrival = timeline.stateAt(13);
    require(nearArrival.phase == MissionPhase::InFlight && arrival.phase == MissionPhase::Arrived &&
            arrival.tomato == 0 && arrival.visited == 2 && arrival.spacecraft.velocity == Vector{},
            "Arrival impulse or visit accounting");
    const auto wait = timeline.stateAt(14);
    require(wait.phase == MissionPhase::Waiting && wait.tomato == 0 && wait.exceptionsUsed == 0,
            "Intermediate waiting");
    const auto second = timeline.stateAt(15);
    require(second.activeLeg == 1 && second.exceptionsUsed == 1 && second.visited == 2,
            "Exception is charged on departure");
    const auto end = timeline.stateAt(100);
    require(timeline.endDay() == 16 && end.phase == MissionPhase::Complete && end.tomato == 1 &&
            end.visited == 3 && end.fractionComplete == 1, "Completion clamps to actual arrival");
    const auto backwards = timeline.stateAt(11);
    require(backwards.spacecraft.position == departure.spacecraft.position &&
            backwards.spacecraft.velocity == departure.spacecraft.velocity && backwards.exceptionsUsed == 0,
            "Reverse seek must be history independent");

    const auto zeroWait = example(true);
    const MissionTimeline adjacent(zeroWait);
    const auto shared = adjacent.stateAt(13);
    require(shared.activeLeg == 1 && shared.visited == 2 && shared.exceptionsUsed == 1 &&
            shared.spacecraft.velocity[0] == 4, "Simultaneous docking and departure");

    auto corrupt = example();
    corrupt.mission->transfers[0].samples.back().position[0] = 1.0;
    bool rejected = false;
    try { const MissionTimeline invalid(corrupt); }
    catch (const std::runtime_error &) { rejected = true; }
    require(rejected, "Endpoint mismatch was hidden by playback");
}

void interpolationAndClock()
{
    const Sample a{{}, {}}, b{{8, 0, 0}, {12, 0, 0}};
    const auto midpoint = interpolateState(a, b, 0.5, 2);
    require(midpoint.position[0] == 1 && midpoint.velocity[0] == 3, "Hermite position or derivative");

    auto scene = example();
    scene.orbits[2] = {1, {{{2000, 0, 0}, {0.001, 0, 0}}, {{2010, 0, 0}, {0.001, 0, 0}}}};
    const MissionTimeline timeline(scene);
    const auto moving = timeline.stateAt(10.1);
    require(moving.spacecraft.position == positionAt(scene.orbits[2], 10.1 - scene.startDay) &&
            moving.spacecraft.position != timeline.stateAt(10).spacecraft.position, "Spacecraft froze while waiting");

    Playback clock{10, 16, 10};
    clock.advance(std::numeric_limits<double>::max());
    require(clock.day == 16 && !clock.playing, "Large step overshot mission end");
    clock.seek(11.25);
    clock.advance(2);
    require(clock.day == 11.25 && !clock.playing, "Seek did not pause");
    clock.toggle();
    clock.changeSpeed(2);
    clock.advance(2);
    require(clock.day == 11.35, "Playback speed did not change the clock");
    clock.reset();
    require(clock.day == 10 && clock.playing, "Restart did not preserve play state");
    clock.seek(-100);
    require(clock.day == 10, "Past seek did not clamp");

    Scene single{3, 9, {scene.orbits[0]}, Mission{100, 600, 0, {0}, {}}};
    const MissionTimeline zero(single);
    require(zero.endDay() == 3 && zero.stateAt(5).phase == MissionPhase::Complete &&
            zero.stateAt(3).fractionComplete == 1, "Zero-leg mission must complete at start");
}
}

int main()
{
    try { transitions(); interpolationAndClock(); }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
