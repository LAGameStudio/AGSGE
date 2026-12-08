/* retro_test_core.c - tiny libretro core that exercises every frontend path
 * gsgsim relies on: options, pixel format, video, batched audio, joypad,
 * analog (paddle), mouse (trackball), keyboard (keypad), serialization and
 * memory exposure. Used by ctest; also handy as a reference when checking how
 * GameStation Go controls reach a core. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libretro.h"

#define W 320
#define H 240

static retro_environment_t env;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;

static struct {
    uint32_t frame;
    int32_t x, y, cx, cy;
    int16_t paddle;
    uint16_t keys;
    uint16_t buttons;
    uint32_t phase;
    uint8_t red_mode;
} st;
static uint32_t fb[W * H];

RETRO_API void retro_set_environment(retro_environment_t cb)
{
    static const struct retro_variable vars[] = {
        {"testcore_color", "Background; blue|red"},
        {NULL, NULL},
    };
    bool no_game = true;
    env = cb;
    cb(RETRO_ENVIRONMENT_SET_VARIABLES, (void *)vars);
    cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_game);
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb) { input_state = cb; }
RETRO_API void retro_init(void) { memset(&st, 0, sizeof st); st.x = W / 2; st.y = H / 2; st.cx = 40; st.cy = 40; }
RETRO_API void retro_deinit(void) {}
RETRO_API unsigned retro_api_version(void) { return RETRO_API_VERSION; }
RETRO_API void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof *info);
    info->library_name = "gsg test core";
    info->library_version = "1";
    info->valid_extensions = "bin|rom|a26|txt";
    info->need_fullpath = false;
}
RETRO_API void retro_get_system_av_info(struct retro_system_av_info *info)
{
    memset(info, 0, sizeof *info);
    info->geometry.base_width = W;
    info->geometry.base_height = H;
    info->geometry.max_width = W;
    info->geometry.max_height = H;
    info->geometry.aspect_ratio = 4.f / 3.f;
    info->timing.fps = 60.0;
    info->timing.sample_rate = 44100.0;
}
RETRO_API void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
RETRO_API void retro_reset(void) { retro_init(); }

static void box(int x, int y, int w, int h, uint32_t c)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            if (xx >= 0 && yy >= 0 && xx < W && yy < H) fb[yy * W + xx] = c;
}

RETRO_API void retro_run(void)
{
    struct retro_variable v = {"testcore_color", NULL};
    st.red_mode = env(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value && strcmp(v.value, "red") == 0;
    input_poll();
    st.buttons = (uint16_t)input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
    if (st.buttons & (1 << RETRO_DEVICE_ID_JOYPAD_LEFT)) st.x -= 2;
    if (st.buttons & (1 << RETRO_DEVICE_ID_JOYPAD_RIGHT)) st.x += 2;
    if (st.buttons & (1 << RETRO_DEVICE_ID_JOYPAD_UP)) st.y -= 2;
    if (st.buttons & (1 << RETRO_DEVICE_ID_JOYPAD_DOWN)) st.y += 2;
    st.paddle = input_state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
    st.cx += input_state(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
    st.cy += input_state(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);
    st.keys = 0;
    for (int k = 0; k < 10; k++)
        if (input_state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_KP0 + k)) st.keys |= (uint16_t)(1u << k);

    uint32_t bg = st.red_mode ? 0xFF401010u : 0xFF101840u;
    for (int i = 0; i < W * H; i++) fb[i] = bg;
    for (int i = 0; i < 16; i++)   /* joypad bits as lamps */
        box(8 + i * 19, 8, 15, 10, (st.buttons >> i) & 1 ? 0xFF40FF80u : 0xFF303040u);
    for (int k = 0; k < 10; k++)   /* keypad lamps */
        box(8 + k * 19, 24, 15, 10, (st.keys >> k) & 1 ? 0xFFFFD040u : 0xFF303040u);
    box(W / 2 - 1 + st.paddle / 256, 40, 3, 16, 0xFF60D0FFu);   /* paddle needle */
    box(st.x - 8, st.y - 8, 16, 16, 0xFFFFFFFFu);
    box(st.cx - 2, st.cy - 2, 5, 5, 0xFFFF60C0u);
    box((int)(st.frame % W), H - 6, 6, 6, 0xFFFFFF00u);
    video(fb, W, H, W * 4);

    int16_t a[735 * 2];
    for (int i = 0; i < 735; i++) {
        st.phase += (st.buttons & (1 << RETRO_DEVICE_ID_JOYPAD_B)) ? 1300000u : 0u;
        a[i * 2] = a[i * 2 + 1] = (st.phase & 0x80000000u) ? 2000 : -2000;
    }
    audio_batch(a, 735);
    st.frame++;
}

RETRO_API size_t retro_serialize_size(void) { return sizeof st; }
RETRO_API bool retro_serialize(void *data, size_t size)
{
    if (size < sizeof st) return false;
    memcpy(data, &st, sizeof st);
    return true;
}
RETRO_API bool retro_unserialize(const void *data, size_t size)
{
    if (size < sizeof st) return false;
    memcpy(&st, data, sizeof st);
    return true;
}
RETRO_API void retro_cheat_reset(void) {}
RETRO_API void retro_cheat_set(unsigned index, bool enabled, const char *code) { (void)index; (void)enabled; (void)code; }
RETRO_API bool retro_load_game(const struct retro_game_info *game)
{
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    (void)game;
    return env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
}
RETRO_API bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t num)
{
    (void)type; (void)info; (void)num;
    return false;
}
RETRO_API void retro_unload_game(void) {}
RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
RETRO_API void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? &st : NULL; }
RETRO_API size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? sizeof st : 0; }
