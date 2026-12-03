#include <glad/gl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
constexpr char vertexSource[] = R"glsl(#version 330 core
layout (location = 0) in vec3 position;
layout (location = 1) in vec3 color;
uniform vec2 orbitAngles;
uniform float distanceToTarget;
uniform float aspect;
out vec3 vertexColor;

mat2 rotation(float angle) {
    return mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
}

void main() {
    vec3 p = position;
    p.xz = rotation(orbitAngles.x) * p.xz;
    p.yz = rotation(orbitAngles.y) * p.yz;
    p.z -= distanceToTarget;
    const float nearPlane = 0.1;
    const float farPlane = 50.0;
    const float focal = 1.0 / tan(radians(45.0) / 2.0);
    gl_Position = vec4(p.x * focal / aspect, p.y * focal,
        (farPlane + nearPlane) / (nearPlane - farPlane) * p.z
        + 2.0 * farPlane * nearPlane / (nearPlane - farPlane), -p.z);
    vertexColor = color;
}
)glsl";

constexpr char fragmentSource[] = R"glsl(#version 330 core
in vec3 vertexColor;
out vec4 pixel;
void main() {
    pixel = vec4(vertexColor, 1.0);
}
)glsl";

// Position and RGB for each cube vertex.
constexpr GLfloat vertices[] = {
    -1, -1, -1, 0.10f, 0.48f, 0.95f,   1, -1, -1, 0.48f, 0.15f, 0.95f,
     1,  1, -1, 0.99f, 0.35f, 0.42f,  -1,  1, -1, 0.80f, 0.22f, 0.56f,
    -1, -1,  1, 0.08f, 0.64f, 0.52f,   1, -1,  1, 0.98f, 0.56f, 0.20f,
     1,  1,  1, 0.97f, 0.84f, 0.29f,  -1,  1,  1, 0.19f, 0.83f, 0.81f,
};
constexpr GLuint indices[] = {
    0, 2, 1, 0, 3, 2,  4, 5, 6, 4, 6, 7,  0, 4, 7, 0, 7, 3,
    1, 2, 6, 1, 6, 5,  3, 7, 6, 3, 6, 2,  0, 1, 5, 0, 5, 4,
};

struct GlfwRuntime
{
    GlfwRuntime()
    {
        glfwSetErrorCallback([](int code, const char *message)
        {
            std::cerr << "GLFW " << code << " - " << message << '\n';
        });
        if (!glfwInit()) { throw std::runtime_error("GLFW initialization failed"); }
    }
    ~GlfwRuntime() { glfwTerminate(); }
};

class Shader
{
public:
    Shader(GLenum type, const char *source) : id_(glCreateShader(type))
    {
        if (!id_) { throw std::runtime_error("Could not create shader"); }
        glShaderSource(id_, 1, &source, nullptr);
        glCompileShader(id_);
        GLint ok = 0;
        glGetShaderiv(id_, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            std::array<char, 2048> log{};
            glGetShaderInfoLog(id_, static_cast<GLsizei>(log.size()), nullptr, log.data());
            glDeleteShader(id_);
            throw std::runtime_error(std::string("Shader compilation failed - ") + log.data());
        }
    }
    ~Shader() { glDeleteShader(id_); }
    GLuint id() const { return id_; }

private:
    const GLuint id_;
};

GLuint linkProgram()
{
    const Shader vertex(GL_VERTEX_SHADER, vertexSource);
    const Shader fragment(GL_FRAGMENT_SHADER, fragmentSource);
    const GLuint program = glCreateProgram();
    if (!program) { throw std::runtime_error("Could not create shader program"); }
    glAttachShader(program, vertex.id());
    glAttachShader(program, fragment.id());
    glLinkProgram(program);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        std::array<char, 2048> log{};
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        glDeleteProgram(program);
        throw std::runtime_error(std::string("Shader linking failed - ") + log.data());
    }
    glDetachShader(program, vertex.id());
    glDetachShader(program, fragment.id());
    return program;
}

struct Camera
{
    float yaw = 0.65f, pitch = 0.35f, distance = 5.5f;

    void move(float yawDelta, float pitchDelta, float distanceDelta)
    {
        yaw = std::remainder(yaw + yawDelta, 6.2831853f);
        pitch = std::clamp(pitch + pitchDelta, -1.5f, 1.5f);
        distance = std::clamp(distance + distanceDelta, 3.5f, 16.0f);
    }
};

class Cube
{
public:
    Cube() : program_(linkProgram())
    {
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vertices_);
        glGenBuffers(1, &indices_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vertices_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
        constexpr GLsizei stride = 6 * sizeof(GLfloat);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void *>(3 * sizeof(GLfloat)));
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        angles_ = glGetUniformLocation(program_, "orbitAngles");
        distance_ = glGetUniformLocation(program_, "distanceToTarget");
        aspect_ = glGetUniformLocation(program_, "aspect");
        glEnable(GL_DEPTH_TEST);
        glClearColor(0.035f, 0.055f, 0.095f, 1.0f);
    }

    ~Cube()
    {
        glDeleteVertexArrays(1, &vao_);
        glDeleteBuffers(1, &indices_);
        glDeleteBuffers(1, &vertices_);
        glDeleteProgram(program_);
    }

    void draw(int width, int height, const Camera &camera) const
    {
        glViewport(0, 0, width, height);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(program_);
        glUniform2f(angles_, camera.yaw, camera.pitch);
        glUniform1f(distance_, camera.distance);
        glUniform1f(aspect_, static_cast<float>(width) / height);
        glBindVertexArray(vao_);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sizeof(indices) / sizeof(indices[0])), GL_UNSIGNED_INT, nullptr);
    }

private:
    const GLuint program_;
    GLuint vao_ = 0, vertices_ = 0, indices_ = 0;
    GLint angles_ = -1, distance_ = -1, aspect_ = -1;
};

void require(bool condition, const char *message)
{
    if (!condition) { throw std::runtime_error(message); }
}

std::array<unsigned char, 4> colorAt(int x, int y)
{
    std::array<unsigned char, 4> result{};
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, result.data());
    return result;
}

void verifyFrame(GLFWwindow *window, const Cube &cube)
{
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    require(width > 0 && height > 0, "Verification needs a visible framebuffer");
    const int oldWidth = width, oldHeight = height;
    Camera camera;
    cube.draw(width, height, camera);
    const auto center = colorAt(width / 2, height / 2);
    const auto corner = colorAt(0, 0);
    GLfloat centerDepth = 1.0f, cornerDepth = 0.0f;
    glReadPixels(width / 2, height / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &centerDepth);
    glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &cornerDepth);
    require(center != corner && glIsEnabled(GL_DEPTH_TEST) && centerDepth > 0 && centerDepth < cornerDepth &&
            cornerDepth == 1.0f, "Cube color or depth readback failed");
    glfwSwapBuffers(window);

    camera.move(0.6f, -0.25f, 0.8f);
    cube.draw(width, height, camera);
    require(center != colorAt(width / 2, height / 2), "Camera movement did not change the rendered cube");
    glfwSwapBuffers(window);

    glfwSetWindowSize(window, 640, 400);
    const double deadline = glfwGetTime() + 3.0;
    do
    {
        glfwWaitEventsTimeout(0.02);
        glfwGetFramebufferSize(window, &width, &height);
    } while (width == oldWidth && height == oldHeight && glfwGetTime() < deadline);
    require(width > 0 && height > 0 && width * oldHeight != height * oldWidth,
            "Framebuffer did not change aspect ratio");
    cube.draw(width, height, camera);
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    require(viewport[2] == width && viewport[3] == height &&
            colorAt(width / 2, height / 2) != colorAt(0, 0), "Resized frame did not render");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error");
    glfwSwapBuffers(window);
    glfwSetWindowShouldClose(window, GLFW_TRUE);
    std::cout << "PASS shaders, cube color/depth readback, camera movement, and resize "
              << oldWidth << 'x' << oldHeight << " -> " << width << 'x' << height << '\n';
}

int run(bool verify)
{
    const GlfwRuntime runtime;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    const std::unique_ptr<GLFWwindow, decltype(&glfwDestroyWindow)> window(
        glfwCreateWindow(800, 600, "KTTSP OpenGL smoke test", nullptr, nullptr), glfwDestroyWindow);
    require(window != nullptr, "Could not create an OpenGL 3.3 core window");
    glfwMakeContextCurrent(window.get());
    require(gladLoadGL(glfwGetProcAddress) && GLAD_GL_VERSION_3_3, "Could not load OpenGL 3.3 core");
    glfwSwapInterval(verify ? 0 : 1);

    std::cout << "GLFW " << glfwGetVersionString() << '\n'
              << "OpenGL " << glGetString(GL_VERSION) << '\n'
              << "GLSL " << glGetString(GL_SHADING_LANGUAGE_VERSION) << '\n'
              << "Vendor " << glGetString(GL_VENDOR) << '\n'
              << "Renderer " << glGetString(GL_RENDERER) << '\n';
    GLint profile = 0;
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
    require(profile & GL_CONTEXT_CORE_PROFILE_BIT, "Driver returned a non-core context");

    const Cube cube;
    if (verify)
    {
        verifyFrame(window.get(), cube);
        return 0;
    }
    std::cout << "Arrows orbit, W/S zoom, Esc closes the window.\n";
    Camera camera;
    double previous = glfwGetTime();
    const auto pressed = [&](int key) { return glfwGetKey(window.get(), key) == GLFW_PRESS; };
    while (!glfwWindowShouldClose(window.get()))
    {
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = static_cast<float>(std::min(now - previous, 0.1));
        previous = now;
        if (pressed(GLFW_KEY_ESCAPE)) { glfwSetWindowShouldClose(window.get(), GLFW_TRUE); }
        camera.move(1.5f * dt * (pressed(GLFW_KEY_RIGHT) - pressed(GLFW_KEY_LEFT)),
                    1.5f * dt * (pressed(GLFW_KEY_UP) - pressed(GLFW_KEY_DOWN)),
                    3.0f * dt * (pressed(GLFW_KEY_S) - pressed(GLFW_KEY_W)));
        int width = 0, height = 0;
        glfwGetFramebufferSize(window.get(), &width, &height);
        if (width == 0 || height == 0)
        {
            glfwWaitEventsTimeout(0.1);
            continue;
        }
        cube.draw(width, height, camera);
        glfwSwapBuffers(window.get());
    }
    return 0;
}
}

int main(int argc, char **argv)
{
    const bool verify = argc == 2 && std::string_view(argv[1]) == "--verify";
    if (argc != 1 && !verify)
    {
        std::cerr << "Usage: kttsp_visualization_smoke [--verify]\n";
        return 1;
    }
    try { return run(verify); }
    catch (const std::exception &error)
    {
        std::cerr << "OpenGL smoke test - " << error.what() << '\n';
        return 1;
    }
}
