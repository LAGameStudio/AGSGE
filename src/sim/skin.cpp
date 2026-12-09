#include "skin.h"

#include <algorithm>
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

// Perceived LED level. PWM at low duty looks brighter than linear, so a cart's
// "dim" 20/255 still reads as a faint glow, as it does on a real backlight.
float led_level(const SkinState &s, int led)
{
    if (!s.leds || led < 0 || led >= GSG_LED_COUNT || !s.leds[led]) return 0.f;
    return std::pow(s.leds[led] / 255.f, 0.55f);
}

const Color kGlow = rgba(0x38D6FF);        // SmartGlow light (colour not measured)
const Color kLedCap = rgba(0x2A8FAE);      // cap tint when lit from below
const Color kLegendOff = rgba(0x9AA0AE);
const Color kLegendLit = rgba(0xE8FCFF);

Color glow_a(float lv, float a) { return {kGlow.r, kGlow.g, kGlow.b, (uint8_t)std::min(255.f, a * lv)}; }

// Backlit cap: tint the cap, light the rim and the legend.
void backlit_pill(Draw &d, float x, float y, float w, float h, float rad, bool on, float lv, const char *label,
                  float label_scale, float label_y)
{
    Color top = on ? rgba(0x6A7080) : rgba(0x3A3E48), bot = on ? rgba(0x4A505E) : rgba(0x24272E);
    d.round_rect(x, y, w, h, rad, mix(top, kLedCap, lv * 0.6f), mix(bot, kLedCap, lv * 0.35f));
    if (lv > 0) {
        d.round_frame(x, y, w, h, rad, 2, glow_a(lv, 230));
        d.glow(x + w / 2, label_y + 4 * label_scale, w * 0.45f, glow_a(lv, 70));
    }
    d.text_center(x + w / 2, label_y, label_scale, mix(kLegendOff, kLegendLit, lv), label);
}

}  // namespace

void Skin::draw(Draw &d, const SkinState &s, float ox, float oy) const
{
    // Shoulder tabs behind body
    for (const Pill &p : kPills) {
        if (p.y > 100) continue;
        bool on = s.held & p.bit;
        float lv = led_level(s, p.led);
        if (lv > 0) d.glow(ox + p.x + p.w / 2, oy + p.y + 16, 110, glow_a(lv, 120));
        backlit_pill(d, ox + p.x, oy + p.y + (on ? 6 : 0), p.w, p.h + 20, 14, on, lv, p.label, 2,
                     oy + p.y + 12 + (on ? 6 : 0));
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
        if (lv > 0) d.glow(cx, cy, PADDLE_R + 50, glow_a(lv, 150));
        d.disc(cx, cy, PADDLE_R + 10, rgba(0x0B0C0E), rgba(0x1A1C21));
        if (lv > 0) d.ring(cx, cy, PADDLE_R + 2, PADDLE_R + 10, glow_a(lv, 255), glow_a(lv, 90));   // light ring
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
        d.text_center(cx, cy + PADDLE_R + 18, 1.5f, mix(rgba(0x8A90A0), kLegendLit, lv * 0.8f), "PADDLE");
    }

    // ---- D-pad ----
    {
        float lv = led_level(s, GSG_LED_DPAD);
        float cx = ox + kPadX, cy = oy + kPadY;
        if (lv > 0) d.glow(cx, cy, 140, glow_a(lv, 120));
        d.disc(cx, cy, 96, rgba(0x121317), rgba(0x1C1E23));
        if (lv > 0) d.ring(cx, cy, 88, 96, glow_a(lv, 60), glow_a(lv, 200));
        Color base_t = mix(rgba(0x3B3F4A), kLedCap, lv * 0.5f), base_b = mix(rgba(0x262930), kLedCap, lv * 0.3f);
        float vx = cx - kArm / 2, vy = cy - kLen - kArm / 2 + 8, vh = 2 * kLen + kArm - 16;
        d.round_rect(vx, vy, kArm, vh, 10, base_t, base_b);
        d.round_rect(vy - cy + cx, cy - kArm / 2, vh, kArm, 10, base_t, base_b);
        if (lv > 0) {
            d.round_frame(vx, vy, kArm, vh, 10, 2, glow_a(lv, 200));
            d.round_frame(vy - cy + cx, cy - kArm / 2, vh, kArm, 10, 2, glow_a(lv, 200));
            d.rect(cx - kArm / 2 + 2, cy - kArm / 2, kArm - 4, kArm, mix(base_t, base_b, 0.5f));   // hide the overlap seams
            d.rect(cx - kArm / 2, cy - kArm / 2 + 2, kArm, kArm - 4, mix(base_t, base_b, 0.5f));
        }
        struct { uint32_t bit; float dx, dy; } dirs[] = {
            {GSG_BTN_UP, 0, -1}, {GSG_BTN_DOWN, 0, 1}, {GSG_BTN_LEFT, -1, 0}, {GSG_BTN_RIGHT, 1, 0}};
        for (auto &dr : dirs) {
            float tx = cx + dr.dx * (kLen - 14), ty = cy + dr.dy * (kLen - 14);
            bool on = s.held & dr.bit;
            Color c = on ? rgba(0xFFFFFF) : mix(rgba(0x8A90A0), kLegendLit, lv);
            if (!on && lv > 0) d.glow(tx, ty, 26, glow_a(lv, 110));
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
        float halo = s.mouse_captured ? std::max(lv, 0.6f) : lv;
        if (halo > 0) d.glow(cx, cy, BALL_R + 54, glow_a(halo, 150));
        d.ring(cx, cy, BALL_R, BALL_R + 14, rgba(0x060607), rgba(0x2A2C33));
        // Lit from below: the light ring shows round the ball and the ball's edge warms up.
        if (lv > 0) d.ring(cx, cy, BALL_R - 2, BALL_R + 8, glow_a(lv, 255), glow_a(lv, 40));
        d.disc(cx, cy, BALL_R, mix(rgba(0xE84A3A), rgba(0xFF8A70), lv * 0.35f), mix(rgba(0x7A1A14), rgba(0xD8606A), lv * 0.6f));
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
        d.text_center(cx, cy + BALL_R + 22, 1.5f, mix(rgba(0x8A90A0), kLegendLit, lv * 0.8f),
                      s.mouse_captured ? "CAPTURED" : "TRACKBALL");
    }

    // ---- Face buttons ----
    {
        float lv = led_level(s, GSG_LED_ABXY);
        if (lv > 0) d.glow(ox + kFaceX, oy + kFaceY, 150, glow_a(lv, 110));
        d.disc(ox + kFaceX, oy + kFaceY, 100, rgba(0x121317), rgba(0x1C1E23));
        for (const Face &f : kFace) {
            float bx = ox + kFaceX + f.dx * kFaceOff, by = oy + kFaceY + f.dy * kFaceOff;
            bool on = s.held & f.bit;
            Color c = rgba(f.color);
            if (on) d.glow(bx, by, 52, {c.r, c.g, c.b, 160});
            d.disc(bx, by + 3, kFaceR, rgba(0x000000, 160), rgba(0x000000, 0));
            if (lv > 0) d.ring(bx, by, kFaceR - 1, kFaceR + 6, glow_a(lv, 255), glow_a(lv, 30));   // light ring
            d.disc(bx, by + (on ? 2 : 0), kFaceR, on ? mix(c, rgba(0xFFFFFF), 0.35f) : c, mix(c, rgba(0x000000), 0.45f));
            if (lv > 0) d.glow(bx, by, 18, rgba(0xFFFFFF, (uint8_t)(90 * lv)));
            d.text_center(bx, by - 8 + (on ? 2 : 0), 2, mix(rgba(0xE0E0E0), rgba(0xFFFFFF), lv), f.label);
        }
    }

    // ---- Keypad ----
    {
        float lv = led_level(s, GSG_LED_KEYPAD);
        float kw = 3 * kKeyW + 2 * kKeyGap, kh = 4 * kKeyH + 3 * kKeyGap;
        if (lv > 0) d.glow(ox + kKeyX0 + kw / 2, oy + kKeyY0 + kh / 2, 200, glow_a(lv, 100));
        d.round_rect(ox + kKeyX0 - 14, oy + kKeyY0 - 14, kw + 28, kh + 28, 16, rgba(0x101114), rgba(0x17181C));
        for (int i = 0; i < 12; i++) {
            int bit = kKeyGrid[i];
            float kx = ox + kKeyX0 + (i % 3) * (kKeyW + kKeyGap), ky = oy + kKeyY0 + (i / 3) * (kKeyH + kKeyGap);
            bool on = s.keys & (1u << bit);
            if (on) d.glow(kx + kKeyW / 2, ky + kKeyH / 2, 50, rgba(0xFFD27A, 140));
            float ky2 = ky + (on ? 2 : 0);
            d.round_rect(kx, ky2, kKeyW, kKeyH, 9, on ? rgba(0x8E8670) : mix(rgba(0x4A4D57), kLedCap, lv * 0.55f),
                         on ? rgba(0x5E5848) : mix(rgba(0x2F3138), kLedCap, lv * 0.3f));
            if (lv > 0) {
                d.round_frame(kx, ky2, kKeyW, kKeyH, 9, 2, glow_a(lv, 220));
                d.glow(kx + kKeyW / 2, ky2 + kKeyH / 2, 22, glow_a(lv, 90));
            }
            d.text_center(kx + kKeyW / 2, ky2 + kKeyH / 2 - 8, 2, mix(rgba(0xD8DAE0), kLegendLit, lv), kKeyLabel[bit]);
        }
        d.text_center(ox + kKeyX0 + kw / 2, oy + kKeyY0 + kh + 22, 1.5f, mix(rgba(0x8A90A0), kLegendLit, lv * 0.8f),
                      "KEYPAD");
    }

    // ---- System buttons ----
    for (const Pill &p : kPills) {
        if (p.y < 100) continue;
        bool on = s.held & p.bit;
        float lv = led_level(s, p.led);
        if (lv > 0) d.glow(ox + p.x + p.w / 2, oy + p.y + p.h / 2, 80, glow_a(lv, 120));
        backlit_pill(d, ox + p.x, oy + p.y + (on ? 2 : 0), p.w, p.h, p.h / 2, on, lv, p.label, 1.5f,
                     oy + p.y + p.h / 2 - 6 + (on ? 2 : 0));
    }

    // Which lights the skin shows: the cart's request, or the Go's result through gsg-leds.txt.
    if (s.lights_caption) {
        Color c = s.lights_go ? rgba(0xFFB547) : rgba(0x6B7080);
        d.text(ox + 330, oy + 62, 1.5f, c, s.lights_caption);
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
