// cart_machine.cpp - hosts a native homebrew cart with hot reload.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "../common/platform.h"
#include "machine.h"

namespace gsg {

void Log::add(uint64_t frame, int level, const std::string &text)
{
    lines_.push_back({frame, text, level});
    while (lines_.size() > 400) lines_.pop_front();
    const char *tag = level == 3 ? "MARK" : level == 2 ? "ERR " : level == 1 ? "WARN" : "INFO";
    fprintf(level >= 1 && level <= 2 ? stderr : stdout, "[%6llu] %s %s\n", (unsigned long long)frame, tag,
            text.c_str());
}

Log &global_log()
{
    static Log log;
    return log;
}

namespace {

struct Watch {
    std::string name;
    int type;
    size_t offset;
};

class CartMachine;
CartMachine *g_active = nullptr;   // host callbacks carry no user pointer

class CartMachine final : public Machine {
public:
    CartMachine(std::string path, std::string data_dir) : path_(std::move(path)), data_dir_(std::move(data_dir))
    {
        fb_.assign((size_t)GSG_SCREEN_W * GSG_SCREEN_H, 0);
        memset(leds_, 0, sizeof leds_);
        memset(&host_, 0, sizeof host_);
        host_.api_version = GSG_API_VERSION;
        host_.host_name = "gsgsim";
        host_.fb = fb_.data();
        host_.pitch = GSG_SCREEN_W;
        host_.audio_push = &CartMachine::cb_audio;
        host_.led_set = &CartMachine::cb_led;
        host_.log = &CartMachine::cb_log;
        host_.watch = &CartMachine::cb_watch;
        host_.breakpoint = &CartMachine::cb_break;
        host_.marker = &CartMachine::cb_marker;
        host_.data_dir = data_dir_.c_str();
        host_.raw_events = &CartMachine::cb_raw_events;
        host_.raw_device_name = &CartMachine::cb_raw_device_name;
        host_.set_view = &CartMachine::cb_set_view;
        host_.request_quit = &CartMachine::cb_request_quit;
        host_.set_home_quit = &CartMachine::cb_set_home_quit;
    }

    ~CartMachine() override
    {
        Activate a(this);
        if (cart_ && cart_->shutdown) cart_->shutdown(&host_, state_.data());
        dl_close(lib_);
    }

    bool load(std::string *error)
    {
        if (!load_library(error)) return false;
        state_.assign(cart_->state_size, 0);
        Activate a(this);
        cart_->init(&host_, state_.data());
        return true;
    }

    std::string title() const override { return cart_ && cart_->name ? cart_->name : stem(path_); }
    std::string kind() const override { return "cart"; }

    void run_frame(const gsg_input &in) override
    {
        Activate a(this);
        synthesize_raw(in);
        cart_->frame(&host_, state_.data(), &in);
        frame_count++;
    }

    FrameView frame() const override
    {
        FrameView v;
        v.pixels = fb_.data();
        v.width = view_w_;
        v.height = view_h_;
        v.pitch_bytes = GSG_SCREEN_W * 2;
        v.format = PixelFormat::RGB565;
        if (view_w_ != GSG_SCREEN_W || view_h_ != GSG_SCREEN_H) {
            view_screen_size(view_w_, view_h_, &v.screen_w, &v.screen_h);
            v.aspect = (float)v.screen_w / (float)v.screen_h;
        }
        return v;
    }

    void drain_audio(std::vector<int16_t> &out) override
    {
        out.insert(out.end(), audio_.begin(), audio_.end());
        audio_.clear();
    }

    // Snapshot layout: magic, frame_count, state bytes, leds.
    bool save_state(std::vector<uint8_t> &out) override
    {
        out.clear();
        put(out, kMagic);
        put(out, frame_count);
        put(out, (uint64_t)state_.size());
        out.insert(out.end(), state_.begin(), state_.end());
        out.insert(out.end(), leds_, leds_ + GSG_LED_COUNT);
        return true;
    }

    bool load_state(const std::vector<uint8_t> &in) override
    {
        size_t pos = 0;
        uint32_t magic;
        uint64_t fc, n;
        if (!get(in, pos, magic) || magic != kMagic || !get(in, pos, fc) || !get(in, pos, n)) return false;
        if (n != state_.size() || pos + n + GSG_LED_COUNT > in.size()) return false;
        memcpy(state_.data(), in.data() + pos, n);
        memcpy(leds_, in.data() + pos + n, GSG_LED_COUNT);
        frame_count = fc;
        return true;
    }

    void reset() override
    {
        Activate a(this);
        if (cart_->shutdown) cart_->shutdown(&host_, state_.data());
        std::fill(state_.begin(), state_.end(), 0);
        watches_.clear();
        frame_count = 0;
        quit_requested = false;
        home_quit = true;
        cart_->init(&host_, state_.data());
    }

    std::vector<MemoryRegion> memory() override { return {{"cart state", state_.data(), state_.size()}}; }

    std::vector<WatchValue> watches() override
    {
        std::vector<WatchValue> out;
        char buf[64];
        for (const Watch &w : watches_) {
            size_t need = w.type == GSG_WATCH_U8 || w.type == GSG_WATCH_BOOL ? 1 : 4;
            if (w.offset + need > state_.size()) {
                out.push_back({w.name, "<out of range>"});
                continue;
            }
            const uint8_t *p = state_.data() + w.offset;
            int32_t i32; uint32_t u32; float f;
            switch (w.type) {
            case GSG_WATCH_I32: memcpy(&i32, p, 4); snprintf(buf, sizeof buf, "%d", i32); break;
            case GSG_WATCH_U32: memcpy(&u32, p, 4); snprintf(buf, sizeof buf, "%u", u32); break;
            case GSG_WATCH_HEX32: memcpy(&u32, p, 4); snprintf(buf, sizeof buf, "0x%08X", u32); break;
            case GSG_WATCH_F32: memcpy(&f, p, 4); snprintf(buf, sizeof buf, "%.4f", f); break;
            case GSG_WATCH_U8: snprintf(buf, sizeof buf, "%u", *p); break;
            case GSG_WATCH_BOOL: snprintf(buf, sizeof buf, "%s", *p ? "true" : "false"); break;
            default: snprintf(buf, sizeof buf, "?"); break;
            }
            out.push_back({w.name, buf});
        }
        return out;
    }

    const uint8_t *leds() const override { return leds_; }

    // Reload when cart file changed and has been stable for two polls.
    bool poll_reload() override
    {
        int64_t mt = file_mtime_ns(path_), sz = file_size(path_);
        if (mt < 0 || sz <= 0) return false;
        if (mt == loaded_mtime_) return false;
        if (mt != pending_mtime_ || sz != pending_size_) {
            pending_mtime_ = mt;
            pending_size_ = sz;
            return false;
        }
        // Stable: swap code.
        Activate a(this);
        void *old_lib = lib_;
        const gsg_cart *old_cart = cart_;
        size_t old_size = state_.size();
        std::string err;
        lib_ = nullptr;
        if (!load_library(&err)) {
            global_log().add(frame_count, 2, "hot reload failed: " + err + " (keeping previous code)");
            lib_ = old_lib;
            cart_ = old_cart;
            loaded_mtime_ = mt;
            return false;
        }
        if (old_cart->shutdown) old_cart->shutdown(&host_, state_.data());
        dl_close(old_lib);
        watches_.clear();
        if (cart_->state_size != old_size) {
            global_log().add(frame_count, 1, "state_size changed; cart restarted from init()");
            state_.assign(cart_->state_size, 0);
            frame_count = 0;
            cart_->init(&host_, state_.data());
        } else if (cart_->reload) {
            cart_->reload(&host_, state_.data());
        }
        global_log().add(frame_count, 0, "hot reloaded " + base_name(path_));
        return true;
    }

private:
    static constexpr uint32_t kMagic = 0x47534731;   // "GSG1"

    struct Activate {
        CartMachine *prev;
        explicit Activate(CartMachine *m) : prev(g_active) { g_active = m; }
        ~Activate() { g_active = prev; }
    };

    template <class T> static void put(std::vector<uint8_t> &v, const T &x)
    {
        const uint8_t *p = (const uint8_t *)&x;
        v.insert(v.end(), p, p + sizeof x);
    }
    template <class T> static bool get(const std::vector<uint8_t> &v, size_t &pos, T &x)
    {
        if (pos + sizeof x > v.size()) return false;
        memcpy(&x, v.data() + pos, sizeof x);
        pos += sizeof x;
        return true;
    }

    bool load_library(std::string *error)
    {
        // Load from a private copy so the build system can overwrite the
        // original (Windows locks loaded DLLs) and dlopen never returns a
        // cached handle for the same path.
        int64_t mt = file_mtime_ns(path_);
        std::string copy = join_path(temp_dir(), stem(path_) + "-" + std::to_string(++generation_) + dl_suffix());
        if (!copy_file(path_, copy)) {
            if (error) *error = "cannot read " + path_;
            return false;
        }
        void *lib = dl_open(copy, error);
        if (!lib) return false;
        auto entry = (gsg_cart_entry_fn)dl_sym(lib, GSG_CART_ENTRY_SYMBOL);
        if (!entry) {
            if (error) *error = "missing symbol gsg_cart_entry";
            dl_close(lib);
            return false;
        }
        const gsg_cart *cart = entry();
        if (!cart || cart->api_version != GSG_API_VERSION || !cart->init || !cart->frame) {
            if (error) *error = "cart api_version mismatch or missing init/frame";
            dl_close(lib);
            return false;
        }
        lib_ = lib;
        cart_ = cart;
        loaded_mtime_ = pending_mtime_ = mt;
        pending_size_ = file_size(path_);
        return true;
    }

    // ---- synthetic raw events --------------------------------------------
    // A simulator has no evdev, so it reports what gsgrun would read on
    // hardware for this frame's input: same codes, same devices, flagged
    // GSG_RAW_SYNTHETIC. Derived from `in` alone, so replay stays exact.
    enum { SIM_KEYS, SIM_BALL, SIM_VOLUME };
    void synthesize_raw(const gsg_input &in)
    {
        static const uint16_t btn_code[GSG_BTN_COUNT] = {103, 108, 105, 106, 305, 307, 304, 308,
                                                         306, 309, 312, 313, 316, 311, 102, GSG_RAW_CODE_UNKNOWN};
        static const uint16_t key_code[GSG_KEYPAD_COUNT] = {82, 79, 80, 81, 75, 76, 77, 71, 72, 73, 10, 11};
        static const uint16_t aux_code[GSG_AUX_COUNT] = {317, 318, 114, 115, 272, 273, 274};
        static const uint8_t aux_dev[GSG_AUX_COUNT] = {SIM_KEYS, SIM_KEYS, SIM_VOLUME, SIM_VOLUME,
                                                       SIM_BALL, SIM_BALL, SIM_BALL};
        raw_.clear();
        uint32_t t = (uint32_t)(frame_count * 16667u);
        auto push = [&](int dev, uint16_t type, uint16_t code, int32_t value) {
            gsg_raw_event e;
            e.time_us = t;
            e.type = type;
            e.code = code;
            e.value = value;
            e.device = (uint16_t)dev;
            e.source = dev == SIM_KEYS ? GSG_RAW_SRC_KEYS : dev == SIM_BALL ? GSG_RAW_SRC_TRACKBALL
                                       : GSG_RAW_SRC_VOLUME;
            e.flags = GSG_RAW_MAPPED | GSG_RAW_SYNTHETIC;
            raw_.push_back(e);
        };
        uint32_t edges = in.pressed | in.released;
        // On hardware a trackball click arrives as BTN_LEFT alone; host derives A from it.
        uint32_t ball_a = (in.aux_pressed | in.aux_released) & GSG_AUX_BALL_LEFT ? GSG_BTN_A : 0;
        for (int i = 0; i < GSG_BTN_COUNT; i++)
            if ((edges & ~ball_a) & (1u << i)) push(SIM_KEYS, 1, btn_code[i], (in.pressed >> i) & 1);
        for (int i = 0; i < GSG_KEYPAD_COUNT; i++)
            if ((in.keys_pressed | in.keys_released) & (1u << i)) push(SIM_KEYS, 1, key_code[i], (in.keys_pressed >> i) & 1);
        for (int i = 0; i < GSG_AUX_COUNT; i++)
            if ((in.aux_pressed | in.aux_released) & (1u << i)) push(aux_dev[i], 1, aux_code[i], (in.aux_pressed >> i) & 1);
        if (in.trackball_dx) push(SIM_BALL, 2, 2 /* REL_Z */, in.trackball_dx);
        if (in.trackball_dy) push(SIM_BALL, 2, 3 /* REL_RX */, in.trackball_dy);
        // Built-in spinner on agpio-keys, 512 per detent in gsg_input. Key mode 12 reports
        // a position wrapping 0..80 (ABS_Z); key mode 25 reports signed REL_X detents.
        // Like evdev's initial axis state, a position-mode spinner reports where it is
        // before it moves, so a reader has a baseline for its first delta.
        bool position = (in.paddle_flags & GSG_PADDLE_POSITION) != 0;
        if (position && !spin_abs_reported_) push(SIM_KEYS, 3, 2 /* ABS_Z */, spin_abs_);
        spin_abs_reported_ = position;
        if (in.paddle_delta) {
            int32_t det = (in.paddle_delta + (in.paddle_delta > 0 ? 256 : -256)) / 512;
            if (!det) det = in.paddle_delta > 0 ? 1 : -1;
            if (in.paddle_flags & GSG_PADDLE_POSITION) {
                spin_abs_ = ((spin_abs_ + det) % GSG_SPINNER_ABS_POSITIONS + GSG_SPINNER_ABS_POSITIONS) % GSG_SPINNER_ABS_POSITIONS;
                push(SIM_KEYS, 3, 2 /* ABS_Z */, spin_abs_);
            } else {
                push(SIM_KEYS, 2, 0 /* REL_X */, det);
            }
        }
    }

    // ---- host callbacks ----
    static int cb_raw_events(const gsg_raw_event **events)
    {
        if (!events) return 0;
        *events = g_active && !g_active->raw_.empty() ? g_active->raw_.data() : nullptr;
        return g_active ? (int)g_active->raw_.size() : 0;
    }
    static const char *cb_raw_device_name(int device)
    {
        static const char *names[] = {"sim agpio-keys", "sim XC Track Ball", "sim zadc-keys"};
        return device >= 0 && device < 3 ? names[device] : nullptr;
    }
    static void cb_audio(const int16_t *s, int frames)
    {
        if (!g_active || !s || frames <= 0) return;
        auto &a = g_active->audio_;
        if (a.size() > (size_t)GSG_AUDIO_RATE * 2) return;   // >1 s backlog: drop
        a.insert(a.end(), s, s + frames * 2);
    }
    static void cb_led(int led, uint8_t v)
    {
        if (g_active && led >= 0 && led < GSG_LED_COUNT) g_active->leds_[led] = v;
    }
    static void cb_log(const char *fmt, ...)
    {
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        global_log().add(g_active ? g_active->frame_count : 0, 0, buf);
    }
    static void cb_watch(const char *name, int type, size_t offset)
    {
        if (!g_active || !name) return;
        for (Watch &w : g_active->watches_)
            if (w.name == name) { w.type = type; w.offset = offset; return; }
        g_active->watches_.push_back({name, type, offset});
    }
    static void cb_break(const char *reason)
    {
        if (!g_active) return;
        g_active->break_requested = true;
        g_active->break_reason = reason ? reason : "breakpoint";
        global_log().add(g_active->frame_count, 1, "breakpoint: " + g_active->break_reason);
    }
    static void cb_marker(const char *label)
    {
        if (g_active && label) global_log().add(g_active->frame_count, 3, label);
    }
    static int cb_set_view(int w, int h)
    {
        if (!g_active || w < 16 || h < 16 || w > GSG_SCREEN_W || h > GSG_SCREEN_H) return 0;
        g_active->view_w_ = w;
        g_active->view_h_ = h;
        return 1;
    }

    static void cb_request_quit()
    {
        if (!g_active) return;
        if (!g_active->quit_requested) global_log().add(g_active->frame_count, 3, "cart asked to quit");
        g_active->quit_requested = true;
    }
    static void cb_set_home_quit(int enabled)
    {
        if (!g_active || g_active->home_quit == (enabled != 0)) return;
        g_active->home_quit = enabled != 0;
        global_log().add(g_active->frame_count, 0, enabled ? "cart gave HOME back to host" : "cart took over HOME");
    }

    std::string path_, data_dir_;
    void *lib_ = nullptr;
    const gsg_cart *cart_ = nullptr;
    gsg_host host_;
    std::vector<uint16_t> fb_;
    int view_w_ = GSG_SCREEN_W, view_h_ = GSG_SCREEN_H;
    std::vector<uint8_t> state_;
    std::vector<int16_t> audio_;
    std::vector<Watch> watches_;
    std::vector<gsg_raw_event> raw_;
    int32_t spin_abs_ = 40;   // simulated ABS_Z spinner position (key mode 12), 0..80
    bool spin_abs_reported_ = false;
    uint8_t leds_[GSG_LED_COUNT];
    int64_t loaded_mtime_ = -1, pending_mtime_ = -1, pending_size_ = -1;
    int generation_ = 0;
};

}  // namespace

std::unique_ptr<Machine> make_cart_machine(const std::string &path, const std::string &data_dir,
                                           std::string *error)
{
    make_dirs(data_dir);
    auto m = std::make_unique<CartMachine>(path, data_dir);
    if (!m->load(error)) return nullptr;
    return m;
}

}  // namespace gsg
