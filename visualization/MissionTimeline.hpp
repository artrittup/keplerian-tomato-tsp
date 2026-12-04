#pragma once

#include "OrbitScene.hpp"

namespace orbit_view
{
enum class MissionPhase { Waiting, InFlight, Arrived, Complete };

struct MissionState
{
    MissionPhase phase;
    Sample spacecraft;
    std::size_t visited, exceptionsUsed;
    double fractionComplete; // Elapsed mission time, in [0,1].
    std::optional<std::size_t> tomato, activeLeg;
};

Sample transferStateAt(const Transfer &leg, double day);

class MissionTimeline
{
public:
    explicit MissionTimeline(const Scene &scene);
    MissionTimeline(Scene &&) = delete;
    double endDay() const { return endDay_; }
    MissionState stateAt(double day) const;
    bool visited(std::size_t tomato, const MissionState &state) const { return visitRank_.at(tomato) < state.visited; }

private:
    const Scene &scene_;
    double endDay_;
    std::vector<std::size_t> exceptions_, visitRank_;
};

struct Playback
{
    double start, end, day;
    double speed = 0.025;
    bool playing = true;

    void reset();
    void seek(double epoch);
    void toggle();
    void changeSpeed(double factor);
    void advance(double seconds);
};
}
