// throttle.h - run carts at GameStation Go speed, not desktop speed.
//
// gsgsim runs cart code natively, often 20x faster than the Go's ARM cores.
// Throttle scales each frame's measured host time into an estimated device
// time, then holds the frame on screen for as many device refreshes as that
// estimate needs. A frame that would miss vsync on a Go misses it here too:
// the game drops to 30 fps, audio starves, and the inspector says why.
//
//   device_us = host_us * (profile.bench_us / host_bench_us) + profile.present_us
//
// bench_us is how long the shared workload (src/common/perfbench.h) takes on
// the device; host_bench_us is the same workload timed on this machine at
// start-up. Profiles live in gsg-perf.txt (tools/ copy documents every value
// and where it came from). Game logic never sees any of this: input, state,
// replays and rewind stay frame-exact, only wall-clock pacing changes.
#pragma once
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
    double present_us = 0;   // texture upload + present per frame on the device
    double refresh_hz = 60;  // device display refresh
    bool vsync = true;       // frame that misses a refresh waits for the next one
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

    // Account one machine frame that took host_us of clock() time. nominal_hz is the
    // machine's own frame rate. Returns how many nominal frame periods the frame
    // occupies on the device (1 when it fits, 2 at half speed, ...; fractional without vsync).
    double frame(double host_us, double nominal_hz);

    // Stats over the last second of frames, for the inspector and status line.
    double last_device_us() const { return last_device_us_; }
    double avg_device_us() const { return shown_avg_; }
    double peak_device_us() const { return shown_peak_; }
    double budget_us(double nominal_hz) const;
    int slow_percent() const { return shown_slow_; }     // % of recent frames over budget
    double device_fps() const { return shown_fps_; }     // what a Go would show

    // Whole-run totals for headless reports.
    uint64_t total_frames() const { return total_frames_; }
    uint64_t total_slow() const { return total_slow_; }
    double total_peak_us() const { return total_peak_; }
    double total_avg_us() const { return total_frames_ ? total_sum_ / total_frames_ : 0; }

private:
    void reset_stats();

    std::vector<PerfProfile> profiles_;
    std::vector<std::string> warnings_;
    std::string path_, selected_ = "go";
    int64_t mtime_ = -1;
    double host_bench_us_ = 0;
    double last_device_us_ = 0;
    // window accumulators
    double win_sum_ = 0, win_peak_ = 0, win_periods_ = 0;
    int win_n_ = 0, win_slow_ = 0;
    double shown_avg_ = 0, shown_peak_ = 0, shown_fps_ = 0;
    int shown_slow_ = 0;
    uint64_t total_frames_ = 0, total_slow_ = 0;
    double total_sum_ = 0, total_peak_ = 0;
};

}  // namespace gsg
