/* inputlab.c - "Input Lab", a controller diagnostic cart for GameStation Go.
 *
 * Shows every control's live state and keeps evidence a tester can report:
 *   - press counts, longest and shortest holds per control
 *   - chatter (press, release, press again within two frames)
 *   - raw switch bounce under 15 ms, timed from host raw events
 *   - stuck controls (held over 10 s) and controls held at power-on
 *   - phantom presses while a volume key is active (firmware remap quirk)
 *   - trackball direction coverage, distance and largest step
 *   - spinner detents per direction and direction blips (dirty encoder)
 *   - raw evdev log and a table of unrecognised codes, for finding Coin
 *   - SmartGlow light test
 *   - a checklist of every input, and a text report saved to data folder
 *
 * Every control is under test, so navigation uses chords nobody presses by
 * accident: hold Select + Start for a page turn, hold * + # to reset.
 *
 * On GameStation Go, Input Lab reads evdev itself (il_direct.h) instead of
 * trusting gsgrun's mapping, and its Modes page sweeps firmware key modes to
 * record which codes each mode sends. On gsgsim it uses host raw events.
 *
 * Launcher key mode (read by tools/build-device.sh): gsg:key-mode 12
 *
 * Controls marked PENDING have no hardware confirmation yet (docs/HARDWARE.md):
 * Coin, Thumb L/R and trackball buttons. They may not exist on a given unit;
 * a tester reports what happens rather than treating silence as a fault.
 */
#include <gsg/gfx.h>
#include <math.h>
#include <string.h>
#include "il_direct.h"

/* ---- control catalogue --------------------------------------------------- */
enum { K_BTN, K_KEY, K_AUX };
#define NO_LED 255
#define CODE_UNKNOWN 0xFFFF

typedef struct {
    const char *name;
    uint8_t kind, bit;
    uint16_t code;      /* evdev code gsgrun maps, CODE_UNKNOWN if none */
    uint8_t pending;    /* 1: not yet confirmed on hardware            */
    uint8_t led;        /* SmartGlow group that follows this control   */
} ctl_def;

static const ctl_def CTL[] = {
    {"Up", K_BTN, 0, 103, 0, GSG_LED_DPAD},        {"Down", K_BTN, 1, 108, 0, GSG_LED_DPAD},
    {"Left", K_BTN, 2, 105, 0, GSG_LED_DPAD},      {"Right", K_BTN, 3, 106, 0, GSG_LED_DPAD},
    {"A", K_BTN, 4, 305, 0, GSG_LED_ABXY},         {"B", K_BTN, 5, 307, 0, GSG_LED_ABXY},
    {"X", K_BTN, 6, 304, 0, GSG_LED_ABXY},         {"Y", K_BTN, 7, 308, 0, GSG_LED_ABXY},
    {"L1", K_BTN, 8, 306, 0, GSG_LED_SHOULDERS},   {"R1", K_BTN, 9, 309, 0, GSG_LED_SHOULDERS},
    {"L2", K_BTN, 10, 312, 0, GSG_LED_SHOULDERS},  {"R2", K_BTN, 11, 313, 0, GSG_LED_SHOULDERS},
    {"Select", K_BTN, 12, 316, 0, GSG_LED_START_SELECT},
    {"Start", K_BTN, 13, 311, 0, GSG_LED_START_SELECT},
    {"Home", K_BTN, 14, 102, 0, NO_LED},
    {"Coin", K_BTN, 15, CODE_UNKNOWN, 1, GSG_LED_COIN},
    {"Key 0", K_KEY, 0, 82, 0, GSG_LED_KEYPAD},    {"Key 1", K_KEY, 1, 79, 0, GSG_LED_KEYPAD},
    {"Key 2", K_KEY, 2, 80, 0, GSG_LED_KEYPAD},    {"Key 3", K_KEY, 3, 81, 0, GSG_LED_KEYPAD},
    {"Key 4", K_KEY, 4, 75, 0, GSG_LED_KEYPAD},    {"Key 5", K_KEY, 5, 76, 0, GSG_LED_KEYPAD},
    {"Key 6", K_KEY, 6, 77, 0, GSG_LED_KEYPAD},    {"Key 7", K_KEY, 7, 71, 0, GSG_LED_KEYPAD},
    {"Key 8", K_KEY, 8, 72, 0, GSG_LED_KEYPAD},    {"Key 9", K_KEY, 9, 73, 0, GSG_LED_KEYPAD},
    {"Key *", K_KEY, 10, 10, 0, GSG_LED_KEYPAD},   {"Key #", K_KEY, 11, 11, 0, GSG_LED_KEYPAD},
    {"Thumb L", K_AUX, 0, 317, 1, NO_LED},         {"Thumb R", K_AUX, 1, 318, 1, NO_LED},
    {"Vol -", K_AUX, 2, 114, 0, NO_LED},           {"Vol +", K_AUX, 3, 115, 0, NO_LED},
    {"Ball L", K_AUX, 4, 272, 1, GSG_LED_TRACKBALL},
    {"Ball R", K_AUX, 5, 273, 1, GSG_LED_TRACKBALL},
    {"Ball M", K_AUX, 6, 274, 1, GSG_LED_TRACKBALL},
};
#define N_DIG ((int)(sizeof CTL / sizeof CTL[0]))
enum {
    I_UP, I_DOWN, I_LEFT, I_RIGHT, I_A, I_B, I_X, I_Y, I_L1, I_R1, I_L2, I_R2, I_SELECT, I_START, I_HOME,
    I_COIN, I_KEY0, I_STAR = I_KEY0 + 10, I_POUND, I_THUMBL, I_THUMBR, I_VOLDN, I_VOLUP, I_BALLL, I_BALLR,
    I_BALLM, I_TRACKBALL /* == N_DIG */, I_SPINNER, N_CHECK
};

/* ---- tuning ---------------------------------------------------------------- */
#define CHATTER_FRAMES 2          /* hold and gap both this short: chatter     */
#define BOUNCE_US 15000           /* raw transitions closer than this: bounce  */
#define STUCK_FRAMES (10 * 60)    /* held this long: possibly stuck            */
#define PHANTOM_FRAMES 15         /* window after a volume key, per jtek port  */
#define BALL_DIR_COUNTS 40        /* trackball counts needed per direction     */
#define SPIN_DETENTS 8            /* spinner detents needed per direction      */
#define BLIP_US 80000             /* opposite detent inside a run this fast    */
#define NAV_FRAMES 40
#define RESET_FRAMES 90
#define LOG_N 40
#define UNK_N 16
#define HIST_N 240
#define TRAIL_N 32

enum { PAGE_OVERVIEW, PAGE_EVENTS, PAGE_STATS, PAGE_LIGHTS, PAGE_REPORT, PAGE_MODES, PAGE_COUNT };
static const char *PAGE_NAME[PAGE_COUNT] = {"OVERVIEW", "RAW EVENTS", "STATISTICS", "LIGHTS", "REPORT", "KEY MODES"};

typedef struct {
    uint32_t presses, releases, chatter, bounce, phantom;
    int32_t down, down_at, longest, shortest, last_release, last_hold;
    uint32_t last_raw_us;
    uint8_t raw_seen, stuck, at_boot, pad;
} dstat;

typedef struct {
    uint32_t frame, time_us;
    uint16_t type, code;
    int32_t value;
    uint16_t device;
    uint8_t source, flags;
} logent;

typedef struct {
    uint16_t device, type, code, used;
    uint32_t count;
    int32_t vmin, vmax, last;
} unknown_code;

typedef struct state {
    int32_t page, nav_hold, nav_latched, reset_hold, reset_latched, started;
    int32_t a_from_ball;
    uint32_t frames;            /* since last reset */
    dstat st[N_DIG];
    /* trackball */
    int32_t ball_x, ball_y, ball_dist, ball_max_step, ball_dirs;
    int32_t ball_left, ball_right, ball_up, ball_down;
    float vis_x, vis_y;
    int16_t trail_x[TRAIL_N], trail_y[TRAIL_N];
    /* spinner */
    int32_t spin_cw, spin_ccw, spin_blips, spin_big, spin_min, spin_max, spin_sign1, spin_sign2;
    uint32_t spin_t1, spin_t2;
    int32_t abs_z_last, abs_z_seen;   /* host path: last ABS_Z spinner position */
    int16_t spin_hist[HIST_N];
    uint8_t ball_hist[HIST_N];
    int32_t hist_pos;
    /* raw */
    int32_t raw_mode;           /* 0 none, 1 hardware via host, 2 simulated, 3 direct evdev */
    uint32_t raw_total, raw_unmapped;
    int32_t log_pos;
    logent log[LOG_N];
    unknown_code unk[UNK_N];
    /* volume window for phantom detection */
    int32_t vol_last;
    /* lights */
    int32_t led_mode, led_sel, led_t;
    uint8_t led_level[GSG_LED_COUNT];
    /* audio */
    uint32_t phase, tone_hz;
    int32_t tone_len;
    /* summary, refreshed every frame (watched by tests) */
    int32_t done_confirmed, total_confirmed, done_pending, total_pending;
    int32_t issues, chatter_total, bounce_total, phantom_total, stuck_total, boot_total;
    int32_t report_saved;
} state;

/* ---- palette ---------------------------------------------------------------- */
#define C_BG gsg_rgb(9, 11, 15)
#define C_PANEL gsg_rgb(18, 22, 29)
#define C_EDGE gsg_rgb(42, 49, 62)
#define C_DIM gsg_rgb(104, 113, 130)
#define C_TEXT gsg_rgb(214, 220, 232)
#define C_HELD gsg_rgb(56, 214, 255)
#define C_OK gsg_rgb(74, 214, 124)
#define C_OKFILL gsg_rgb(16, 58, 34)
#define C_WARN gsg_rgb(255, 184, 64)
#define C_BAD gsg_rgb(255, 86, 86)
#define C_PEND gsg_rgb(176, 136, 255)

/* ---- input helpers -------------------------------------------------------------- */
static uint32_t field(const gsg_input *in, int kind, int which)
{
    /* which: 0 held, 1 pressed, 2 released */
    if (kind == K_BTN) return which == 0 ? in->held : which == 1 ? in->pressed : in->released;
    if (kind == K_KEY) return which == 0 ? in->keys_held : which == 1 ? in->keys_pressed : in->keys_released;
    return which == 0 ? in->aux_held : which == 1 ? in->aux_pressed : in->aux_released;
}
static int is_on(const gsg_input *in, int i, int which) { return (field(in, CTL[i].kind, which) >> CTL[i].bit) & 1; }

static int ctl_for_code(uint16_t code)
{
    for (int i = 0; i < N_DIG; i++)
        if (CTL[i].code == code) return i;
    return -1;
}

static const char *code_name(int type, int code)
{
    static const struct { uint16_t type, code; const char *name; } T[] = {
        {1, 103, "KEY_UP"}, {1, 108, "KEY_DOWN"}, {1, 105, "KEY_LEFT"}, {1, 106, "KEY_RIGHT"},
        {1, 102, "KEY_HOME"}, {1, 304, "BTN_SOUTH"}, {1, 305, "BTN_EAST"}, {1, 306, "BTN_C"},
        {1, 307, "BTN_NORTH"}, {1, 308, "BTN_WEST"}, {1, 309, "BTN_Z"}, {1, 310, "BTN_TL"},
        {1, 311, "BTN_TR"}, {1, 312, "BTN_TL2"}, {1, 313, "BTN_TR2"}, {1, 314, "BTN_SELECT"},
        {1, 315, "BTN_START"}, {1, 316, "BTN_MODE"}, {1, 317, "BTN_THUMBL"}, {1, 318, "BTN_THUMBR"},
        {1, 544, "BTN_DPAD_UP"}, {1, 545, "BTN_DPAD_DOWN"}, {1, 546, "BTN_DPAD_LEFT"},
        {1, 547, "BTN_DPAD_RIGHT"}, {1, 114, "KEY_VOLUMEDOWN"}, {1, 115, "KEY_VOLUMEUP"},
        {1, 272, "BTN_LEFT"}, {1, 273, "BTN_RIGHT"}, {1, 274, "BTN_MIDDLE"}, {1, 82, "KEY_KP0"},
        {1, 79, "KEY_KP1"}, {1, 80, "KEY_KP2"}, {1, 81, "KEY_KP3"}, {1, 75, "KEY_KP4"},
        {1, 76, "KEY_KP5"}, {1, 77, "KEY_KP6"}, {1, 71, "KEY_KP7"}, {1, 72, "KEY_KP8"},
        {1, 73, "KEY_KP9"}, {1, 10, "KEY_9"}, {1, 11, "KEY_0"},
        {2, 0, "REL_X"}, {2, 1, "REL_Y"}, {2, 2, "REL_Z"}, {2, 3, "REL_RX"}, {2, 4, "REL_RY"},
        {2, 6, "REL_HWHEEL"}, {2, 7, "REL_DIAL"}, {2, 8, "REL_WHEEL"},
        {3, 0, "ABS_X"}, {3, 1, "ABS_Y"}, {3, 2, "ABS_Z"}, {3, 16, "ABS_HAT0X"}, {3, 17, "ABS_HAT0Y"},
    };
    if (code == CODE_UNKNOWN) return "(unknown)";
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (T[i].type == type && T[i].code == code) return T[i].name;
    return NULL;
}

static const char *type_name(int type) { return type == 1 ? "KEY" : type == 2 ? "REL" : type == 3 ? "ABS" : "?"; }

static const char *dev_name(const gsg_host *h, int device)
{
    if (IL.active) return il_node_name(device);
    return h->raw_device_name ? h->raw_device_name(device) : NULL;
}

/* Per-control kind and bit, for il_direct's code-to-control rebuild. */
static uint8_t CTL_KIND[N_DIG], CTL_BIT[N_DIG];

static int frames_ms(int32_t f) { return (int)((f * 1000 + 30) / 60); }

/* ---- statistics ---------------------------------------------------------------- */
static void reset_stats(state *s, const gsg_input *in, int at_boot)
{
    int page = s->page, led_mode = s->led_mode, led_sel = s->led_sel, raw_mode = s->raw_mode;
    uint32_t vol_last = (uint32_t)s->vol_last;
    int32_t abs_z_last = s->abs_z_last, abs_z_seen = s->abs_z_seen;
    memset(s, 0, sizeof *s);
    s->abs_z_last = abs_z_last;
    s->abs_z_seen = abs_z_seen;
    s->page = page;
    s->led_mode = led_mode;
    s->led_sel = led_sel;
    s->raw_mode = raw_mode;
    s->vol_last = (int32_t)vol_last;
    s->started = 1;
    s->spin_min = s->spin_max = in->paddle;
    s->nav_latched = s->reset_latched = 1;   /* chord still held: wait for release */
    for (int i = 0; i < N_DIG; i++) {
        s->st[i].shortest = -1;
        s->st[i].last_release = -1000;
        /* Something already down cannot be timed; count it from its next press. */
        if (is_on(in, i, 0)) s->st[i].at_boot = (uint8_t)at_boot;
    }
}

static void note_press(state *s, int i)
{
    dstat *d = &s->st[i];
    int32_t now = (int32_t)s->frames;
    d->presses++;
    d->down = 1;
    d->down_at = now;
    if (d->last_hold <= CHATTER_FRAMES && now - d->last_release <= CHATTER_FRAMES && d->releases) d->chatter++;
    int vol = i == I_VOLDN || i == I_VOLUP;
    int keypad = i >= I_KEY0 && i <= I_POUND;
    if (!vol && !keypad && i != I_HOME && now - s->vol_last <= PHANTOM_FRAMES && s->vol_last > 0) d->phantom++;
    s->tone_hz = 330 + (uint32_t)i * 37;
    s->tone_len = 3;
}

static void note_release(state *s, int i)
{
    dstat *d = &s->st[i];
    if (!d->down) return;   /* was down before reset */
    int32_t now = (int32_t)s->frames, hold = now - d->down_at;
    d->down = 0;
    d->releases++;
    d->last_release = now;
    d->last_hold = hold;
    if (hold > d->longest) d->longest = hold;
    if (d->shortest < 0 || hold < d->shortest) d->shortest = hold;
}

static void log_raw(state *s, const gsg_raw_event *e)
{
    logent *l = &s->log[s->log_pos];
    s->log_pos = (s->log_pos + 1) % LOG_N;
    l->frame = s->frames;
    l->time_us = e->time_us;
    l->type = e->type;
    l->code = e->code;
    l->value = e->value;
    l->device = e->device;
    l->source = e->source;
    l->flags = e->flags;
}

static void note_unknown(state *s, const gsg_raw_event *e)
{
    int slot = -1;
    for (int i = 0; i < UNK_N; i++) {
        unknown_code *u = &s->unk[i];
        if (u->used && u->device == e->device && u->type == e->type && u->code == e->code) { slot = i; break; }
        if (!u->used && slot < 0) slot = i;
    }
    if (slot < 0) return;
    unknown_code *u = &s->unk[slot];
    if (!u->used) {
        u->used = 1;
        u->device = e->device;
        u->type = e->type;
        u->code = e->code;
        u->vmin = u->vmax = e->value;
    }
    u->count++;
    u->last = e->value;
    if (e->value < u->vmin) u->vmin = e->value;
    if (e->value > u->vmax) u->vmax = e->value;
}

static void note_detents(state *s, int32_t det, uint32_t t_us)
{
    if (!det) return;
    int sign = det > 0 ? 1 : -1;
    if (det > 0) s->spin_cw += det; else s->spin_ccw -= det;
    if (det > 1 || det < -1) s->spin_big++;
    /* + - + inside a fast run: one detent read backwards. */
    if (s->spin_sign2 && s->spin_sign1 == -s->spin_sign2 && sign == s->spin_sign2 &&
        t_us - s->spin_t2 < BLIP_US)
        s->spin_blips++;
    s->spin_sign2 = s->spin_sign1;
    s->spin_t2 = s->spin_t1;
    s->spin_sign1 = sign;
    s->spin_t1 = t_us;
}

static void process_raw(state *s, const gsg_host *h)
{
    const gsg_raw_event *ev = NULL;
    int n;
    if (IL.active) { ev = IL.ev; n = IL.nev; s->raw_mode = 3; }
    else n = h->raw_events ? h->raw_events(&ev) : -1;
    if (n < 0) { s->raw_mode = 0; return; }
    if (!s->raw_mode) s->raw_mode = 1;
    for (int k = 0; k < n && ev; k++) {
        const gsg_raw_event *e = &ev[k];
        if (e->flags & GSG_RAW_SYNTHETIC) s->raw_mode = 2;
        s->raw_total++;
        log_raw(s, e);
        if (!(e->flags & GSG_RAW_MAPPED)) { s->raw_unmapped++; note_unknown(s, e); }
        if (e->type == 1 && e->value <= 1) {
            int i = ctl_for_code(e->code);
            if (i >= 0) {
                dstat *d = &s->st[i];
                if (d->raw_seen && e->time_us - d->last_raw_us < BOUNCE_US && !(e->flags & GSG_RAW_SYNTHETIC))
                    d->bounce++;
                d->raw_seen = 1;
                d->last_raw_us = e->time_us;
            }
        }
        /* Spinner: REL_X detents (mode 25) or wrapping ABS_Z decoded by il_direct (mode 12). */
        if (IL.active) {
            if (IL.det[k]) note_detents(s, IL.det[k], e->time_us);
        } else if (e->type == 2 && e->code == 0 && e->source == GSG_RAW_SRC_KEYS && (e->flags & GSG_RAW_MAPPED)) {
            note_detents(s, e->value, e->time_us);
        } else if (e->type == 3 && e->code == 2 && e->source == GSG_RAW_SRC_KEYS && (e->flags & GSG_RAW_MAPPED)) {
            /* Key mode 12: ABS_Z position wrapping 0..80; detents the shorter way round. */
            if (s->abs_z_seen) note_detents(s, il_wrap_delta(e->value, s->abs_z_last, GSG_SPINNER_ABS_POSITIONS), e->time_us);
            s->abs_z_last = e->value;
            s->abs_z_seen = 1;
        }
    }
}

static void update(state *s, const gsg_host *h, const gsg_input *raw_in)
{
    gsg_input in = *raw_in;
    /* gsgrun also reports a trackball left click as A. Credit only Ball L. */
    if ((in.pressed & GSG_BTN_A) && (in.aux_pressed & GSG_AUX_BALL_LEFT)) s->a_from_ball = 1;
    if (s->a_from_ball) {
        in.held &= ~(uint32_t)GSG_BTN_A;
        in.pressed &= ~(uint32_t)GSG_BTN_A;
        in.released &= ~(uint32_t)GSG_BTN_A;
        if (!(raw_in->held & GSG_BTN_A)) s->a_from_ball = 0;
    }
    if (!s->started) reset_stats(s, &in, 1);
    s->frames++;

    if (in.aux_held & (GSG_AUX_VOL_DOWN | GSG_AUX_VOL_UP)) s->vol_last = (int32_t)s->frames;
    for (int i = 0; i < N_DIG; i++) {
        /* A release that happened while statistics were paused (key-mode sweep) has no
         * edge: close the hold now instead of reporting the control as stuck. */
        if (s->st[i].down && !is_on(&in, i, 0) && !is_on(&in, i, 2)) note_release(s, i);
        if (is_on(&in, i, 1)) note_press(s, i);
        if (is_on(&in, i, 2)) note_release(s, i);
        dstat *d = &s->st[i];
        if (d->down && (int32_t)s->frames - d->down_at >= STUCK_FRAMES) d->stuck = 1;
    }
    int raw_before = s->raw_mode;
    uint32_t cw = (uint32_t)s->spin_cw, ccw = (uint32_t)s->spin_ccw;
    process_raw(s, h);
    /* Hosts without raw events: derive detents from paddle movement. */
    if (!raw_before && !s->raw_mode && in.paddle_delta && cw == (uint32_t)s->spin_cw && ccw == (uint32_t)s->spin_ccw)
        note_detents(s, in.paddle_delta / 512 ? in.paddle_delta / 512 : (in.paddle_delta > 0 ? 1 : -1),
                     s->frames * 16667u);
    if (in.paddle < s->spin_min) s->spin_min = in.paddle;
    if (in.paddle > s->spin_max) s->spin_max = in.paddle;

    /* trackball */
    int dx = in.trackball_dx, dy = in.trackball_dy;
    if (dx < 0) s->ball_left -= dx; else s->ball_right += dx;
    if (dy < 0) s->ball_up -= dy; else s->ball_down += dy;
    s->ball_x += dx;
    s->ball_y += dy;
    int step = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    s->ball_dist += step;
    if (step > s->ball_max_step) s->ball_max_step = step;
    s->ball_dirs = (s->ball_left >= BALL_DIR_COUNTS) | (s->ball_right >= BALL_DIR_COUNTS) << 1 |
                   (s->ball_up >= BALL_DIR_COUNTS) << 2 | (s->ball_down >= BALL_DIR_COUNTS) << 3;
    s->vis_x = (s->vis_x + dx * 0.6f) * 0.93f;
    s->vis_y = (s->vis_y + dy * 0.6f) * 0.93f;
    float r2 = s->vis_x * s->vis_x + s->vis_y * s->vis_y, lim = 46.f;
    if (r2 > lim * lim) {
        float k = lim / sqrtf(r2);
        s->vis_x *= k;
        s->vis_y *= k;
    }
    int tp = (int)(s->frames % TRAIL_N);
    s->trail_x[tp] = (int16_t)s->vis_x;
    s->trail_y[tp] = (int16_t)s->vis_y;
    s->hist_pos = (s->hist_pos + 1) % HIST_N;
    s->spin_hist[s->hist_pos] = in.paddle;
    s->ball_hist[s->hist_pos] = (uint8_t)(step > 255 ? 255 : step);

    /* chords */
    int nav = (in.held & GSG_BTN_SELECT) && (in.held & GSG_BTN_START);
    if (!nav) s->nav_hold = s->nav_latched = 0;
    else if (!s->nav_latched && ++s->nav_hold >= NAV_FRAMES) {
        s->page = (s->page + 1) % PAGE_COUNT;
        s->nav_latched = 1;
        s->nav_hold = 0;
        s->report_saved = 0;
        h->marker(PAGE_NAME[s->page]);
    }
    int rst = (in.keys_held & GSG_KEY_STAR) && (in.keys_held & GSG_KEY_POUND);
    if (!rst) s->reset_hold = s->reset_latched = 0;
    else if (!s->reset_latched && ++s->reset_hold >= RESET_FRAMES) {
        reset_stats(s, &in, 0);
        h->log("Input Lab: statistics reset");
    }

    /* lights page: keypad picks a light */
    if (s->page == PAGE_LIGHTS) {
        for (int k = 0; k <= 9; k++)
            if (in.keys_pressed & GSG_KEY(k)) {
                if (k == 0) s->led_mode = 0;
                else if (k == 9) s->led_mode = 1;
                else { s->led_mode = 2; s->led_sel = k - 1; }
            }
    }

    /* summary */
    s->done_confirmed = s->done_pending = s->total_confirmed = s->total_pending = 0;
    s->chatter_total = s->bounce_total = s->phantom_total = s->stuck_total = s->boot_total = 0;
    for (int i = 0; i < N_CHECK; i++) {
        int pending = i < N_DIG ? CTL[i].pending : 0;
        int done = i < N_DIG ? (s->st[i].presses && s->st[i].releases)
                 : i == I_TRACKBALL ? s->ball_dirs == 15
                 : (s->spin_cw >= SPIN_DETENTS && s->spin_ccw >= SPIN_DETENTS);
        if (pending) { s->total_pending++; s->done_pending += done; }
        else { s->total_confirmed++; s->done_confirmed += done; }
    }
    for (int i = 0; i < N_DIG; i++) {
        dstat *d = &s->st[i];
        s->chatter_total += (int32_t)d->chatter;
        s->bounce_total += (int32_t)d->bounce;
        s->phantom_total += (int32_t)d->phantom;
        s->stuck_total += d->stuck;
        s->boot_total += d->at_boot;
    }
    s->issues = s->chatter_total + s->bounce_total + s->stuck_total + s->boot_total + s->spin_blips;
}

/* ---- lights ------------------------------------------------------------------------- */
static void drive_lights(state *s, const gsg_host *h, const gsg_input *in)
{
    uint8_t lv[GSG_LED_COUNT];
    memset(lv, 0, sizeof lv);
    if (s->page == PAGE_LIGHTS) {
        s->led_t++;
        if (s->led_mode == 1) memset(lv, 255, sizeof lv);
        else if (s->led_mode == 2) lv[s->led_sel] = 255;
        else {
            /* Chase: each light ramps up and down over one second, then all on. */
            int cycle = 60 * (GSG_LED_COUNT + 1), t = s->led_t % cycle, which = t / 60, ph = t % 60;
            int level = ph < 30 ? ph * 255 / 29 : (59 - ph) * 255 / 29;
            if (which < GSG_LED_COUNT) { lv[which] = (uint8_t)level; s->led_sel = which; }
            else memset(lv, 255, sizeof lv);
        }
    } else {
        /* Follow mode: a group glows while any of its controls is down. */
        for (int i = 0; i < N_DIG; i++)
            if (CTL[i].led != NO_LED && is_on(in, i, 0)) lv[CTL[i].led] = 255;
        if (in->trackball_dx || in->trackball_dy) lv[GSG_LED_TRACKBALL] = 255;
        if (in->paddle_delta) lv[GSG_LED_PADDLE] = 255;
        for (int i = 0; i < GSG_LED_COUNT; i++)
            if (lv[i] < s->led_level[i]) lv[i] = (uint8_t)(s->led_level[i] * 7 / 8);   /* fade out */
    }
    for (int i = 0; i < GSG_LED_COUNT; i++) {
        s->led_level[i] = lv[i];
        h->led_set(i, lv[i]);
    }
}

/* ---- audio ------------------------------------------------------------------------- */
static void audio(state *s, const gsg_host *h)
{
    int16_t buf[GSG_AUDIO_FRAMES_PER_TICK * 2];
    for (int i = 0; i < GSG_AUDIO_FRAMES_PER_TICK; i++) {
        int16_t v = 0;
        if (s->tone_len > 0) {
            s->phase += (s->tone_hz << 16) / GSG_AUDIO_RATE;
            int env = 1400 * (GSG_AUDIO_FRAMES_PER_TICK * s->tone_len - i) / (GSG_AUDIO_FRAMES_PER_TICK * 3);
            v = (int16_t)((s->phase & 0x8000) ? env : -env);
        }
        buf[i * 2] = buf[i * 2 + 1] = v;
    }
    if (s->tone_len > 0) s->tone_len--;
    h->audio_push(buf, GSG_AUDIO_FRAMES_PER_TICK);
}

/* ---- key-mode sweep (hardware only) ------------------------------------------------------
 * Firmware key modes decide which codes the built-in controls send. The sweep
 * applies each candidate mode in turn, asks the tester to use spinner, keypad
 * and A, records what arrives, and restores the mode it found. Results go on
 * the Key Modes page and in the report. Statistics pause while it runs, so
 * presses made for the sweep do not count as test presses. */
#define SWEEP_SETTLE 45            /* frames after a mode change before counting */
#define SWEEP_WINDOW (8 * 60)      /* frames of counting per mode                */
#define MANUAL_REVERT (20 * 60)    /* manual mode reverts unless A confirms it   */
#define SWEEP_OTHER 6
static const int SWEEP_MODES[] = {12, 18, 21, 25};
#define SWEEP_N ((int)(sizeof SWEEP_MODES / sizeof SWEEP_MODES[0]))

typedef struct {
    int mode, applied, keys_nodes;
    uint32_t spin, keypad, star_pound, buttons, other;
    int n_other;
    uint16_t other_type[SWEEP_OTHER], other_code[SWEEP_OTHER], other_dev[SWEEP_OTHER];
} sweep_row;

static struct {
    int running, step, t, done;
    sweep_row row[SWEEP_N];
    int sel, manual_left;           /* manual mode: selected number, frames to revert */
} SW = {0, 0, 0, 0, {{0}}, 12, 0};

static int is_keypad_code(uint16_t c)
{
    return (c >= 71 && c <= 73) || (c >= 75 && c <= 77) || (c >= 79 && c <= 82);
}

static void sweep_note(sweep_row *row, const gsg_raw_event *e, int det)
{
    if (det) { row->spin += (uint32_t)(det < 0 ? -det : det); return; }   /* REL_X or ABS_Z spinner */
    if (e->type == 1 && e->value != 1) return;   /* count presses, not releases or repeats */
    if (e->type == 1 && e->source == GSG_RAW_SRC_KEYS && is_keypad_code(e->code)) { row->keypad++; return; }
    if (e->type == 1 && e->source == GSG_RAW_SRC_KEYS && (e->code == 10 || e->code == 11)) { row->star_pound++; return; }
    if (e->type == 1 && ctl_for_code(e->code) >= 0) { row->buttons++; return; }
    if (e->source == GSG_RAW_SRC_TRACKBALL) return;
    row->other++;
    for (int i = 0; i < row->n_other; i++)
        if (row->other_type[i] == e->type && row->other_code[i] == e->code && row->other_dev[i] == e->device) return;
    if (row->n_other < SWEEP_OTHER) {
        row->other_type[row->n_other] = e->type;
        row->other_code[row->n_other] = e->code;
        row->other_dev[row->n_other++] = e->device;
    }
}

static void sweep_start(const gsg_host *h)
{
    memset(SW.row, 0, sizeof SW.row);
    SW.running = 1;
    SW.step = 0;
    SW.t = 0;
    SW.done = 0;
    SW.manual_left = 0;
    h->log("Input Lab: key-mode sweep started (found mode %d)", IL.key_mode_found);
}

/* One frame of the sweep; returns 1 while it runs. */
static int sweep_tick(const gsg_host *h)
{
    if (!SW.running) return 0;
    sweep_row *row = &SW.row[SW.step];
    if (SW.t == 0) {
        row->mode = SWEEP_MODES[SW.step];
        row->applied = il_write_key_mode(row->mode) && IL.key_mode == row->mode;
    }
    if (SW.t == SWEEP_SETTLE) {
        row->keys_nodes = 0;
        for (int i = 0; i < IL.nn; i++) row->keys_nodes += IL.n[i].source == GSG_RAW_SRC_KEYS;
    }
    if (SW.t >= SWEEP_SETTLE)
        for (int k = 0; k < IL.nev; k++) sweep_note(row, &IL.ev[k], IL.det[k]);
    if (++SW.t >= SWEEP_SETTLE + SWEEP_WINDOW) {
        h->log("Input Lab: key mode %d: spinner %u, keypad %u, */# %u, buttons %u, other %u", row->mode, row->spin,
               row->keypad, row->star_pound, row->buttons, row->other);
        SW.t = 0;
        if (++SW.step >= SWEEP_N) {
            SW.running = 0;
            SW.done = 1;
            if (IL.key_mode_found >= 0) il_write_key_mode(IL.key_mode_found);
            h->log("Input Lab: key-mode sweep done; mode %d restored", IL.key_mode);
        }
    }
    return 1;
}

/* Key Modes page controls (outside a sweep): L1 sweeps; Left/Right pick a
 * mode; A applies it, and A again in that mode keeps it; B restores. */
static void modes_controls(const gsg_host *h, const gsg_input *in)
{
    if (!IL.active || IL.key_mode_found < 0) return;
    if (in->pressed & GSG_BTN_L1) { sweep_start(h); return; }
    if (in->pressed & GSG_BTN_LEFT) SW.sel = SW.sel > 0 ? SW.sel - 1 : 63;
    if (in->pressed & GSG_BTN_RIGHT) SW.sel = SW.sel < 63 ? SW.sel + 1 : 0;
    if (in->pressed & GSG_BTN_A) {
        if (SW.manual_left && IL.key_mode == SW.sel) SW.manual_left = 0;   /* A works here: keep */
        else if (il_write_key_mode(SW.sel)) SW.manual_left = SW.sel == IL.key_mode_found ? 0 : MANUAL_REVERT;
    }
    if (in->pressed & GSG_BTN_B) { il_write_key_mode(IL.key_mode_found); SW.manual_left = 0; }
}

static void modes_revert_tick(void)
{
    if (SW.manual_left && --SW.manual_left == 0) il_write_key_mode(IL.key_mode_found);
}

/* ---- report (shared by screen and file) ----------------------------------------------- */
typedef struct { char *p; size_t left; } sbuf;
static void put(sbuf *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b->p, b->left, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= b->left) n = b->left ? (int)b->left - 1 : 0;
    b->p += n;
    b->left -= (size_t)n;
}

static const char *raw_mode_name(const state *s)
{
    return s->raw_mode == 3 ? "direct evdev" : s->raw_mode == 1 ? "hardware evdev via host"
         : s->raw_mode == 2 ? "simulated" : "not provided by host";
}

static const char *verdict(const state *s)
{
    if (s->issues) return "FAULTS FOUND";
    if (s->done_confirmed < s->total_confirmed) return "INCOMPLETE";
    return "PASS";
}

static void build_report(const state *s, const gsg_host *h, char *out, size_t size, int brief)
{
    sbuf b = {out, size};
    out[0] = 0;
    uint32_t sec = s->frames / 60;
    put(&b, "AGSGE Input Lab report\n");
    put(&b, "host %s, raw events: %s, test time %u:%02u\n", h->host_name, raw_mode_name(s), sec / 60, sec % 60);
    put(&b, "VERDICT: %s\n", verdict(s));
    put(&b, "confirmed inputs exercised %d/%d, pending-verification inputs %d/%d\n", s->done_confirmed,
        s->total_confirmed, s->done_pending, s->total_pending);
    put(&b, "\nNot yet exercised:");
    int any = 0;
    for (int i = 0; i < N_DIG; i++)
        if (!(s->st[i].presses && s->st[i].releases)) { put(&b, "%s %s%s", any ? "," : "", CTL[i].name, CTL[i].pending ? "?" : ""); any = 1; }
    if (s->ball_dirs != 15) { put(&b, "%s Trackball(%s%s%s%s)", any ? "," : "", s->ball_dirs & 1 ? "" : "L",
                                  s->ball_dirs & 2 ? "" : "R", s->ball_dirs & 4 ? "" : "U", s->ball_dirs & 8 ? "" : "D"); any = 1; }
    if (s->spin_cw < SPIN_DETENTS || s->spin_ccw < SPIN_DETENTS) { put(&b, "%s Spinner", any ? "," : ""); any = 1; }
    put(&b, "%s\n", any ? "" : " none");
    put(&b, "(? = control not confirmed on hardware; it may not exist)\n");

    put(&b, "\nIssues:\n");
    int issues = 0;
    for (int i = 0; i < N_DIG; i++) {
        const dstat *d = &s->st[i];
        if (!(d->chatter || d->bounce || d->stuck || d->at_boot || d->phantom)) continue;
        put(&b, "  %-8s", CTL[i].name);
        if (d->chatter) put(&b, " chatter x%u", d->chatter);
        if (d->bounce) put(&b, " bounce x%u", d->bounce);
        if (d->stuck) put(&b, " held >10s");
        if (d->at_boot) put(&b, " held at start");
        if (d->phantom) put(&b, " near-volume press x%u", d->phantom);
        put(&b, "\n");
        issues++;
    }
    if (s->spin_blips) { put(&b, "  Spinner  direction blips x%d\n", s->spin_blips); issues++; }
    if (!issues) put(&b, "  none\n");

    put(&b, "\nTrackball: L%d R%d U%d D%d counts, distance %d, largest step %d\n", s->ball_left, s->ball_right,
        s->ball_up, s->ball_down, s->ball_dist, s->ball_max_step);
    put(&b, "Spinner: %d detents clockwise, %d counter-clockwise, multi-detent events %d, blips %d, range %d..%d\n",
        s->spin_cw, s->spin_ccw, s->spin_big, s->spin_blips, s->spin_min, s->spin_max);

    put(&b, "\nUnrecognised raw codes (%u events):\n", s->raw_unmapped);
    int u = 0;
    for (int i = 0; i < UNK_N; i++) {
        const unknown_code *c = &s->unk[i];
        if (!c->used) continue;
        const char *dn = dev_name(h, c->device);
        const char *cn = code_name(c->type, c->code);
        put(&b, "  dev %u '%s' %s %u %s x%u values %d..%d\n", c->device, dn ? dn : "?", type_name(c->type), c->code,
            cn ? cn : "", c->count, c->vmin, c->vmax);
        u++;
    }
    if (!u) put(&b, "  none\n");

    if (IL.active) {
        if (IL.key_mode_found < 0) put(&b, "\nKey mode: unavailable (no %s)\n", IL_KEY_MODE_PATH);
        else put(&b, "\nKey mode: %d at start, %d now\n", IL.key_mode_found, IL.key_mode);
        if (SW.done) {
            put(&b, "Key mode sweep (presses counted in %d s per mode):\n", SWEEP_WINDOW / 60);
            put(&b, "  mode applied keys-nodes spinner keypad */# buttons other\n");
            for (int i = 0; i < SWEEP_N; i++) {
                const sweep_row *w = &SW.row[i];
                put(&b, "  %4d %7s %10d %7u %6u %3u %7u %5u", w->mode, w->applied ? "yes" : "NO", w->keys_nodes, w->spin,
                    w->keypad, w->star_pound, w->buttons, w->other);
                for (int k = 0; k < w->n_other; k++) {
                    const char *cn = code_name(w->other_type[k], w->other_code[k]);
                    put(&b, " %s%s:%u", k ? "" : " [", type_name(w->other_type[k]), w->other_code[k]);
                    if (cn) put(&b, "(%s)", cn);
                }
                put(&b, "%s\n", w->n_other ? " ]" : "");
            }
        }
    }

    if (brief) return;
    put(&b, "\nControl   evdev code      presses hold-max-ms hold-min-ms chatter bounce near-vol\n");
    for (int i = 0; i < N_DIG; i++) {
        const dstat *d = &s->st[i];
        const char *cn = CTL[i].code == CODE_UNKNOWN ? "unknown" : code_name(1, CTL[i].code);
        put(&b, "%-8s%c %-15s %7u %11d %11d %7u %6u %8u\n", CTL[i].name, CTL[i].pending ? '?' : ' ', cn ? cn : "?",
            d->presses, frames_ms(d->longest), d->shortest < 0 ? 0 : frames_ms(d->shortest), d->chatter, d->bounce,
            d->phantom);
    }
}

static void save_report(state *s, const gsg_host *h)
{
    static const char name[] = "inputlab-report.txt";
    char path[1024], text[8192];
    snprintf(path, sizeof path, "%s/%s", h->data_dir ? h->data_dir : ".", name);
    build_report(s, h, text, sizeof text, 0);
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
        h->log("Input Lab: report saved to %s", path);
        s->report_saved = 1;
    } else {
        h->log("Input Lab: cannot write %s", path);
        s->report_saved = -1;
    }
}

/* ---- drawing ----------------------------------------------------------------------- */
static int ctl_issue(const state *s, int i)
{
    const dstat *d = &s->st[i];
    return d->chatter || d->bounce || d->stuck || d->at_boot;
}

/* A control tile: fill shows live state, outline shows history. */
static void tile(gsgfx *g, const state *s, const gsg_input *in, int i, int x, int y, int w, int h, const char *label)
{
    int held = is_on(in, i, 0) && !(i == I_A && s->a_from_ball);
    int done = s->st[i].presses && s->st[i].releases;
    int bad = ctl_issue(s, i);
    uint16_t fill = held ? C_HELD : done ? C_OKFILL : C_PANEL;
    uint16_t edge = bad ? C_BAD : held ? C_HELD : done ? C_OK : CTL[i].pending ? C_PEND : C_EDGE;
    gsgfx_rect(g, x, y, w, h, fill, 255);
    gsgfx_frame(g, x, y, w, h, edge);
    if (bad || CTL[i].pending) gsgfx_frame(g, x + 1, y + 1, w - 2, h - 2, edge);
    if (held) gsgfx_glow(g, x + w / 2, y + h / 2, (w > h ? w : h) * 3 / 4, gsg_rgb(10, 40, 50));
    const char *t = label ? label : CTL[i].name;
    int tw = gsgfx_text_width(t, 1);
    gsgfx_text(g, x + (w - tw) / 2, y + (h - 8) / 2, 1, held ? gsg_rgb(0, 0, 0) : done ? C_TEXT : C_DIM, t);
    if (CTL[i].pending && w >= 40) gsgfx_text(g, x + w - 9, y + 2, 1, C_PEND, "?");
    if (bad) gsgfx_text(g, x + 2, y + 2, 1, C_BAD, "!");
    if (s->st[i].presses && w >= 30) {
        char n[12];
        snprintf(n, sizeof n, "%u", s->st[i].presses > 999 ? 999 : s->st[i].presses);
        gsgfx_text(g, x + w - gsgfx_text_width(n, 1) - 2, y + h - 9, 1, held ? gsg_rgb(0, 40, 60) : C_DIM, n);
    }
}

static void panel(gsgfx *g, int x, int y, int w, int h, const char *title)
{
    gsgfx_rect(g, x, y, w, h, C_PANEL, 255);
    gsgfx_frame(g, x, y, w, h, C_EDGE);
    if (title) gsgfx_text(g, x + 8, y + 6, 1, C_DIM, title);
}

static void sparkline_i16(gsgfx *g, int x, int y, int w, int h, const int16_t *v, int pos, uint16_t c)
{
    int prev_y = -1;
    for (int k = 0; k < w; k++) {
        int idx = (pos - (w - 1 - k) * HIST_N / w + HIST_N * 4) % HIST_N;
        int yy = y + h / 2 - (int)v[idx] * (h / 2 - 1) / 32768;
        if (prev_y >= 0) gsgfx_line(g, x + k - 1, prev_y, x + k, yy, c, 0);
        prev_y = yy;
    }
}

static void bars_u8(gsgfx *g, int x, int y, int w, int h, const uint8_t *v, int pos, uint16_t c)
{
    for (int k = 0; k < w; k += 2) {
        int idx = (pos - (w - 1 - k) * HIST_N / w + HIST_N * 4) % HIST_N;
        int bh = v[idx] * h / 64;
        if (bh > h) bh = h;
        if (bh) gsgfx_rect(g, x + k, y + h - bh, 1, bh, c, 255);
    }
}

static void header(gsgfx *g, const state *s, const gsg_host *h)
{
    gsgfx_text(g, 20, 12, 3, C_TEXT, "INPUT LAB");
    gsgfx_textf(g, 250, 14, 1, C_DIM, "page %d/%d", s->page + 1, PAGE_COUNT);
    gsgfx_text(g, 250, 26, 2, C_HELD, PAGE_NAME[s->page]);
    uint32_t sec = s->frames / 60;
    gsgfx_textf(g, 640, 12, 1, C_DIM, "host %s   time %u:%02u", h->host_name, sec / 60, sec % 60);
    gsgfx_textf(g, 640, 24, 1, s->raw_mode == 1 || s->raw_mode == 3 ? C_OK : s->raw_mode == 2 ? C_WARN : C_DIM, "raw events: %s",
                raw_mode_name(s));
    const char *v = verdict(s);
    uint16_t vc = s->issues ? C_BAD : s->done_confirmed < s->total_confirmed ? C_WARN : C_OK;
    gsgfx_textf(g, 640, 36, 1, vc, "%s", v);

    /* progress bar: confirmed inputs, then pending ones */
    int x = 20, y = 54, w = 984;
    gsgfx_rect(g, x, y, w, 10, C_PANEL, 255);
    int wc = w * 31 / 37, wp = w - wc - 4;
    if (s->total_confirmed) gsgfx_rect(g, x, y, wc * s->done_confirmed / s->total_confirmed, 10, C_OK, 255);
    if (s->total_pending) gsgfx_rect(g, x + wc + 4, y, wp * s->done_pending / s->total_pending, 10, C_PEND, 255);
    gsgfx_frame(g, x, y, wc, 10, C_EDGE);
    gsgfx_frame(g, x + wc + 4, y, wp, 10, C_EDGE);
    gsgfx_textf(g, x, y + 14, 1, C_DIM, "confirmed inputs exercised %d/%d", s->done_confirmed, s->total_confirmed);
    gsgfx_textf(g, x + wc + 4, y + 14, 1, C_PEND, "pending %d/%d", s->done_pending, s->total_pending);
}

static void footer(gsgfx *g, const state *s)
{
    int y = 582;
    gsgfx_rect(g, 0, y - 6, GSG_SCREEN_W, 1, C_EDGE, 255);
    gsgfx_text(g, 20, y, 1, C_DIM, "hold SELECT+START: next page    hold * + #: reset    hold HOME: exit (device)");
    if (s->nav_hold) gsgfx_rect(g, 20, y + 10, 200 * s->nav_hold / NAV_FRAMES, 3, C_HELD, 255);
    if (s->reset_hold) gsgfx_rect(g, 300, y + 10, 200 * s->reset_hold / RESET_FRAMES, 3, C_WARN, 255);
    gsgfx_text(g, 760, y, 1, C_DIM, "legend:");
    gsgfx_rect(g, 820, y - 1, 9, 9, C_HELD, 255);
    gsgfx_text(g, 832, y, 1, C_DIM, "held");
    gsgfx_frame(g, 870, y - 1, 9, 9, C_OK);
    gsgfx_text(g, 882, y, 1, C_DIM, "done");
    gsgfx_frame(g, 920, y - 1, 9, 9, C_PEND);
    gsgfx_text(g, 932, y, 1, C_PEND, "?pend");
    gsgfx_text(g, 978, y, 1, C_BAD, "!bad");
}

static void draw_overview(gsgfx *g, const state *s, const gsg_input *in)
{
    panel(g, 20, 84, 650, 480, "CONTROLS (schematic)");
    /* shoulders */
    tile(g, s, in, I_L2, 34, 104, 64, 24, NULL);
    tile(g, s, in, I_L1, 104, 104, 64, 24, NULL);
    tile(g, s, in, I_R1, 522, 104, 64, 24, NULL);
    tile(g, s, in, I_R2, 592, 104, 64, 24, NULL);
    /* D-pad */
    int dx = 104, dy = 210, a = 30;
    tile(g, s, in, I_UP, dx - a / 2, dy - a * 3 / 2, a, a, "U");
    tile(g, s, in, I_DOWN, dx - a / 2, dy + a / 2, a, a, "D");
    tile(g, s, in, I_LEFT, dx - a * 3 / 2, dy - a / 2, a, a, "L");
    tile(g, s, in, I_RIGHT, dx + a / 2, dy - a / 2, a, a, "R");
    gsgfx_rect(g, dx - a / 2, dy - a / 2, a, a, C_EDGE, 255);
    /* ABXY: X top, A right, B bottom, Y left */
    int bx = 588, by = 210;
    tile(g, s, in, I_X, bx - 16, by - 50, 32, 30, NULL);
    tile(g, s, in, I_A, bx + 20, by - 15, 32, 30, NULL);
    tile(g, s, in, I_B, bx - 16, by + 20, 32, 30, NULL);
    tile(g, s, in, I_Y, bx - 52, by - 15, 32, 30, NULL);

    /* trackball */
    int tx = 262, ty = 210, tr = 58;
    int ball_done = s->ball_dirs == 15;
    gsgfx_disc(g, tx, ty, tr, C_PANEL, 255);
    gsgfx_circle(g, tx, ty, tr, ball_done ? C_OK : C_EDGE);
    gsgfx_circle(g, tx, ty, tr - 1, ball_done ? C_OK : C_EDGE);
    for (int k = 0; k < TRAIL_N; k++) {
        int idx = (int)((s->frames + 1 + (uint32_t)k) % TRAIL_N);
        gsgfx_disc(g, tx + s->trail_x[idx], ty + s->trail_y[idx], 2, gsgfx_scale(C_HELD, 40 + k * 6), 255);
    }
    int moving = in->trackball_dx || in->trackball_dy;
    if (moving) gsgfx_glow(g, tx + (int)s->vis_x, ty + (int)s->vis_y, 24, gsg_rgb(20, 70, 90));
    gsgfx_disc(g, tx + (int)s->vis_x, ty + (int)s->vis_y, 7, moving ? C_HELD : C_TEXT, 255);
    /* direction ticks */
    uint16_t dc[4];
    for (int k = 0; k < 4; k++) dc[k] = (s->ball_dirs >> k) & 1 ? C_OK : C_EDGE;
    gsgfx_rect(g, tx - tr - 8, ty - 8, 4, 16, dc[0], 255);
    gsgfx_rect(g, tx + tr + 4, ty - 8, 4, 16, dc[1], 255);
    gsgfx_rect(g, tx - 8, ty - tr - 8, 16, 4, dc[2], 255);
    gsgfx_rect(g, tx - 8, ty + tr + 4, 16, 4, dc[3], 255);
    gsgfx_text(g, tx - 36, ty + tr + 10, 1, ball_done ? C_OK : C_DIM, "TRACKBALL");

    /* spinner */
    int px = 420, py = 210, pr = 52;
    int spin_done = s->spin_cw >= SPIN_DETENTS && s->spin_ccw >= SPIN_DETENTS;
    gsgfx_disc(g, px, py, pr, C_PANEL, 255);
    gsgfx_circle(g, px, py, pr, spin_done ? C_OK : C_EDGE);
    /* detent ring: one notch per 512 units, so a full turn of the drawing is 64 detents */
    float ang = (float)in->paddle / 512.f * (6.2831853f / 64.f) - 1.5707963f;
    for (int k = 0; k < 64; k += 4) {
        float t = k * (6.2831853f / 64.f);
        int nx = (int)((pr - 6) * cosf(t)), ny = (int)((pr - 6) * sinf(t));
        gsgfx_pixel(g, px + nx, py + ny, C_DIM);
    }
    int ex = px + (int)((pr - 10) * cosf(ang)), ey = py + (int)((pr - 10) * sinf(ang));
    gsgfx_line(g, px, py, ex, ey, in->paddle_delta ? C_HELD : C_TEXT, 0);
    gsgfx_disc(g, ex, ey, 4, in->paddle_delta ? C_HELD : C_TEXT, 255);
    gsgfx_disc(g, px, py, 5, C_EDGE, 255);
    gsgfx_text(g, px - 28, py + pr + 10, 1, spin_done ? C_OK : C_DIM, "SPINNER");
    gsgfx_textf(g, px - 60, py + pr + 26, 1, C_DIM, "ccw %3d  cw %3d", s->spin_ccw, s->spin_cw);

    /* centre row */
    tile(g, s, in, I_SELECT, 34, 330, 74, 24, NULL);
    tile(g, s, in, I_START, 114, 330, 74, 24, NULL);
    tile(g, s, in, I_HOME, 194, 330, 74, 24, NULL);
    tile(g, s, in, I_COIN, 274, 330, 74, 24, NULL);
    tile(g, s, in, I_VOLDN, 354, 330, 74, 24, NULL);
    tile(g, s, in, I_VOLUP, 434, 330, 74, 24, NULL);
    tile(g, s, in, I_THUMBL, 514, 330, 70, 24, NULL);
    tile(g, s, in, I_THUMBR, 590, 330, 70, 24, NULL);
    tile(g, s, in, I_BALLL, 222, 292, 24, 20, "L");
    tile(g, s, in, I_BALLM, 250, 292, 24, 20, "M");
    tile(g, s, in, I_BALLR, 278, 292, 24, 20, "R");
    gsgfx_text(g, 214, 316, 1, C_DIM, "ball btns");

    /* keypad */
    static const int order[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
    static const char *lab[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
    gsgfx_text(g, 34, 370, 1, C_DIM, "KEYPAD");
    for (int k = 0; k < 12; k++) {
        int col = k % 3, row = k / 3;
        tile(g, s, in, I_KEY0 + order[k], 34 + col * 50, 384 + row * 42, 44, 36, lab[k]);
    }

    /* checklist */
    gsgfx_text(g, 210, 370, 1, C_DIM, "CHECKLIST");
    for (int i = 0; i < N_CHECK; i++) {
        int col = i % 4, row = i / 4;
        int x = 210 + col * 112, y = 384 + row * 18;
        const char *nm = i < N_DIG ? CTL[i].name : i == I_TRACKBALL ? "Trackball" : "Spinner";
        int pending = i < N_DIG && CTL[i].pending;
        int done = i < N_DIG ? (s->st[i].presses && s->st[i].releases) : i == I_TRACKBALL ? ball_done : spin_done;
        int bad = i < N_DIG ? ctl_issue(s, i) : i == I_SPINNER ? s->spin_blips > 0 : 0;
        uint16_t c = bad ? C_BAD : done ? C_OK : pending ? C_PEND : C_DIM;
        gsgfx_frame(g, x, y, 10, 10, c);
        if (done) gsgfx_rect(g, x + 2, y + 2, 6, 6, c, 255);
        gsgfx_textf(g, x + 14, y + 1, 1, c, "%s%s", nm, pending ? "?" : "");
    }

    /* right column: live numbers and alerts */
    panel(g, 684, 84, 320, 140, "TRACKBALL");
    gsgfx_textf(g, 696, 102, 1, C_TEXT, "now   dx %+4d  dy %+4d", in->trackball_dx, in->trackball_dy);
    gsgfx_textf(g, 696, 114, 1, C_TEXT, "total x %+6d  y %+6d", s->ball_x, s->ball_y);
    gsgfx_textf(g, 696, 126, 1, C_TEXT, "distance %d   max step %d", s->ball_dist, s->ball_max_step);
    gsgfx_textf(g, 696, 138, 1, C_DIM, "counts L%d R%d U%d D%d", s->ball_left, s->ball_right, s->ball_up, s->ball_down);
    bars_u8(g, 696, 154, 296, 60, s->ball_hist, s->hist_pos, C_HELD);
    gsgfx_frame(g, 694, 152, 300, 64, C_EDGE);

    panel(g, 684, 232, 320, 140, "SPINNER (SDK paddle)");
    gsgfx_textf(g, 696, 250, 1, C_TEXT, "position %+6d   delta %+6d", in->paddle, in->paddle_delta);
    gsgfx_textf(g, 696, 262, 1, C_TEXT, "seen %+6d .. %+6d", s->spin_min, s->spin_max);
    gsgfx_textf(g, 696, 274, 1, s->spin_blips ? C_BAD : C_DIM, "multi-detent %d   blips %d", s->spin_big, s->spin_blips);
    sparkline_i16(g, 696, 290, 296, 72, s->spin_hist, s->hist_pos, C_HELD);
    gsgfx_frame(g, 694, 288, 300, 76, C_EDGE);
    gsgfx_rect(g, 695, 326, 298, 1, C_EDGE, 255);

    panel(g, 684, 380, 320, 184, "ALERTS");
    int y = 398, lines = 0;
    for (int i = 0; i < N_DIG && lines < 12; i++) {
        const dstat *d = &s->st[i];
        if (d->down && (int32_t)s->frames - d->down_at > 120) {
            gsgfx_textf(g, 696, y, 1, d->stuck ? C_BAD : C_WARN, "%s held %d.%d s%s", CTL[i].name,
                        ((int32_t)s->frames - d->down_at) / 60, ((int32_t)s->frames - d->down_at) % 60 / 6,
                        d->stuck ? "  STUCK?" : "");
            y += 12; lines++;
        }
        if (ctl_issue(s, i) && lines < 12) {
            gsgfx_textf(g, 696, y, 1, C_BAD, "%s: chatter %u bounce %u%s%s", CTL[i].name, d->chatter, d->bounce,
                        d->stuck ? " stuck" : "", d->at_boot ? " held-at-start" : "");
            y += 12; lines++;
        }
        if (d->phantom && lines < 12) {
            gsgfx_textf(g, 696, y, 1, C_WARN, "%s pressed near volume key x%u", CTL[i].name, d->phantom);
            y += 12; lines++;
        }
    }
    if (s->spin_blips && lines < 12) { gsgfx_textf(g, 696, y, 1, C_BAD, "spinner direction blips x%d", s->spin_blips); y += 12; lines++; }
    if (s->raw_unmapped && lines < 12) { gsgfx_textf(g, 696, y, 1, C_PEND, "%u unrecognised raw events: see page 2", s->raw_unmapped); y += 12; lines++; }
    if (!lines) gsgfx_text(g, 696, y, 1, C_DIM, "none");
}

static void draw_events(gsgfx *g, const state *s, const gsg_host *h)
{
    panel(g, 20, 84, 600, 480, "RAW EVENT LOG (newest first)");
    gsgfx_text(g, 32, 100, 1, C_DIM, "frame    +ms  dev type code               value  input");
    int y = 114;
    uint32_t newer_t = 0;
    for (int k = 0; k < LOG_N && y < 552; k++) {
        int idx = (s->log_pos - 1 - k + LOG_N * 2) % LOG_N;
        const logent *l = &s->log[idx];
        if (!l->type) break;
        const char *cn = code_name(l->type, l->code);
        char cbuf[24];
        if (!cn) { snprintf(cbuf, sizeof cbuf, "code %u", l->code); cn = cbuf; }
        int ci = l->type == 1 ? ctl_for_code(l->code) : -1;
        const char *what = !(l->flags & GSG_RAW_MAPPED) ? "UNRECOGNISED"
                         : ci >= 0 ? CTL[ci].name
                         : l->source == GSG_RAW_SRC_KEYS && ((l->type == 2 && l->code == 0) || (l->type == 3 && l->code == 2))
                               ? "spinner"
                         : l->type == 2 ? "trackball" : "mapped";
        int gap = k && newer_t ? (int)((newer_t - l->time_us) / 1000) : 0;
        newer_t = l->time_us;
        uint16_t c = !(l->flags & GSG_RAW_MAPPED) ? C_PEND : C_TEXT;
        gsgfx_textf(g, 32, y, 1, c, "%6u %5d  %3u  %s  %-18s %+6d  %s", l->frame, gap, l->device, type_name(l->type),
                    cn, l->value, what);
        y += 11;
    }
    if (!s->raw_total)
        gsgfx_text(g, 32, y, 1, C_DIM, s->raw_mode ? "press or move any control" : "this host does not report raw events");

    panel(g, 632, 84, 372, 260, "UNRECOGNISED CODES");
    gsgfx_text(g, 644, 100, 1, C_DIM, "Coin is unconfirmed. Press it here: a new");
    gsgfx_text(g, 644, 110, 1, C_DIM, "code below names its device and code.");
    y = 128;
    int any = 0;
    for (int i = 0; i < UNK_N && y < 336; i++) {
        const unknown_code *u = &s->unk[i];
        if (!u->used) continue;
        const char *dn = dev_name(h, u->device);
        const char *cn = code_name(u->type, u->code);
        gsgfx_textf(g, 644, y, 1, C_PEND, "dev %u %.18s", u->device, dn ? dn : "?");
        gsgfx_textf(g, 644, y + 10, 1, C_TEXT, "  %s %u %s x%u  %d..%d", type_name(u->type), u->code, cn ? cn : "",
                    u->count, u->vmin, u->vmax);
        y += 24;
        any = 1;
    }
    if (!any) gsgfx_text(g, 644, y, 1, C_DIM, "none yet");

    panel(g, 632, 352, 372, 212, "FEED");
    gsgfx_textf(g, 644, 370, 1, C_TEXT, "source: %s", raw_mode_name(s));
    gsgfx_textf(g, 644, 382, 1, C_TEXT, "events %u   unrecognised %u", s->raw_total, s->raw_unmapped);
    gsgfx_text(g, 644, 400, 1, C_DIM, "Spinner: ABS_Z 0..80 wrapping (mode 12) or");
    gsgfx_text(g, 644, 410, 1, C_DIM, "REL_X detents (mode 25) on agpio-keys.");
    gsgfx_text(g, 644, 426, 1, C_DIM, "Raw timing finds switch bounce that is");
    gsgfx_text(g, 644, 436, 1, C_DIM, "too fast for 60 Hz frames (<15 ms).");
    if (s->raw_mode == 2) {
        gsgfx_text(g, 644, 456, 1, C_WARN, "Simulator: events are synthesized from");
        gsgfx_text(g, 644, 466, 1, C_WARN, "input, so they show expected codes only.");
    }
}

static void draw_stats(gsgfx *g, const state *s)
{
    panel(g, 20, 84, 984, 480, NULL);
    gsgfx_text(g, 32, 92, 1, C_DIM,
               "control    evdev code       presses  hold max ms  hold min ms  chatter  bounce  near-vol  state");
    int y = 106;
    for (int i = 0; i < N_DIG; i++) {
        const dstat *d = &s->st[i];
        const char *cn = CTL[i].code == CODE_UNKNOWN ? "unknown" : code_name(1, CTL[i].code);
        const char *st = d->stuck ? "STUCK?" : d->at_boot ? "held at start" : ctl_issue(s, i) ? "FAULT"
                       : d->presses && d->releases ? "ok" : CTL[i].pending ? "pending hw" : "not pressed";
        uint16_t c = ctl_issue(s, i) ? C_BAD : d->presses && d->releases ? C_TEXT : CTL[i].pending ? C_PEND : C_DIM;
        if (i & 1) gsgfx_rect(g, 22, y - 2, 980, 12, gsg_rgb(22, 27, 35), 255);
        gsgfx_textf(g, 32, y, 1, c, "%-9s%c %-15s %8u %12d %12d %8u %7u %9u  %s", CTL[i].name, CTL[i].pending ? '?' : ' ',
                    cn ? cn : "?", d->presses, frames_ms(d->longest), d->shortest < 0 ? 0 : frames_ms(d->shortest),
                    d->chatter, d->bounce, d->phantom, st);
        y += 12;
    }
    gsgfx_textf(g, 32, y + 6, 1, C_DIM, "chatter: re-press within %d frames of a %d-frame tap.  bounce: raw edges < %d ms apart.",
                CHATTER_FRAMES, CHATTER_FRAMES, BOUNCE_US / 1000);
}

static void draw_lights(gsgfx *g, const state *s, const gsg_host *h)
{
    static const char *nm[GSG_LED_COUNT] = {"D-pad", "A B X Y", "Shoulders", "Keypad", "Trackball", "Spinner",
                                            "Start/Select", "Coin"};
    panel(g, 20, 84, 984, 480, NULL);
    gsgfx_text(g, 36, 98, 2, C_TEXT, "SmartGlow light test");
    gsgfx_text(g, 36, 122, 1, C_DIM, "keypad 1-8: hold one light on    9: all on    0: chase (each light ramps up and down, then all)");
    const char *mode = s->led_mode == 0 ? "chase" : s->led_mode == 1 ? "all on" : "single";
    gsgfx_textf(g, 36, 136, 1, C_HELD, "mode: %s", mode);
    for (int i = 0; i < GSG_LED_COUNT; i++) {
        int col = i % 4, row = i / 4;
        int x = 40 + col * 240, y = 160 + row * 150;
        int lv = s->led_level[i];
        int active = s->led_mode == 1 || s->led_sel == i;
        gsgfx_rect(g, x, y, 220, 130, gsg_rgb(14, 17, 23), 255);
        gsgfx_frame(g, x, y, 220, 130, active ? C_HELD : C_EDGE);
        if (lv) gsgfx_glow(g, x + 110, y + 56, 20 + lv / 6, gsgfx_scale(C_HELD, lv));
        gsgfx_disc(g, x + 110, y + 56, 16, gsgfx_scale(C_HELD, 60 + lv * 196 / 255), 255);
        gsgfx_textf(g, x + 10, y + 8, 1, C_DIM, "light %d  key %d", i, i + 1);
        gsgfx_text(g, x + 10, y + 96, 2, active ? C_TEXT : C_DIM, nm[i]);
        gsgfx_rect(g, x + 10, y + 118, 200 * lv / 255, 4, C_HELD, 255);
    }
    gsgfx_text(g, 36, 470, 1, C_WARN, "Light-to-control mapping is UNCONFIRMED except Trackball ring (key_led13).");
    gsgfx_text(g, 36, 482, 1, C_DIM, "On device, gsgrun routes each id through gsg-leds.txt beside this cart. A light that never");
    gsgfx_text(g, 36, 494, 1, C_DIM, "glows usually lacks a line there: map it from --probe output first (see INPUTLAB-CHECKLIST.md).");
    gsgfx_text(g, 36, 506, 1, C_DIM, "Trackball ring never goes fully dark on device, because it also powers the trackball.");
    if (!strcmp(h->host_name, "gsgsim")) gsgfx_text(g, 36, 524, 1, C_DIM, "gsgsim: lights glow on device skin. Press L to see them as the Go would, through gsg-leds.txt.");
}

static void draw_modes(gsgfx *g, const gsg_host *h)
{
    panel(g, 20, 84, 984, 150, "FIRMWARE KEY MODE");
    if (!IL.active || IL.key_mode_found < 0) {
        gsgfx_text(g, 36, 106, 1, C_TEXT, IL.active ? "This unit has no key-mode control at " IL_KEY_MODE_PATH "."
                                                    : "Key modes are a GameStation Go firmware setting.");
        gsgfx_text(g, 36, 120, 1, C_DIM, "This page works when Input Lab runs on the device under gsgrun.");
        (void)h;
        return;
    }
    gsgfx_textf(g, 36, 106, 2, C_HELD, "MODE %d", IL.key_mode);
    gsgfx_textf(g, 200, 110, 1, C_DIM, "found %d at start; restored on exit", IL.key_mode_found);
    if (SW.running) {
        const sweep_row *w = &SW.row[SW.step];
        int left = SWEEP_SETTLE + SWEEP_WINDOW - SW.t;
        gsgfx_textf(g, 36, 136, 2, C_WARN, "SWEEP %d/%d: MODE %d", SW.step + 1, SWEEP_N, SWEEP_MODES[SW.step]);
        gsgfx_text(g, 36, 162, 1, C_TEXT, SW.t < SWEEP_SETTLE ? "switching mode, hands off..."
                   : "Turn spinner both ways, press keypad 1 5 * #, press A and D-pad.");
        gsgfx_rect(g, 36, 180, 940, 8, C_EDGE, 255);
        gsgfx_rect(g, 36, 180, 940 * (SWEEP_SETTLE + SWEEP_WINDOW - left) / (SWEEP_SETTLE + SWEEP_WINDOW), 8, C_WARN, 255);
        gsgfx_textf(g, 36, 198, 1, C_TEXT, "this mode so far: spinner %u  keypad %u  */# %u  buttons %u  other %u",
                    w->spin, w->keypad, w->star_pound, w->buttons, w->other);
    } else {
        gsgfx_text(g, 36, 136, 1, C_TEXT, "L1: sweep modes 12, 18, 21, 25 (about 35 s, then the start mode is restored)");
        gsgfx_textf(g, 36, 150, 1, C_TEXT, "Left/Right: pick mode %d   A: apply   A again in that mode: keep   B: restore %d",
                    SW.sel, IL.key_mode_found);
        if (SW.manual_left)
            gsgfx_textf(g, 36, 168, 1, C_WARN, "mode %d reverts in %d s unless A is pressed", IL.key_mode,
                        (SW.manual_left + 59) / 60);
        gsgfx_text(g, 36, 186, 1, C_DIM, "A mode can silence controls, including Select+Start: manual modes revert by themselves.");
    }

    panel(g, 20, 244, 984, 320, "SWEEP RESULTS (presses and detents per mode)");
    gsgfx_text(g, 36, 264, 1, C_DIM, "mode  applied  agpio nodes  spinner  keypad  * #  buttons  other codes");
    int y = 280;
    for (int i = 0; i < SWEEP_N; i++) {
        const sweep_row *w = &SW.row[i];
        if (!w->mode) continue;
        uint16_t c = !w->applied ? C_BAD : w->spin && w->keypad ? C_OK : C_TEXT;
        gsgfx_textf(g, 36, y, 1, c, "%4d  %7s  %11d  %7u  %6u  %3u  %7u  %u", w->mode, w->applied ? "yes" : "NO",
                    w->keys_nodes, w->spin, w->keypad, w->star_pound, w->buttons, w->other);
        int x = 600;   /* after the 'other' count, which can reach 4 digits */
        for (int k = 0; k < w->n_other && x < 960; k++) {
            const char *cn = code_name(w->other_type[k], w->other_code[k]);
            char buf[40];
            snprintf(buf, sizeof buf, "%s %u%s%s", type_name(w->other_type[k]), w->other_code[k], cn ? " " : "", cn ? cn : "");
            gsgfx_text(g, x, y, 1, C_PEND, buf);
            x += (int)strlen(buf) * 8 + 12;
        }
        y += 16;
    }
    if (y == 280) gsgfx_text(g, 36, y, 1, C_DIM, "no sweep yet");
    gsgfx_text(g, 36, 520, 1, C_DIM, "Green row: spinner and keypad both work in that mode. Other codes are new codes the mode");
    gsgfx_text(g, 36, 532, 1, C_DIM, "sends; the report saves them. Send inputlab-report.txt with the owner checklist.");
}

static void draw_report(gsgfx *g, state *s, const gsg_host *h)
{
    char text[8192];
    if (!s->report_saved) save_report(s, h);
    build_report(s, h, text, sizeof text, 1);
    panel(g, 20, 84, 984, 480, NULL);
    gsgfx_textf(g, 32, 94, 1, s->report_saved > 0 ? C_OK : C_BAD, "%s",
                s->report_saved > 0 ? "Full report with per-control table saved to <data>/inputlab-report.txt"
                                    : "Report could not be saved to data folder");
    const int max_chars = 118;
    int y = 112;
    char *p = text;
    while (*p && y < 552) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        uint16_t c = C_TEXT;
        if (!strncmp(p, "VERDICT", 7)) c = s->issues ? C_BAD : s->done_confirmed < s->total_confirmed ? C_WARN : C_OK;
        else if (p[0] == ' ' && p[1] == ' ') c = C_WARN;
        else if (p[0] == '(') c = C_DIM;
        /* wrap long lines at a comma or space */
        while ((int)strlen(p) > max_chars && y < 552) {
            int cut = max_chars;
            while (cut > 40 && p[cut] != ' ') cut--;
            char keep = p[cut];
            p[cut] = 0;
            gsgfx_text(g, 32, y, 1, c, p);
            p[cut] = keep;
            p += cut + (keep == ' ');
            y += 11;
        }
        gsgfx_text(g, 32, y, 1, c, p);
        y += 11;
        if (!nl) break;
        p = nl + 1;
    }
}

/* ---- cart entry points ----------------------------------------------------------------- */
static void watches(const gsg_host *h)
{
    GSG_WATCH(h, state, page, GSG_WATCH_I32);
    GSG_WATCH(h, state, done_confirmed, GSG_WATCH_I32);
    GSG_WATCH(h, state, total_confirmed, GSG_WATCH_I32);
    GSG_WATCH(h, state, done_pending, GSG_WATCH_I32);
    GSG_WATCH(h, state, total_pending, GSG_WATCH_I32);
    GSG_WATCH(h, state, issues, GSG_WATCH_I32);
    GSG_WATCH(h, state, chatter_total, GSG_WATCH_I32);
    GSG_WATCH(h, state, stuck_total, GSG_WATCH_I32);
    GSG_WATCH(h, state, phantom_total, GSG_WATCH_I32);
    GSG_WATCH(h, state, boot_total, GSG_WATCH_I32);
    GSG_WATCH(h, state, ball_dirs, GSG_WATCH_I32);
    GSG_WATCH(h, state, spin_cw, GSG_WATCH_I32);
    GSG_WATCH(h, state, spin_ccw, GSG_WATCH_I32);
    GSG_WATCH(h, state, raw_mode, GSG_WATCH_I32);
    GSG_WATCH(h, state, raw_total, GSG_WATCH_U32);
    GSG_WATCH(h, state, report_saved, GSG_WATCH_I32);
    h->watch("presses_a", GSG_WATCH_U32, offsetof(state, st) + I_A * sizeof(dstat) + offsetof(dstat, presses));
    h->watch("presses_key5", GSG_WATCH_U32, offsetof(state, st) + (I_KEY0 + 5) * sizeof(dstat) + offsetof(dstat, presses));
    h->watch("presses_thumbl", GSG_WATCH_U32, offsetof(state, st) + I_THUMBL * sizeof(dstat) + offsetof(dstat, presses));
    h->watch("presses_ball_left", GSG_WATCH_U32, offsetof(state, st) + I_BALLL * sizeof(dstat) + offsetof(dstat, presses));
}

static void init(const gsg_host *h, void *mem)
{
    (void)mem;
    for (int i = 0; i < N_DIG; i++) {
        CTL_KIND[i] = CTL[i].kind;
        CTL_BIT[i] = CTL[i].bit;
    }
    watches(h);
    h->log("Input Lab: hold Select+Start to change page, hold * and # to reset");
}

static void reload(const gsg_host *h, void *mem)
{
    (void)mem;
    watches(h);
}

static void frame(const gsg_host *h, void *mem, const gsg_input *host_in)
{
    state *s = (state *)mem;
    il_direct_open(h);
    il_direct_poll(ctl_for_code, CTL_KIND, CTL_BIT);
    gsg_input direct;
    const gsg_input *in = host_in;
    if (IL.active) { direct = il_direct_input(host_in); in = &direct; }
    if (!sweep_tick(h)) {
        update(s, h, in);
        if (s->page == PAGE_MODES) modes_controls(h, in);
        modes_revert_tick();
    }
    drive_lights(s, h, in);
    audio(s, h);

    gsgfx g = gsgfx_from_host(h);
    gsgfx_clear(&g, C_BG);
    header(&g, s, h);
    switch (s->page) {
    case PAGE_OVERVIEW: draw_overview(&g, s, in); break;
    case PAGE_EVENTS: draw_events(&g, s, h); break;
    case PAGE_STATS: draw_stats(&g, s); break;
    case PAGE_LIGHTS: draw_lights(&g, s, h); break;
    case PAGE_MODES: draw_modes(&g, h); break;
    default: draw_report(&g, s, h); break;
    }
    footer(&g, s);
}

static void shutdown(const gsg_host *h, void *mem)
{
    state *s = (state *)mem;
    if (s->frames > 60) save_report(s, h);   /* keep evidence when tester exits early */
    il_direct_close();                         /* restores the key mode it found */
}

static const gsg_cart cart = {
    GSG_API_VERSION, "Input Lab", "AGSGE", sizeof(state), init, reload, frame, shutdown,
};

GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
