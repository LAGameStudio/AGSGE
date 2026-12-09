// input_builder.h - turns raw "held" state into a gsg_input with edges.
#pragma once
#include <cstring>
#include "gsg/gsg.h"

namespace gsg {

struct RawInput {
    uint32_t held = 0;
    uint16_t keys = 0;
    uint16_t aux = 0;           // gsg_aux bits
    int32_t trackball_dx = 0;   // accumulated since last frame
    int32_t trackball_dy = 0;
    int32_t paddle = 0;         // position; wrapped (spinner) or clamped (absolute) on build
    bool paddle_spinner = true; // GameStation Go's paddle is an endless spinner
    bool paddle_position = true;// spinner reported as wrapping ABS_Z (key mode 12), not REL_X (mode 25)
};

class InputBuilder {
public:
    gsg_input build(const RawInput &raw, uint64_t frame)
    {
        gsg_input in;
        memset(&in, 0, sizeof in);
        in.frame = frame;
        in.held = raw.held;
        in.pressed = raw.held & ~prev_held_;
        in.released = ~raw.held & prev_held_;
        in.keys_held = raw.keys;
        in.keys_pressed = (uint16_t)(raw.keys & ~prev_keys_);
        in.keys_released = (uint16_t)(~raw.keys & prev_keys_);
        in.aux_held = raw.aux;
        in.aux_pressed = (uint16_t)(raw.aux & ~prev_aux_);
        in.aux_released = (uint16_t)(~raw.aux & prev_aux_);
        in.trackball_dx = clamp16(raw.trackball_dx);
        in.trackball_dy = clamp16(raw.trackball_dy);
        int32_t p = raw.paddle_spinner ? wrap16(raw.paddle) : clamp16(raw.paddle);
        in.paddle = (int16_t)p;
        // A spinner wraps, so take the shortest way round; an absolute paddle cannot wrap.
        in.paddle_delta = raw.paddle_spinner ? wrap16(p - prev_paddle_) : clamp16(p - prev_paddle_);
        in.paddle_flags = raw.paddle_spinner ? GSG_PADDLE_SPINNER | (raw.paddle_position ? GSG_PADDLE_POSITION : 0) : 0;
        prev_held_ = raw.held;
        prev_keys_ = raw.keys;
        prev_aux_ = raw.aux;
        prev_paddle_ = p;
        return in;
    }
    void reset_edges(const gsg_input &last)
    {
        prev_held_ = last.held;
        prev_keys_ = last.keys_held;
        prev_aux_ = last.aux_held;
        prev_paddle_ = last.paddle;
    }

private:
    static int16_t clamp16(int32_t v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

public:
    static int16_t wrap16(int32_t v) { return (int16_t)(uint16_t)(uint32_t)v; }

private:
    uint32_t prev_held_ = 0;
    uint16_t prev_keys_ = 0;
    uint16_t prev_aux_ = 0;
    int32_t prev_paddle_ = 0;
};

}  // namespace gsg
