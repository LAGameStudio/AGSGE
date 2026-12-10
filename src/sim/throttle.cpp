#include "throttle.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../common/perfbench.h"
#include "../common/platform.h"
#include "desktop.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <time.h>
#endif

namespace gsg {

// CPU time this thread has used, so a frame preempted by another program is not
// mistaken for a heavy frame. Units cancel out in Throttle::scale().
double Throttle::clock()
{
#if defined(_WIN32)
    ULONG64 cycles = 0;   // GetThreadTimes ticks at 15.6 ms: far too coarse
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return (double)cycles / 1000.0;
#elif defined(__linux__)
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
#else
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

std::vector<PerfProfile> builtin_perf_profiles()
{
    // Keep in step with tools/gsg-perf.txt, which explains each number.
    PerfProfile go;
    go.id = "go";
    go.label = "GameStation Go";
    go.source = "estimate";
    go.note = "CPU est. A7 1.0 GHz; upload measured";
    go.bench_us = 8090;
    go.upload_us = 34000;
    PerfProfile worst;
    worst.id = "worst";
    worst.label = "Go, worst case";
    worst.source = "estimate";
    worst.note = "CPU est. A7 600 MHz; upload measured";
    worst.bench_us = 16170;
    worst.upload_us = 34000;
    return {go, worst};
}

static std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool load_perf_profiles(const std::string &path, std::vector<PerfProfile> &out, std::vector<std::string> &warnings)
{
    std::vector<uint8_t> bytes;
    if (path.empty() || !read_file(path, bytes)) return false;
    std::string text(bytes.begin(), bytes.end());
    std::vector<PerfProfile> got;
    std::vector<bool> version_ok;
    size_t pos = 0;
    int line_no = 0;
    char w[200];
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        line_no++;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;
        if (line[0] == '[') {
            size_t close = line.find(']');
            PerfProfile p;
            p.id = trim(line.substr(1, close == std::string::npos ? std::string::npos : close - 1));
            p.label = p.id;
            if (p.id.empty() || p.id == "off") {
                snprintf(w, sizeof w, "line %d: profile needs a name other than 'off'", line_no);
                warnings.push_back(w);
                p.id = "unnamed" + std::to_string(line_no);
            }
            got.push_back(p);
            version_ok.push_back(false);
            continue;
        }
        if (got.empty()) {
            snprintf(w, sizeof w, "line %d: value before any [profile] section", line_no);
            warnings.push_back(w);
            continue;
        }
        size_t sp = line.find_first_of(" \t");
        std::string key = line.substr(0, sp), val = sp == std::string::npos ? "" : trim(line.substr(sp));
        PerfProfile &p = got.back();
        double num = atof(val.c_str());
        if (key == "label") p.label = val;
        else if (key == "source") p.source = val;
        else if (key == "note") p.note = val;
        else if (key == "bench_version") version_ok.back() = (int)num == GSG_PERFBENCH_VERSION;
        else if (key == "bench_us") p.bench_us = num;
        else if (key == "upload_us") p.upload_us = num;
        else if (key == "present_us") p.present_us = num;
        else if (key == "refresh_hz") p.refresh_hz = num;
        else if (key == "vsync") p.vsync = num != 0;
        else {
            snprintf(w, sizeof w, "line %d: unknown key '%s'", line_no, key.c_str());
            warnings.push_back(w);
        }
    }
    out.clear();
    for (size_t i = 0; i < got.size(); i++) {
        PerfProfile &p = got[i];
        if (!version_ok[i]) {
            snprintf(w, sizeof w, "[%s] skipped: bench_version is not %d (re-run gsgrun --bench)", p.id.c_str(),
                     GSG_PERFBENCH_VERSION);
            warnings.push_back(w);
        } else if (p.bench_us <= 0 || p.refresh_hz < 1 || p.present_us < 0 || p.upload_us < 0) {
            snprintf(w, sizeof w, "[%s] skipped: needs bench_us > 0 and refresh_hz >= 1", p.id.c_str());
            warnings.push_back(w);
        } else out.push_back(p);
    }
    return true;
}

double measure_host_bench_us(int runs)
{
    std::vector<uint16_t> fb((size_t)GSG_SCREEN_W * GSG_SCREEN_H);
    std::vector<gsg_perfbench_entity> ents(GSG_PERFBENCH_ENTITIES);
    volatile uint32_t sink = 0;
    double best = 1e30;
    for (int i = 0; i < runs + 2; i++) {
        double t0 = Throttle::clock();
        sink = sink + gsg_perfbench_run(fb.data(), ents.data());
        double us = Throttle::clock() - t0;
        if (i >= 2) best = std::min(best, us);   // two warm-up runs wake the CPU's clock
    }
    (void)sink;
    return best;
}

void Throttle::locate(const std::string &explicit_path, const std::string &cart_path)
{
    std::vector<std::string> tries;
    if (!explicit_path.empty()) tries.push_back(explicit_path);
    else {
        if (!cart_path.empty()) tries.push_back(join_path(dir_name(absolute_path(cart_path)), "gsg-perf.txt"));
        std::string d = exe_dir();
        for (const char *rel : {"tools", "../tools", "../../tools"})
            tries.push_back(join_path(join_path(d, rel), "gsg-perf.txt"));
    }
    path_.clear();
    for (const std::string &p : tries)
        if (file_exists(p)) { path_ = absolute_path(p); break; }
    if (path_.empty() && !explicit_path.empty()) path_ = explicit_path;
    mtime_ = -2;
    poll();
}

bool Throttle::poll()
{
    int64_t mt = path_.empty() ? -1 : file_mtime_ns(path_);
    if (mt == mtime_) return false;
    mtime_ = mt;
    warnings_.clear();
    std::vector<PerfProfile> loaded;
    if (!load_perf_profiles(path_, loaded, warnings_) || loaded.empty()) {
        if (!path_.empty() && mt >= 0 && loaded.empty()) warnings_.push_back("no usable profile; using built-in estimates");
        loaded = builtin_perf_profiles();
    }
    profiles_ = loaded;
    if (selected_ != "off" && !active()) selected_ = default_id();
    reset_stats();
    return true;
}

void Throttle::calibrate()
{
    host_bench_us_ = measure_host_bench_us();
    reset_stats();
}

bool Throttle::select(const std::string &id)
{
    if (id == "off") { selected_ = id; reset_stats(); return true; }
    for (const PerfProfile &p : profiles_)
        if (p.id == id) {
            selected_ = id;
            if (host_bench_us_ <= 0) calibrate();
            reset_stats();
            return true;
        }
    return false;
}

const PerfProfile *Throttle::active() const
{
    if (selected_ == "off") return nullptr;
    for (const PerfProfile &p : profiles_)
        if (p.id == selected_) return &p;
    return nullptr;
}

std::string Throttle::default_id() const
{
    for (const PerfProfile &p : profiles_)
        if (p.measured()) return p.id;
    for (const PerfProfile &p : profiles_)
        if (p.id == "go") return p.id;
    return profiles_.empty() ? "off" : profiles_.front().id;
}

double Throttle::scale() const
{
    const PerfProfile *p = active();
    return p && host_bench_us_ > 0 ? p->bench_us / host_bench_us_ : 0;
}

void Throttle::restart(double now_us)
{
    origin_ = dev_t_ = next_tick_ = now_us;
    win_start_ = now_us;
}

double Throttle::busy_until() const
{
    return std::max(dev_t_, next_tick_);
}

int Throttle::begin_pass(double now_us, double nominal_hz)
{
    period_us_ = 1e6 / std::max(1.0, nominal_hz);
    // The desktop itself fell far behind the device clock (debugger stop, slow host):
    // drop that time rather than replay it, as gsgrun drops time after a stall.
    if (now_us - busy_until() > 250000) { dev_t_ = now_us; next_tick_ = now_us; }
    dev_t_ = std::max(dev_t_, next_tick_);
    // gsgrun: due = ticks whose time has come; more than 4 are dropped.
    int due = (int)((dev_t_ - next_tick_) / period_us_) + 1;
    if (due > 4) {
        win_dropped_ += due - 4;
        total_dropped_ += (uint64_t)(due - 4);
        next_tick_ += (due - 4) * period_us_;
        due = 4;
    }
    return due;
}

void Throttle::tick(double host_us)
{
    double dev = host_us * scale();
    dev_t_ += dev;
    next_tick_ += period_us_;
    win_tick_sum_ += dev;
    win_tick_peak_ = std::max(win_tick_peak_, dev);
    win_ticks_++;
    total_ticks_++;
    total_tick_sum_ += dev;
    total_tick_peak_ = std::max(total_tick_peak_, dev);
}

double Throttle::end_pass(double view_fraction)
{
    const PerfProfile *p = active();
    if (!p) return dev_t_;
    double up = p->upload_us * std::max(0.0, std::min(1.0, view_fraction));
    dev_t_ += up + p->present_us;
    if (p->vsync) {   // SDL_RenderPresent returns at the next refresh
        double refresh = 1e6 / p->refresh_hz;
        dev_t_ = origin_ + std::ceil((dev_t_ - origin_) / refresh - 1e-9) * refresh;
    }
    win_upload_ += up;
    win_presents_++;
    total_presents_++;
    total_upload_sum_ += up;
    if (dev_t_ - win_start_ >= 500000) roll_window();
    return dev_t_;
}

void Throttle::roll_window()
{
    double secs = (dev_t_ - win_start_) / 1e6;
    shown_sim_hz_ = (win_ticks_ + 0.0) / secs;
    shown_fps_ = win_presents_ / secs;
    shown_tick_avg_ = win_ticks_ ? win_tick_sum_ / win_ticks_ : 0;
    shown_tick_peak_ = win_tick_peak_;
    shown_upload_ = win_presents_ ? win_upload_ / win_presents_ : 0;
    shown_dropped_ = win_dropped_;
    win_start_ = dev_t_;
    win_tick_sum_ = win_tick_peak_ = win_upload_ = 0;
    win_ticks_ = win_presents_ = win_dropped_ = 0;
}

void Throttle::reset_stats()
{
    win_start_ = dev_t_;
    win_tick_sum_ = win_tick_peak_ = win_upload_ = 0;
    win_ticks_ = win_presents_ = win_dropped_ = 0;
    shown_sim_hz_ = shown_fps_ = shown_tick_avg_ = shown_tick_peak_ = shown_upload_ = 0;
    shown_dropped_ = 0;
    total_ticks_ = total_presents_ = total_dropped_ = 0;
    total_tick_sum_ = total_tick_peak_ = total_upload_sum_ = 0;
    origin_ = dev_t_;
}

}  // namespace gsg
