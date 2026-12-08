// draw.h - SDL_Renderer helpers: anti-aliased-looking shapes and bitmap text.
#pragma once
#include <SDL.h>

#include <string>

namespace gsg {

struct Color {
    uint8_t r, g, b, a;
};
inline Color rgba(uint32_t hex, uint8_t a = 255)
{
    return {(uint8_t)(hex >> 16), (uint8_t)(hex >> 8), (uint8_t)hex, a};
}
inline Color mix(Color a, Color b, float t)
{
    auto l = [t](uint8_t x, uint8_t y) { return (uint8_t)(x + (y - x) * t); };
    return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), l(a.a, b.a)};
}

class Draw {
public:
    explicit Draw(SDL_Renderer *r);
    ~Draw();
    SDL_Renderer *renderer() const { return r_; }

    void rect(float x, float y, float w, float h, Color c);
    void rect_v(float x, float y, float w, float h, Color top, Color bottom);   // vertical gradient
    void round_rect(float x, float y, float w, float h, float rad, Color top, Color bottom);
    void round_frame(float x, float y, float w, float h, float rad, float thick, Color c);
    void disc(float cx, float cy, float r, Color center, Color edge);
    void ring(float cx, float cy, float r0, float r1, Color inner, Color outer);
    void glow(float cx, float cy, float r, Color c);   // additive radial
    void line(float x0, float y0, float x1, float y1, float thick, Color c);
    void triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c);

    // 8x8 font, scale is pixel multiplier. Returns width drawn.
    float text(float x, float y, float scale, Color c, const std::string &s);
    float text_center(float cx, float y, float scale, Color c, const std::string &s);
    static float text_width(const std::string &s, float scale) { return (float)s.size() * 8.f * scale; }

private:
    SDL_Renderer *r_;
    SDL_Texture *font_ = nullptr;
};

}  // namespace gsg
