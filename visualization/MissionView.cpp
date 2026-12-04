#include "Hud.hpp"
#include "ViewerControls.hpp"

#ifdef KTTSP_HAS_MISSION_INTERFACE
#include "MissionInterface.hpp"
#include <imgui.h>
#endif
#include "OrbitScene.hpp"

#include <glad/gl.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
using namespace orbit_view;
constexpr Color coral{0.99f, 0.45f, 0.32f, 1};
constexpr Color normalArc{0.23f, 0.90f, 0.54f, 0.88f};
constexpr Color exceptionArc{1.0f, 0.54f, 0.22f, 1.0f};
constexpr Color visitedMarker{0.38f, 0.81f, 0.94f, 0.95f};
constexpr Color currentMarker{0.83f, 0.96f, 1.0f, 1.0f};
constexpr Color unvisitedMarker{0.55f, 0.63f, 0.74f, 0.62f};

void require(bool ok, const char *message)
{
    if (!ok) { throw std::runtime_error(message); }
}

constexpr char vertexShader[] = R"glsl(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec4 color;
uniform vec3 target, right, up, back;
uniform float distanceToTarget, aspect, farPlane;
uniform int mode;
out vec4 tint;
out vec3 surface;
void main() {
    tint = color;
    surface = position;
    if (mode == 3) {
        gl_Position = vec4(position, 1.0);
    } else {
        vec3 v = position - target;
        vec3 p = vec3(dot(v, right), dot(v, up), dot(v, back) - distanceToTarget);
        const float n = 0.04, focal = 2.74747742;
        gl_Position = vec4(focal * p.x / aspect, focal * p.y,
            (farPlane + n) / (n - farPlane) * p.z + 2.0 * farPlane * n / (n - farPlane), -p.z);
        gl_PointSize = (mode == 4) ? 20.0 : 10.0;
    }
}
)glsl";

constexpr char fragmentShader[] = R"glsl(#version 330 core
uniform int mode;
uniform int activeArc;
in vec4 tint;
in vec3 surface;
out vec4 pixel;
void main() {
    pixel = tint;
    if (mode == 0) {
        vec3 n = normalize(surface);
        float light = max(0.0, dot(n, normalize(vec3(-0.4, -0.8, 0.7))));
        // Procedural shading on a sphere, without a texture or a topographic model.
        float mottling = sin(13.0*n.x + 5.0*n.z) * sin(18.0*n.y + 3.0*n.x) * 0.04;
        pixel.rgb *= 0.20 + 0.80 * light + mottling;
    } else if (mode == 1 && activeArc != 0) {
        pixel = vec4(mix(tint.rgb, vec3(1.0), 0.24), 1.0);
    } else if (mode == 2) {
        float r = length(gl_PointCoord - 0.5) * 2.0;
        if (r >= 1.0) discard;
        pixel.rgb = mix(tint.rgb, vec3(1.0, 0.85, 0.63), 0.60 * (1.0-r));
        pixel.a *= 1.0 - smoothstep(0.66, 1.0, r);
    } else if (mode == 4) {
        vec2 d = abs(gl_PointCoord - 0.5);
        float diamond = d.x + d.y;
        if (diamond > 0.5) discard;
        pixel = diamond < 0.31 ? vec4(0.95, 0.99, 1.0, 1.0) : vec4(0.10, 0.60, 0.83, 1.0);
    }
}
)glsl";

struct Shader
{
    GLuint id;
    Shader(GLenum type, const char *source) : id(glCreateShader(type))
    {
        require(id != 0, "Could not create scene shader");
        glShaderSource(id, 1, &source, nullptr);
        glCompileShader(id);
        GLint ok = 0;
        glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            std::array<char, 2048> log{};
            glGetShaderInfoLog(id, static_cast<GLsizei>(log.size()), nullptr, log.data());
            glDeleteShader(id);
            throw std::runtime_error(log.data());
        }
    }
    ~Shader() { glDeleteShader(id); }
};

GLuint linkProgram()
{
    const Shader vertex(GL_VERTEX_SHADER, vertexShader), fragment(GL_FRAGMENT_SHADER, fragmentShader);
    const auto program = glCreateProgram();
    require(program != 0, "Could not create scene program");
    glAttachShader(program, vertex.id);
    glAttachShader(program, fragment.id);
    glLinkProgram(program);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        std::array<char, 2048> log{};
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        glDeleteProgram(program);
        throw std::runtime_error(log.data());
    }
    return program;
}

struct Mesh
{
    GLuint vao = 0, vbo = 0;
    Mesh()
    {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<const void *>(offsetof(Vertex, color)));
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
    }
    ~Mesh()
    {
        glDeleteBuffers(1, &vbo);
        glDeleteVertexArrays(1, &vao);
    }
    void upload(const std::vector<Vertex> &data, GLenum usage) const
    {
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(Vertex), data.data(), usage);
    }
    void draw(GLenum primitive, std::size_t count) const
    {
        glBindVertexArray(vao);
        glDrawArrays(primitive, 0, static_cast<GLsizei>(count));
    }
};

bool scrubAt(GLFWwindow *window, Input &input, double x, double y, bool starting)
{
    if (!input.timeline) { return false; }
    int width, height, framebufferWidth, framebufferHeight;
    glfwGetWindowSize(window, &width, &height);
    glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
    if (width <= 0 || height <= 0 || framebufferWidth < 460 || framebufferHeight < 320) { return false; }
    x *= static_cast<double>(framebufferWidth) / width;
    y *= static_cast<double>(framebufferHeight) / height;
    if (starting && (x < 22 || x > framebufferWidth - 22 || y < framebufferHeight - 34)) { return false; }
    const double fraction = std::clamp((x - 22) / (framebufferWidth - 44), 0.0, 1.0);
    input.time.seek(fraction == 1 ? input.time.end : input.time.start + fraction * (input.time.end - input.time.start));
    return true;
}

bool guiCapturesMouse(const Input &input)
{
#ifdef KTTSP_HAS_MISSION_INTERFACE
    return input.graphical && ImGui::GetIO().WantCaptureMouse;
#else
    (void)input;
    return false;
#endif
}

void bindControls(GLFWwindow *window, Input &input)
{
    glfwSetWindowUserPointer(window, &input);
    glfwGetCursorPos(window, &input.mouseX, &input.mouseY);
    glfwSetCursorPosCallback(window, [](GLFWwindow *w, double x, double y)
    {
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
        const double dx = x - i.mouseX, dy = y - i.mouseY;
        i.mouseX = x;
        i.mouseY = y;
        if (i.scrubbing) { scrubAt(w, i, x, y, false); return; }
        if (i.sceneDrag == GLFW_MOUSE_BUTTON_LEFT) { i.camera.rotate(dx, dy); }
        if (i.sceneDrag == GLFW_MOUSE_BUTTON_RIGHT)
        {
            int width, height;
            glfwGetWindowSize(w, &width, &height);
            const double viewWidth = i.graphical ? i.viewWidth : width;
            const double viewHeight = i.graphical ? i.viewHeight : height;
            if (viewWidth > 0 && viewHeight > 0)
            {
                const auto distance = i.camera.distance(i.radius, viewWidth / viewHeight);
                i.camera.pan(dx, dy, 2 * distance * std::tan(pi / 9.0) / viewHeight);
            }
        }
    });
    glfwSetMouseButtonCallback(window, [](GLFWwindow *w, int button, int action, int)
    {
        if (button != GLFW_MOUSE_BUTTON_LEFT && button != GLFW_MOUSE_BUTTON_RIGHT) { return; }
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
        if (action == GLFW_PRESS)
        {
            double x, y;
            glfwGetCursorPos(w, &x, &y);
            if (!i.graphical && button == GLFW_MOUSE_BUTTON_LEFT) { i.scrubbing = scrubAt(w, i, x, y, true); }
            if (!i.scrubbing && i.overView(x, y) && !guiCapturesMouse(i)) { i.sceneDrag = button; }
        }
        else
        {
            if (i.sceneDrag == button) { i.sceneDrag = -1; }
            if (button == GLFW_MOUSE_BUTTON_LEFT) { i.scrubbing = false; }
        }
    });
    glfwSetScrollCallback(window, [](GLFWwindow *w, double, double y)
    {
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
        if (i.overView(i.mouseX, i.mouseY) && !guiCapturesMouse(i)) { i.camera.scroll(y); }
    });
    glfwSetKeyCallback(window, [](GLFWwindow *w, int key, int, int action, int)
    {
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
#ifdef KTTSP_HAS_MISSION_INTERFACE
        if (i.graphical && ImGui::GetIO().WantCaptureKeyboard) { return; }
#endif
        if (i.editingDay)
        {
            if (action != GLFW_PRESS && action != GLFW_REPEAT) { return; }
            if (key == GLFW_KEY_ESCAPE) { i.editingDay = false; }
            if (key == GLFW_KEY_BACKSPACE && !i.dayText.empty()) { i.dayText.pop_back(); i.seekError = false; }
            if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER)
            {
                double day = 0;
                const auto *end = i.dayText.data() + i.dayText.size();
                const auto result = std::from_chars(i.dayText.data(), end, day);
                i.seekError = result.ec != std::errc{} || result.ptr != end || !std::isfinite(day);
                if (!i.seekError) { i.time.seek(day); i.editingDay = false; }
            }
            return;
        }
        if (action != GLFW_PRESS) { return; }
        switch (key)
        {
        case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(w, GLFW_TRUE); break;
        case GLFW_KEY_R: i.camera = {}; break;
        case GLFW_KEY_SPACE: i.time.toggle(); break;
        case GLFW_KEY_HOME: i.time.reset(); break;
        case GLFW_KEY_EQUAL: case GLFW_KEY_KP_ADD: i.time.changeSpeed(2.0); break;
        case GLFW_KEY_MINUS: case GLFW_KEY_KP_SUBTRACT: i.time.changeSpeed(0.5); break;
        case GLFW_KEY_1: i.transfers.show(Visibility::All); break;
        case GLFW_KEY_2: i.transfers.show(Visibility::Exceptions); break;
        case GLFW_KEY_3: i.transfers.show(Visibility::Selected); break;
        case GLFW_KEY_4: i.transfers.show(Visibility::Normal); break;
        case GLFW_KEY_F: if (i.timeline) { i.follow = !i.follow; } break;
        case GLFW_KEY_G:
            if (i.timeline)
            {
                i.time.playing = false;
                if (i.graphical) { i.requestDayInput = true; }
                else
                {
                    i.editingDay = true;
                    i.seekError = false;
                    i.dayText.clear();
                }
            }
            break;
        case GLFW_KEY_LEFT:
        case GLFW_KEY_RIGHT:
            i.stepLeg(key == GLFW_KEY_RIGHT ? 1 : -1);
            break;
        case GLFW_KEY_D:
        case GLFW_KEY_A:
            if (const auto *leg = i.transfers.selected())
            {
                i.time.seek(key == GLFW_KEY_D ? leg->departureDay : leg->arrivalDay);
            }
            break;
        }
    });
    glfwSetCharCallback(window, [](GLFWwindow *w, unsigned int code)
    {
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
        if (i.editingDay && i.dayText.size() < 24 && code < 128 &&
            std::string_view("0123456789.-+eE").find(static_cast<char>(code)) != std::string_view::npos)
        {
            i.dayText.push_back(static_cast<char>(code == 'e' ? 'E' : code));
            i.seekError = false;
        }
    });
}

Vertex vertexAt(const Vector &p, Color c)
{
    return {static_cast<float>(p[0] / metersPerUnit), static_cast<float>(p[1] / metersPerUnit),
            static_cast<float>(p[2] / metersPerUnit), c};
}

std::string decimal(double value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << value;
    return out.str();
}

class Renderer
{
public:
    explicit Renderer(const Scene &scene) : scene_(scene), program_(linkProgram())
    {
        std::vector<Vertex> lines;
        for (const auto &orbit : scene.orbits)
        {
            first_.push_back(static_cast<GLint>(lines.size()));
            count_.push_back(static_cast<GLsizei>(orbit.samples.size()));
            const auto &p = orbit.samples.front().position;
            const double shell = std::hypot(p[0], p[1], p[2]) / metersPerUnit;
            const Color color = scene.mission ? Color{0.33f,0.51f,0.72f,0.27f}
                              : shell < 6 ? Color{0.30f,0.76f,0.85f,0.55f}
                              : shell < 10 ? Color{0.47f,0.60f,0.95f,0.44f}
                                           : Color{0.31f,0.57f,0.73f,0.35f};
            for (const auto &sample : orbit.samples)
            {
                const auto &p = sample.position;
                radius = std::max(radius, std::hypot(p[0], p[1], p[2]) / metersPerUnit);
                lines.push_back(vertexAt(p, color));
            }
        }
        orbits_.upload(lines, GL_STATIC_DRAW);
        if (scene.mission)
        {
            lines.clear();
            for (const auto &leg : scene.mission->transfers)
            {
                arcFirst_.push_back(static_cast<GLint>(lines.size()));
                arcCount_.push_back(static_cast<GLsizei>(leg.samples.size()));
                if (leg.exceptional)
                {
                    exceptionFirst_.push_back(arcFirst_.back());
                    exceptionCount_.push_back(arcCount_.back());
                }
                else
                {
                    normalFirst_.push_back(arcFirst_.back());
                    normalCount_.push_back(arcCount_.back());
                }
                for (const auto &sample : leg.samples)
                {
                    const auto &p = sample.position;
                    radius = std::max(radius, std::hypot(p[0], p[1], p[2]) / metersPerUnit);
                    lines.push_back(vertexAt(p, leg.exceptional ? exceptionArc : normalArc));
                }
            }
            arcs_.upload(lines, GL_STATIC_DRAW);
        }
        require(std::isfinite(radius) && radius <= 1e9, "Scene is outside the renderable scale");
        std::vector<Vertex> sphere;
        const auto point = [](int i, int j)
        {
            const double lat = pi * (i / 32.0 - 0.5), lon = 2*pi*j / 64.0;
            return vertexAt({moonRadiusMeters*std::cos(lat)*std::cos(lon),
                             moonRadiusMeters*std::cos(lat)*std::sin(lon), moonRadiusMeters*std::sin(lat)},
                            {0.78f, 0.83f, 0.91f, 1});
        };
        for (int i = 0; i < 32; ++i)
        {
            for (int j = 0; j < 64; ++j)
            {
                const auto a = point(i,j), b = point(i,j+1), c = point(i+1,j+1), d = point(i+1,j);
                sphere.insert(sphere.end(), {a,b,c,a,c,d});
            }
        }
        moonVertices_ = sphere.size();
        moon_.upload(sphere, GL_STATIC_DRAW);
        markers_.reserve(scene.orbits.size());
        glUseProgram(program_);
        mode_ = glGetUniformLocation(program_, "mode");
        activeArc_ = glGetUniformLocation(program_, "activeArc");
        glEnable(GL_PROGRAM_POINT_SIZE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0.026f, 0.046f, 0.079f, 1);
    }
    ~Renderer() { glDeleteProgram(program_); }

    void frame(int width, int height, const Input &input, std::optional<SceneViewport> sceneArea = std::nullopt)
    {
        const auto &time = input.time;
        const auto state = input.timeline ? std::optional<MissionState>(input.timeline->stateAt(time.day)) : std::nullopt;
        const auto camera = effectiveCamera(input, state);
        const auto area = sceneArea.value_or(SceneViewport{0, 0, width, height});
        glUseProgram(program_);
        glViewport(area.x, area.y, area.width, area.height);
        glEnable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (sceneArea)
        {
            glEnable(GL_SCISSOR_TEST);
            glScissor(area.x, area.y, area.width, area.height);
        }
        const double aspect = static_cast<double>(area.width) / area.height;
        const auto vec = [&](const char *name, const Vector &v)
        {
            glUniform3f(glGetUniformLocation(program_, name), static_cast<float>(v[0]),
                        static_cast<float>(v[1]), static_cast<float>(v[2]));
        };
        vec("target", camera.target); vec("right", camera.right()); vec("up", camera.up()); vec("back", camera.back());
        const auto distance = camera.distance(radius, aspect);
        glUniform1f(glGetUniformLocation(program_, "distanceToTarget"), static_cast<float>(distance));
        glUniform1f(glGetUniformLocation(program_, "aspect"), static_cast<float>(aspect));
        glUniform1f(glGetUniformLocation(program_, "farPlane"),
                    static_cast<float>(distance + 5*radius + std::hypot(camera.target[0], camera.target[1], camera.target[2])));
        glUniform1i(mode_, 0);
        moon_.draw(GL_TRIANGLES, moonVertices_);

        glDepthMask(GL_FALSE);
        glUniform1i(mode_, 1);
        if (input.showOrbits)
        {
            glBindVertexArray(orbits_.vao);
            glMultiDrawArrays(GL_LINE_LOOP, first_.data(), count_.data(), static_cast<GLsizei>(count_.size()));
        }
        if (input.showTransfers) { drawArcs(input.transfers, state ? state->activeLeg : std::nullopt); }
        glDepthMask(GL_TRUE);

        markers_.clear();
        for (std::size_t id = 0; id < scene_.orbits.size(); ++id)
        {
            const Color color = !state || !input.highlightVisits ? coral : state->tomato == id ? currentMarker :
                                input.timeline->visited(id, *state) ? visitedMarker : unvisitedMarker;
            markers_.push_back(vertexAt(positionAt(scene_.orbits[id], time.day - time.start), color));
        }
        if (input.showTransfers && input.transfers.visibility == Visibility::Selected)
        {
            if (const auto *leg = input.transfers.selected())
            {
                markers_.push_back(vertexAt(leg->samples.front().position, {0.94f,0.96f,0.92f,1}));
                markers_.push_back(vertexAt(leg->samples.back().position, leg->exceptional ? exceptionArc : normalArc));
            }
        }
        glUniform1i(mode_, 2);
        tomatoes_.upload(markers_, GL_STREAM_DRAW);
        tomatoes_.draw(GL_POINTS, markers_.size());
        if (state)
        {
            marker_.front() = vertexAt(state->spacecraft.position, currentMarker);
            glUniform1i(mode_, 4);
            glDepthFunc(GL_LEQUAL);
            spacecraft_.upload(marker_, GL_STREAM_DRAW);
            spacecraft_.draw(GL_POINTS, 1);
            glDepthFunc(GL_LESS);
        }

        if (sceneArea) { glDisable(GL_SCISSOR_TEST); }
        if (!input.graphical && width >= 460 && height >= 320) { drawHud(width, height, input, state); }
    }

    double radius = moonRadiusMeters / metersPerUnit;
    std::size_t visibleOrbitCount() const { return count_.size(); }
    std::size_t visibleArcCount(const TransferView &view) const
    {
        if (view.visibility == Visibility::Selected) { return view.selected() ? 1 : 0; }
        if (view.visibility == Visibility::Normal) { return normalCount_.size(); }
        return view.visibility == Visibility::Exceptions ? exceptionCount_.size() : arcCount_.size();
    }

private:
    void drawArcs(const TransferView &view, std::optional<std::size_t> active) const
    {
        if (arcCount_.empty()) { return; }
        glBindVertexArray(arcs_.vao);
        if (view.visibility == Visibility::Selected)
        {
            glDrawArrays(GL_LINE_STRIP, arcFirst_.at(view.index), arcCount_.at(view.index));
        }
        else
        {
            const auto &first = view.visibility == Visibility::Exceptions ? exceptionFirst_ :
                                view.visibility == Visibility::Normal ? normalFirst_ : arcFirst_;
            const auto &count = view.visibility == Visibility::Exceptions ? exceptionCount_ :
                                view.visibility == Visibility::Normal ? normalCount_ : arcCount_;
            if (!count.empty())
            {
                glMultiDrawArrays(GL_LINE_STRIP, first.data(), count.data(), static_cast<GLsizei>(count.size()));
            }
        }
        if (active && view.includes(*active))
        {
            glUniform1i(activeArc_, 1);
            glDrawArrays(GL_LINE_STRIP, arcFirst_[*active], arcCount_[*active]);
            glUniform1i(activeArc_, 0);
        }
    }

    void drawHud(int width, int height, const Input &input, const std::optional<MissionState> &state)
    {
        const auto &time = input.time;
        const auto &view = input.transfers;
        Hud hud(width, height);
        const Color pale{0.84f,0.92f,0.96f,1}, muted{0.55f,0.72f,0.81f,1}, panel{0.025f,0.055f,0.091f,0.96f};
        hud.box(22, 22, 298, 113, panel);
        hud.box(22, 22, 3, 113, {0.34f,0.80f,0.84f,1});
        hud.text(37, 36, 2, "KTTSP / MOON ORBITS", pale);
        hud.text(37, 63, 2, "DAY " + decimal(time.day), pale);
        hud.text(37, 86, 1.5f, std::to_string(scene_.orbits.size()) + " TOMATOES / MJD2000", muted);
        hud.text(37, 110, 1.4f, std::string(time.playing ? "PLAYING" : "PAUSED") + " / " + decimal(time.speed) + " DAYS/S", coral);
        const float bottom = state ? height - 135.0f : height - 68.0f;
        hud.box(22, bottom, 403, state ? 100.0f : 46.0f, panel);
        hud.text(35, bottom + 9, 1.2f, "LEFT DRAG ORBIT   RIGHT DRAG PAN   SCROLL ZOOM", pale);
        hud.text(35, bottom + 27, 1.2f, "R CAMERA   SPACE PLAY/PAUSE   HOME TIME   +/- SPEED", muted);
        if (state)
        {
            hud.text(35, bottom + 45, 1.2f, "1 ALL   2 EXCEPTIONS   3 SELECTED", pale);
            hud.text(35, bottom + 63, 1.2f, "ARROWS SELECT   D DEPARTURE   A ARRIVAL", muted);
            hud.text(35, bottom + 81, 1.2f, "F FOLLOW   G ENTER DAY   DRAG TIMELINE", muted);
            drawStatus(hud, width, height, input, *state, pale, muted, panel);
            const float x = width - 318.0f;
            hud.box(x, 22, 296, 172, panel);
            const char *filter = view.visibility == Visibility::All ? "ALL" :
                                 view.visibility == Visibility::Exceptions ? "EXCEPTIONS" :
                                 view.visibility == Visibility::Normal ? "NORMAL" : "SELECTED";
            hud.text(x+14, 35, 1.5f, std::string(filter) + " / " + std::to_string(visibleArcCount(view)) + " ARCS", pale);
            if (const auto *leg = view.selected())
            {
                const Color color = leg->exceptional ? exceptionArc : normalArc;
                hud.text(x+14, 57, 1.6f, "LEG " + std::to_string(view.index+1) + " / " +
                         (leg->exceptional ? "EXCEPTION" : "NORMAL"), color);
                hud.text(x+14, 80, 1.4f, "FROM " + std::to_string(leg->source) + " TO " + std::to_string(leg->destination), pale);
                hud.text(x+14, 99, 1.4f, "DEPART DAY " + decimal(leg->departureDay), muted);
                hud.text(x+14, 118, 1.4f, "ARRIVE DAY " + decimal(leg->arrivalDay), muted);
                hud.text(x+14, 137, 1.4f, "FLIGHT " + decimal(leg->flightDays) + " DAYS", muted);
                hud.text(x+14, 157, 1.5f, "DELTA-V " + decimal(leg->deltaVMps) + " M/S", color);
            }
            else { hud.text(x+14, 57, 1.5f, "NO TRANSFERS", muted); }
        }
        glDisable(GL_DEPTH_TEST);
        glUniform1i(mode_, 3);
        overlay_.upload(hud.vertices(), GL_STREAM_DRAW);
        overlay_.draw(GL_TRIANGLES, hud.vertices().size());
    }

    void drawStatus(Hud &hud, int width, int height, const Input &input, const MissionState &state,
                    Color pale, Color muted, Color panel) const
    {
        const auto &mission = *scene_.mission;
        const auto name = state.phase == MissionPhase::InFlight ? "IN FLIGHT" :
                          state.phase == MissionPhase::Arrived ? "ARRIVED" :
                          state.phase == MissionPhase::Complete ? "MISSION COMPLETE" : "WAITING";
        hud.box(22, 147, 298, 136, panel);
        hud.text(37, 158, 1.5f, name, pale);
        if (state.activeLeg)
        {
            const auto &leg = mission.transfers[*state.activeLeg];
            hud.text(37, 178, 1.25f, "ACTIVE " + std::to_string(*state.activeLeg + 1) + " / " +
                     std::to_string(leg.source) + " TO " + std::to_string(leg.destination), muted);
        }
        else
        {
            std::string location = "AT TOMATO " + std::to_string(*state.tomato);
            if (state.visited <= mission.transfers.size())
            {
                location += " / NEXT " + std::to_string(mission.transfers[state.visited - 1].destination);
            }
            hud.text(37, 178, 1.25f, location, muted);
        }
        hud.text(37, 199, 1.25f, "VISITED " + std::to_string(state.visited) + " / REMAIN " +
                 std::to_string(scene_.orbits.size() - state.visited), pale);
        hud.text(37, 219, 1.25f, "EXCEPTIONS " + std::to_string(state.exceptionsUsed) + " / " +
                 std::to_string(mission.exceptionBudget) + "   TIME " + decimal(100 * state.fractionComplete) + "%", pale);
        hud.text(37, 239, 1.25f, input.follow ? "CAMERA FOLLOW" : "CAMERA FREE", muted);
        hud.text(37, 260, 1.1f, "VISITED", visitedMarker);
        hud.text(104, 260, 1.1f, "CURRENT", currentMarker);
        hud.text(175, 260, 1.1f, "UNVISITED", unvisitedMarker);

        const float track = static_cast<float>(width - 44);
        const float progress = track * static_cast<float>(state.fractionComplete);
        hud.box(22, height - 21.0f, track, 5, {0.16f,0.26f,0.37f,1});
        if (progress > 0) { hud.box(22, height - 21.0f, progress, 5, visitedMarker); }
        hud.box(20 + progress, height - 25.0f, 4, 13, currentMarker);
        if (input.editingDay)
        {
            hud.box(22, height - 186.0f, 403, 41, panel);
            hud.text(35, height - 178.0f, 1.3f, "DAY: " + input.dayText, pale);
            hud.text(35, height - 158.0f, 1.1f, input.seekError ? "ENTER A VALID DAY" : "ENTER SEEK   ESC CANCEL", muted);
        }
    }

    const Scene &scene_;
    const GLuint program_;
    Mesh moon_, orbits_, arcs_, tomatoes_, spacecraft_, overlay_;
    GLint mode_ = -1, activeArc_ = -1;
    std::size_t moonVertices_ = 0;
    std::vector<GLint> first_;
    std::vector<GLsizei> count_;
    std::vector<GLint> arcFirst_, exceptionFirst_, normalFirst_;
    std::vector<GLsizei> arcCount_, exceptionCount_, normalCount_;
    std::vector<Vertex> markers_;
    std::vector<Vertex> marker_{1};
};

std::vector<unsigned char> readPixels(int width, int height, int y = 0)
{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}

bool containsArcColor(const std::vector<unsigned char> &pixels, bool exceptional)
{
    for (std::size_t i = 0; i < pixels.size(); i += 3)
    {
        const int r = pixels[i], g = pixels[i+1], b = pixels[i+2];
        if (exceptional ? (r > 130 && r > g + 35 && g > b + 20) : (g > 105 && g > r + 40 && g > b + 25))
        {
            return true;
        }
    }
    return false;
}

void capture(const std::filesystem::path &path, int width, int height)
{
    if (std::filesystem::exists(std::filesystem::symlink_status(path)))
    {
        throw std::runtime_error("Capture already exists. Use a fresh path");
    }
    const auto pixels = readPixels(width, height);
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << width << ' ' << height << "\n255\n";
    for (int y = height - 1; y >= 0; --y)
    {
        file.write(reinterpret_cast<const char *>(pixels.data() + static_cast<std::size_t>(y) * width * 3), width * 3);
    }
    file.close();
    require(static_cast<bool>(file), "Could not write screenshot");
}

void verify(GLFWwindow *window, Renderer &renderer, Input &input)
{
    require(renderer.visibleOrbitCount() == 49, "Expected all 49 ESA orbits");
    int width, height;
    glfwGetFramebufferSize(window, &width, &height);
    require(width > 0 && height > 0, "Verification requires a drawable framebuffer");
    const auto renderMiddle = [&]()
    {
        renderer.frame(width, height, input);
        return readPixels(width, height / 2, height / 4);
    };
    auto &time = input.time;
    time.toggle();
    const auto initial = renderMiddle();
    float moonDepth = 1.0f;
    glReadPixels(width / 2, height / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &moonDepth);
    require(moonDepth > 0 && moonDepth < 1, "The Moon did not write depth at the origin");
    time.advance(3);
    require(time.day == time.start && renderMiddle() == initial, "Paused scene changed");
    time.toggle();
    time.changeSpeed(2);
    time.advance(3);
    require(time.day == time.start + 3 * time.speed && renderMiddle() != initial,
            "Playback did not move the rendered tomato markers");
    time.reset();
    require(time.day == time.start && renderMiddle() == initial, "Time reset did not restore positions");
    input.camera.rotate(60, -30);
    require(renderMiddle() != initial, "Orbit-camera rotation did not change the view");
    const auto rotated = renderMiddle();
    input.camera.pan(20, -14, 0.04);
    require(renderMiddle() != rotated, "Pan did not change the view");
    const auto panned = renderMiddle();
    input.camera.scroll(2);
    require(renderMiddle() != panned, "Zoom did not change the view");
    input.camera = {};
    require(renderMiddle() == initial, "Camera reset did not restore the view");
    auto &view = input.transfers;
    if (view.mission && view.selected())
    {
        const auto total = view.mission->transfers.size();
        const auto exceptions = std::count_if(view.mission->transfers.begin(), view.mission->transfers.end(),
                                            [](const auto &leg) { return leg.exceptional; });
        require(renderer.visibleArcCount(view) == total, "All-transfers mode changed the arc count");
        const auto all = renderMiddle();
        view.show(Visibility::Exceptions);
        require(renderer.visibleArcCount(view) == static_cast<std::size_t>(exceptions), "Exception filter failed");
        const auto onlyExceptions = renderMiddle();
        require(exceptions == static_cast<std::ptrdiff_t>(total) || all != onlyExceptions, "Exception filter did not change the view");
        if (exceptions != 0)
        {
            require(view.selected()->exceptional && containsArcColor(onlyExceptions, true) &&
                    !containsArcColor(onlyExceptions, false), "Exception-only frame did not isolate orange arcs");
        }
        view.show(Visibility::Normal);
        require(renderer.visibleArcCount(view) == total - static_cast<std::size_t>(exceptions), "Normal filter failed");
        if (renderer.visibleArcCount(view) != 0)
        {
            const auto onlyNormal = renderMiddle();
            require(!view.selected()->exceptional && containsArcColor(onlyNormal, false) &&
                    !containsArcColor(onlyNormal, true), "Normal-only frame did not isolate green arcs");
        }
        view.show(Visibility::Selected);
        require(renderer.visibleArcCount(view) == 1 && containsArcColor(renderMiddle(), view.selected()->exceptional),
                "Individual transfer is missing its expected color");
        const auto first = view.index;
        view.step(1);
        require(view.index == (first + 1) % total, "Transfer selection did not advance");
        if (const auto normal = std::find_if(view.mission->transfers.begin(), view.mission->transfers.end(),
                                           [](const auto &leg) { return !leg.exceptional; });
            normal != view.mission->transfers.end())
        {
            view.index = static_cast<std::size_t>(normal - view.mission->transfers.begin());
            require(containsArcColor(renderMiddle(), false), "Normal individual transfer was not rendered in green");
        }
        view = {view.mission};
        std::cout << "PASS " << total << " arcs, " << exceptions << " orange exceptions, and individual selection\n";
    }
    if (input.timeline && view.selected())
    {
        const auto &leg = view.mission->transfers.front();
        time.seek(leg.departureDay + leg.flightDays / 2);
        const auto state = input.timeline->stateAt(time.day);
        require(state.activeLeg == 0, "Expected an active first transfer");
        const auto &p = state.spacecraft.position;
        input.follow = true;
        // Approach the marker from outside its lunar radius so the Moon cannot occlude it.
        input.camera.yaw = std::atan2(p[1], p[0]);
        input.camera.pitch = std::atan2(p[2], std::hypot(p[0], p[1]));
        renderer.frame(width, height, input);
        std::array<unsigned char, 4> center{};
        glReadPixels(width / 2, height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center.data());
        require(center[0] > 220 && center[1] > 235 && center[2] > 240, "Follow camera did not center the spacecraft marker");
        time.seek(time.end);
        const auto complete = input.timeline->stateAt(time.day);
        require(complete.phase == MissionPhase::Complete && complete.visited == view.mission->order.size(),
                "Mission did not complete at final arrival");
        renderer.frame(width, height, input);
        time.seek(time.start);
        require(input.timeline->stateAt(time.day).visited == 1, "Reverse seek retained later mission visits");
        input.follow = false;
        input.camera = {};
        std::cout << "PASS spacecraft marker, follow camera, reverse seek and exact mission completion\n";
    }
    glfwSwapBuffers(window);

    const int oldWidth = width, oldHeight = height;
    glfwSetWindowSize(window, 840, 680);
    const double timeout = glfwGetTime() + 3;
    do
    {
        glfwWaitEventsTimeout(0.02);
        glfwGetFramebufferSize(window, &width, &height);
    } while (width * oldHeight == height * oldWidth && glfwGetTime() < timeout);
    require(width > 0 && height > 0 && width * oldHeight != height * oldWidth, "Window resize did not change aspect");
    renderer.frame(width, height, input);
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    require(viewport[2] == width && viewport[3] == height && glGetError() == GL_NO_ERROR, "Resize or OpenGL error");
    glfwSwapBuffers(window);
    glfwSetWindowShouldClose(window, GLFW_TRUE);
    std::cout << "PASS 49 orbit draws, Moon depth, playback/pause/speed/reset, camera orbit/pan/zoom/reset, resize "
              << oldWidth << 'x' << oldHeight << " -> " << width << 'x' << height << ", shutdown\n";
}

struct Options
{
    bool verify = false, verifyInterface = false;
    int frames = 0;
    double day, zoom = 1.0;
    Visibility visibility = Visibility::All;
    std::size_t leg = 1;
    bool follow = false, identifiers = false;
    std::filesystem::path screenshot;
};

template<class T>
T number(std::string_view text)
{
    T value{};
    const char *end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    require(result.ec == std::errc{} && result.ptr == end && std::isfinite(value), "Invalid numerical argument");
    return value;
}

Options options(int argc, char **argv, const Scene &scene)
{
    Options o{};
    o.day = scene.startDay;
    if (argc == 3 && std::string_view(argv[2]) == "--verify") { o.verify = true; return o; }
    if (argc == 3 && std::string_view(argv[2]) == "--verify-interface") { o.verifyInterface = true; return o; }
    for (int i = 2; i < argc; i += 2)
    {
        require(i + 1 < argc, "Missing viewer option value");
        const std::string_view flag = argv[i];
        if (flag == "--day") { o.day = number<double>(argv[i+1]); }
        else if (flag == "--zoom") { o.zoom = number<double>(argv[i+1]); }
        else if (flag == "--capture") { o.screenshot = argv[i+1]; }
        else if (flag == "--benchmark") { o.frames = number<int>(argv[i+1]); }
        else if (flag == "--leg") { o.leg = number<std::size_t>(argv[i+1]); }
        else if (flag == "--follow" && std::string_view(argv[i+1]) == "on") { o.follow = true; }
        else if (flag == "--ids" && std::string_view(argv[i+1]) == "on") { o.identifiers = true; }
        else if (flag == "--transfers")
        {
            const std::string_view filter = argv[i+1];
            if (filter == "all") { o.visibility = Visibility::All; }
            else if (filter == "normal") { o.visibility = Visibility::Normal; }
            else if (filter == "exceptions") { o.visibility = Visibility::Exceptions; }
            else if (filter == "selected") { o.visibility = Visibility::Selected; }
            else { throw std::invalid_argument("Expected --transfers all|normal|exceptions|selected"); }
        }
        else { throw std::runtime_error("Unknown viewer option"); }
    }
    const auto count = scene.mission ? scene.mission->transfers.size() : 0;
    const double end = !scene.mission ? scene.endDay : count ? scene.mission->transfers.back().arrivalDay : scene.startDay;
    require(o.day >= scene.startDay && o.day <= end && o.zoom >= 0.15 && o.zoom <= 12 &&
            o.frames >= 0 && o.frames <= 10000 && (o.frames == 0 || o.screenshot.empty()) &&
            (!o.follow || scene.mission.has_value()), "Invalid day, zoom, follow mode, or benchmark/capture combination");
    require(o.leg > 0 && o.leg <= std::max<std::size_t>(1, count) &&
            (count != 0 || o.visibility == Visibility::All), "Invalid leg or transfer filter for this scene");
    return o;
}

int run(const Scene &scene, const Options &options)
{
    std::optional<MissionTimeline> timeline;
    if (scene.mission) { timeline.emplace(scene); }
    glfwSetErrorCallback([](int, const char *message) { std::cerr << "GLFW - " << message << '\n'; });
    require(glfwInit() != 0, "GLFW initialization failed");
    struct Runtime { ~Runtime() { glfwTerminate(); } } runtime;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHint(GLFW_SAMPLES, 4);
#ifdef KTTSP_HAS_MISSION_INTERFACE
    const bool graphical = !options.verify;
#else
    const bool graphical = false;
#endif
    require(!options.verifyInterface || (graphical && timeline), "Interface verification requires Dear ImGui and a mission scene");
    int windowWidth = graphical ? 1440 : 1200, windowHeight = graphical ? 900 : 800;
    if (graphical && !options.verifyInterface && !options.frames && options.screenshot.empty())
    {
        if (auto *monitor = glfwGetPrimaryMonitor())
        {
            int workWidth = 0, workHeight = 0;
            glfwGetMonitorWorkarea(monitor, nullptr, nullptr, &workWidth, &workHeight);
            if (workWidth > 0) { windowWidth = std::clamp(workWidth - 48, 820, windowWidth); }
            if (workHeight > 0) { windowHeight = std::clamp(workHeight - 64, 560, windowHeight); }
        }
    }
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(windowWidth, windowHeight,
                         scene.mission ? "KTTSP - Mission Viewer" : "KTTSP - Moon and Tomato Orbits",
                         nullptr, nullptr), glfwDestroyWindow);
    require(window != nullptr, "Could not create the OpenGL window");
    glfwMakeContextCurrent(window.get());
    require(gladLoadGL(glfwGetProcAddress) && GLAD_GL_VERSION_3_3, "Could not load OpenGL 3.3");
    glfwSwapInterval(options.frames || options.verify || options.verifyInterface || !options.screenshot.empty() ? 0 : 1);
    std::cout << "OpenGL " << glGetString(GL_VERSION) << " | " << glGetString(GL_VENDOR)
              << " | " << glGetString(GL_RENDERER) << "\nLoaded " << scene.orbits.size() << " tomato orbits\n";

    Renderer renderer(scene);
    const double end = timeline ? timeline->endDay() : scene.endDay;
    Input input{{}, {scene.startDay, end, options.day, 0.025, options.day < end}, renderer.radius,
                {scene.mission ? &*scene.mission : nullptr, Visibility::All, options.leg - 1},
                timeline ? &*timeline : nullptr, options.follow};
    input.camera.zoom = options.zoom;
    input.showIds = options.identifiers;
    if (options.verify) { verify(window.get(), renderer, input); return 0; }
    input.transfers.show(options.visibility);
    bindControls(window.get(), input);
    glfwSetWindowSizeLimits(window.get(), graphical ? 820 : scene.mission ? 660 : 460,
                            graphical ? 560 : scene.mission ? 480 : 320,
                            GLFW_DONT_CARE, GLFW_DONT_CARE);
#ifdef KTTSP_HAS_MISSION_INTERFACE
    MissionInterface gui(window.get(), scene);
    input.graphical = true;
#endif
    const auto draw = [&](int width, int height)
    {
#ifdef KTTSP_HAS_MISSION_INTERFACE
        const auto viewport = gui.beginFrame(input, width, height);
        renderer.frame(width, height, input, viewport);
        gui.render(input);
        return viewport;
#else
        renderer.frame(width, height, input);
        return SceneViewport{0, 0, width, height};
#endif
    };
#ifdef KTTSP_HAS_MISSION_INTERFACE
    if (options.verifyInterface)
    {
        input.time.playing = false;
        const auto frame = [&]
        {
            glfwPollEvents();
            int width, height;
            glfwGetFramebufferSize(window.get(), &width, &height);
            require(width > 0 && height > 0, "Interface test requires a drawable framebuffer");
            const auto viewport = draw(width, height);
            require(viewport.x > 0 && viewport.y > 0 && viewport.width > 0 && viewport.height > 0 &&
                    viewport.x + viewport.width <= width && viewport.y + viewport.height <= height,
                    "Mission interface viewport is outside the framebuffer");
            require(ImGui::GetDrawData()->TotalVtxCount > 500 && glGetError() == GL_NO_ERROR,
                    "Mission interface failed to render");
            glfwSwapBuffers(window.get());
            return viewport;
        };
        frame();
        const auto wide = frame();
        const auto camera = input.camera;
        const auto click = [&](MissionInterface::TestControl control)
        {
            gui.reproduceClick(control, true);
            frame();
            gui.reproduceClick(control, false);
            frame();
        };
        click(MissionInterface::TestControl::Follow);
        require(input.follow && input.sceneDrag == -1 && input.camera.target == camera.target &&
                input.camera.yaw == camera.yaw && input.camera.pitch == camera.pitch, "Follow control did not preserve camera input");
        if (const auto *leg = input.transfers.selected())
        {
            click(MissionInterface::TestControl::Arrival);
            require(input.time.day == leg->arrivalDay && !input.time.playing, "Arrival button did not seek to the exact epoch");
            click(MissionInterface::TestControl::Timeline);
            const auto midpoint = (input.time.start + input.time.end) * 0.5;
            require(std::abs(input.time.day - midpoint) < (input.time.end - input.time.start) * 0.005 &&
                    !input.time.playing, "Mission slider did not seek and pause");
            click(MissionInterface::TestControl::Restart);
            require(input.time.day == input.time.start, "Restart button did not restore the initial epoch");
        }
        input.showIds = true;
        glfwSetWindowSize(window.get(), 980, 720);
        const auto compact = frame();
        require(compact.width < wide.width && compact.height < wide.height, "Compact viewport did not resize");
        std::cout << "ImGui " << ImGui::GetVersion()
                  << " | wide and compact viewports, follow, arrival, slider, restart and identifiers verified\n";
        return 0;
    }
#endif
    if (!options.screenshot.empty())
    {
        input.time.playing = false;
        int width, height;
        glfwGetFramebufferSize(window.get(), &width, &height);
        require(width > 0 && height > 0, "Capture requires a drawable framebuffer");
        if (graphical)
        {
            draw(width, height);
            glfwSwapBuffers(window.get());
            glfwPollEvents();
            glfwGetFramebufferSize(window.get(), &width, &height);
            require(width > 0 && height > 0, "Capture requires a drawable framebuffer");
        }
        draw(width, height);
        capture(options.screenshot, width, height);
        require(glGetError() == GL_NO_ERROR, "OpenGL capture failed");
        glfwSwapBuffers(window.get());
        return 0;
    }

    double last = glfwGetTime();
    std::vector<double> durations;
    const int warmup = options.frames ? 30 : 0;
    int frames = 0;
    while (!glfwWindowShouldClose(window.get()))
    {
        const auto begin = glfwGetTime();
        glfwPollEvents();
        const double elapsed = begin - last;
        last = begin;
        input.time.advance(options.frames ? 1.0 / 60.0 : elapsed);
        int width, height;
        glfwGetFramebufferSize(window.get(), &width, &height);
        if (width <= 0 || height <= 0) { glfwWaitEventsTimeout(0.1); continue; }
        draw(width, height);
        if (options.frames) { glFinish(); }
        glfwSwapBuffers(window.get());
        if (!options.frames) { continue; }
        if (frames++ >= warmup) { durations.push_back(1000 * (glfwGetTime() - begin)); }
        if (durations.size() == static_cast<std::size_t>(options.frames))
        {
            std::sort(durations.begin(), durations.end());
            const double total = std::accumulate(durations.begin(), durations.end(), 0.0);
            std::cout << width << 'x' << height << " | " << durations.size() << " frames | median "
                      << durations[durations.size()/2] << " ms | p95 "
                      << durations[static_cast<std::size_t>(std::ceil(0.95 * durations.size())) - 1] << " ms | "
                      << 1000.0 * durations.size() / total << " FPS\n";
            break;
        }
    }
    return 0;
}
}

int main(int argc, char **argv)
{
    try
    {
        require(argc >= 2, "Usage: kttsp_orbit_viewer SCENE [--verify | --verify-interface | --benchmark FRAMES | --capture FILE.ppm]\n"
                           "       [--day DAY] [--zoom FACTOR] [--transfers all|normal|exceptions|selected] [--leg ONE_BASED]"
                           " [--follow on] [--ids on]");
        const auto scene = readScene(argv[1]);
        return run(scene, options(argc, argv, scene));
    }
    catch (const std::exception &error)
    {
        std::cerr << "Orbit viewer - " << error.what() << '\n';
        return 1;
    }
}
