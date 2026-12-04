#pragma once

#include "ViewerControls.hpp"

#include <array>

struct GLFWwindow;

namespace orbit_view
{
class MissionInterface
{
public:
    enum class TestControl { Follow, Restart, Arrival, Timeline, Count };

    MissionInterface(GLFWwindow *window, const Scene &scene);
    ~MissionInterface();
    MissionInterface(const MissionInterface &) = delete;
    MissionInterface &operator=(const MissionInterface &) = delete;

    SceneViewport beginFrame(Input &input, int framebufferWidth, int framebufferHeight);
    void render(const Input &input);
    // Queue graphics-test input after GLFW has updated the cursor for the next frame.
    void reproduceClick(TestControl control, bool pressed);

private:
    void playback(Input &input);
    void status(const Input &input);
    void summary() const;
    void transfer(Input &input) const;
    void sceneControls(Input &input);
    void drawLabels(const Input &input) const;
    void rememberControl(TestControl control);

    const Scene &scene_;
    std::size_t normal_ = 0, exceptions_ = 0, multiple_ = 0, maximumRevolutions_ = 0;
    double totalDeltaV_ = 0, flightDays_ = 0, waitDays_ = 0, duration_ = 0;
    double dayInput_ = 0;
    bool dayInputActive_ = false;
    std::array<std::optional<std::array<float, 2>>, static_cast<std::size_t>(TestControl::Count)> controls_{};
    std::optional<TestControl> clickControl_;
    bool clickPressed_ = false;
};
}
