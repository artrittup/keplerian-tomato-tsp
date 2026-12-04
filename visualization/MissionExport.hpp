#pragma once

#include "OrbitScene.hpp"

class Problem;
struct Solution;

namespace orbit_view
{
Mission reconstructMission(const Problem &problem, const Solution &solution);
void verifyMission(const Mission &expected, const Mission &actual);
void verifyMissionMarkers(const Scene &scene);
void verifyMissionPlayback(const Problem &problem, const Scene &scene);
void reportMission(const Mission &mission, bool perLeg);
}
