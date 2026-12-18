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
 *   host->fb (1024x600 RGB565, or a smaller view chosen with set_view()) and
 *   pushes audio with host->audio_push().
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

/* ---- Auxiliary inputs ------------------------------------------------------
 * Added after API 1 shipped, in space that was reserved, so API version and
 * struct sizes are unchanged. Hosts that predate them leave aux fields zero.
 * None of these are needed to play a game; they exist for diagnostics and for
 * controls whose physical identity is not yet confirmed (docs/HARDWARE.md). */
enum gsg_aux {
    GSG_AUX_THUMBL      = 1u << 0, /* BTN_THUMBL (317): in a port's button walk; physical control unconfirmed */
    GSG_AUX_THUMBR      = 1u << 1, /* BTN_THUMBR (318): same                                               */
    GSG_AUX_VOL_DOWN    = 1u << 2, /* KEY_VOLUMEDOWN (114) on zadc-keys; host still changes volume         */
    GSG_AUX_VOL_UP      = 1u << 3, /* KEY_VOLUMEUP (115)                                                    */
    GSG_AUX_BALL_LEFT   = 1u << 4, /* BTN_LEFT on trackball device; host also reports it as GSG_BTN_A       */
    GSG_AUX_BALL_RIGHT  = 1u << 5, /* BTN_RIGHT on trackball device                                         */
    GSG_AUX_BALL_MIDDLE = 1u << 6  /* BTN_MIDDLE on trackball device                                        */
};
#define GSG_AUX_COUNT 7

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
    int16_t  paddle;         /* position; wraps on a spinner (see below)    */
    int16_t  paddle_delta;   /* movement since previous frame, never clamped */
    uint16_t aux_held;       /* gsg_aux bits (0 on hosts without them)       */
    uint16_t aux_pressed;
    uint16_t aux_released;
    uint16_t paddle_flags;   /* gsg_paddle_flag bits (0 on older hosts)      */
    uint16_t frame_flags;    /* gsg_frame_flag bits (0 on older hosts)       */
} gsg_input;

/* ---- Frame flags -----------------------------------------------------------
 * GSG_FRAME_NO_PRESENT: host will not show this frame's picture, because it
 * is catching up to keep simulation at 60 Hz. Cart should still advance game
 * state and push this tick's audio, and may skip drawing to save time. Carts
 * that ignore the flag stay correct; they just spend time on unseen pixels. */
enum gsg_frame_flag {
    GSG_FRAME_NO_PRESENT = 1u << 0
};

/* ---- Spinner and paddle --------------------------------------------------
 * GameStation Go's built-in "paddle" is an endless rotary spinner: it has no
 * stops and reports relative detents. Hosts report each detent as
 * GSG_SPINNER_DETENT units. On a spinner, paddle is a wrapping position
 * (int16 arithmetic: one lap of the value is 128 detents, which is not one
 * physical turn) and paddle_delta is the exact movement this frame, so it
 * never stops at an end. Read paddle_delta for steering, menus and speed;
 * read paddle as an angle only if wrap-around suits the game.
 * An absolute paddle (a potentiometer with stops, e.g. a USB paddle) clears
 * GSG_PADDLE_SPINNER: paddle is then clamped to -32768..32767. */
enum gsg_paddle_flag {
    GSG_PADDLE_SPINNER  = 1u << 0, /* relative, endless: paddle wraps          */
    GSG_PADDLE_POSITION = 1u << 1  /* hardware reports the spinner as a wrapping
                                      position (ABS_Z, key mode 12), not REL_X
                                      detents (key mode 25); diagnostics only   */
};
#define GSG_SPINNER_DETENT 512
/* Key mode 12: the spinner's ABS_Z position wraps 80 <-> 0 (verified on hardware;
 * the kernel advertises 0..255, which is wrong). */
#define GSG_SPINNER_ABS_POSITIONS 81

/* ---- Raw input events (diagnostics) -----------------------------------------
 * host->raw_events() hands a cart every input event the host saw since the
 * previous frame, before translation: Linux evdev type/code/value on gsgrun,
 * events synthesized from gsg_input on gsgsim. Use it to discover unknown
 * controls and to time switch bounce below frame resolution. Never let it
 * drive gameplay: on hardware it is not part of recorded input. */
enum gsg_raw_source {
    GSG_RAW_SRC_KEYS, GSG_RAW_SRC_TRACKBALL, GSG_RAW_SRC_VOLUME, GSG_RAW_SRC_PADDLE,
    GSG_RAW_SRC_OTHER,       /* device host does not recognise (e.g. a Coin candidate)  */
    GSG_RAW_SRC_COUNT
};
#define GSG_RAW_MAPPED    0x01  /* host translated event into gsg_input            */
#define GSG_RAW_SYNTHETIC 0x02  /* made up by a simulator, not read from hardware   */
#define GSG_RAW_CODE_UNKNOWN 0xFFFFu /* simulator: real code is not yet known       */

typedef struct gsg_raw_event {
    uint32_t time_us;   /* host clock, microseconds, wraps; spacing is what matters */
    uint16_t type;      /* evdev: 1 EV_KEY, 2 EV_REL, 3 EV_ABS                 */
    uint16_t code;      /* evdev code, e.g. 305 BTN_EAST                       */
    int32_t  value;     /* EV_KEY: 1 down, 0 up, 2 autorepeat                  */
    uint16_t device;    /* host device index, see raw_device_name()            */
    uint8_t  source;    /* gsg_raw_source                                      */
    uint8_t  flags;     /* GSG_RAW_*                                           */
} gsg_raw_event;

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

    /* Diagnostics; NULL on hosts that predate them, so check before calling.
     * raw_events(): sets *events to this frame's events and returns how many.
     * Pointer stays valid until frame() returns. */
    int (*raw_events)(const gsg_raw_event **events);
    const char *(*raw_device_name)(int device);   /* e.g. "agpio-keys"; NULL if unknown */

    /* Optional smaller picture; NULL on hosts that predate it.
     * set_view(w, h) asks host to show only top-left w x h pixels of fb
     * (same pitch), scaled up by GPU to fit screen, at the largest whole
     * multiple that fits, else aspect-preserving. Uploading fewer pixels is
     * much cheaper on device. Call from init() or reload(); call with
     * GSG_SCREEN_W, GSG_SCREEN_H to return to full screen. Returns 1 if host
     * accepted the size, 0 if not (then keep drawing full screen). */
    int (*set_view)(int w, int h);

    /* Optional exit control; NULL on hosts that predate it.
     * request_quit() asks host to end the session after current frame()
     * returns: gsgrun exits back to the launcher, gsgsim closes. shutdown()
     * still runs. Use it for an in-game "Exit" option.
     * set_home_quit(0) turns off host's own hold-HOME-to-exit (gsgrun: one
     * second) so a cart can give HOME its own meaning, such as a confirm
     * dialog or a longer hold; set_home_quit(1) restores it. A cart that
     * turns it off must offer its own way out. Hosts reset it to on for
     * each cart that loads. */
    void (*request_quit)(void);
    void (*set_home_quit)(int enabled);
    void *host_reserved[3];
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
