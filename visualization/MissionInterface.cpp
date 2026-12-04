#include "MissionInterface.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace orbit_view
{
namespace
{
const ImVec4 muted{0.59f, 0.67f, 0.76f, 1};
const ImVec4 accent{0.30f, 0.88f, 0.86f, 1};
const ImVec4 green{0.44f, 0.91f, 0.62f, 1};
const ImVec4 orange{1, 0.65f, 0.39f, 1};
constexpr ImGuiWindowFlags fixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

void panel(const char *id, ImVec2 position, ImVec2 size, ImGuiWindowFlags flags = 0)
{
    ImGui::SetNextWindowPos(position);
    ImGui::SetNextWindowSize(size);
    ImGui::Begin(id, nullptr, fixed | flags);
}

void title(const char *text, float size = 19)
{
    ImGui::PushFont(nullptr, size);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

void row(const char *label, const char *value)
{
    ImGui::TextColored(muted, "%s", label);
    ImGui::SameLine();
    const float width = ImGui::CalcTextSize(value).x;
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width;
    if (right > ImGui::GetCursorPosX()) { ImGui::SetCursorPosX(right); }
    ImGui::TextUnformatted(value);
}

void value(const char *label, double v, const char *format = "%.3f")
{
    char text[64];
    std::snprintf(text, sizeof(text), format, v);
    row(label, text);
}

const char *name(MissionPhase phase)
{
    switch (phase)
    {
    case MissionPhase::Waiting: return "Waiting";
    case MissionPhase::InFlight: return "In flight";
    case MissionPhase::Arrived: return "Arrived";
    case MissionPhase::Complete: return "Completed";
    }
    return "";
}

double dot(const Vector &a, const Vector &b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
}

MissionInterface::MissionInterface(GLFWwindow *window, const Scene &scene) : scene_(scene)
{
    if (scene.mission)
    {
        for (const auto &leg : scene.mission->transfers)
        {
            exceptions_ += leg.exceptional;
            normal_ += !leg.exceptional;
            multiple_ += leg.revolutions() != 0;
            maximumRevolutions_ = std::max(maximumRevolutions_, leg.revolutions());
            totalDeltaV_ += leg.deltaVMps;
            flightDays_ += leg.flightDays;
            waitDays_ += leg.waitDays;
            duration_ = leg.arrivalDay - scene.startDay;
        }
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigNavCaptureKeyboard = false;
    io.Fonts->AddFontDefaultVector();

    ImGui::StyleColorsDark();
    auto &s = ImGui::GetStyle();
    s.FontSizeBase = 16.0f;
    s.WindowRounding = 9;
    s.ChildRounding = 6;
    s.FrameRounding = 5;
    s.TabRounding = 4;
    s.GrabRounding = 4;
    s.WindowPadding = {14, 12};
    s.FramePadding = {9, 5};
    s.ItemSpacing = {8, 7};
    s.ScrollbarSize = 10;
    const auto set = [&](ImGuiCol i, ImVec4 c) { s.Colors[i] = c; };
    set(ImGuiCol_Text, {0.91f, 0.95f, 0.99f, 1});
    set(ImGuiCol_TextDisabled, muted);
    set(ImGuiCol_WindowBg, {0.047f, 0.071f, 0.110f, 1});
    set(ImGuiCol_Border, {0.16f, 0.23f, 0.32f, 1});
    set(ImGuiCol_Separator, {0.17f, 0.24f, 0.34f, 1});
    set(ImGuiCol_FrameBg, {0.085f, 0.13f, 0.20f, 1});
    set(ImGuiCol_FrameBgHovered, {0.12f, 0.20f, 0.29f, 1});
    set(ImGuiCol_FrameBgActive, {0.13f, 0.23f, 0.32f, 1});
    set(ImGuiCol_Button, {0.11f, 0.19f, 0.28f, 1});
    set(ImGuiCol_ButtonHovered, {0.15f, 0.32f, 0.41f, 1});
    set(ImGuiCol_ButtonActive, {0.12f, 0.40f, 0.43f, 1});
    set(ImGuiCol_Header, {0.10f, 0.20f, 0.28f, 1});
    set(ImGuiCol_HeaderHovered, {0.13f, 0.27f, 0.35f, 1});
    set(ImGuiCol_Tab, {0.07f, 0.12f, 0.19f, 1});
    set(ImGuiCol_TabSelected, {0.11f, 0.25f, 0.32f, 1});
    set(ImGuiCol_TabHovered, {0.11f, 0.32f, 0.40f, 1});
    set(ImGuiCol_CheckMark, accent);
    set(ImGuiCol_SliderGrab, accent);
    set(ImGuiCol_SliderGrabActive, {0.60f, 1.0f, 0.94f, 1});
    set(ImGuiCol_PlotHistogram, {0.19f, 0.64f, 0.64f, 1});

    if (!ImGui_ImplGlfw_InitForOpenGL(window, true))
    {
        ImGui::DestroyContext();
        throw std::runtime_error("Dear ImGui GLFW setup failed");
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330 core"))
    {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        throw std::runtime_error("Dear ImGui OpenGL setup failed");
    }
}

MissionInterface::~MissionInterface()
{
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

SceneViewport MissionInterface::beginFrame(Input &input, int fw, int fh)
{
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    auto &io = ImGui::GetIO();
    if (clickControl_)
    {
        const auto &point = controls_[static_cast<std::size_t>(*clickControl_)].value();
        io.AddMousePosEvent(point[0], point[1]);
        io.AddMouseButtonEvent(0, clickPressed_);
        clickControl_.reset();
    }
    controls_.fill(std::nullopt);
    ImGui::NewFrame();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    constexpr float margin = 12, header = 64, bottom = 124;
    const bool wide = w >= 1220;
    const float left = wide ? 267.0f : 224.0f;
    const float right = wide ? 270.0f : 0.0f;
    const float top = header + 2 * margin;
    const float height = std::max(1.0f, h - top - bottom - 2 * margin);
    input.viewLeft = left + 2 * margin;
    input.viewTop = top;
    input.viewWidth = std::max(1.0, w - input.viewLeft - (wide ? right + 2 * margin : margin));
    input.viewHeight = height;

    panel("Mission header", {margin, margin}, {w - 2*margin, header}, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored(accent, "KTTSP");
    ImGui::SameLine();
    title("Mission viewer", 23);
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), w - 310.0f));
    ImGui::TextColored(muted, "%zu bodies  /  %zu transfers", scene_.orbits.size(), normal_ + exceptions_);
    ImGui::TextColored(muted, "Moon-centered inertial view");
    ImGui::End();

    panel("Playback", {margin, h - bottom - margin}, {w - 2*margin, bottom});
    playback(input);
    ImGui::End();

    panel("Mission information", {margin, top}, {left, height});
    if (ImGui::BeginTabBar("Mission tabs"))
    {
        if (ImGui::BeginTabItem("Status")) { status(input); ImGui::EndTabItem(); }
        if (!wide)
        {
            if (ImGui::BeginTabItem("Leg")) { transfer(input); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("View")) { sceneControls(input); ImGui::EndTabItem(); }
        }
        if (ImGui::BeginTabItem(wide ? "Summary" : "Route")) { summary(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    ImGui::End();

    if (wide)
    {
        panel("Inspection and scene controls", {w - right - margin, top}, {right, height});
        transfer(input);
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        sceneControls(input);
        ImGui::End();
    }

    const auto x = static_cast<int>(std::lround(input.viewLeft * io.DisplayFramebufferScale.x));
    const auto y = static_cast<int>(std::lround(input.viewTop * io.DisplayFramebufferScale.y));
    const auto width = std::max(1, static_cast<int>(std::lround(input.viewWidth * io.DisplayFramebufferScale.x)));
    const auto pixelsHigh = std::max(1, static_cast<int>(std::lround(height * io.DisplayFramebufferScale.y)));
    return {std::clamp(x, 0, fw-1), std::max(0, fh - y - pixelsHigh), std::min(width, std::max(1, fw-x)),
            std::min(pixelsHigh, std::max(1, fh-y))};
}

void MissionInterface::playback(Input &input)
{
    auto &t = input.time;
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.36f, 0.40f, 1));
    if (ImGui::Button(t.playing ? "Pause" : "Play", {61, 0})) { t.toggle(); }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("Restart")) { t.reset(); }
    rememberControl(TestControl::Restart);
    ImGui::SameLine();
    ImGui::BeginDisabled(!input.transfers.selected());
    if (ImGui::Button("Previous")) { input.stepLeg(-1); }
    ImGui::SameLine();
    if (ImGui::Button("Next")) { input.stepLeg(1); }
    ImGui::SameLine();
    if (ImGui::Button("Departure")) { t.seek(input.transfers.selected()->departureDay); }
    ImGui::SameLine();
    if (ImGui::Button("Arrival")) { t.seek(input.transfers.selected()->arrivalDay); }
    rememberControl(TestControl::Arrival);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(152);
    char speed[48];
    std::snprintf(speed, sizeof(speed), "%.3g days/s", t.speed);
    if (ImGui::BeginCombo("##playback-rate", speed))
    {
        for (double rate : {0.005, 0.025, 0.10, 0.25, 1.0, 2.0, 4.0, 8.0})
        {
            char label[48];
            std::snprintf(label, sizeof(label), "%.3g days/s", rate);
            if (ImGui::Selectable(label, rate == t.speed)) { t.speed = rate; }
        }
        ImGui::EndCombo();
    }

    double day = t.day;
    ImGui::SetNextItemWidth(-1);
    ImGui::BeginDisabled(t.start == t.end);
    if (ImGui::SliderScalar("##mission-day", ImGuiDataType_Double, &day, &t.start, &t.end,
                           "Day %.6f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_NoInput))
    {
        t.seek(day);
    }
    rememberControl(TestControl::Timeline);
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(207);
    if (!dayInputActive_) { dayInput_ = t.day; }
    if (input.requestDayInput) { ImGui::SetKeyboardFocusHere(); input.requestDayInput = false; }
    if (ImGui::InputDouble("##exact-day", &dayInput_, 0, 0, "%.17g", ImGuiInputTextFlags_EnterReturnsTrue) &&
        std::isfinite(dayInput_))
    {
        t.seek(dayInput_);
    }
    dayInputActive_ = ImGui::IsItemActive();
    ImGui::SameLine();
    ImGui::TextColored(muted, "Exact day  /  Enter to seek");
    if (ImGui::GetContentRegionAvail().x > 330)
    {
        ImGui::SameLine();
        ImGui::TextColored(muted, "  Space play/pause   G seek   F follow   R reset");
    }
}

void MissionInterface::status(const Input &input)
{
    ImGui::Spacing();
    ImGui::TextColored(muted, "MISSION DAY  /  MJD2000");
    ImGui::PushFont(nullptr, 30);
    ImGui::Text("%.6f", input.time.day);
    ImGui::PopFont();
    if (!input.timeline)
    {
        ImGui::TextColored(muted, "Orbit scene");
        value("Tomatoes", static_cast<double>(scene_.orbits.size()), "%.0f");
        return;
    }
    const auto s = input.timeline->stateAt(input.time.day);
    ImGui::TextColored(accent, "%s", name(s.phase));
    if (s.tomato) { ImGui::Text("At tomato %zu", *s.tomato); }
    ImGui::Spacing();
    char percent[32];
    std::snprintf(percent, sizeof(percent), "%.2f%%", s.fractionComplete * 100);
    ImGui::ProgressBar(static_cast<float>(s.fractionComplete), {-1, 18}, percent);
    value("Total duration", duration_, "%.3f d");
    ImGui::Separator();
    value("Visited", static_cast<double>(s.visited), "%.0f");
    value("Remaining", static_cast<double>(scene_.orbits.size() - s.visited), "%.0f");
    value("Exceptions used", static_cast<double>(s.exceptionsUsed), "%.0f");
    value("Exceptions left", static_cast<double>(scene_.mission->exceptionBudget - s.exceptionsUsed), "%.0f");
    ImGui::Separator();
    if (s.activeLeg)
    {
        const auto &leg = scene_.mission->transfers[*s.activeLeg];
        ImGui::TextColored(leg.exceptional ? orange : green, "Active transfer %zu", *s.activeLeg + 1);
        ImGui::Text("Tomato %zu to %zu", leg.source, leg.destination);
        value("Delta-V", leg.deltaVMps, "%.3f m/s");
        row("Class", leg.exceptional ? "Exceptional" : "Normal");
    }
    else if (s.visited <= scene_.mission->transfers.size())
    {
        const auto &next = scene_.mission->transfers[s.visited - 1];
        ImGui::TextColored(muted, "Next transfer %zu", s.visited);
        ImGui::Text("Tomato %zu to %zu", next.source, next.destination);
        value("Departure day", next.departureDay, "%.6f");
    }
}

void MissionInterface::summary() const
{
    ImGui::Spacing();
    title("Loaded solution");
    value("Tomatoes", static_cast<double>(scene_.orbits.size()), "%.0f");
    if (!scene_.mission) { return; }
    value("Transfers", static_cast<double>(normal_ + exceptions_), "%.0f");
    value("Normal", static_cast<double>(normal_), "%.0f");
    value("Exceptional", static_cast<double>(exceptions_), "%.0f");
    value("Exception cap", static_cast<double>(scene_.mission->exceptionBudget), "%.0f");
    ImGui::Separator();
    value("Mission duration", duration_, "%.6f d");
    value("Time in flight", flightDays_, "%.3f d");
    value("Time waiting", waitDays_, "%.3f d");
    value("Total Delta-V", totalDeltaV_, "%.3f m/s");
    value("Multi-revolution", static_cast<double>(multiple_), "%.0f");
    value("Max revolutions", static_cast<double>(maximumRevolutions_), "%.0f");
}

void MissionInterface::transfer(Input &input) const
{
    title("Transfer inspection");
    if (input.transfers.selected())
    {
        ImGui::SetNextItemWidth(-1);
        char preview[48];
        std::snprintf(preview, sizeof(preview), "Transfer %zu of %zu", input.transfers.index + 1,
                      scene_.mission->transfers.size());
        if (ImGui::BeginCombo("##inspected-transfer", preview))
        {
            for (std::size_t i = 0; i < scene_.mission->transfers.size(); ++i)
            {
                if (input.transfers.visibility != Visibility::Selected && !input.transfers.includes(i)) { continue; }
                const auto &leg = scene_.mission->transfers[i];
                char label[64];
                std::snprintf(label, sizeof(label), "%zu  /  %zu to %zu", i + 1, leg.source, leg.destination);
                const bool current = i == input.transfers.index;
                if (ImGui::Selectable(label, current)) { input.transfers.index = i; }
                if (current) { ImGui::SetItemDefaultFocus(); }
            }
            ImGui::EndCombo();
        }
    }
    if (const auto *leg = input.transfers.selected())
    {
        ImGui::TextColored(leg->exceptional ? orange : green, "Leg %zu  /  %s", input.transfers.index + 1,
                           leg->exceptional ? "Exceptional" : "Normal");
        ImGui::Text("Tomato %zu to %zu", leg->source, leg->destination);
        value("Departure day", leg->departureDay, "%.6f");
        value("Arrival day", leg->arrivalDay, "%.6f");
        value("Waiting", leg->waitDays, "%.6f d");
        value("Flight", leg->flightDays, "%.6f d");
        value("Delta-V", leg->deltaVMps, "%.3f m/s");
        value("Revolutions", static_cast<double>(leg->revolutions()), "%.0f");
    }
    else { ImGui::TextColored(muted, "No transfers in this scene"); }
}

void MissionInterface::sceneControls(Input &input)
{
    title("Scene controls");
    ImGui::Checkbox("Tomato orbits", &input.showOrbits);
    ImGui::BeginDisabled(!input.transfers.selected());
    ImGui::Checkbox("Transfer trajectories", &input.showTransfers);
    const char *modes[] = {"All transfers", "Normal only", "Exceptional only", "Selected transfer"};
    int filter = static_cast<int>(input.transfers.visibility);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##transfer-filter", &filter, modes, 4)) { input.transfers.show(static_cast<Visibility>(filter)); }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!input.timeline);
    ImGui::Checkbox("Visit status colors", &input.highlightVisits);
    ImGui::EndDisabled();
    ImGui::Checkbox("Object identifiers", &input.showIds);
    ImGui::SetItemTooltip("Label the Moon, spacecraft and visible tomatoes.");
    ImGui::Separator();
    ImGui::BeginDisabled(!input.timeline);
    ImGui::Checkbox("Follow spacecraft", &input.follow);
    rememberControl(TestControl::Follow);
    ImGui::EndDisabled();
    if (ImGui::Button("Reset camera")) { input.camera = {}; }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##camera-preset", "Camera presets"))
    {
        if (ImGui::Selectable("Overview")) { input.camera = {}; }
        if (ImGui::Selectable("Polar")) { input.camera = {}; input.camera.pitch = 1.54; }
        if (ImGui::Selectable("Equatorial")) { input.camera = {}; input.camera.pitch = 0; }
        ImGui::EndCombo();
    }
    ImGui::TextWrapped("Left drag orbit / Right drag pan / Scroll zoom");
}

void MissionInterface::drawLabels(const Input &input) const
{
    if (!input.showIds) { return; }
    const auto state = input.timeline ? std::optional<MissionState>(input.timeline->stateAt(input.time.day)) : std::nullopt;
    const auto camera = effectiveCamera(input, state);
    const double aspect = input.viewWidth / input.viewHeight;
    const auto right = camera.right(), up = camera.up(), back = camera.back();
    const double distance = camera.distance(input.radius, aspect);
    const Vector eye{camera.target[0] + back[0]*distance, camera.target[1] + back[1]*distance, camera.target[2] + back[2]*distance};
    auto *draw = ImGui::GetForegroundDrawList();
    draw->PushClipRect({static_cast<float>(input.viewLeft), static_cast<float>(input.viewTop)},
        {static_cast<float>(input.viewLeft + input.viewWidth), static_cast<float>(input.viewTop + input.viewHeight)}, true);
    std::vector<ImVec2> used;
    used.reserve(scene_.orbits.size() + 2);
    const auto labelAt = [&](const Vector &p, const char *label, ImU32 color, bool checkMoon)
    {
        const Vector world{p[0]/metersPerUnit, p[1]/metersPerUnit, p[2]/metersPerUnit};
        const Vector v{world[0]-eye[0], world[1]-eye[1], world[2]-eye[2]};
        const double depth = -dot(v, back);
        if (depth <= 0.04) { return; }
        if (checkMoon)
        {
            const double nearest = std::clamp(-dot(eye, v) / dot(v, v), 0.0, 1.0);
            const double radius = moonRadiusMeters / metersPerUnit;
            if (std::hypot(eye[0]+nearest*v[0], eye[1]+nearest*v[1], eye[2]+nearest*v[2]) < radius) { return; }
        }
        const double x = dot(v, right) * 2.74747742 / (depth * aspect);
        const double y = dot(v, up) * 2.74747742 / depth;
        if (std::abs(x) > 1 || std::abs(y) > 1) { return; }
        const ImVec2 at{static_cast<float>(input.viewLeft + (x+1)*input.viewWidth/2 + 7),
                       static_cast<float>(input.viewTop + (1-y)*input.viewHeight/2 - 7)};
        if (std::any_of(used.begin(), used.end(), [&](const auto &other)
            { return std::abs(other.x-at.x)<35 && std::abs(other.y-at.y)<16; })) { return; }
        used.push_back(at);
        draw->AddText(at, color, label);
    };
    if (state)
    {
        char label[24] = "SC";
        if (state->tomato) { std::snprintf(label, sizeof(label), "SC / T%zu", *state->tomato); }
        labelAt(state->spacecraft.position, label, IM_COL32(144,243,245,255), true);
    }
    labelAt({up[0]*moonRadiusMeters, up[1]*moonRadiusMeters, up[2]*moonRadiusMeters}, "Moon",
            IM_COL32(219,232,243,235), false);
    for (std::size_t id = 0; id < scene_.orbits.size(); ++id)
    {
        char label[16];
        std::snprintf(label, sizeof(label), "T%zu", id);
        labelAt(positionAt(scene_.orbits[id], input.time.day - scene_.startDay), label, IM_COL32(219,232,243,235), true);
    }
    draw->PopClipRect();
}

void MissionInterface::render(const Input &input)
{
    drawLabels(input);
    ImGui::GetForegroundDrawList()->AddRect(
        {static_cast<float>(input.viewLeft), static_cast<float>(input.viewTop)},
        {static_cast<float>(input.viewLeft + input.viewWidth), static_cast<float>(input.viewTop + input.viewHeight)},
        IM_COL32(49, 67, 88, 255));
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void MissionInterface::rememberControl(TestControl control)
{
    if (!ImGui::IsItemVisible()) { return; }
    const auto low = ImGui::GetItemRectMin();
    const auto high = ImGui::GetItemRectMax();
    controls_[static_cast<std::size_t>(control)] =
        std::array<float, 2>{(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f};
}

void MissionInterface::reproduceClick(TestControl control, bool pressed)
{
    clickControl_ = control;
    clickPressed_ = pressed;
}
}
