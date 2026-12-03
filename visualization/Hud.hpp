#pragma once

#include <array>
#include <string_view>
#include <vector>

namespace orbit_view
{
using Color = std::array<float, 4>;
struct Vertex { float x, y, z; Color color; };

class Hud
{
public:
    Hud(int width, int height) : width_(width), height_(height) {}
    void box(float x, float y, float w, float h, Color color);
    void text(float x, float y, float scale, std::string_view text, Color color);
    const std::vector<Vertex> &vertices() const { return vertices_; }

private:
    int width_, height_;
    std::vector<Vertex> vertices_;
};
}
