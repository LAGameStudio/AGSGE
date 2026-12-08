#include "draw.h"

#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <vector>

#include "gsg/gsg.h"
extern "C" {
#include "gsg/font8x8.inc"
}

namespace gsg {

static SDL_Vertex vtx(float x, float y, Color c)
{
    SDL_Vertex v;
    v.position = {x, y};
    v.color = {c.r, c.g, c.b, c.a};
    v.tex_coord = {0, 0};
    return v;
}

Draw::Draw(SDL_Renderer *r) : r_(r)
{
    // 128 glyphs in a 16x8 grid of 8x8 cells, white on transparent.
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, 128, 64, 32, SDL_PIXELFORMAT_ARGB8888);
    uint32_t *px = (uint32_t *)s->pixels;
    int stride = s->pitch / 4;
    for (int ch = 0; ch < 128; ch++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                bool on = gsg_font8x8[ch][y] & (1u << x);
                px[(ch / 16 * 8 + y) * stride + (ch % 16) * 8 + x] = on ? 0xFFFFFFFFu : 0x00FFFFFFu;
            }
    font_ = SDL_CreateTextureFromSurface(r_, s);
    SDL_SetTextureBlendMode(font_, SDL_BLENDMODE_BLEND);
    SDL_FreeSurface(s);
}

Draw::~Draw()
{
    if (font_) SDL_DestroyTexture(font_);
}

void Draw::rect(float x, float y, float w, float h, Color c)
{
    rect_v(x, y, w, h, c, c);
}

void Draw::rect_v(float x, float y, float w, float h, Color top, Color bottom)
{
    SDL_Vertex v[4] = {vtx(x, y, top), vtx(x + w, y, top), vtx(x + w, y + h, bottom), vtx(x, y + h, bottom)};
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v, 4, idx, 6);
}

void Draw::round_rect(float x, float y, float w, float h, float rad, Color top, Color bottom)
{
    rad = std::fmin(rad, std::fmin(w, h) * 0.5f);
    const int seg = 10;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    auto col_at = [&](float py) { return mix(top, bottom, h > 0 ? (py - y) / h : 0.f); };
    v.push_back(vtx(cx, cy, col_at(cy)));
    const float corners[4][3] = {{x + w - rad, y + rad, -90}, {x + w - rad, y + h - rad, 0},
                                 {x + rad, y + h - rad, 90}, {x + rad, y + rad, 180}};
    for (auto &c : corners)
        for (int i = 0; i <= seg; i++) {
            float a = (c[2] + 90.f * i / seg) * (float)M_PI / 180.f;
            float px = c[0] + std::cos(a) * rad, py = c[1] + std::sin(a) * rad;
            v.push_back(vtx(px, py, col_at(py)));
        }
    int n = (int)v.size() - 1;
    for (int i = 0; i < n; i++) {
        idx.push_back(0);
        idx.push_back(1 + i);
        idx.push_back(1 + (i + 1) % n);
    }
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Draw::round_frame(float x, float y, float w, float h, float rad, float t, Color c)
{
    rad = std::fmin(rad, std::fmin(w, h) * 0.5f);
    const int seg = 10;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    const float corners[4][3] = {{x + w - rad, y + rad, -90}, {x + w - rad, y + h - rad, 0},
                                 {x + rad, y + h - rad, 90}, {x + rad, y + rad, 180}};
    for (auto &cr : corners)
        for (int i = 0; i <= seg; i++) {
            float a = (cr[2] + 90.f * i / seg) * (float)M_PI / 180.f;
            float ca = std::cos(a), sa = std::sin(a);
            v.push_back(vtx(cr[0] + ca * rad, cr[1] + sa * rad, c));
            v.push_back(vtx(cr[0] + ca * (rad - t), cr[1] + sa * (rad - t), c));
        }
    int n = (int)v.size() / 2;
    for (int i = 0; i < n; i++) {
        int a0 = i * 2, a1 = i * 2 + 1, b0 = ((i + 1) % n) * 2, b1 = b0 + 1;
        int t6[6] = {a0, b0, a1, a1, b0, b1};
        idx.insert(idx.end(), t6, t6 + 6);
    }
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Draw::disc(float cx, float cy, float r, Color center, Color edge)
{
    ring(cx, cy, 0.f, r, center, edge);
}

void Draw::ring(float cx, float cy, float r0, float r1, Color inner, Color outer)
{
    int seg = (int)std::fmax(24.f, r1 * 0.8f);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    for (int i = 0; i <= seg; i++) {
        float a = 2.f * (float)M_PI * i / seg;
        float ca = std::cos(a), sa = std::sin(a);
        v.push_back(vtx(cx + ca * r0, cy + sa * r0, inner));
        v.push_back(vtx(cx + ca * r1, cy + sa * r1, outer));
    }
    for (int i = 0; i < seg; i++) {
        int a0 = i * 2, a1 = a0 + 1, b0 = a0 + 2, b1 = a0 + 3;
        int t6[6] = {a0, b0, a1, a1, b0, b1};
        idx.insert(idx.end(), t6, t6 + 6);
    }
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Draw::glow(float cx, float cy, float r, Color c)
{
    // Additive blending via a temporary blend mode on geometry.
    int seg = 48;
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    Color clear = {c.r, c.g, c.b, 0};
    v.push_back(vtx(cx, cy, c));
    for (int i = 0; i <= seg; i++) {
        float a = 2.f * (float)M_PI * i / seg;
        v.push_back(vtx(cx + std::cos(a) * r, cy + std::sin(a) * r, clear));
    }
    for (int i = 0; i < seg; i++) {
        idx.push_back(0);
        idx.push_back(1 + i);
        idx.push_back(2 + i);
    }
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_ADD);
    SDL_RenderGeometry(r_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Draw::line(float x0, float y0, float x1, float y1, float t, Color c)
{
    float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * t * 0.5f, ny = dx / len * t * 0.5f;
    SDL_Vertex v[4] = {vtx(x0 + nx, y0 + ny, c), vtx(x1 + nx, y1 + ny, c), vtx(x1 - nx, y1 - ny, c),
                       vtx(x0 - nx, y0 - ny, c)};
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v, 4, idx, 6);
}

void Draw::triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c)
{
    SDL_Vertex v[3] = {vtx(x0, y0, c), vtx(x1, y1, c), vtx(x2, y2, c)};
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r_, nullptr, v, 3, nullptr, 0);
}

float Draw::text(float x, float y, float scale, Color c, const std::string &s)
{
    SDL_SetTextureColorMod(font_, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(font_, c.a);
    float x0 = x;
    for (unsigned char ch : s) {
        if (ch == '\n') { x = x0; y += 10 * scale; continue; }
        if (ch > 127) ch = '?';
        SDL_Rect src = {(ch % 16) * 8, (ch / 16) * 8, 8, 8};
        SDL_FRect dst = {x, y, 8 * scale, 8 * scale};
        if (ch != ' ') SDL_RenderCopyF(r_, font_, &src, &dst);
        x += 8 * scale;
    }
    return x - x0;
}

float Draw::text_center(float cx, float y, float scale, Color c, const std::string &s)
{
    return text(cx - text_width(s, scale) * 0.5f, y, scale, c, s);
}

}  // namespace gsg
