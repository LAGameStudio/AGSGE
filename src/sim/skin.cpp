#include "skin.h"

#include <cmath>
#include <cstdio>

namespace gsg {

namespace {

constexpr float kPi = 3.14159265358979f;

struct Pill {
    uint32_t bit;
    float x, y, w, h;
    const char *label;
    int led;
};

// Shoulders sit on top edge; system buttons below screen.
const Pill kPills[] = {
    {GSG_BTN_L2, 70, 12, 130, 44, "L2", GSG_LED_SHOULDERS},
    {GSG_BTN_L1, 210, 12, 130, 44, "L1", GSG_LED_SHOULDERS},
    {GSG_BTN_R1, 1300, 12, 130, 44, "R1", GSG_LED_SHOULDERS},
    {GSG_BTN_R2, 1440, 12, 130, 44, "R2", GSG_LED_SHOULDERS},
    {GSG_BTN_SELECT, 510, 738, 110, 34, "SELECT", GSG_LED_START_SELECT},
    {GSG_BTN_START, 680, 738, 110, 34, "START", GSG_LED_START_SELECT},
    {GSG_BTN_HOME, 850, 738, 110, 34, "HOME", -1},
    {GSG_BTN_COIN, 1020, 738, 110, 34, "COIN", GSG_LED_COIN},
};

struct Face {
    uint32_t bit;
    float dx, dy;
    const char *label;
    uint32_t color;
};
constexpr float kFaceX = 1486.f, kFaceY = 215.f, kFaceOff = 54.f, kFaceR = 30.f;
const Face kFace[] = {
    {GSG_BTN_X, 0, -1, "X", 0x4F8DFF},
    {GSG_BTN_A, 1, 0, "A", 0xFF4F5E},
    {GSG_BTN_B, 0, 1, "B", 0xFFC23F},
    {GSG_BTN_Y, -1, 0, "Y", 0x3FD68A},
};

constexpr float kPadX = 154.f, kPadY = 430.f, kArm = 46.f, kLen = 62.f;

constexpr float kKeyX0 = 1380.f, kKeyY0 = 424.f, kKeyW = 64.f, kKeyH = 52.f, kKeyGap = 10.f;
// Phone order: 1 2 3 / 4 5 6 / 7 8 9 / * 0 #
const int kKeyGrid[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
const char *kKeyLabel[12] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "#"};

float led_level(const SkinState &s, int led)
{
    if (!s.leds || led < 0 || led >= GSG_LED_COUNT) return 0.f;
    return s.leds[led] / 255.f;
}

const Color kGlow = rgba(0x38D6FF);

}  // namespace

void Skin::draw(Draw &d, const SkinState &s, float ox, float oy) const
{
    // Shoulder tabs behind body
    for (const Pill &p : kPills) {
        if (p.y > 100) continue;
        bool on = s.held & p.bit;
        float lv = led_level(s, p.led);
        if (lv > 0) d.glow(ox + p.x + p.w / 2, oy + p.y + 16, 90, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(90 * lv)});
        Color top = on ? rgba(0x6A7080) : rgba(0x3A3E48), bot = on ? rgba(0x4A505E) : rgba(0x24272E);
        d.round_rect(ox + p.x, oy + p.y + (on ? 6 : 0), p.w, p.h + 20, 14, top, bot);
        d.text_center(ox + p.x + p.w / 2, oy + p.y + 12 + (on ? 6 : 0), 2, rgba(0xC8CCD8), p.label);
    }

    // Body
    d.round_rect(ox + 20, oy + 40, 1600, 760, 92, rgba(0x2C2F36), rgba(0x15161A));
    d.round_frame(ox + 20, oy + 40, 1600, 760, 92, 3, rgba(0x4A4E58, 160));
    d.round_frame(ox + 26, oy + 46, 1588, 748, 86, 2, rgba(0x000000, 90));
    // Woodgrain-free accent stripe along bottom
    d.rect_v(ox + 300, oy + 790, 1040, 4, rgba(0xE0632A, 200), rgba(0xE0632A, 0));

    // Screen bezel
    d.round_rect(ox + SCREEN_X - 22, oy + SCREEN_Y - 22, GSG_SCREEN_W + 44, GSG_SCREEN_H + 44, 26, rgba(0x08090B),
                 rgba(0x101114));
    d.round_frame(ox + SCREEN_X - 22, oy + SCREEN_Y - 22, GSG_SCREEN_W + 44, GSG_SCREEN_H + 44, 26, 2,
                  rgba(0x3A3D45));
    d.text(ox + SCREEN_X - 10, oy + SCREEN_Y + GSG_SCREEN_H + 6, 1, rgba(0x6B7080), "1024 x 600");
    d.text(ox + SCREEN_X + GSG_SCREEN_W - 70, oy + SCREEN_Y + GSG_SCREEN_H + 6, 1, rgba(0x6B7080), "GSG SIM");

    // ---- Paddle knob ----
    {
        float lv = led_level(s, GSG_LED_PADDLE);
        float cx = ox + PADDLE_X, cy = oy + PADDLE_Y;
        if (lv > 0) d.glow(cx, cy, PADDLE_R + 46, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(140 * lv)});
        d.disc(cx, cy, PADDLE_R + 10, rgba(0x0B0C0E), rgba(0x1A1C21));
        // Knurled edge
        for (int i = 0; i < 36; i++) {
            float a = s.paddle_angle + i * 2 * kPi / 36;
            d.line(cx + std::cos(a) * (PADDLE_R - 6), cy + std::sin(a) * (PADDLE_R - 6), cx + std::cos(a) * PADDLE_R,
                   cy + std::sin(a) * PADDLE_R, 3, rgba(0x55596A));
        }
        d.disc(cx, cy, PADDLE_R - 6, rgba(0x4A4E5C), rgba(0x23252C));
        float a = s.paddle_angle - kPi / 2;
        d.line(cx + std::cos(a) * 12, cy + std::sin(a) * 12, cx + std::cos(a) * (PADDLE_R - 12),
               cy + std::sin(a) * (PADDLE_R - 12), 6, rgba(0xF2F2F2));
        d.text_center(cx, cy + PADDLE_R + 18, 1.5f, rgba(0x8A90A0), "PADDLE");
    }

    // ---- D-pad ----
    {
        float lv = led_level(s, GSG_LED_DPAD);
        float cx = ox + kPadX, cy = oy + kPadY;
        if (lv > 0) d.glow(cx, cy, 130, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(110 * lv)});
        d.disc(cx, cy, 96, rgba(0x121317), rgba(0x1C1E23));
        Color base_t = rgba(0x3B3F4A), base_b = rgba(0x262930);
        d.round_rect(cx - kArm / 2, cy - kLen - kArm / 2 + 8, kArm, 2 * kLen + kArm - 16, 10, base_t, base_b);
        d.round_rect(cx - kLen - kArm / 2 + 8, cy - kArm / 2, 2 * kLen + kArm - 16, kArm, 10, base_t, base_b);
        struct { uint32_t bit; float dx, dy; } dirs[] = {
            {GSG_BTN_UP, 0, -1}, {GSG_BTN_DOWN, 0, 1}, {GSG_BTN_LEFT, -1, 0}, {GSG_BTN_RIGHT, 1, 0}};
        for (auto &dr : dirs) {
            float tx = cx + dr.dx * (kLen - 14), ty = cy + dr.dy * (kLen - 14);
            bool on = s.held & dr.bit;
            Color c = on ? rgba(0xFFFFFF) : rgba(0x8A90A0);
            if (on) d.glow(tx, ty, 34, rgba(0xFFFFFF, 90));
            // Arrow
            float px = -dr.dy, py = dr.dx;
            d.triangle(tx + dr.dx * 10, ty + dr.dy * 10, tx - dr.dx * 6 + px * 10, ty - dr.dy * 6 + py * 10,
                       tx - dr.dx * 6 - px * 10, ty - dr.dy * 6 - py * 10, c);
        }
        d.disc(cx, cy, 12, rgba(0x2A2D35), rgba(0x30333C));
    }

    // ---- Trackball ----
    {
        float lv = led_level(s, GSG_LED_TRACKBALL);
        float cx = ox + BALL_X, cy = oy + BALL_Y;
        if (lv > 0 || s.mouse_captured)
            d.glow(cx, cy, BALL_R + 50, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(150 * (s.mouse_captured ? 1.f : lv))});
        d.ring(cx, cy, BALL_R, BALL_R + 14, rgba(0x060607), rgba(0x2A2C33));
        d.disc(cx, cy, BALL_R, rgba(0xE84A3A), rgba(0x7A1A14));
        // Rolling speckles: project a lattice that scrolls with accumulated motion.
        for (int gy = -3; gy <= 3; gy++)
            for (int gx = -3; gx <= 3; gx++) {
                float u = std::fmod(gx * 26.f + s.ball_x * 0.6f, 182.f);
                float v = std::fmod(gy * 26.f + s.ball_y * 0.6f, 182.f);
                if (u < -91) u += 182;
                if (u > 91) u -= 182;
                if (v < -91) v += 182;
                if (v > 91) v -= 182;
                float r2 = (u * u + v * v) / (BALL_R * BALL_R);
                if (r2 >= 0.85f) continue;
                float k = std::sqrt(1.f - r2);
                d.disc(cx + u * (0.7f + 0.3f * k), cy + v * (0.7f + 0.3f * k), 4.f * k, rgba(0x3A0A08, 200),
                       rgba(0x3A0A08, 0));
            }
        d.glow(cx - 22, cy - 26, 34, rgba(0xFFFFFF, 110));   // specular
        d.text_center(cx, cy + BALL_R + 22, 1.5f, rgba(0x8A90A0), s.mouse_captured ? "CAPTURED" : "TRACKBALL");
    }

    // ---- Face buttons ----
    {
        float lv = led_level(s, GSG_LED_ABXY);
        if (lv > 0) d.glow(ox + kFaceX, oy + kFaceY, 140, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(100 * lv)});
        d.disc(ox + kFaceX, oy + kFaceY, 100, rgba(0x121317), rgba(0x1C1E23));
        for (const Face &f : kFace) {
            float bx = ox + kFaceX + f.dx * kFaceOff, by = oy + kFaceY + f.dy * kFaceOff;
            bool on = s.held & f.bit;
            Color c = rgba(f.color);
            if (on) d.glow(bx, by, 52, {c.r, c.g, c.b, 160});
            d.disc(bx, by + 3, kFaceR, rgba(0x000000, 160), rgba(0x000000, 0));
            d.disc(bx, by + (on ? 2 : 0), kFaceR, on ? mix(c, rgba(0xFFFFFF), 0.35f) : c, mix(c, rgba(0x000000), 0.45f));
            d.text_center(bx, by - 8 + (on ? 2 : 0), 2, rgba(0xFFFFFF), f.label);
        }
    }

    // ---- Keypad ----
    {
        float lv = led_level(s, GSG_LED_KEYPAD);
        float kw = 3 * kKeyW + 2 * kKeyGap, kh = 4 * kKeyH + 3 * kKeyGap;
        if (lv > 0) d.glow(ox + kKeyX0 + kw / 2, oy + kKeyY0 + kh / 2, 190, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(90 * lv)});
        d.round_rect(ox + kKeyX0 - 14, oy + kKeyY0 - 14, kw + 28, kh + 28, 16, rgba(0x101114), rgba(0x17181C));
        for (int i = 0; i < 12; i++) {
            int bit = kKeyGrid[i];
            float kx = ox + kKeyX0 + (i % 3) * (kKeyW + kKeyGap), ky = oy + kKeyY0 + (i / 3) * (kKeyH + kKeyGap);
            bool on = s.keys & (1u << bit);
            if (on) d.glow(kx + kKeyW / 2, ky + kKeyH / 2, 50, rgba(0xFFD27A, 140));
            d.round_rect(kx, ky + (on ? 2 : 0), kKeyW, kKeyH, 9, on ? rgba(0x8E8670) : rgba(0x4A4D57),
                         on ? rgba(0x5E5848) : rgba(0x2F3138));
            d.text_center(kx + kKeyW / 2, ky + kKeyH / 2 - 8 + (on ? 2 : 0), 2, rgba(0xF0F0F0), kKeyLabel[bit]);
        }
        d.text_center(ox + kKeyX0 + kw / 2, oy + kKeyY0 + kh + 22, 1.5f, rgba(0x8A90A0), "KEYPAD");
    }

    // ---- System buttons ----
    for (const Pill &p : kPills) {
        if (p.y < 100) continue;
        bool on = s.held & p.bit;
        float lv = led_level(s, p.led);
        if (lv > 0) d.glow(ox + p.x + p.w / 2, oy + p.y + p.h / 2, 70, {kGlow.r, kGlow.g, kGlow.b, (uint8_t)(110 * lv)});
        d.round_rect(ox + p.x, oy + p.y + (on ? 2 : 0), p.w, p.h, p.h / 2, on ? rgba(0x7A808E) : rgba(0x3A3E48),
                     on ? rgba(0x555A66) : rgba(0x24272E));
        d.text_center(ox + p.x + p.w / 2, oy + p.y + p.h / 2 - 6 + (on ? 2 : 0), 1.5f, rgba(0xD0D4DE), p.label);
    }

    // Volume indicator (top right)
    {
        char buf[32];
        snprintf(buf, sizeof buf, "VOL %d", s.volume);
        d.text(ox + 1180, oy + 62, 1.5f, rgba(0x6B7080), buf);
        for (int i = 0; i < 10; i++)
            d.rect(ox + 1268 + i * 7, oy + 70 - i, 5, (float)(4 + i), i < s.volume ? rgba(0x38D6FF) : rgba(0x30333C));
    }
}

Hit Skin::hit(float x, float y) const
{
    auto in_circle = [&](float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; };
    for (const Pill &p : kPills)
        if (x >= p.x && x < p.x + p.w && y >= p.y && y < p.y + p.h + (p.y < 100 ? 20 : 0)) return {HitKind::Button, p.bit};
    for (const Face &f : kFace)
        if (in_circle(kFaceX + f.dx * kFaceOff, kFaceY + f.dy * kFaceOff, kFaceR + 4)) return {HitKind::Button, f.bit};
    for (int i = 0; i < 12; i++) {
        float kx = kKeyX0 + (i % 3) * (kKeyW + kKeyGap), ky = kKeyY0 + (i / 3) * (kKeyH + kKeyGap);
        if (x >= kx && x < kx + kKeyW && y >= ky && y < ky + kKeyH) return {HitKind::Key, 1u << kKeyGrid[i]};
    }
    if (in_circle(PADDLE_X, PADDLE_Y, PADDLE_R + 10)) return {HitKind::Paddle, 0};
    if (in_circle(BALL_X, BALL_Y, BALL_R + 10)) return {HitKind::Trackball, 0};
    if (in_circle(kPadX, kPadY, 96)) {
        float dx = x - kPadX, dy = y - kPadY;
        if (dx * dx + dy * dy < 14 * 14) return {};
        if (std::fabs(dx) > std::fabs(dy)) return {HitKind::Button, dx < 0 ? (uint32_t)GSG_BTN_LEFT : (uint32_t)GSG_BTN_RIGHT};
        return {HitKind::Button, dy < 0 ? (uint32_t)GSG_BTN_UP : (uint32_t)GSG_BTN_DOWN};
    }
    return {};
}

}  // namespace gsg
