// retro_machine.cpp - minimal, strict libretro frontend.
//
// GameStation Go firmware runs its library through libretro cores
// (stella2014, prosystem, a5200, mame2003/2014/2016, genesis_plus_gx, ...).
// Loading those same cores here lets homebrew authors test ROM-based games
// (Atari 2600/5200/7800 homebrew) with GameStation Go controls mapped in.
//
// Software rendering only: cores that need SET_HW_RENDER are refused.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>

#include "../common/platform.h"
#include "libretro.h"
#include "machine.h"

namespace gsg {
namespace {

class RetroMachine;
RetroMachine *g_rm = nullptr;   // libretro callbacks are global by design

struct Option {
    std::string desc;
    std::vector<std::string> values;
    std::string value;
};

class RetroMachine final : public Machine {
public:
    ~RetroMachine() override
    {
        if (lib_) {
            g_rm = this;
            if (game_loaded_) {
                save_sram();
                p_unload_game();
            }
            if (inited_) p_deinit();
            g_rm = nullptr;
            dl_close(lib_);
        }
    }

    bool open(const std::string &core_path, const std::string &content,
              const std::vector<std::pair<std::string, std::string>> &overrides, const std::string &sysdir,
              const std::string &savedir, std::string *error)
    {
        system_dir_ = sysdir;
        save_dir_ = savedir;
        make_dirs(system_dir_);
        make_dirs(save_dir_);
        for (auto &kv : overrides) overrides_[kv.first] = kv.second;

        lib_ = dl_open(core_path, error);
        if (!lib_) return false;
#define LOAD(sym)                                                                     \
    p_##sym = (decltype(p_##sym))dl_sym(lib_, "retro_" #sym);                       \
    if (!p_##sym) {                                                                   \
        if (error) *error = "core lacks retro_" #sym;                               \
        return false;                                                                 \
    }
        LOAD(set_environment) LOAD(set_video_refresh) LOAD(set_audio_sample) LOAD(set_audio_sample_batch)
        LOAD(set_input_poll) LOAD(set_input_state) LOAD(init) LOAD(deinit) LOAD(api_version)
        LOAD(get_system_info) LOAD(get_system_av_info) LOAD(set_controller_port_device) LOAD(reset) LOAD(run)
        LOAD(serialize_size) LOAD(serialize) LOAD(unserialize) LOAD(load_game) LOAD(unload_game)
        LOAD(get_memory_data) LOAD(get_memory_size)
#undef LOAD
        if (p_api_version() != RETRO_API_VERSION) {
            if (error) *error = "core reports unsupported libretro API version";
            return false;
        }
        g_rm = this;
        p_set_environment(&RetroMachine::env);
        p_set_video_refresh(&RetroMachine::video);
        p_set_audio_sample(&RetroMachine::audio1);
        p_set_audio_sample_batch(&RetroMachine::audio_batch);
        p_set_input_poll(&RetroMachine::poll);
        p_set_input_state(&RetroMachine::input_state);

        retro_system_info si;
        memset(&si, 0, sizeof si);
        p_get_system_info(&si);
        core_name_ = si.library_name ? si.library_name : stem(core_path);
        if (si.library_version) core_name_ += std::string(" ") + si.library_version;

        p_init();
        inited_ = true;

        retro_game_info gi;
        memset(&gi, 0, sizeof gi);
        std::vector<uint8_t> data;
        content_path_ = content;
        gi.path = content_path_.c_str();
        if (!si.need_fullpath) {
            if (!read_file(content, data)) {
                if (error) *error = "cannot read " + content;
                return false;
            }
            gi.data = data.data();
            gi.size = data.size();
        }
        if (!p_load_game(&gi)) {
            if (error) *error = "core refused content " + base_name(content);
            return false;
        }
        game_loaded_ = true;
        if (hw_render_requested_) {
            if (error) *error = "core requires hardware (OpenGL/Vulkan) rendering, which gsgsim does not provide";
            return false;
        }
        retro_system_av_info av;
        memset(&av, 0, sizeof av);
        p_get_system_av_info(&av);
        apply_av(av);
        // Ports: 0 = joypad (also analog/mouse/keyboard are polled from it)
        p_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
        load_sram();
        g_rm = nullptr;
        return true;
    }

    std::string title() const override { return stem(content_path_) + "  [" + core_name_ + "]"; }
    std::string kind() const override { return "libretro"; }

    void run_frame(const gsg_input &in) override
    {
        cur_ = in;
        g_rm = this;
        // Keyboard callback cores want key events, not polling.
        if (kbd_cb_) push_key_events(in);
        p_run();
        g_rm = nullptr;
        frame_count++;
    }

    FrameView frame() const override
    {
        FrameView v;
        v.pixels = fb_.data();
        v.width = fb_w_;
        v.height = fb_h_;
        v.pitch_bytes = fb_w_ * 4;
        v.format = PixelFormat::XRGB8888;
        v.aspect = aspect_;
        return v;
    }

    double fps() const override { return fps_; }
    double audio_rate() const override { return rate_; }
    void drain_audio(std::vector<int16_t> &out) override
    {
        out.insert(out.end(), audio_.begin(), audio_.end());
        audio_.clear();
    }

    bool save_state(std::vector<uint8_t> &out) override
    {
        g_rm = this;
        size_t n = p_serialize_size();
        out.resize(n + 8);
        bool ok = n > 0 && p_serialize(out.data() + 8, n);
        memcpy(out.data(), &frame_count, 8);
        g_rm = nullptr;
        return ok;
    }
    bool load_state(const std::vector<uint8_t> &in) override
    {
        if (in.size() < 8) return false;
        g_rm = this;
        bool ok = p_unserialize(in.data() + 8, in.size() - 8);
        if (ok) memcpy(&frame_count, in.data(), 8);
        g_rm = nullptr;
        return ok;
    }
    void reset() override
    {
        g_rm = this;
        p_reset();
        g_rm = nullptr;
        frame_count = 0;
    }

    std::vector<MemoryRegion> memory() override
    {
        std::vector<MemoryRegion> out;
        static const struct { unsigned id; const char *name; } ids[] = {
            {RETRO_MEMORY_SYSTEM_RAM, "system RAM"},
            {RETRO_MEMORY_SAVE_RAM, "save RAM"},
            {RETRO_MEMORY_VIDEO_RAM, "video RAM"},
        };
        for (auto &r : ids) {
            size_t n = p_get_memory_size(r.id);
            void *d = p_get_memory_data(r.id);
            if (n && d) out.push_back({r.name, (const uint8_t *)d, n});
        }
        return out;
    }

    std::vector<WatchValue> watches() override
    {
        std::vector<WatchValue> out;
        for (auto &kv : options_) out.push_back({kv.first, kv.second.value});
        return out;
    }

    const uint8_t *leds() const override { return leds_; }

    void save_sram()
    {
        size_t n = p_get_memory_size(RETRO_MEMORY_SAVE_RAM);
        void *d = p_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        if (n && d) write_file(sram_path(), d, n);
    }

private:
    std::string sram_path() const { return join_path(save_dir_, stem(content_path_) + ".srm"); }
    void load_sram()
    {
        size_t n = p_get_memory_size(RETRO_MEMORY_SAVE_RAM);
        void *d = p_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        std::vector<uint8_t> buf;
        if (n && d && read_file(sram_path(), buf) && buf.size() == n) memcpy(d, buf.data(), n);
    }

    void apply_av(const retro_system_av_info &av)
    {
        fps_ = av.timing.fps > 1 ? av.timing.fps : 60.0;
        rate_ = av.timing.sample_rate > 1000 ? av.timing.sample_rate : 44100.0;
        apply_geometry(av.geometry);
    }
    void apply_geometry(const retro_game_geometry &g)
    {
        aspect_ = g.aspect_ratio > 0 ? g.aspect_ratio : 0.f;
        if (fb_.empty()) {
            fb_w_ = g.base_width ? (int)g.base_width : 320;
            fb_h_ = g.base_height ? (int)g.base_height : 240;
            fb_.assign((size_t)fb_w_ * fb_h_, 0xFF000000u);
        }
    }

    // Translate GameStation Go input to RetroPad (by printed legend).
    int16_t joypad(unsigned id) const
    {
        const uint32_t h = cur_.held;
        switch (id) {
        case RETRO_DEVICE_ID_JOYPAD_UP: return !!(h & GSG_BTN_UP);
        case RETRO_DEVICE_ID_JOYPAD_DOWN: return !!(h & GSG_BTN_DOWN);
        case RETRO_DEVICE_ID_JOYPAD_LEFT: return !!(h & GSG_BTN_LEFT);
        case RETRO_DEVICE_ID_JOYPAD_RIGHT: return !!(h & GSG_BTN_RIGHT);
        case RETRO_DEVICE_ID_JOYPAD_A: return !!(h & GSG_BTN_A);
        case RETRO_DEVICE_ID_JOYPAD_B: return !!(h & GSG_BTN_B);
        case RETRO_DEVICE_ID_JOYPAD_X: return !!(h & GSG_BTN_X);
        case RETRO_DEVICE_ID_JOYPAD_Y: return !!(h & GSG_BTN_Y);
        case RETRO_DEVICE_ID_JOYPAD_L: return !!(h & GSG_BTN_L1);
        case RETRO_DEVICE_ID_JOYPAD_R: return !!(h & GSG_BTN_R1);
        case RETRO_DEVICE_ID_JOYPAD_L2: return !!(h & GSG_BTN_L2);
        case RETRO_DEVICE_ID_JOYPAD_R2: return !!(h & GSG_BTN_R2);
        case RETRO_DEVICE_ID_JOYPAD_SELECT: return !!(h & (GSG_BTN_SELECT | GSG_BTN_COIN));
        case RETRO_DEVICE_ID_JOYPAD_START: return !!(h & GSG_BTN_START);
        }
        return 0;
    }
    int16_t joypad_mask() const
    {
        int16_t m = 0;
        for (unsigned i = 0; i < 16; i++)
            if (joypad(i)) m |= (int16_t)(1 << i);
        return m;
    }
    static unsigned keypad_retrok(int bit)
    {
        if (bit < 10) return RETROK_KP0 + bit;
        return bit == 10 ? RETROK_KP_MULTIPLY : RETROK_HASH;
    }
    int16_t keyboard(unsigned id) const
    {
        for (int b = 0; b < GSG_KEYPAD_COUNT; b++)
            if (keypad_retrok(b) == id) return !!(cur_.keys_held & (1u << b));
        if (id == RETROK_5) return !!(cur_.held & GSG_BTN_COIN);        // MAME-style coin
        if (id == RETROK_1) return !!(cur_.held & GSG_BTN_START);       // MAME-style start
        return 0;
    }
    void push_key_events(const gsg_input &in)
    {
        for (int b = 0; b < GSG_KEYPAD_COUNT; b++) {
            uint16_t bit = (uint16_t)(1u << b);
            if (in.keys_pressed & bit) kbd_cb_(true, keypad_retrok(b), 0, 0);
            if (in.keys_released & bit) kbd_cb_(false, keypad_retrok(b), 0, 0);
        }
    }

    // ---- libretro callbacks ----
    static void core_log(enum retro_log_level level, const char *fmt, ...)
    {
        char buf[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        if (level == RETRO_LOG_DEBUG) return;
        global_log().add(g_rm ? g_rm->frame_count : 0, level == RETRO_LOG_ERROR ? 2 : level == RETRO_LOG_WARN ? 1 : 0,
                         std::string("core: ") + buf);
    }

    static bool env(unsigned cmd, void *data)
    {
        RetroMachine *m = g_rm;
        if (!m) return false;
        switch (cmd & ~(unsigned)RETRO_ENVIRONMENT_EXPERIMENTAL) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            ((retro_log_callback *)data)->log = &RetroMachine::core_log;
            return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *(bool *)data = true;
            return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            auto f = *(const retro_pixel_format *)data;
            if (f != RETRO_PIXEL_FORMAT_0RGB1555 && f != RETRO_PIXEL_FORMAT_XRGB8888 && f != RETRO_PIXEL_FORMAT_RGB565)
                return false;
            m->pixfmt_ = f;
            return true;
        }
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            *(const char **)data = m->system_dir_.c_str();
            return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *(const char **)data = m->save_dir_.c_str();
            return true;
        case RETRO_ENVIRONMENT_SET_GEOMETRY:
            m->apply_geometry(*(const retro_game_geometry *)data);
            return true;
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
            m->apply_av(*(const retro_system_av_info *)data);
            m->av_changed = true;
            return true;
        case RETRO_ENVIRONMENT_SET_HW_RENDER:
            m->hw_render_requested_ = true;
            return false;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
            return true;
        case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
            *(uint64_t *)data = (1 << RETRO_DEVICE_JOYPAD) | (1 << RETRO_DEVICE_ANALOG) | (1 << RETRO_DEVICE_MOUSE) |
                                (1 << RETRO_DEVICE_KEYBOARD);
            return true;
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
            *(unsigned *)data = 0;   // legacy SET_VARIABLES path; every core supports it
            return true;
        case RETRO_ENVIRONMENT_SET_VARIABLES: {
            for (auto *v = (const retro_variable *)data; v && v->key; v++) m->define_option(v->key, v->value);
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            auto *v = (retro_variable *)data;
            auto it = m->options_.find(v->key ? v->key : "");
            if (it == m->options_.end()) { v->value = nullptr; return false; }
            v->value = it->second.value.c_str();
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *(bool *)data = false;
            return true;
        case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
            m->kbd_cb_ = ((const retro_keyboard_callback *)data)->callback;
            return true;
        case RETRO_ENVIRONMENT_SET_MESSAGE: {
            auto *msg = (const retro_message *)data;
            if (msg && msg->msg) global_log().add(m->frame_count, 0, std::string("core msg: ") + msg->msg);
            return true;
        }
        case RETRO_ENVIRONMENT_GET_LANGUAGE:
            *(unsigned *)data = RETRO_LANGUAGE_ENGLISH;
            return true;
        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
            *(int *)data = 1 | 2;
            return true;
        case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
            *(bool *)data = false;
            return true;
        case RETRO_ENVIRONMENT_GET_USERNAME:
            *(const char **)data = "gsgsim";
            return true;
        case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
        case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
        case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
        case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
        case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
        case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY:
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
        case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
            return true;
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
            return true;
        case RETRO_ENVIRONMENT_SHUTDOWN:
            global_log().add(m->frame_count, 1, "core requested shutdown");
            m->shutdown_requested = true;
            return true;
        default:
            return false;
        }
    }

    void define_option(const std::string &key, const char *spec)
    {
        // "Description; first|second|third" - first value is default.
        Option o;
        std::string s = spec ? spec : "";
        size_t semi = s.find(';');
        o.desc = s.substr(0, semi);
        std::string vals = semi == std::string::npos ? "" : s.substr(semi + 1);
        while (!vals.empty() && vals[0] == ' ') vals.erase(0, 1);
        size_t start = 0;
        while (start <= vals.size()) {
            size_t bar = vals.find('|', start);
            o.values.push_back(vals.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        o.value = o.values.empty() ? "" : o.values[0];
        auto ov = overrides_.find(key);
        if (ov != overrides_.end()) o.value = ov->second;
        options_[key] = o;
    }

    static void video(const void *data, unsigned w, unsigned h, size_t pitch)
    {
        RetroMachine *m = g_rm;
        if (!m || !data || !w || !h) return;   // NULL = dupe previous frame
        if ((int)w != m->fb_w_ || (int)h != m->fb_h_) {
            m->fb_w_ = (int)w;
            m->fb_h_ = (int)h;
            m->fb_.assign((size_t)w * h, 0xFF000000u);
        }
        for (unsigned y = 0; y < h; y++) {
            const uint8_t *row = (const uint8_t *)data + y * pitch;
            uint32_t *dst = m->fb_.data() + (size_t)y * w;
            switch (m->pixfmt_) {
            case RETRO_PIXEL_FORMAT_XRGB8888:
                for (unsigned x = 0; x < w; x++) dst[x] = ((const uint32_t *)row)[x] | 0xFF000000u;
                break;
            case RETRO_PIXEL_FORMAT_RGB565:
                for (unsigned x = 0; x < w; x++) {
                    uint16_t p = ((const uint16_t *)row)[x];
                    uint32_t r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
                    dst[x] = 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
                }
                break;
            default:   // 0RGB1555
                for (unsigned x = 0; x < w; x++) {
                    uint16_t p = ((const uint16_t *)row)[x];
                    uint32_t r = (p >> 10) & 31, g = (p >> 5) & 31, b = p & 31;
                    dst[x] = 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
                }
                break;
            }
        }
    }

    static void audio1(int16_t l, int16_t r)
    {
        if (!g_rm) return;
        g_rm->audio_.push_back(l);
        g_rm->audio_.push_back(r);
    }
    static size_t audio_batch(const int16_t *d, size_t frames)
    {
        if (!g_rm || !d) return frames;
        auto &a = g_rm->audio_;
        if (a.size() < (size_t)g_rm->rate_ * 2) a.insert(a.end(), d, d + frames * 2);
        return frames;
    }
    static void poll() {}
    static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
    {
        RetroMachine *m = g_rm;
        if (!m || port != 0) return 0;
        switch (device & RETRO_DEVICE_MASK) {
        case RETRO_DEVICE_JOYPAD:
            if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return m->joypad_mask();
            return m->joypad(id);
        case RETRO_DEVICE_ANALOG:
            // Paddle drives left stick X; trackball motion is not an analog stick.
            if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT && id == RETRO_DEVICE_ID_ANALOG_X) return m->cur_.paddle;
            return 0;
        case RETRO_DEVICE_MOUSE:
            switch (id) {
            case RETRO_DEVICE_ID_MOUSE_X: return m->cur_.trackball_dx;
            case RETRO_DEVICE_ID_MOUSE_Y: return m->cur_.trackball_dy;
            case RETRO_DEVICE_ID_MOUSE_LEFT: return !!(m->cur_.held & GSG_BTN_A);
            case RETRO_DEVICE_ID_MOUSE_RIGHT: return !!(m->cur_.held & GSG_BTN_B);
            }
            return 0;
        case RETRO_DEVICE_KEYBOARD:
            return m->keyboard(id);
        }
        return 0;
    }

public:
    bool av_changed = false;
    bool shutdown_requested = false;

private:
    void *lib_ = nullptr;
    bool inited_ = false, game_loaded_ = false, hw_render_requested_ = false;
    std::string core_name_, content_path_, system_dir_, save_dir_;
    retro_pixel_format pixfmt_ = RETRO_PIXEL_FORMAT_0RGB1555;
    std::vector<uint32_t> fb_;
    int fb_w_ = 0, fb_h_ = 0;
    float aspect_ = 0.f;
    double fps_ = 60.0, rate_ = 44100.0;
    std::vector<int16_t> audio_;
    gsg_input cur_{};
    retro_keyboard_event_t kbd_cb_ = nullptr;
    std::map<std::string, Option> options_;
    std::map<std::string, std::string> overrides_;
    uint8_t leds_[GSG_LED_COUNT] = {255, 255, 0, 0, 0, 0, 255, 0};

    void (*p_set_environment)(retro_environment_t);
    void (*p_set_video_refresh)(retro_video_refresh_t);
    void (*p_set_audio_sample)(retro_audio_sample_t);
    void (*p_set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*p_set_input_poll)(retro_input_poll_t);
    void (*p_set_input_state)(retro_input_state_t);
    void (*p_init)(void);
    void (*p_deinit)(void);
    unsigned (*p_api_version)(void);
    void (*p_get_system_info)(retro_system_info *);
    void (*p_get_system_av_info)(retro_system_av_info *);
    void (*p_set_controller_port_device)(unsigned, unsigned);
    void (*p_reset)(void);
    void (*p_run)(void);
    size_t (*p_serialize_size)(void);
    bool (*p_serialize)(void *, size_t);
    bool (*p_unserialize)(const void *, size_t);
    bool (*p_load_game)(const retro_game_info *);
    void (*p_unload_game)(void);
    void *(*p_get_memory_data)(unsigned);
    size_t (*p_get_memory_size)(unsigned);

};

}  // namespace

std::unique_ptr<Machine> make_retro_machine(const std::string &core_path, const std::string &content_path,
                                            const std::vector<std::pair<std::string, std::string>> &options,
                                            const std::string &system_dir, const std::string &save_dir,
                                            std::string *error)
{
    static bool core_loaded_once = false;
    // libretro cores keep global state; one per process is the safe rule.
    if (core_loaded_once) {
        if (error) *error = "only one libretro core may be loaded per gsgsim session; restart gsgsim to switch";
        return nullptr;
    }
    auto m = std::make_unique<RetroMachine>();
    if (!m->open(core_path, content_path, options, system_dir, save_dir, error)) return nullptr;
    core_loaded_once = true;
    return m;
}

}  // namespace gsg
