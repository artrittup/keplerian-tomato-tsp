#include "Hud.hpp"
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
constexpr double pi = 3.14159265358979323846;
constexpr Color coral{0.99f, 0.45f, 0.32f, 1};
constexpr Color normalArc{0.23f, 0.90f, 0.54f, 0.88f};
constexpr Color exceptionArc{1.0f, 0.54f, 0.22f, 1.0f};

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
        gl_PointSize = 10.0;
    }
}
)glsl";

constexpr char fragmentShader[] = R"glsl(#version 330 core
uniform int mode;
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
    } else if (mode == 2) {
        float r = length(gl_PointCoord - 0.5) * 2.0;
        if (r >= 1.0) discard;
        pixel.rgb = mix(tint.rgb, vec3(1.0, 0.85, 0.63), 0.60 * (1.0-r));
        pixel.a *= 1.0 - smoothstep(0.66, 1.0, r);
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

struct Playback
{
    double start, end, day;
    double speed = 0.025; // Simulated days per real second.
    bool playing = true;

    void reset() { day = start; }
    void toggle() { playing = !playing; }
    void changeSpeed(double factor) { speed = std::clamp(speed * factor, 0.001, 8.0); }
    void advance(double seconds)
    {
        if (!playing) { return; }
        day += seconds * speed;
        if (day >= end)
        {
            day = end;
            playing = false;
        }
    }
};

enum class Visibility { All, Exceptions, Selected };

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

    void step(int direction)
    {
        if (!selected()) { return; }
        const auto count = mission->transfers.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            index = (index + (direction > 0 ? 1 : count - 1)) % count;
            if (visibility != Visibility::Exceptions || selected()->exceptional) { return; }
        }
    }

    void show(Visibility next)
    {
        visibility = next;
        if (next == Visibility::Exceptions && selected() && !selected()->exceptional) { step(1); }
    }
};

struct Input
{
    Camera camera;
    Playback time;
    double radius;
    TransferView transfers;
    double mouseX = 0, mouseY = 0;
};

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
        if (glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) { i.camera.rotate(dx, dy); }
        if (glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS)
        {
            int width, height;
            glfwGetWindowSize(w, &width, &height);
            if (width > 0 && height > 0)
            {
                const auto distance = i.camera.distance(i.radius, static_cast<double>(width) / height);
                i.camera.pan(dx, dy, 2 * distance * std::tan(pi / 9.0) / height);
            }
        }
    });
    glfwSetScrollCallback(window, [](GLFWwindow *w, double, double y)
    {
        static_cast<Input *>(glfwGetWindowUserPointer(w))->camera.scroll(y);
    });
    glfwSetKeyCallback(window, [](GLFWwindow *w, int key, int, int action, int)
    {
        if (action != GLFW_PRESS) { return; }
        auto &i = *static_cast<Input *>(glfwGetWindowUserPointer(w));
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
        case GLFW_KEY_LEFT: i.transfers.step(-1); break;
        case GLFW_KEY_RIGHT: i.transfers.step(1); break;
        case GLFW_KEY_D:
        case GLFW_KEY_A:
            if (const auto *leg = i.transfers.selected())
            {
                i.time.day = key == GLFW_KEY_D ? leg->departureDay : leg->arrivalDay;
                i.time.playing = false;
            }
            break;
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
        glEnable(GL_PROGRAM_POINT_SIZE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0.026f, 0.046f, 0.079f, 1);
    }
    ~Renderer() { glDeleteProgram(program_); }

    void frame(int width, int height, const Input &input)
    {
        const auto &camera = input.camera;
        const auto &time = input.time;
        glViewport(0, 0, width, height);
        glEnable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const double aspect = static_cast<double>(width) / height;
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
        glBindVertexArray(orbits_.vao);
        glMultiDrawArrays(GL_LINE_LOOP, first_.data(), count_.data(), static_cast<GLsizei>(count_.size()));
        drawArcs(input.transfers);
        glDepthMask(GL_TRUE);

        markers_.clear();
        for (const auto &orbit : scene_.orbits)
        {
            markers_.push_back(vertexAt(positionAt(orbit, time.day - time.start),
                                        scene_.mission ? Color{0.55f,0.69f,0.83f,0.60f} : coral));
        }
        if (input.transfers.visibility == Visibility::Selected)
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

        if (width >= 460 && height >= 320) { drawHud(width, height, input); }
    }

    double radius = moonRadiusMeters / metersPerUnit;
    std::size_t visibleOrbitCount() const { return count_.size(); }
    std::size_t visibleArcCount(const TransferView &view) const
    {
        if (view.visibility == Visibility::Selected) { return view.selected() ? 1 : 0; }
        return view.visibility == Visibility::Exceptions ? exceptionCount_.size() : arcCount_.size();
    }

private:
    void drawArcs(const TransferView &view) const
    {
        if (arcCount_.empty()) { return; }
        glBindVertexArray(arcs_.vao);
        if (view.visibility == Visibility::Selected)
        {
            glDrawArrays(GL_LINE_STRIP, arcFirst_.at(view.index), arcCount_.at(view.index));
        }
        else
        {
            const auto &first = view.visibility == Visibility::Exceptions ? exceptionFirst_ : arcFirst_;
            const auto &count = view.visibility == Visibility::Exceptions ? exceptionCount_ : arcCount_;
            if (!count.empty())
            {
                glMultiDrawArrays(GL_LINE_STRIP, first.data(), count.data(), static_cast<GLsizei>(count.size()));
            }
        }
    }

    void drawHud(int width, int height, const Input &input)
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
        const float bottom = scene_.mission ? height - 102.0f : height - 68.0f;
        hud.box(22, bottom, 403, scene_.mission ? 80.0f : 46.0f, panel);
        hud.text(35, bottom + 9, 1.2f, "LEFT DRAG ORBIT   RIGHT DRAG PAN   SCROLL ZOOM", pale);
        hud.text(35, bottom + 27, 1.2f, "R CAMERA   SPACE PLAY/PAUSE   HOME TIME   +/- SPEED", muted);
        if (scene_.mission)
        {
            hud.text(35, bottom + 45, 1.2f, "1 ALL   2 EXCEPTIONS   3 SELECTED", pale);
            hud.text(35, bottom + 63, 1.2f, "ARROWS SELECT   D DEPARTURE   A ARRIVAL", muted);
            const float x = width - 318.0f;
            hud.box(x, 22, 296, 172, panel);
            const char *filter = view.visibility == Visibility::All ? "ALL" :
                                 view.visibility == Visibility::Exceptions ? "EXCEPTIONS" : "SELECTED";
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

    const Scene &scene_;
    const GLuint program_;
    Mesh moon_, orbits_, arcs_, tomatoes_, overlay_;
    GLint mode_ = -1;
    std::size_t moonVertices_ = 0;
    std::vector<GLint> first_;
    std::vector<GLsizei> count_;
    std::vector<GLint> arcFirst_, exceptionFirst_;
    std::vector<GLsizei> arcCount_, exceptionCount_;
    std::vector<Vertex> markers_;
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
    bool verify = false;
    int frames = 0;
    double day, zoom = 1.0;
    Visibility visibility = Visibility::All;
    std::size_t leg = 1;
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
    for (int i = 2; i < argc; i += 2)
    {
        require(i + 1 < argc, "Missing viewer option value");
        const std::string_view flag = argv[i];
        if (flag == "--day") { o.day = number<double>(argv[i+1]); }
        else if (flag == "--zoom") { o.zoom = number<double>(argv[i+1]); }
        else if (flag == "--capture") { o.screenshot = argv[i+1]; }
        else if (flag == "--benchmark") { o.frames = number<int>(argv[i+1]); }
        else if (flag == "--leg") { o.leg = number<std::size_t>(argv[i+1]); }
        else if (flag == "--transfers")
        {
            const std::string_view filter = argv[i+1];
            if (filter == "all") { o.visibility = Visibility::All; }
            else if (filter == "exceptions") { o.visibility = Visibility::Exceptions; }
            else if (filter == "selected") { o.visibility = Visibility::Selected; }
            else { throw std::invalid_argument("Expected --transfers all|exceptions|selected"); }
        }
        else { throw std::runtime_error("Unknown viewer option"); }
    }
    require(o.day >= scene.startDay && o.day <= scene.endDay && o.zoom >= 0.15 && o.zoom <= 12 &&
            o.frames >= 0 && o.frames <= 10000 && (o.frames == 0 || o.screenshot.empty()),
            "Invalid day, zoom, or benchmark/capture combination");
    const auto count = scene.mission ? scene.mission->transfers.size() : 0;
    require(o.leg > 0 && o.leg <= std::max<std::size_t>(1, count) &&
            (count != 0 || o.visibility == Visibility::All), "Invalid leg or transfer filter for this scene");
    return o;
}

int run(const Scene &scene, const Options &options)
{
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
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(1200, 800, scene.mission ? "KTTSP - Mission Transfers" : "KTTSP - Moon and Tomato Orbits",
                         nullptr, nullptr), glfwDestroyWindow);
    require(window != nullptr, "Could not create the OpenGL window");
    glfwMakeContextCurrent(window.get());
    require(gladLoadGL(glfwGetProcAddress) && GLAD_GL_VERSION_3_3, "Could not load OpenGL 3.3");
    glfwSwapInterval(options.frames || options.verify || !options.screenshot.empty() ? 0 : 1);
    std::cout << "OpenGL " << glGetString(GL_VERSION) << " | " << glGetString(GL_VENDOR)
              << " | " << glGetString(GL_RENDERER) << "\nLoaded " << scene.orbits.size() << " tomato orbits\n";

    Renderer renderer(scene);
    Input input{{}, {scene.startDay, scene.endDay, options.day}, renderer.radius,
                {scene.mission ? &*scene.mission : nullptr, Visibility::All, options.leg - 1}};
    input.camera.zoom = options.zoom;
    if (options.verify) { verify(window.get(), renderer, input); return 0; }
    input.transfers.show(options.visibility);
    bindControls(window.get(), input);
    glfwSetWindowSizeLimits(window.get(), scene.mission ? 660 : 460, scene.mission ? 420 : 320,
                            GLFW_DONT_CARE, GLFW_DONT_CARE);
    if (!options.screenshot.empty())
    {
        input.time.playing = false;
        int width, height;
        glfwGetFramebufferSize(window.get(), &width, &height);
        require(width > 0 && height > 0, "Capture requires a drawable framebuffer");
        renderer.frame(width, height, input);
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
        renderer.frame(width, height, input);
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
        require(argc >= 2, "Usage: kttsp_orbit_viewer SCENE [--verify | --benchmark FRAMES | --capture FILE.ppm]\n"
                           "       [--day DAY] [--zoom FACTOR] [--transfers all|exceptions|selected] [--leg ONE_BASED]");
        const auto scene = readScene(argv[1]);
        return run(scene, options(argc, argv, scene));
    }
    catch (const std::exception &error)
    {
        std::cerr << "Orbit viewer - " << error.what() << '\n';
        return 1;
    }
}
