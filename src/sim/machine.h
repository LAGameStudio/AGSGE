// machine.h - something the simulator can run one frame at a time.
//
// Two implementations:
//   CartMachine  - native GameStation Go homebrew cart (.so/.dll, gsg.h ABI)
//   RetroMachine - libretro core + content, as the stock firmware runs games
//
// Debugger features (pause, step, rewind, replay, inspector) only use this
// interface, so they work identically for both.
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "gsg/gsg.h"

namespace gsg {

enum class PixelFormat { RGB565, XRGB8888 };

struct FrameView {
    const void *pixels = nullptr;
    int width = 0, height = 0;
    int pitch_bytes = 0;
    PixelFormat format = PixelFormat::RGB565;
    float aspect = 0.f;   // display aspect; 0 means width/height
    // Cart view (gsg_host::set_view): picture is shown on a GSG_SCREEN_W x
    // GSG_SCREEN_H screen at screen_w x screen_h, centred; 0 means fill.
    int screen_w = 0, screen_h = 0;
};

// Size a cart view is shown at on device: largest whole multiple that fits,
// else fill. Matches gsgrun.
inline void view_screen_size(int w, int h, int *sw, int *sh)
{
    int s = GSG_SCREEN_W / w < GSG_SCREEN_H / h ? GSG_SCREEN_W / w : GSG_SCREEN_H / h;
    if (s >= 1) { *sw = w * s; *sh = h * s; }
    else { *sw = GSG_SCREEN_W; *sh = GSG_SCREEN_H; }
}

struct MemoryRegion {
    std::string name;
    const uint8_t *data = nullptr;
    size_t size = 0;
};

struct WatchValue {
    std::string name;
    std::string value;
};

// Log shared by machines and simulator UI.
struct LogLine {
    uint64_t frame;
    std::string text;
    int level;   // 0 info, 1 warn, 2 error, 3 marker
};
class Log {
public:
    void add(uint64_t frame, int level, const std::string &text);
    const std::deque<LogLine> &lines() const { return lines_; }
private:
    std::deque<LogLine> lines_;
};
Log &global_log();

class Machine {
public:
    virtual ~Machine() = default;
    virtual std::string title() const = 0;
    virtual std::string kind() const = 0;            // "cart" or "libretro"

    // Run one frame. Audio produced goes to the internal buffer.
    virtual void run_frame(const gsg_input &in) = 0;
    virtual FrameView frame() const = 0;

    virtual double fps() const { return 60.0; }
    virtual double audio_rate() const { return GSG_AUDIO_RATE; }
    // Append produced stereo s16 samples to out and clear internal buffer.
    virtual void drain_audio(std::vector<int16_t> &out) = 0;

    // Snapshots: complete machine state, deterministic given equal input.
    virtual bool save_state(std::vector<uint8_t> &out) = 0;
    virtual bool load_state(const std::vector<uint8_t> &in) = 0;
    virtual void reset() = 0;

    // Inspector
    virtual std::vector<MemoryRegion> memory() { return {}; }
    virtual std::vector<WatchValue> watches() { return {}; }
    virtual const uint8_t *leds() const { return nullptr; }   // GSG_LED_COUNT entries

    // Hot reload: return true when code was swapped this call.
    virtual bool poll_reload() { return false; }
    // Set by host->breakpoint(); cleared by simulator.
    bool break_requested = false;
    std::string break_reason;
    // Set by host->request_quit(); simulator closes after this frame.
    bool quit_requested = false;
    // host->set_home_quit(); gsgsim has no hold-HOME exit, so this is only shown.
    bool home_quit = true;

    uint64_t frame_count = 0;
};

std::unique_ptr<Machine> make_cart_machine(const std::string &path, const std::string &data_dir,
                                           std::string *error);
std::unique_ptr<Machine> make_retro_machine(const std::string &core_path, const std::string &content_path,
                                            const std::vector<std::pair<std::string, std::string>> &options,
                                            const std::string &system_dir, const std::string &save_dir,
                                            std::string *error);

}  // namespace gsg
