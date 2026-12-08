/*
 * gsg.h - GameStation Go homebrew cartridge ABI
 *
 * A "cart" is a shared library (.so on Linux/device, .dll on Windows) that
 * exports one function, gsg_cart_entry(). Hosts load it:
 *   - gsgsim : desktop simulator with debugger (Windows, Linux)
 *   - gsgrun : on-device runner (ARMv7 Linux, GameStation Go custom firmware)
 *
 * Contract in one paragraph:
 *   Host owns every byte of game state (cart->state_size). It calls
 *   init() once, then frame() at 60 Hz with a fresh gsg_input. Cart draws into
 *   host->fb (1024x600 RGB565) and pushes audio with host->audio_push().
 *   Because host owns state, it can hot-reload cart code, snapshot, rewind and
 *   replay input deterministically. Keep all mutable game data inside state:
 *   no globals, no heap pointers stored in state, no wall-clock reads that
 *   affect simulation (use input->frame instead).
 *
 * License: MIT (see LICENSE in repository root).
 */
#ifndef GSG_H
#define GSG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GSG_API_VERSION 1

#define GSG_SCREEN_W 1024
#define GSG_SCREEN_H 600
#define GSG_FPS 60
#define GSG_AUDIO_RATE 48000          /* stereo, signed 16-bit, interleaved */
#define GSG_AUDIO_FRAMES_PER_TICK 800 /* GSG_AUDIO_RATE / GSG_FPS */

#if defined(_WIN32)
#define GSG_EXPORT __declspec(dllexport)
#else
#define GSG_EXPORT __attribute__((visibility("default")))
#endif

/* ---- Buttons ------------------------------------------------------------
 * Names follow printed legends. Evdev codes below were verified on hardware
 * by community ports (see docs/HARDWARE.md); gsgrun translates them. */
enum gsg_button {
    GSG_BTN_UP     = 1u << 0,  /* KEY_UP     */
    GSG_BTN_DOWN   = 1u << 1,  /* KEY_DOWN   */
    GSG_BTN_LEFT   = 1u << 2,  /* KEY_LEFT   */
    GSG_BTN_RIGHT  = 1u << 3,  /* KEY_RIGHT  */
    GSG_BTN_A      = 1u << 4,  /* BTN_EAST   */
    GSG_BTN_B      = 1u << 5,  /* BTN_NORTH  */
    GSG_BTN_X      = 1u << 6,  /* BTN_SOUTH  */
    GSG_BTN_Y      = 1u << 7,  /* BTN_WEST   */
    GSG_BTN_L1     = 1u << 8,  /* BTN_C      */
    GSG_BTN_R1     = 1u << 9,  /* BTN_Z      */
    GSG_BTN_L2     = 1u << 10, /* BTN_TL2    */
    GSG_BTN_R2     = 1u << 11, /* BTN_TR2    */
    GSG_BTN_SELECT = 1u << 12, /* BTN_MODE   */
    GSG_BTN_START  = 1u << 13, /* BTN_TR     */
    GSG_BTN_HOME   = 1u << 14, /* KEY_HOME - host may reserve it for exit */
    GSG_BTN_COIN   = 1u << 15  /* "credit" button - evdev code UNCONFIRMED */
};
#define GSG_BTN_COUNT 16

/* ---- Numeric keypad: bit n = key n for 0..9, then star and pound ---------- */
#define GSG_KEY(n)     (1u << (n))
#define GSG_KEY_STAR   (1u << 10)  /* device emits KEY_9   */
#define GSG_KEY_POUND  (1u << 11)  /* device emits KEY_0   */
#define GSG_KEYPAD_COUNT 12

/* ---- SmartGlow lights -----------------------------------------------------
 * Logical light ids. gsgrun maps them to /sys/class/leds/key_ledN through a
 * table (gsg-leds.txt) because physical numbering is not yet documented. */
enum gsg_led {
    GSG_LED_DPAD, GSG_LED_ABXY, GSG_LED_SHOULDERS, GSG_LED_KEYPAD,
    GSG_LED_TRACKBALL, GSG_LED_PADDLE, GSG_LED_START_SELECT, GSG_LED_COIN,
    GSG_LED_COUNT
};

typedef struct gsg_input {
    uint64_t frame;          /* frames since init, deterministic clock      */
    uint32_t held;           /* gsg_button bits currently down             */
    uint32_t pressed;        /* bits that went down this frame             */
    uint32_t released;       /* bits that went up this frame               */
    uint16_t keys_held;      /* keypad bits                                */
    uint16_t keys_pressed;
    uint16_t keys_released;
    int16_t  trackball_dx;   /* counts since previous frame, +x right       */
    int16_t  trackball_dy;   /* +y down                                     */
    int16_t  paddle;         /* absolute position, -32768..32767            */
    int16_t  paddle_delta;   /* change since previous frame                 */
    uint16_t reserved[5];
} gsg_input;

/* Watch types for host->watch() */
enum gsg_watch_type {
    GSG_WATCH_I32, GSG_WATCH_U32, GSG_WATCH_F32, GSG_WATCH_U8, GSG_WATCH_BOOL,
    GSG_WATCH_HEX32
};

typedef struct gsg_host {
    uint32_t api_version;
    const char *host_name;   /* "gsgsim" or "gsgrun"                        */
    uint16_t *fb;            /* RGB565, GSG_SCREEN_W x GSG_SCREEN_H         */
    int pitch;               /* in pixels (uint16_t units)                  */

    /* Queue interleaved stereo samples at GSG_AUDIO_RATE. Push roughly
     * GSG_AUDIO_FRAMES_PER_TICK frames per frame() call. */
    void (*audio_push)(const int16_t *stereo, int frames);

    void (*led_set)(int led, uint8_t brightness);   /* gsg_led, 0..255      */
    void (*log)(const char *fmt, ...);

    /* Debug hooks. On gsgrun these are cheap no-ops (log prints to stderr). */
    /* watch(): register a live value for the inspector panel. Pass an offset
     * into state, not a pointer, so watches survive hot reload and rewind. */
    void (*watch)(const char *name, int type, size_t state_offset);
    void (*breakpoint)(const char *reason);         /* pause simulator      */
    void (*marker)(const char *label);              /* timeline annotation  */

    const char *data_dir;    /* writable folder for saves and assets         */
    void *host_reserved[8];
} gsg_host;

typedef struct gsg_cart {
    uint32_t api_version;    /* set to GSG_API_VERSION                       */
    const char *name;
    const char *author;
    size_t state_size;       /* host allocates and zero-fills this           */

    /* Called once with zeroed state. */
    void (*init)(const gsg_host *host, void *state);
    /* Called after hot reload with surviving state. May be NULL. */
    void (*reload)(const gsg_host *host, void *state);
    /* Called at 60 Hz. Draw a complete frame into host->fb. */
    void (*frame)(const gsg_host *host, void *state, const gsg_input *in);
    /* Called before unload (exit or hot reload). May be NULL. */
    void (*shutdown)(const gsg_host *host, void *state);
} gsg_cart;

typedef const gsg_cart *(*gsg_cart_entry_fn)(void);
#define GSG_CART_ENTRY_SYMBOL "gsg_cart_entry"

/* Helper: declare an offset-based watch, e.g. GSG_WATCH(host, my_state, score, GSG_WATCH_I32) */
#define GSG_WATCH(host, type_name, field, wtype) \
    (host)->watch(#field, (wtype), offsetof(type_name, field))

static inline uint16_t gsg_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

#ifdef __cplusplus
}
#endif
#endif /* GSG_H */
