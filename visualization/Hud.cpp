#include "Hud.hpp"

#include <cstdint>

namespace orbit_view
{
namespace
{
// Five columns by seven rows, with one bit per illuminated pixel.
constexpr std::string_view characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-+/:%";
constexpr std::uint8_t glyphs[][7] = {
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31}, {14,17,19,21,25,17,14},
    {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30}, {14,16,16,30,17,17,14},
    {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14},
    {0,0,0,0,0,12,12}, {0,0,0,31,0,0,0}, {0,4,4,31,4,4,0},
    {1,1,2,4,8,16,16}, {0,12,12,0,12,12,0}, {25,26,2,4,8,11,19}
};
static_assert(characters.size() == sizeof(glyphs) / sizeof(glyphs[0]));
}

void Hud::box(float x, float y, float w, float h, Color color)
{
    const auto v = [&](float a, float b) { return Vertex{2 * a / width_ - 1, 1 - 2 * b / height_, 0, color}; };
    const auto a = v(x, y), b = v(x + w, y), c = v(x + w, y + h), d = v(x, y + h);
    vertices_.insert(vertices_.end(), {a, b, c, a, c, d});
}

void Hud::text(float x, float y, float scale, std::string_view text, Color color)
{
    for (char c : text)
    {
        const auto index = characters.find(c);
        if (index != std::string_view::npos)
        {
            for (int row = 0; row < 7; ++row)
            {
                for (int col = 0; col < 5; ++col)
                {
                    if (glyphs[index][row] & (16 >> col))
                    {
                        box(x + col * scale, y + row * scale, scale, scale, color);
                    }
                }
            }
        }
        x += 6 * scale;
    }
}
}
