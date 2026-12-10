// throttle.h - run carts at GameStation Go speed, not desktop speed.
//
// gsgsim runs cart code natively, often 20x faster than the Go's ARM cores.
// Throttle replays gsgrun's main loop on a virtual device clock that runs at
// wall-clock speed:
//
//   each pass: run every 60 Hz tick that is due (at most 4, the rest are
//   dropped), upload the picture, present on the next refresh (vsync).
//
// Each tick's device cost is its measured host CPU time scaled by
// profile.bench_us / host_bench_us (the shared workload in
// src/common/perfbench.h timed on both); each upload costs profile.upload_us
// scaled by the cart's view size (set_view). So a cart that is too heavy, or
// that uploads a full 1024x600 frame, shows the same low screen rate and the
// same slowed simulation that it would on hardware. Game state is untouched
// except that catch-up ticks carry GSG_FRAME_NO_PRESENT, as on the device.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg {

struct PerfProfile {
    std::string id;          // section name, e.g. "go"
    std::string label;       // menu text
    std::string source;      // "measured", "estimate", ...
    std::string note;        // one line shown in the inspector
    double bench_us = 0;     // perfbench time on the device
    double upload_us = 0;    // texture upload of a full 1024x600 frame; scaled by view area
    double present_us = 0;   // fixed CPU cost per present (clear, copy, flip), vsync wait excluded
    double refresh_hz = 60;  // device display refresh
    bool vsync = true;       // present waits for the next refresh
    bool measured() const { return source == "measured"; }
};

// Built-in profiles, used when no gsg-perf.txt is found. Same values as tools/gsg-perf.txt.
std::vector<PerfProfile> builtin_perf_profiles();
// Parse gsg-perf.txt. Returns false (and leaves out untouched) on an unreadable file.
// Profiles written for another perfbench version are skipped with a warning.
bool load_perf_profiles(const std::string &path, std::vector<PerfProfile> &out, std::vector<std::string> &warnings);

// Time the perfbench workload on this machine: best of `runs`, in Throttle::clock() units.
double measure_host_bench_us(int runs = 15);

class Throttle {
public:
    // Host time source for frames and the bench: thread CPU time where the OS
    // has a precise one (microseconds on Linux, kilocycles on Windows).
    static double clock();

    // Finds gsg-perf.txt like gsg-leds.txt: explicit path, beside the cart, the SDK's tools/.
    void locate(const std::string &explicit_path, const std::string &cart_path);
    bool poll();   // reload when the file changes; true when it did
    void calibrate();   // re-time the host (a few ms)

    const std::vector<PerfProfile> &profiles() const { return profiles_; }
    const std::string &path() const { return path_; }
    const std::vector<std::string> &warnings() const { return warnings_; }

    // "off" disables throttling; any profile id selects it. Unknown ids keep the current choice.
    bool select(const std::string &id);
    const std::string &selected_id() const { return selected_; }
    const PerfProfile *active() const;   // nullptr when off
    std::string default_id() const;      // "measured" profile if present, else "go"

    double host_bench_us() const { return host_bench_us_; }
    double scale() const;                // device time per host time (0 when off)

    // ---- gsgrun loop replay, in device microseconds on a clock the caller owns.
    void restart(double now_us);                 // forget the timeline (pause, rewind, load)
    double busy_until() const;                   // next pass may start at this time
    // Starts a pass at max(now, busy_until()). Returns ticks to run now (0..4).
    int begin_pass(double now_us, double nominal_hz);
    void tick(double host_us);                   // one tick ran; host_us of clock() time
    // Upload + present. view_fraction: shown pixels / full screen. Returns present time.
    double end_pass(double view_fraction);

    // Stats over the last half second of device time.
    double sim_hz() const { return shown_sim_hz_; }       // ticks per second (60 when keeping up)
    double screen_fps() const { return shown_fps_; }      // presents per second
    double avg_tick_us() const { return shown_tick_avg_; }
    double peak_tick_us() const { return shown_tick_peak_; }
    double avg_upload_us() const { return shown_upload_; }
    int dropped() const { return shown_dropped_; }        // ticks dropped, last window
    double tick_budget_us(double nominal_hz) const { return 1e6 / std::max(1.0, nominal_hz); }
    bool struggling() const { return shown_sim_hz_ > 0 && shown_sim_hz_ < 57.0; }

    // Whole-run totals for headless reports.
    uint64_t total_ticks() const { return total_ticks_; }
    uint64_t total_presents() const { return total_presents_; }
    uint64_t total_dropped() const { return total_dropped_; }
    double total_device_s() const { return (dev_t_ - origin_) / 1e6; }
    double total_tick_peak_us() const { return total_tick_peak_; }
    double total_tick_avg_us() const { return total_ticks_ ? total_tick_sum_ / total_ticks_ : 0; }
    double total_upload_avg_us() const { return total_presents_ ? total_upload_sum_ / total_presents_ : 0; }

private:
    void reset_stats();
    void roll_window();

    std::vector<PerfProfile> profiles_;
    std::vector<std::string> warnings_;
    std::string path_, selected_ = "go";
    int64_t mtime_ = -1;
    double host_bench_us_ = 0;
    // timeline
    double origin_ = 0, dev_t_ = 0, next_tick_ = 0, period_us_ = 1e6 / 60;
    // window
    double win_start_ = 0, win_tick_sum_ = 0, win_tick_peak_ = 0, win_upload_ = 0;
    int win_ticks_ = 0, win_presents_ = 0, win_dropped_ = 0;
    double shown_sim_hz_ = 0, shown_fps_ = 0, shown_tick_avg_ = 0, shown_tick_peak_ = 0, shown_upload_ = 0;
    int shown_dropped_ = 0;
    uint64_t total_ticks_ = 0, total_presents_ = 0, total_dropped_ = 0;
    double total_tick_sum_ = 0, total_tick_peak_ = 0, total_upload_sum_ = 0;
};

}  // namespace gsg
