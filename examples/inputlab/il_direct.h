/* il_direct.h - Input Lab's own evdev reader and firmware key-mode control.
 *
 * On GameStation Go, Input Lab does not trust any translation layer: it opens
 * every /dev/input/event* node itself (read-only, never grabbed), logs every
 * event, and rebuilds button, keypad and spinner state from raw codes. gsgrun's
 * mapping is bypassed, so a control that sends an unexpected code still shows
 * up, and a control that sends nothing shows nothing.
 *
 * One exception: gsgrun grabs the dedicated USB trackball (EVIOCGRAB), so its
 * events reach only gsgrun. Trackball motion and its buttons therefore still
 * come from gsgrun's gsg_input.
 *
 * It also reads and writes the firmware key mode
 * (/sys/devices/platform/usb_control/key_mode). The mode decides which codes
 * the built-in controls send. Mode 12 sends keypad keys and the spinner as a
 * wrapping ABS_Z position; mode 25 sends the spinner as REL_X and silences
 * the keypad (verified by JD Video Game Productions on hardware). The Modes page sweeps candidate modes and records
 * what each one sends, then restores the mode it found.
 *
 * Linux and gsgrun only; elsewhere every function is a no-op and Input Lab
 * uses host->raw_events() as before. */
#ifndef IL_DIRECT_H
#define IL_DIRECT_H

#include <gsg/gsg.h>
#include <stdio.h>
#include <string.h>

#define IL_KEY_MODE_PATH "/sys/devices/platform/usb_control/key_mode"
#define IL_MAX_NODES 24
#define IL_MAX_EVENTS 512

typedef struct {
    int fd, node;
    char name[64];
    uint8_t source;
    int spin_abs, spin_range, spin_last;   /* ABS_Z spinner (key mode 12) */
} il_node;

typedef struct {
    int active;                     /* 1: reading evdev directly            */
    il_node n[IL_MAX_NODES];
    int nn;
    int rescan_in;                  /* frames until next scan               */
    gsg_raw_event ev[IL_MAX_EVENTS];
    int16_t det[IL_MAX_EVENTS];     /* spinner detents each event carried   */
    int nev, dropped;
    uint32_t held;                  /* rebuilt from raw codes               */
    uint16_t keys, aux;
    int32_t paddle;
    uint32_t prev_held;
    uint16_t prev_keys, prev_aux;
    int16_t prev_paddle;
    int hat_x, hat_y;
    int key_mode_found, key_mode;   /* -1: unknown or no key-mode control   */
} il_direct;

static il_direct IL;

/* Detents between two readings of a wrapping position: the shorter way round. */
static int il_wrap_delta(int now, int last, int range)
{
    int d = (now - last) % range;
    if (d > range / 2) d -= range;
    if (d < -range / 2) d += range;
    return d;
}


#if defined(__linux__)
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000   /* strict C99 hides it; value is the same on every Linux arch */
#endif

static uint8_t il_source_for(const char *name)
{
    char ln[64];
    size_t i = 0;
    for (; name[i] && i + 1 < sizeof ln; i++) ln[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    ln[i] = 0;
    if (!strcmp(ln, "agpio-keys") || strstr(ln, "gamepad")) return GSG_RAW_SRC_KEYS;
    if (strstr(ln, "track") && strstr(ln, "ball")) return GSG_RAW_SRC_TRACKBALL;
    if (!strcmp(ln, "zadc-keys")) return GSG_RAW_SRC_VOLUME;
    return GSG_RAW_SRC_OTHER;
}

static void il_scan(void)
{
    for (int node = 0; node < 32 && IL.nn < IL_MAX_NODES; node++) {
        int have = 0;
        for (int j = 0; j < IL.nn; j++) have |= IL.n[j].node == node;
        if (have) continue;
        char path[40];
        snprintf(path, sizeof path, "/dev/input/event%d", node);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        il_node *d = &IL.n[IL.nn++];
        memset(d, 0, sizeof *d);
        d->fd = fd;
        d->node = node;
        if (ioctl(fd, EVIOCGNAME(sizeof d->name - 1), d->name) < 0) d->name[0] = 0;
        d->source = il_source_for(d->name);
        unsigned long absbits[(ABS_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))];
        memset(absbits, 0, sizeof absbits);
        struct input_absinfo zi;
        if (d->source == GSG_RAW_SRC_KEYS && ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbits), absbits) >= 0 &&
            (absbits[ABS_Z / (8 * sizeof(long))] >> (ABS_Z % (8 * sizeof(long))) & 1) &&
            ioctl(fd, EVIOCGABS(ABS_Z), &zi) == 0) {
            d->spin_abs = 1;
            d->spin_range = GSG_SPINNER_ABS_POSITIONS;   /* wraps 80 <-> 0; absinfo says 0..255 */
            d->spin_last = zi.value;
        }
    }
}

static int il_read_key_mode(void)
{
    FILE *f = fopen(IL_KEY_MODE_PATH, "r");
    if (!f) return -1;
    int m = -1;
    if (fscanf(f, "%d", &m) != 1) m = -1;
    fclose(f);
    return m;
}

/* Returns 1 on success. Nodes can be recreated by the driver, and keys held
 * across the change would never see their release, so state starts clean. */
static int il_write_key_mode(int mode)
{
    FILE *f = fopen(IL_KEY_MODE_PATH, "w");
    if (!f) return 0;
    int ok = fprintf(f, "%d\n", mode) > 0;
    ok &= fclose(f) == 0;
    if (!ok) return 0;
    IL.key_mode = il_read_key_mode();
    IL.held = 0;
    IL.keys = IL.aux = 0;
    IL.hat_x = IL.hat_y = 0;
    IL.rescan_in = 20;
    return 1;
}

static void il_direct_open(const gsg_host *h)
{
    if (IL.active || !h->host_name || strcmp(h->host_name, "gsgrun") != 0) return;
    memset(&IL, 0, sizeof IL);
    IL.active = 1;
    IL.key_mode_found = IL.key_mode = il_read_key_mode();
    il_scan();
}

static void il_direct_close(void)
{
    if (!IL.active) return;
    if (IL.key_mode_found >= 0 && IL.key_mode != IL.key_mode_found) il_write_key_mode(IL.key_mode_found);
    for (int i = 0; i < IL.nn; i++) close(IL.n[i].fd);
    IL.nn = 0;
    IL.active = 0;
}

static void il_set(uint32_t *word, uint32_t bit, int down) { *word = down ? *word | bit : *word & ~bit; }

/* Applies one event; returns 1 if Input Lab recognises it. *det gets spinner detents. */
static int il_apply(il_node *d, const struct input_event *e, int (*ctl_of)(uint16_t), const uint8_t *kind,
                    const uint8_t *bit, int *det)
{
    *det = 0;
    if (e->type == EV_KEY) {
        if (e->value == 2) return 1;   /* autorepeat of a known or unknown key: log only */
        int down = e->value != 0;
        int dpad = e->code >= BTN_DPAD_UP && e->code <= BTN_DPAD_RIGHT ? (int)(e->code - BTN_DPAD_UP) : -1;
        if (dpad >= 0) { il_set(&IL.held, 1u << dpad, down); return 1; }
        /* Trackball buttons come from gsgrun (it grabs the device); never count them twice. */
        if (d->source == GSG_RAW_SRC_TRACKBALL) return 1;
        int i = ctl_of(e->code);
        if (i < 0) return 0;
        uint32_t m = 1u << bit[i];
        if (kind[i] == 0) il_set(&IL.held, m, down);
        else if (kind[i] == 1) { uint32_t k = IL.keys; il_set(&k, m, down); IL.keys = (uint16_t)k; }
        else { uint32_t a = IL.aux; il_set(&a, m, down); IL.aux = (uint16_t)a; }
        return 1;
    }
    if (e->type == EV_REL) {
        if (d->source == GSG_RAW_SRC_KEYS && e->code == REL_X) {   /* spinner detents (mode 25) */
            *det = e->value;
            IL.paddle = (int16_t)(uint16_t)(uint32_t)(IL.paddle + e->value * GSG_SPINNER_DETENT);
            return 1;
        }
        return e->code == REL_Z || e->code == REL_RX || d->source == GSG_RAW_SRC_TRACKBALL;
    }
    if (e->type == EV_ABS && e->code == ABS_Z && d->spin_abs) {   /* spinner position (mode 12) */
        *det = il_wrap_delta(e->value, d->spin_last, d->spin_range);
        d->spin_last = e->value;
        IL.paddle = (int16_t)(uint16_t)(uint32_t)(IL.paddle + *det * GSG_SPINNER_DETENT);
        return 1;
    }
    if (e->type == EV_ABS && (e->code == ABS_HAT0X || e->code == ABS_HAT0Y)) {
        if (e->code == ABS_HAT0X) IL.hat_x = e->value; else IL.hat_y = e->value;
        return 1;
    }
    return 0;
}

/* Reads every node; fills IL.ev and rebuilt state. Call once per frame. */
static void il_direct_poll(int (*ctl_of)(uint16_t), const uint8_t *kind, const uint8_t *bit)
{
    if (!IL.active) return;
    if (--IL.rescan_in <= 0) { il_scan(); IL.rescan_in = 120; }
    IL.nev = 0;
    for (int i = 0; i < IL.nn; i++) {
        il_node *d = &IL.n[i];
        struct input_event e;
        ssize_t r;
        while ((r = read(d->fd, &e, sizeof e)) == (ssize_t)sizeof e) {
            if (e.type == EV_SYN || e.type == EV_MSC) continue;
            int det;
            int known = il_apply(d, &e, ctl_of, kind, bit, &det);
            if (IL.nev >= IL_MAX_EVENTS) { IL.dropped++; continue; }
            IL.det[IL.nev] = (int16_t)det;
            gsg_raw_event *o = &IL.ev[IL.nev++];
            o->time_us = (uint32_t)((uint64_t)e.time.tv_sec * 1000000u + (uint64_t)e.time.tv_usec);
            o->type = e.type;
            o->code = e.code;
            o->value = e.value;
            o->device = (uint16_t)d->node;
            o->source = d->source;
            o->flags = known ? GSG_RAW_MAPPED : 0;
        }
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            close(d->fd);   /* node went away, e.g. after a key-mode change */
            IL.n[i--] = IL.n[--IL.nn];
        }
    }
}
#else

static int il_write_key_mode(int mode) { (void)mode; return 0; }
static void il_direct_open(const gsg_host *h) { (void)h; }
static void il_direct_close(void) {}
static void il_direct_poll(int (*ctl_of)(uint16_t), const uint8_t *kind, const uint8_t *bit)
{
    (void)ctl_of; (void)kind; (void)bit;
}
#endif

static const char *il_node_name(int node)
{
    for (int i = 0; i < IL.nn; i++)
        if (IL.n[i].node == node) return IL.n[i].name;
    return NULL;
}

/* Rebuilds a gsg_input from raw state. Trackball fields come from the host. */
static gsg_input il_direct_input(const gsg_input *host)
{
    gsg_input in = *host;
    uint32_t held = IL.held;
    if (IL.hat_x < 0) held |= GSG_BTN_LEFT;
    if (IL.hat_x > 0) held |= GSG_BTN_RIGHT;
    if (IL.hat_y < 0) held |= GSG_BTN_UP;
    if (IL.hat_y > 0) held |= GSG_BTN_DOWN;
    uint16_t ball = GSG_AUX_BALL_LEFT | GSG_AUX_BALL_RIGHT | GSG_AUX_BALL_MIDDLE;
    uint16_t aux = (uint16_t)((IL.aux & ~ball) | (host->aux_held & ball));
    in.held = held;
    in.pressed = held & ~IL.prev_held;
    in.released = ~held & IL.prev_held;
    in.keys_held = IL.keys;
    in.keys_pressed = (uint16_t)(IL.keys & ~IL.prev_keys);
    in.keys_released = (uint16_t)(~IL.keys & IL.prev_keys);
    in.aux_held = aux;
    in.aux_pressed = (uint16_t)(aux & ~IL.prev_aux);
    in.aux_released = (uint16_t)(~aux & IL.prev_aux);
    in.paddle = (int16_t)IL.paddle;
    in.paddle_delta = (int16_t)(uint16_t)(uint32_t)(in.paddle - IL.prev_paddle);
    in.paddle_flags = (uint16_t)(GSG_PADDLE_SPINNER | (host->paddle_flags & GSG_PADDLE_POSITION));
    IL.prev_held = held;
    IL.prev_keys = IL.keys;
    IL.prev_aux = aux;
    IL.prev_paddle = in.paddle;
    return in;
}

#endif
