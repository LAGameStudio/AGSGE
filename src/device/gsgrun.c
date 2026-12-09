/* gsgrun - runs a gsg cart on GameStation Go hardware (ARMv7 Linux, community
 * custom firmware). Video and audio go through firmware SDL2 (KMSDRM);
 * controls are read straight from evdev, because SDL on this firmware does not
 * surface keypad, trackball or volume keys reliably (see docs/HARDWARE.md).
 *
 * Written in C99 with no C++ runtime, so one binary links against an old glibc
 * sysroot (tools/make-sysroot.sh) and starts on device firmware.
 *
 * Also runs on desktop Linux for testing: evdev devices named like the
 * device's are used, and keyboard input falls back to SDL.
 */
#include <SDL.h>

#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gsg/gsg.h"
#include "../common/ledmap.h"
#include "../common/perfbench.h"

#define BITS_PER_LONG (sizeof(long) * 8)
#define NBITS(x) ((((x)-1) / BITS_PER_LONG) + 1)
static bool test_bit(int bit, const unsigned long *arr) { return (arr[bit / BITS_PER_LONG] >> (bit % BITS_PER_LONG)) & 1; }

static uint64_t g_frame;

/* ---- raw input + edge builder ------------------------------------------- */
typedef struct {
    uint32_t held;
    uint16_t keys, aux;
    int32_t dx, dy, paddle;
    bool paddle_absolute;   /* last paddle event came from an ABS axis with stops */
    bool paddle_position;   /* last spinner event was a wrapping ABS_Z position */
} raw_input;

typedef struct {
    uint32_t held;
    uint16_t keys, aux;
    int32_t paddle;
} prev_input;

static int16_t clamp16(int64_t v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
static int16_t wrap16(int64_t v) { return (int16_t)(uint16_t)(uint64_t)v; }

static gsg_input build_input(const raw_input *r, prev_input *p, uint64_t frame)
{
    gsg_input in;
    memset(&in, 0, sizeof in);
    in.frame = frame;
    in.held = r->held;
    in.pressed = r->held & ~p->held;
    in.released = ~r->held & p->held;
    in.keys_held = r->keys;
    in.keys_pressed = (uint16_t)(r->keys & ~p->keys);
    in.keys_released = (uint16_t)(~r->keys & p->keys);
    in.aux_held = r->aux;
    in.aux_pressed = (uint16_t)(r->aux & ~p->aux);
    in.aux_released = (uint16_t)(~r->aux & p->aux);
    in.trackball_dx = clamp16(r->dx);
    in.trackball_dy = clamp16(r->dy);
    /* The Go's spinner is endless: position wraps and delta takes the short way round. */
    in.paddle = r->paddle_absolute ? clamp16(r->paddle) : wrap16(r->paddle);
    in.paddle_delta = r->paddle_absolute ? clamp16(in.paddle - p->paddle) : wrap16(in.paddle - p->paddle);
    in.paddle_flags = r->paddle_absolute ? 0 : GSG_PADDLE_SPINNER | (r->paddle_position ? GSG_PADDLE_POSITION : 0);
    p->held = r->held;
    p->keys = r->keys;
    p->aux = r->aux;
    p->paddle = in.paddle;
    return in;
}

/* ---- evdev code tables (verified by community button walk) --------------- */
static uint32_t button_for_code(int code)
{
    static int coin = -2;
    if (coin == -2) coin = getenv("GSG_COIN_CODE") ? atoi(getenv("GSG_COIN_CODE")) : -1;
    switch (code) {
    case KEY_UP:    case BTN_DPAD_UP:    return GSG_BTN_UP;
    case KEY_DOWN:  case BTN_DPAD_DOWN:  return GSG_BTN_DOWN;
    case KEY_LEFT:  case BTN_DPAD_LEFT:  return GSG_BTN_LEFT;
    case KEY_RIGHT: case BTN_DPAD_RIGHT: return GSG_BTN_RIGHT;
    case BTN_EAST: return GSG_BTN_A;
    case BTN_NORTH: return GSG_BTN_B;
    case BTN_SOUTH: return GSG_BTN_X;
    case BTN_WEST: return GSG_BTN_Y;
    case BTN_C: return GSG_BTN_L1;
    case BTN_Z: return GSG_BTN_R1;
    case BTN_TL2: return GSG_BTN_L2;
    case BTN_TR2: return GSG_BTN_R2;
    case BTN_MODE: return GSG_BTN_SELECT;
    case BTN_TR: return GSG_BTN_START;
    case KEY_HOME: return GSG_BTN_HOME;
    }
    return code == coin ? GSG_BTN_COIN : 0;
}

static uint16_t keypad_for_code(int code)
{
    switch (code) {
    case KEY_KP0: return GSG_KEY(0);
    case KEY_KP1: return GSG_KEY(1);
    case KEY_KP2: return GSG_KEY(2);
    case KEY_KP3: return GSG_KEY(3);
    case KEY_KP4: return GSG_KEY(4);
    case KEY_KP5: return GSG_KEY(5);
    case KEY_KP6: return GSG_KEY(6);
    case KEY_KP7: return GSG_KEY(7);
    case KEY_KP8: return GSG_KEY(8);
    case KEY_KP9: return GSG_KEY(9);
    case KEY_9: return GSG_KEY_STAR;    /* device quirk: '*' reports KEY_9 */
    case KEY_0: return GSG_KEY_POUND;   /* device quirk: '#' reports KEY_0 */
    }
    return 0;
}

/* Auxiliary inputs (gsg_aux): reported for diagnostics, never game buttons. */
static uint16_t aux_for_code(int code, bool trackball)
{
    switch (code) {
    case BTN_THUMBL: return GSG_AUX_THUMBL;
    case BTN_THUMBR: return GSG_AUX_THUMBR;
    case KEY_VOLUMEDOWN: return GSG_AUX_VOL_DOWN;
    case KEY_VOLUMEUP: return GSG_AUX_VOL_UP;
    }
    if (!trackball) return 0;
    return code == BTN_LEFT ? GSG_AUX_BALL_LEFT : code == BTN_RIGHT ? GSG_AUX_BALL_RIGHT
         : code == BTN_MIDDLE ? GSG_AUX_BALL_MIDDLE : 0;
}

/* ---- evdev devices --------------------------------------------------------
 * A device with no recognised role stays open, read passively and never
 * grabbed: its events reach carts only through host->raw_events(), which is
 * how a diagnostic cart spots an unknown control such as Coin. */
enum role { ROLE_KEYS = 1, ROLE_TRACKBALL = 2, ROLE_VOLUME = 4, ROLE_PADDLE = 8 };

typedef struct {
    int fd, index;
    char name[128];
    unsigned roles;
    bool spinner_x, dedicated_trackball, dropped;
    uint32_t buttons, dpad_hat;
    uint16_t keypad, aux;
    int paddle_axis, abs_min, abs_max;
    bool spinner_abs;                /* mode 12: spinner as wrapping ABS_Z position */
    int spin_range, spin_last;
} dev;

#define MAX_DEVS 16
static dev g_devs[MAX_DEVS];
static int g_ndevs;
static int g_volume_delta;

static void lower_copy(char *dst, const char *src, size_t n)
{
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++) dst[i] = (char)tolower((unsigned char)src[i]);
    dst[i] = 0;
}

static bool has_role(enum role r)
{
    for (int i = 0; i < g_ndevs; i++)
        if (g_devs[i].roles & r) return true;
    return false;
}

static void scan_devices(void)
{
    const char *forced_paddle = getenv("GSG_PADDLE_DEVICE");   /* name substring or /dev path */
    const char *forced_axis = getenv("GSG_PADDLE_AXIS");       /* ABS code number */
    for (int i = 0; i < 32 && g_ndevs < MAX_DEVS; i++) {
        bool have = false;
        for (int j = 0; j < g_ndevs; j++) have |= g_devs[j].index == i;
        if (have) continue;
        char path[64];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        dev d;
        memset(&d, 0, sizeof d);
        d.fd = fd;
        d.index = i;
        d.paddle_axis = -1;
        ioctl(fd, EVIOCGNAME(sizeof d.name - 1), d.name);
        char ln[128];
        lower_copy(ln, d.name, sizeof ln);
        unsigned long absbits[NBITS(ABS_CNT)] = {0}, relbits[NBITS(REL_CNT)] = {0};
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbits), absbits);
        ioctl(fd, EVIOCGBIT(EV_REL, sizeof relbits), relbits);
        struct input_id id = {0};
        ioctl(fd, EVIOCGID, &id);
        bool built_in_keys = strcmp(ln, "agpio-keys") == 0;
        bool named_paddle = strstr(ln, "paddle") || strstr(ln, "knob") ||
                            strstr(ln, "spinner") || strstr(ln, "dial");
        bool forced = forced_paddle && (strstr(d.name, forced_paddle) || strcmp(path, forced_paddle) == 0);
        d.dedicated_trackball = (strstr(ln, "track") && strstr(ln, "ball")) ||
                               (id.bustype == BUS_USB && id.vendor == 0xff11 && id.product == 0xfe01);
        bool litestar_ball = strstr(ln, "litestar") && test_bit(REL_Z, relbits) && test_bit(REL_RX, relbits);
        if (built_in_keys || strstr(ln, "gamepad")) d.roles |= ROLE_KEYS;
        if (d.dedicated_trackball || litestar_ball) d.roles |= ROLE_TRACKBALL;
        if (strcmp(ln, "zadc-keys") == 0) d.roles |= ROLE_VOLUME;
        if (forced || named_paddle) {
            int axis = forced_axis ? atoi(forced_axis) : -1;
            for (int a = 0; axis < 0 && a < ABS_CNT; a++)
                if (test_bit(a, absbits)) axis = a;
            struct input_absinfo ai;
            if (axis >= 0 && axis < ABS_CNT && ioctl(fd, EVIOCGABS(axis), &ai) == 0 && ai.maximum > ai.minimum) {
                d.abs_min = ai.minimum;
                d.abs_max = ai.maximum;
                d.paddle_axis = axis;
                d.roles |= ROLE_PADDLE;
            }
        }
        d.spinner_x = d.paddle_axis < 0 && test_bit(REL_X, relbits) &&
                      (built_in_keys || forced || named_paddle);
        /* Key mode 12 reports the built-in spinner as an ABS_Z position, alongside the
         * keypad. It steps by 1 and wraps 80 <-> 0 (81 positions), although the kernel
         * advertises 0..255, so the range is fixed here rather than read from absinfo. */
        struct input_absinfo zi;
        if (built_in_keys && test_bit(ABS_Z, absbits) && ioctl(fd, EVIOCGABS(ABS_Z), &zi) == 0) {
            d.spinner_abs = true;
            d.spin_range = GSG_SPINNER_ABS_POSITIONS;
            d.spin_last = zi.value;
            d.roles |= ROLE_PADDLE;
        }
        /* Keep generic wheel support on controllers, but ignore wheels on the trackball. */
        if (d.spinner_x || (!(d.roles & ROLE_TRACKBALL) && (d.roles || forced || named_paddle) &&
            (test_bit(REL_DIAL, relbits) || test_bit(REL_WHEEL, relbits) || test_bit(REL_HWHEEL, relbits))))
            d.roles |= ROLE_PADDLE;
        if (!d.roles) {
            unsigned long evbits[NBITS(EV_CNT)] = {0};
            ioctl(fd, EVIOCGBIT(0, sizeof evbits), evbits);
            if (!test_bit(EV_KEY, evbits) && !test_bit(EV_REL, evbits) && !test_bit(EV_ABS, evbits)) {
                close(fd);
                continue;
            }
        }
        /* The LiteStar trackball shares a device with its controller and keypad. */
        if (d.dedicated_trackball) ioctl(fd, EVIOCGRAB, 1);
        fprintf(stderr, "gsgrun: %s '%s'%s%s%s%s%s\n", path, d.name,
                d.roles & ROLE_KEYS ? " keys" : "", d.roles & ROLE_TRACKBALL ? " trackball" : "",
                d.roles & ROLE_VOLUME ? " volume" : "", d.roles & ROLE_PADDLE ? " paddle" : "",
                d.roles ? "" : " (unrecognised: raw events only)");
        g_devs[g_ndevs++] = d;
    }
}

/* Raw event log for host->raw_events(): collected during poll, handed to
 * the cart for exactly one frame. */
#define MAX_RAW 512
static gsg_raw_event g_raw[MAX_RAW], g_raw_out[MAX_RAW];
static int g_nraw, g_nraw_out, g_raw_dropped;

static uint8_t raw_source(const dev *d)
{
    if (d->roles & ROLE_KEYS) return GSG_RAW_SRC_KEYS;
    if (d->roles & ROLE_TRACKBALL) return GSG_RAW_SRC_TRACKBALL;
    if (d->roles & ROLE_VOLUME) return GSG_RAW_SRC_VOLUME;
    if (d->roles & ROLE_PADDLE) return GSG_RAW_SRC_PADDLE;
    return GSG_RAW_SRC_OTHER;
}

static void note_raw(const dev *d, const struct input_event *ev, bool mapped)
{
    if (g_nraw >= MAX_RAW) { g_raw_dropped++; return; }
    gsg_raw_event *r = &g_raw[g_nraw++];
    r->time_us = (uint32_t)((uint64_t)ev->time.tv_sec * 1000000u + (uint64_t)ev->time.tv_usec);
    r->type = ev->type;
    r->code = ev->code;
    r->value = ev->value;
    r->device = (uint16_t)d->index;
    r->source = raw_source(d);
    r->flags = mapped ? GSG_RAW_MAPPED : 0;
}

/* Detents between two readings of a wrapping position: the shorter way round. */
static int spin_abs_delta(int now, int last, int range)
{
    int d = (now - last) % range;
    if (d > range / 2) d -= range;
    if (d < -range / 2) d += range;
    return d;
}

/* Applies one event to device state; returns true if it feeds gsg_input. */
static bool translate_event(dev *d, const struct input_event *ev, raw_input *raw)
{
    if (ev->type == EV_KEY) {
        bool down = ev->value != 0;
        if (ev->value == 2) return false;   /* autorepeat */
        uint16_t a = aux_for_code(ev->code, (d->roles & ROLE_TRACKBALL) != 0);
        if (ev->code == KEY_VOLUMEUP || ev->code == KEY_VOLUMEDOWN) {
            if (ev->value == 1) g_volume_delta += ev->code == KEY_VOLUMEUP ? 1 : -1;
            /* Aux only, never game buttons: firmware remaps them in game mode. */
            d->aux = (uint16_t)(down ? d->aux | a : d->aux & ~a);
            return true;
        }
        if (d->roles & ROLE_VOLUME) return false;
        if (!d->roles) {   /* unrecognised device: only an explicitly configured coin code */
            uint32_t c = button_for_code(ev->code) & GSG_BTN_COIN;
            if (c) d->buttons = down ? d->buttons | c : d->buttons & ~c;
            return c != 0;
        }
        if (a) d->aux = (uint16_t)(down ? d->aux | a : d->aux & ~a);
        uint32_t b = button_for_code(ev->code);
        if ((d->roles & ROLE_TRACKBALL) && ev->code == BTN_LEFT) b = GSG_BTN_A;
        if (b) { d->buttons = down ? d->buttons | b : d->buttons & ~b; return true; }
        uint16_t k = keypad_for_code(ev->code);
        if (k) { d->keypad = (uint16_t)(down ? d->keypad | k : d->keypad & ~k); return true; }
        return a != 0;
    } else if (ev->type == EV_REL) {
        if (d->roles & ROLE_TRACKBALL) {
            bool x = ev->code == REL_Z || (d->dedicated_trackball && ev->code == REL_X);
            bool y = ev->code == REL_RX || (d->dedicated_trackball && ev->code == REL_Y);
            if (x) raw->dx += ev->value;
            if (y) raw->dy += ev->value;
            return x || y;
        } else if ((d->roles & ROLE_PADDLE) && ((ev->code == REL_X && d->spinner_x) ||
                   ev->code == REL_DIAL || ev->code == REL_WHEEL || ev->code == REL_HWHEEL)) {
            /* Endless spinner: wrap, never saturate, so it keeps registering. */
            raw->paddle = wrap16(raw->paddle + (int64_t)ev->value * GSG_SPINNER_DETENT);
            raw->paddle_absolute = false;
            raw->paddle_position = false;
            return true;
        }
    } else if (ev->type == EV_ABS && d->roles) {
        if (ev->code == ABS_Z && d->spinner_abs) {
            int det = spin_abs_delta(ev->value, d->spin_last, d->spin_range);
            d->spin_last = ev->value;
            raw->paddle = wrap16(raw->paddle + (int64_t)det * GSG_SPINNER_DETENT);
            raw->paddle_absolute = false;
            raw->paddle_position = true;
            return true;
        } else if (ev->code == d->paddle_axis) {
            int64_t range = (int64_t)d->abs_max - d->abs_min;
            raw->paddle = clamp16(((int64_t)ev->value - d->abs_min) * 65535 / range - 32768);
            raw->paddle_absolute = true;
            return true;
        } else if ((d->roles & ROLE_KEYS) && ev->code == ABS_HAT0X) {
            d->dpad_hat &= ~(uint32_t)(GSG_BTN_LEFT | GSG_BTN_RIGHT);
            d->dpad_hat |= ev->value < 0 ? GSG_BTN_LEFT : ev->value > 0 ? GSG_BTN_RIGHT : 0;
            return true;
        } else if ((d->roles & ROLE_KEYS) && ev->code == ABS_HAT0Y) {
            d->dpad_hat &= ~(uint32_t)(GSG_BTN_UP | GSG_BTN_DOWN);
            d->dpad_hat |= ev->value < 0 ? GSG_BTN_UP : ev->value > 0 ? GSG_BTN_DOWN : 0;
            return true;
        }
    }
    return false;
}

static void handle_event(dev *d, const struct input_event *ev, raw_input *raw)
{
    if (ev->type == EV_SYN && ev->code == SYN_DROPPED) {
        d->dropped = true;
        d->buttons = d->dpad_hat = d->keypad = d->aux = 0;
        return;
    }
    if (d->dropped) {
        if (ev->type == EV_SYN && ev->code == SYN_REPORT) d->dropped = false;
        return;
    }
    if (ev->type == EV_SYN || ev->type == EV_MSC) return;
    note_raw(d, ev, translate_event(d, ev, raw));
}

static int cb_raw_events(const gsg_raw_event **events)
{
    if (events) *events = g_nraw_out ? g_raw_out : NULL;
    return g_nraw_out;
}

static const char *cb_raw_device_name(int device)
{
    for (int i = 0; i < g_ndevs; i++)
        if (g_devs[i].index == device) return g_devs[i].name;
    return NULL;
}

static void poll_devices(raw_input *raw)
{
    raw->held = 0;
    raw->keys = 0;
    raw->aux = 0;
    for (int i = 0; i < g_ndevs; i++) {
        dev *d = &g_devs[i];
        struct input_event ev;
        ssize_t n;
        while ((n = read(d->fd, &ev, sizeof ev)) == (ssize_t)sizeof ev) handle_event(d, &ev, raw);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            close(d->fd);
            d->fd = -1;
            continue;
        }
        raw->held |= d->buttons | d->dpad_hat;
        raw->keys |= d->keypad;
        raw->aux |= d->aux;
    }
    int w = 0;
    for (int i = 0; i < g_ndevs; i++)
        if (g_devs[i].fd >= 0) g_devs[w++] = g_devs[i];
    g_ndevs = w;
}

/* ---- LEDs: logical id -> /sys/class/leds/<name>/brightness ---------------- */
#define MAX_LED_PATHS 4
static const char trackball_led[] = "/sys/class/leds/" GSG_LEDMAP_TRACKBALL_SYSFS "/brightness";
static char g_led_paths[GSG_LED_COUNT][MAX_LED_PATHS][160];
static int g_led_npaths[GSG_LED_COUNT];
static int g_led_cur[GSG_LED_COUNT] = {-1, -1, -1, -1, -1, -1, -1, -1};
static int saved_trackball_brightness = -1;

static bool write_brightness(const char *path, unsigned brightness)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[8];
    int len = snprintf(buf, sizeof buf, "%u\n", brightness);
    bool ok = write(fd, buf, (size_t)len) == len;
    close(fd);
    return ok;
}

static void restore_trackball_power(void)
{
    if (saved_trackball_brightness >= 0)
        write_brightness(trackball_led, (unsigned)saved_trackball_brightness);
}

static void enable_trackball_power(void)
{
    /* On the Go this LED gates power to the internal USB trackball. */
    if (access("/sys/devices/platform/usb_control/key_mode", F_OK) != 0) return;
    FILE *f = fopen(trackball_led, "r");
    if (!f) return;
    int brightness;
    bool valid = fscanf(f, "%d", &brightness) == 1 && brightness >= 0 && brightness <= 255;
    fclose(f);
    if (!valid || atexit(restore_trackball_power) != 0) return;
    if (brightness != 0 || write_brightness(trackball_led, GSG_LEDMAP_TRACKBALL_BOOT))
        saved_trackball_brightness = brightness;
}

static char g_led_sysfs[GSG_LED_COUNT][MAX_LED_PATHS][64];

static void leds_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256], name[64];
    int id;
    while (fgets(line, sizeof line, f))
        if (gsg_ledmap_parse_line(line, &id, name, sizeof name) && g_led_npaths[id] < MAX_LED_PATHS) {
            snprintf(g_led_sysfs[id][g_led_npaths[id]], 64, "%s", name);
            snprintf(g_led_paths[id][g_led_npaths[id]++], 160, "/sys/class/leds/%s/brightness", name);
        }
    fclose(f);
}

static void cb_led(int led, uint8_t v)
{
    if (led < 0 || led >= GSG_LED_COUNT || g_led_cur[led] == v) return;
    g_led_cur[led] = v;
    for (int i = 0; i < g_led_npaths[led]; i++)
        write_brightness(g_led_paths[led][i],
                         gsg_ledmap_write_value(g_led_sysfs[led][i], v, saved_trackball_brightness >= 0));
}

/* ---- host callbacks ------------------------------------------------------ */
static SDL_AudioDeviceID g_audio;

static void cb_audio(const int16_t *s, int frames)
{
    if (!g_audio || !s || frames <= 0) return;
    if (SDL_GetQueuedAudioSize(g_audio) < GSG_AUDIO_RATE * 4 / 8)   /* keep latency under ~125 ms */
        SDL_QueueAudio(g_audio, s, (Uint32)frames * 4);
}
static void cb_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%6llu] ", (unsigned long long)g_frame);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}
static void cb_watch(const char *n, int t, size_t o) { (void)n; (void)t; (void)o; }
static void cb_break(const char *r) { fprintf(stderr, "[%6llu] breakpoint: %s (ignored on device)\n", (unsigned long long)g_frame, r ? r : ""); }
static void cb_marker(const char *l) { fprintf(stderr, "[%6llu] marker: %s\n", (unsigned long long)g_frame, l ? l : ""); }

/* ---- probe mode ------------------------------------------------------------ */
static int probe(int seconds)
{
    int fds[32], nfd = 0;
    enable_trackball_power();
    if (saved_trackball_brightness == 0) usleep(500000);   /* USB enumeration */
    printf("== input devices ==\n");
    for (int i = 0; i < 32; i++) {
        char path[64];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        char name[128] = {0};
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        unsigned long evbits[NBITS(EV_CNT)], absbits[NBITS(ABS_CNT)], relbits[NBITS(REL_CNT)];
        memset(evbits, 0, sizeof evbits);
        memset(absbits, 0, sizeof absbits);
        memset(relbits, 0, sizeof relbits);
        ioctl(fd, EVIOCGBIT(0, sizeof evbits), evbits);
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbits), absbits);
        ioctl(fd, EVIOCGBIT(EV_REL, sizeof relbits), relbits);
        printf("dev#%d event%-2d %-28s%s%s%s", nfd, i, name, test_bit(EV_KEY, evbits) ? " KEY" : "",
               test_bit(EV_REL, evbits) ? " REL" : "", test_bit(EV_ABS, evbits) ? " ABS" : "");
        for (int a = 0; a < ABS_CNT; a++)
            if (test_bit(a, absbits)) {
                struct input_absinfo ai;
                ioctl(fd, EVIOCGABS(a), &ai);
                printf(" abs%d[%d..%d]", a, ai.minimum, ai.maximum);
            }
        for (int r = 0; r < REL_CNT; r++)
            if (test_bit(r, relbits)) printf(" rel%d", r);
        printf("\n");
        fds[nfd++] = fd;
    }
    printf("\n== LEDs (each lights for 0.7 s; note which control glows) ==\n");
    DIR *dir = opendir("/sys/class/leds");
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir))) {
            if (e->d_name[0] == '.') continue;
            char p[300];
            snprintf(p, sizeof p, "/sys/class/leds/%s/brightness", e->d_name);
            if (saved_trackball_brightness >= 0 && strcmp(p, trackball_led) == 0) {
                printf("  %s (kept on for trackball input)\n", e->d_name);
                continue;
            }
            int fd = open(p, O_WRONLY | O_CLOEXEC);
            if (fd < 0) { printf("  %s (not writable)\n", e->d_name); continue; }
            printf("  %s\n", e->d_name);
            fflush(stdout);
            if (write(fd, "255", 3) < 0) {}
            usleep(700000);
            if (write(fd, "0", 1) < 0) {}
            close(fd);
        }
        closedir(dir);
    }
    printf("\n== events for %d s: move every control, especially paddle and coin ==\n", seconds);
    fflush(stdout);
    for (int t = 0; t < seconds * 200; t++) {
        for (int i = 0; i < nfd; i++) {
            struct input_event ev;
            while (read(fds[i], &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type == EV_SYN) continue;
                const char *ty = ev.type == EV_KEY ? "KEY" : ev.type == EV_REL ? "REL" : ev.type == EV_ABS ? "ABS" : "?";
                printf("  dev#%d %s code=%d value=%d\n", i, ty, ev.code, ev.value);
                fflush(stdout);
            }
        }
        usleep(5000);
    }
    for (int i = 0; i < nfd; i++) close(fds[i]);
    return 0;
}

static void make_dirs(const char *path)
{
    char buf[1100];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *p = buf + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(buf, 0755); *p = '/'; }
    mkdir(buf, 0755);
}

/* ---- Speed measurement -------------------------------------------------------
 * --bench times the shared perfbench workload and the frame upload/present path,
 * reads the refresh rate off vsync, and prints a [measured] section for
 * gsg-perf.txt so gsgsim throttles to this device instead of an estimate.
 * --perf (or GSG_PERF=1) prints per-second frame timings while a cart runs, to
 * compare against gsgsim's "Go speed" estimate for the same cart. */
static double perf_us(uint64_t ticks)
{
    return (double)ticks * 1e6 / (double)SDL_GetPerformanceFrequency();
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof *v, cmp_double);
    return n ? v[n / 2] : 0;
}

/* First value of "key" in a "key : value" file such as /proc/cpuinfo. */
static int read_keyed(const char *path, const char *key, char *out, size_t cap)
{
    char line[256];
    size_t klen = strlen(key);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, klen) != 0) continue;
        char *v = strchr(line + klen, ':');
        if (!v) continue;
        v++;
        while (*v == ' ' || *v == '\t') v++;
        v[strcspn(v, "\r\n")] = 0;
        snprintf(out, cap, "%s", v);
        fclose(f);
        return 1;
    }
    fclose(f);
    return 0;
}

static long read_long(const char *path)
{
    long v = -1;
    FILE *f = fopen(path, "r");
    if (f) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); }
    return v;
}

static int bench(bool windowed)
{
    char cpu[128] = "unknown", hw[128] = "", part[32] = "", mem[64] = "?";
    if (!read_keyed("/proc/cpuinfo", "model name", cpu, sizeof cpu)) read_keyed("/proc/cpuinfo", "Processor", cpu, sizeof cpu);
    read_keyed("/proc/cpuinfo", "Hardware", hw, sizeof hw);
    read_keyed("/proc/cpuinfo", "CPU part", part, sizeof part);
    read_keyed("/proc/meminfo", "MemTotal", mem, sizeof mem);
    int cores = 0;
    {
        char line[256];
        FILE *f = fopen("/proc/cpuinfo", "r");
        while (f && fgets(line, sizeof line, f)) cores += strncmp(line, "processor", 9) == 0;
        if (f) fclose(f);
    }
    long cur = read_long("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    long max = read_long("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    char gov[64] = "?";
    {
        FILE *f = fopen("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "r");
        if (f) { if (fgets(gov, sizeof gov, f)) gov[strcspn(gov, "\r\n")] = 0; fclose(f); }
    }
    printf("# gsgrun --bench: paste the [measured] section below into gsg-perf.txt\n");
    printf("# cpu: %s, part %s, %d core(s), hardware %s\n", cpu, part[0] ? part : "?", cores, hw[0] ? hw : "?");
    printf("# cpufreq cpu0: cur %ld kHz, max %ld kHz, governor %s; MemTotal %s\n", cur, max, gov, mem);
    fflush(stdout);

    static uint16_t fb[GSG_SCREEN_W * GSG_SCREEN_H];
    static gsg_perfbench_entity ents[GSG_PERFBENCH_ENTITIES];
    double runs[15];
    volatile uint32_t sink = 0;
    for (int i = 0; i < 18; i++) {
        uint64_t t0 = SDL_GetPerformanceCounter();
        sink += gsg_perfbench_run(fb, ents);
        double us = perf_us(SDL_GetPerformanceCounter() - t0);
        if (i >= 3) runs[i - 3] = us;   /* three warm-ups let cpufreq ramp */
    }
    double bench_best = runs[0];
    for (int i = 1; i < 15; i++) if (runs[i] < bench_best) bench_best = runs[i];
    double bench_med = median(runs, 15);
    (void)sink;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    SDL_ShowCursor(SDL_DISABLE);
    SDL_Window *win = SDL_CreateWindow("gsgrun bench", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, GSG_SCREEN_W,
                                       GSG_SCREEN_H, windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : NULL;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "gsgrun: no renderer: %s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(ren, GSG_SCREEN_W, GSG_SCREEN_H);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, GSG_SCREEN_W, GSG_SCREEN_H);
    SDL_RendererInfo ri;
    const char *rname = SDL_GetRendererInfo(ren, &ri) == 0 ? ri.name : "?";
    bool vsync_flag = SDL_GetRendererInfo(ren, &ri) == 0 && (ri.flags & SDL_RENDERER_PRESENTVSYNC);

    enum { WARM = 30, N = 180 };
    static double upload[N], present[N], interval[N];
    uint64_t last = 0;
    for (int i = 0; i < WARM + N; i++) {
        fb[(i * 7919) % (GSG_SCREEN_W * GSG_SCREEN_H)] ^= 0xFFFF;   /* new content every frame */
        uint64_t t0 = SDL_GetPerformanceCounter();
        SDL_UpdateTexture(tex, NULL, fb, GSG_SCREEN_W * 2);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        uint64_t t1 = SDL_GetPerformanceCounter();
        SDL_RenderPresent(ren);
        uint64_t t2 = SDL_GetPerformanceCounter();
        if (i >= WARM) {
            upload[i - WARM] = perf_us(t1 - t0);
            present[i - WARM] = perf_us(t2 - t1);
            interval[i - WARM] = perf_us(t2 - last);
        }
        last = t2;
    }
    double up = median(upload, N), pr = median(present, N), iv = median(interval, N);
    /* A vsynced present blocks until the refresh, so frames arrive one refresh apart
     * even though the work is far shorter. Without vsync, frames arrive as fast as the work. */
    bool vsync = iv > 8000.0 && up < iv * 0.6;   /* 8 ms: no panel refreshes faster than 125 Hz */
    double hz = vsync ? 1e6 / iv : 60.0;
    printf("# renderer %s, vsync flag %d; upload+copy median %.0f us, present call median %.0f us, frame interval median %.0f us\n",
           rname, vsync_flag ? 1 : 0, up, pr, iv);
    printf("# perfbench v%d: best %.0f us, median %.0f us\n", GSG_PERFBENCH_VERSION, bench_best, bench_med);
    if (!vsync) printf("# frames were not held to a refresh: vsync 0, refresh_hz assumed 60 (gsgrun paces to 60 itself)\n");
    printf("[measured]\n");
    printf("label GameStation Go (measured)\n");
    printf("source measured\n");
    printf("note %.40s, %ld MHz max, gsgrun --bench\n", cpu, max > 0 ? max / 1000 : 0);
    printf("bench_version %d\n", GSG_PERFBENCH_VERSION);
    printf("bench_us %.0f\n", bench_best);
    /* Without vsync the present call's own time is work the frame pays for. */
    printf("present_us %.0f\n", up + (vsync ? 0 : pr));
    printf("refresh_hz %.2f\n", hz);
    printf("vsync %d\n", vsync ? 1 : 0);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: gsgrun [--data DIR] [--leds FILE] [--window] [--perf] <cart.so>\n"
            "       gsgrun --probe [SECONDS]   list input devices and LEDs, print live events\n"
            "       gsgrun --bench [--window]  measure this device's speed for gsgsim (gsg-perf.txt)\n"
            "--perf (or GSG_PERF=1) prints frame timings once a second while the cart runs.\n"
            "Hold HOME for one second to exit.\n"
            "env: GSG_PADDLE_DEVICE (name or /dev path), GSG_PADDLE_AXIS (ABS code), GSG_COIN_CODE (key code)\n");
}

int main(int argc, char **argv)
{
    const char *cart_path = NULL, *data_arg = NULL, *leds_arg = NULL;
    bool windowed = false, bench_mode = false;
    bool perf_log = getenv("GSG_PERF") && strcmp(getenv("GSG_PERF"), "0") != 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--probe")) return probe(i + 1 < argc ? atoi(argv[i + 1]) : 20);
        else if (!strcmp(argv[i], "--bench")) bench_mode = true;
        else if (!strcmp(argv[i], "--perf")) perf_log = true;
        else if (!strcmp(argv[i], "--data") && i + 1 < argc) data_arg = argv[++i];
        else if (!strcmp(argv[i], "--leds") && i + 1 < argc) leds_arg = argv[++i];
        else if (!strcmp(argv[i], "--window")) windowed = true;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(); return 0; }
        else cart_path = argv[i];
    }
    if (bench_mode) return bench(windowed);
    if (!cart_path) { usage(); return 2; }

    /* Defaults live beside cart: <dir>/data and <dir>/gsg-leds.txt */
    char cart_dir[512], data_dir[1024], leds_file[1024];
    snprintf(cart_dir, sizeof cart_dir, "%.500s", cart_path);
    char *slash = strrchr(cart_dir, '/');
    if (slash) *slash = 0; else snprintf(cart_dir, sizeof cart_dir, ".");
    snprintf(data_dir, sizeof data_dir, "%.1000s", data_arg ? data_arg : "");
    if (!data_arg) snprintf(data_dir, sizeof data_dir, "%s/data", cart_dir);
    snprintf(leds_file, sizeof leds_file, "%.1000s", leds_arg ? leds_arg : "");
    if (!leds_arg) snprintf(leds_file, sizeof leds_file, "%s/gsg-leds.txt", cart_dir);
    make_dirs(data_dir);
    leds_load(leds_file);

    void *lib = dlopen(cart_path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "gsgrun: %s\n", dlerror()); return 1; }
    gsg_cart_entry_fn entry = (gsg_cart_entry_fn)dlsym(lib, GSG_CART_ENTRY_SYMBOL);
    const gsg_cart *cart = entry ? entry() : NULL;
    if (!cart || cart->api_version != GSG_API_VERSION || !cart->init || !cart->frame) {
        fprintf(stderr, "gsgrun: %s is not a gsg cart (api %d)\n", cart_path, GSG_API_VERSION);
        return 1;
    }

    enable_trackball_power();
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    SDL_ShowCursor(SDL_DISABLE);
    SDL_Window *win = SDL_CreateWindow(cart->name ? cart->name : "gsgrun", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       GSG_SCREEN_W, GSG_SCREEN_H, windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(ren, GSG_SCREEN_W, GSG_SCREEN_H);   /* HDMI: scale to TV */
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, GSG_SCREEN_W, GSG_SCREEN_H);

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = GSG_AUDIO_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_audio) SDL_PauseAudioDevice(g_audio, 0);
    else fprintf(stderr, "gsgrun: no audio: %s\n", SDL_GetError());

    uint16_t *fb = (uint16_t *)calloc((size_t)GSG_SCREEN_W * GSG_SCREEN_H, 2);
    void *state = calloc(1, cart->state_size ? cart->state_size : 1);
    gsg_host host;
    memset(&host, 0, sizeof host);
    host.api_version = GSG_API_VERSION;
    host.host_name = "gsgrun";
    host.fb = fb;
    host.pitch = GSG_SCREEN_W;
    host.audio_push = cb_audio;
    host.led_set = cb_led;
    host.log = cb_log;
    host.watch = cb_watch;
    host.breakpoint = cb_break;
    host.marker = cb_marker;
    host.data_dir = data_dir;
    host.raw_events = cb_raw_events;
    host.raw_device_name = cb_raw_device_name;

    scan_devices();
    if (!has_role(ROLE_KEYS)) fprintf(stderr, "gsgrun: no controller found; using SDL keyboard fallback\n");
    if (!has_role(ROLE_TRACKBALL))
        fprintf(stderr, "gsgrun: no trackball device found; will keep scanning\n");
    if (!has_role(ROLE_PADDLE))
        fprintf(stderr, "gsgrun: paddle device not identified; run 'gsgrun --probe' and set GSG_PADDLE_DEVICE\n");

    cart->init(&host, state);
    raw_input raw;
    prev_input prev;
    memset(&raw, 0, sizeof raw);
    memset(&prev, 0, sizeof prev);
    uint32_t home_down_at = 0, last_scan = SDL_GetTicks();
    bool running = true;
    const uint64_t freq = SDL_GetPerformanceFrequency();
    uint64_t next = SDL_GetPerformanceCounter();
    while (running) {
        SDL_Event e;
        uint32_t kb_held = 0;
        while (SDL_PollEvent(&e))
            if (e.type == SDL_QUIT) running = false;
        if (!has_role(ROLE_KEYS)) {   /* desktop fallback */
            const Uint8 *ks = SDL_GetKeyboardState(NULL);
            if (ks[SDL_SCANCODE_UP]) kb_held |= GSG_BTN_UP;
            if (ks[SDL_SCANCODE_DOWN]) kb_held |= GSG_BTN_DOWN;
            if (ks[SDL_SCANCODE_LEFT]) kb_held |= GSG_BTN_LEFT;
            if (ks[SDL_SCANCODE_RIGHT]) kb_held |= GSG_BTN_RIGHT;
            if (ks[SDL_SCANCODE_X]) kb_held |= GSG_BTN_A;
            if (ks[SDL_SCANCODE_Z]) kb_held |= GSG_BTN_B;
            if (ks[SDL_SCANCODE_RETURN]) kb_held |= GSG_BTN_START;
            if (ks[SDL_SCANCODE_ESCAPE]) running = false;
        }
        if (SDL_GetTicks() - last_scan > 2000) { scan_devices(); last_scan = SDL_GetTicks(); }
        poll_devices(&raw);
        if (g_volume_delta) {
            char cmd[96];
            snprintf(cmd, sizeof cmd, "amixer -q sset Master %d%%%c >/dev/null 2>&1 &", 10 * abs(g_volume_delta),
                     g_volume_delta > 0 ? '+' : '-');
            if (system(cmd) != 0) {}
            g_volume_delta = 0;
        }
        raw_input fr = raw;
        fr.held |= kb_held;
        gsg_input in = build_input(&fr, &prev, g_frame);
        raw.dx = raw.dy = 0;
        memcpy(g_raw_out, g_raw, (size_t)g_nraw * sizeof g_raw[0]);
        g_nraw_out = g_nraw;
        g_nraw = 0;
        if (g_raw_dropped) {
            fprintf(stderr, "gsgrun: raw event log full, dropped %d events\n", g_raw_dropped);
            g_raw_dropped = 0;
        }

        /* Hold HOME one second to exit; a tap still reaches the cart. */
        if (in.held & GSG_BTN_HOME) {
            if (!home_down_at) home_down_at = SDL_GetTicks();
            else if (SDL_GetTicks() - home_down_at > 1000) running = false;
        } else home_down_at = 0;

        uint64_t f0 = SDL_GetPerformanceCounter();
        cart->frame(&host, state, &in);
        g_frame++;
        uint64_t f1 = SDL_GetPerformanceCounter();
        SDL_UpdateTexture(tex, NULL, fb, GSG_SCREEN_W * 2);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        uint64_t f2 = SDL_GetPerformanceCounter();
        SDL_RenderPresent(ren);
        if (perf_log) {
            /* Same numbers gsgsim estimates: cart frame, upload, shown frame rate. */
            static uint64_t win_start;
            static double cart_sum, cart_peak, up_sum;
            static int frames, late;
            double cart_us = perf_us(f1 - f0), up_us = perf_us(f2 - f1);
            if (!win_start) win_start = f0;
            cart_sum += cart_us;
            up_sum += up_us;
            if (cart_us > cart_peak) cart_peak = cart_us;
            if (cart_us + up_us > 1e6 / GSG_FPS) late++;
            frames++;
            uint64_t now_c = SDL_GetPerformanceCounter();
            if (now_c - win_start >= freq) {
                fprintf(stderr, "gsgrun perf: %.1f fps, cart avg %.2f ms peak %.2f ms, upload avg %.2f ms, %d frame(s) over %.1f ms\n",
                        frames * (double)freq / (double)(now_c - win_start), cart_sum / frames / 1000, cart_peak / 1000,
                        up_sum / frames / 1000, late, 1000.0 / GSG_FPS);
                win_start = now_c;
                cart_sum = cart_peak = up_sum = 0;
                frames = late = 0;
            }
        }

        /* Pace to 60 Hz even without vsync. */
        next += freq / GSG_FPS;
        uint64_t now = SDL_GetPerformanceCounter();
        if (now < next) SDL_Delay((Uint32)((next - now) * 1000 / freq));
        else if (now - next > freq / 4) next = now;
    }
    if (cart->shutdown) cart->shutdown(&host, state);
    for (int i = 0; i < GSG_LED_COUNT; i++) cb_led(i, 0);
    if (g_audio) SDL_CloseAudioDevice(g_audio);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    dlclose(lib);
    free(state);
    free(fb);
    return 0;
}
