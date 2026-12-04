#pragma once

#include "MissionTimeline.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace orbit_view
{
inline constexpr double pi = 3.14159265358979323846;
struct Camera
{
    double yaw = -0.96, pitch = 0.45, zoom = 1.0;
    Vector target{};

    Vector right() const { return {-std::sin(yaw), std::cos(yaw), 0}; }
    Vector up() const { return {-std::sin(pitch)*std::cos(yaw), -std::sin(pitch)*std::sin(yaw), std::cos(pitch)}; }
    Vector back() const { return {std::cos(pitch)*std::cos(yaw), std::cos(pitch)*std::sin(yaw), std::sin(pitch)}; }
    double distance(double radius, double aspect) const { return 3.55 * radius * zoom / std::min(1.0, aspect); }
    void rotate(double x, double y)
    {
        yaw = std::remainder(yaw - x * 0.005, 2.0*pi);
        pitch = std::clamp(pitch + y * 0.005, -1.54, 1.54);
    }
    void pan(double x, double y, double scale)
    {
        const auto r = right(), u = up();
        for (std::size_t i = 0; i < target.size(); ++i) { target[i] += scale * (-x*r[i] + y*u[i]); }
    }
    void scroll(double steps) { zoom = std::clamp(zoom * std::exp(-steps * 0.14), 0.15, 12.0); }
};

enum class Visibility { All, Normal, Exceptions, Selected };

struct TransferView
{
    const Mission *mission = nullptr;
    Visibility visibility = Visibility::All;
    std::size_t index = 0;

    const Transfer *selected() const
    {
        if (!mission || index >= mission->transfers.size()) { return nullptr; }
        return &mission->transfers[index];
    }

    bool includes(std::size_t leg) const
    {
        if (!mission || leg >= mission->transfers.size()) { return false; }
        switch (visibility)
        {
        case Visibility::All: return true;
        case Visibility::Normal: return !mission->transfers[leg].exceptional;
        case Visibility::Exceptions: return mission->transfers[leg].exceptional;
        case Visibility::Selected: return leg == index;
        }
        return false;
    }

    void step(int direction)
    {
        if (!selected()) { return; }
        const auto count = mission->transfers.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            index = (index + (direction > 0 ? 1 : count - 1)) % count;
            if (visibility == Visibility::Selected || includes(index)) { return; }
        }
    }

    void show(Visibility next)
    {
        visibility = next;
        if (selected() && !includes(index)) { step(1); }
    }
};

struct Input
{
    Camera camera;
    Playback time;
    double radius;
    TransferView transfers;
    const MissionTimeline *timeline = nullptr;
    bool follow = false, scrubbing = false, editingDay = false, seekError = false;
    std::string dayText;
    double mouseX = 0, mouseY = 0;
    bool showOrbits = true, showTransfers = true, highlightVisits = true, showIds = false;
    bool graphical = false, requestDayInput = false;
    int sceneDrag = -1;
    double viewLeft = 0, viewTop = 0, viewWidth = 0, viewHeight = 0;
    bool overView(double x, double y) const
    {
        return !graphical || (x >= viewLeft && x < viewLeft + viewWidth && y >= viewTop && y < viewTop + viewHeight);
    }
    void stepLeg(int direction)
    {
        transfers.step(direction);
        if (const auto *leg = transfers.selected()) { time.seek(leg->departureDay); }
    }
};

struct SceneViewport { int x, y, width, height; };

inline Camera effectiveCamera(const Input &input, const std::optional<MissionState> &state)
{
    auto camera = input.camera;
    if (input.follow && state)
    {
        for (std::size_t i = 0; i < camera.target.size(); ++i)
        {
            camera.target[i] += state->spacecraft.position[i] / metersPerUnit;
        }
    }
    return camera;
}
}
