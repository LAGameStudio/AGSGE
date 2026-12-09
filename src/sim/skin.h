// skin.h - drawn GameStation Go-style device body with live controls.
// Layout is functional, not a measured replica: control groups sit where
// reviews place them (paddle upper left, trackball lower left, keypad right).
#pragma once
#include <cstdint>

#include "draw.h"
#include "gsg/gsg.h"

namespace gsg {

struct SkinState {
    uint32_t held = 0;
    uint16_t keys = 0;
    float paddle_angle = 0.f;     // radians, for knob indicator
    float ball_x = 0.f, ball_y = 0.f;   // accumulated rotation for texture
    const uint8_t *leds = nullptr;   // GSG_LED_COUNT levels the skin lights up
    const char *lights_caption = nullptr;
    bool lights_go = false;          // leds come from the Go view (gsg-leds.txt)
    bool mouse_captured = false;
    int volume = 7;               // 0..10
};

enum class HitKind { None, Button, Key, Paddle, Trackball };
struct Hit {
    HitKind kind = HitKind::None;
    uint32_t bit = 0;   // button bit or keypad bit
};

struct Skin {
    static constexpr float W = 1640.f, H = 820.f;
    static constexpr float SCREEN_X = 308.f, SCREEN_Y = 110.f;
    static constexpr float PADDLE_X = 154.f, PADDLE_Y = 200.f, PADDLE_R = 62.f;
    static constexpr float BALL_X = 154.f, BALL_Y = 662.f, BALL_R = 72.f;

    void draw(Draw &d, const SkinState &s, float ox, float oy) const;
    Hit hit(float x, float y) const;   // x,y in skin coordinates
};

}  // namespace gsg
