/* hello.c - smallest useful GameStation Go cart. Copy it to start a project.
 *
 * Moves a square with D-pad or trackball, beeps on A, shows keypad presses,
 * lights SmartGlow for controls it uses, and exposes two watches.
 */
#include <gsg/gfx.h>
#include <math.h>

typedef struct state {
    int32_t x, y;           /* square position */
    int32_t beep_frames;    /* remaining beep length */
    uint32_t phase;         /* oscillator phase, 16.16 */
    char last_key;
} state;

static void register_watches(const gsg_host *h)
{
    GSG_WATCH(h, state, x, GSG_WATCH_I32);
    GSG_WATCH(h, state, y, GSG_WATCH_I32);
    GSG_WATCH(h, state, beep_frames, GSG_WATCH_I32);
}

static void init(const gsg_host *h, void *mem)
{
    state *s = (state *)mem;
    s->x = GSG_SCREEN_W / 2;
    s->y = GSG_SCREEN_H / 2;
    s->last_key = '-';
    h->led_set(GSG_LED_DPAD, 255);
    h->led_set(GSG_LED_TRACKBALL, 255);
    h->led_set(GSG_LED_ABXY, 255);
    h->led_set(GSG_LED_KEYPAD, 255);
    register_watches(h);
    h->log("hello cart ready on %s", h->host_name);
}

static void reload(const gsg_host *h, void *mem)
{
    (void)mem;
    register_watches(h);   /* watch list is cleared on hot reload */
}

static void frame(const gsg_host *h, void *mem, const gsg_input *in)
{
    state *s = (state *)mem;
    gsgfx g = gsgfx_from_host(h);

    if (in->held & GSG_BTN_LEFT) s->x -= 6;
    if (in->held & GSG_BTN_RIGHT) s->x += 6;
    if (in->held & GSG_BTN_UP) s->y -= 6;
    if (in->held & GSG_BTN_DOWN) s->y += 6;
    s->x += in->trackball_dx;
    s->y += in->trackball_dy;
    if (s->x < 20) s->x = 20;
    if (s->x > GSG_SCREEN_W - 20) s->x = GSG_SCREEN_W - 20;
    if (s->y < 20) s->y = 20;
    if (s->y > GSG_SCREEN_H - 20) s->y = GSG_SCREEN_H - 20;
    if (in->pressed & GSG_BTN_A) s->beep_frames = 8;
    for (int k = 0; k < GSG_KEYPAD_COUNT; k++)
        if (in->keys_pressed & (1u << k)) s->last_key = "0123456789*#"[k];

    gsgfx_clear(&g, gsg_rgb(12, 14, 22));
    gsgfx_text(&g, 40, 40, 4, gsg_rgb(255, 255, 255), "HELLO, GAMESTATION GO");
    gsgfx_textf(&g, 40, 90, 2, gsg_rgb(140, 200, 255), "frame %llu   last key %c   paddle %d",
                (unsigned long long)in->frame, s->last_key, in->paddle);
    gsgfx_glow(&g, s->x, s->y, 60, gsg_rgb(40, 120, 255));
    gsgfx_rect(&g, s->x - 16, s->y - 16, 32, 32, s->beep_frames ? gsg_rgb(255, 220, 80) : gsg_rgb(255, 255, 255), 255);

    /* Audio: 800 stereo frames per tick at 48 kHz. */
    int16_t buf[GSG_AUDIO_FRAMES_PER_TICK * 2];
    for (int i = 0; i < GSG_AUDIO_FRAMES_PER_TICK; i++) {
        int16_t v = 0;
        if (s->beep_frames > 0) {
            s->phase += (880u << 16) / GSG_AUDIO_RATE;
            v = (s->phase & 0x8000) ? 3000 : -3000;
        }
        buf[i * 2] = buf[i * 2 + 1] = v;
    }
    if (s->beep_frames > 0) s->beep_frames--;
    h->audio_push(buf, GSG_AUDIO_FRAMES_PER_TICK);
}

static const gsg_cart cart = {
    GSG_API_VERSION, "Hello", "AGSGE", sizeof(state), init, reload, frame, NULL,
};

GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
