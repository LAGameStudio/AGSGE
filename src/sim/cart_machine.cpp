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
        cart_->frame(&host_, state_.data(), &in);
        frame_count++;
    }

    FrameView frame() const override
    {
        FrameView v;
        v.pixels = fb_.data();
        v.width = GSG_SCREEN_W;
        v.height = GSG_SCREEN_H;
        v.pitch_bytes = GSG_SCREEN_W * 2;
        v.format = PixelFormat::RGB565;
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

    // ---- host callbacks ----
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

    std::string path_, data_dir_;
    void *lib_ = nullptr;
    const gsg_cart *cart_ = nullptr;
    gsg_host host_;
    std::vector<uint16_t> fb_;
    std::vector<uint8_t> state_;
    std::vector<int16_t> audio_;
    std::vector<Watch> watches_;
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
