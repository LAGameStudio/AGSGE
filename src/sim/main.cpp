// gsgsim - GameStation Go device simulator and homebrew debugger.
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "../common/input_builder.h"
#include "../common/ledmap.h"
#include "../common/platform.h"
#include "desktop.h"
#include "draw.h"
#include "go_export.h"
#include "leds.h"
#include "machine.h"
#include "menu.h"
#include "replay.h"
#include "skin.h"
#include "throttle.h"

using namespace gsg;

namespace {

const char *kVersion = "0.1.0";

void usage()
{
    printf(
        "gsgsim %s - GameStation Go simulator\n\n"
        "usage: gsgsim [options] [cart.so|cart.dll]      (no cart: starts Lumen)\n"
        "       gsgsim [options] --core <core_libretro.so|.dll> <rom>\n"
        "       gsgsim [--data DIR] --export-go <cart>     build cart's source for the device\n\n"
        "options:\n"
        "  --core PATH          run content through a libretro core\n"
        "  --opt KEY=VALUE      libretro core option (repeatable)\n"
        "  --data DIR           cart data / save folder (default ./gsg-data)\n"
        "  --record FILE        record input from first frame to FILE.gsgrec\n"
        "  --replay FILE        play FILE.gsgrec, then pause\n"
        "  --headless N         run N frames without a window, then exit\n"
        "  --screenshot FILE    with --headless: save last frame as BMP\n"
        "  --screen-only        start with bare 1024x600 view\n"
        "  --key-mode N         simulate firmware key mode 12 (default), 18, 21 or 25\n"
        "  --inspector          start with inspector panel open\n"
        "  --lights cart|go     skin shows the lights the cart sets (cart, default) or what the Go\n"
        "                       would light through gsg-leds.txt (go); L toggles while running\n"
        "  --leds FILE          gsg-leds.txt for the Go view (default: beside cart, then\n"
        "                       DATA/go/<cart>/, then the SDK's tools/)\n"
        "  --throttle ID        pace frames at GameStation Go speed: go (default), worst, a profile\n"
        "                       from gsg-perf.txt, or off for desktop speed\n"
        "  --perf FILE          gsg-perf.txt throttle profiles (default: beside cart, then the SDK's tools/)\n"
        "  --input F:SPEC       scripted input at frame F: start, a+left, paddle=9000, spin=-1, ball=12,-4, key=5,\n"
        "                       thumbl, thumbr, volup, voldown, ballleft, ballright, ballmid\n"
        "  --input F-G:SPEC     hold buttons/keys in SPEC from frame F through frame G\n"
        "  --exit-after N       quit after N machine frames\n"
        "  --ui-shot FILE       save whole window as BMP when quitting\n"
        "  --export-go          rebuild the cart's C source as a GameStation Go device cart in\n"
        "                       DATA/go/<cart>/ (WSL2 on Windows, arm-linux-gnueabihf-gcc elsewhere)\n"
        "  --export-to DIR      with --export-go: copy the result to DIR/<cart>/ (e.g. SD card bin folder)\n"
        "  --export-plan        show which sources --export-go would build, then exit\n"
        "  --keys               print host key bindings\n"
        "\nRight-click the simulator for its menu: load a cart, switch carts, Export for Go.\n",
        kVersion);
}

void print_keys()
{
    printf(
        "Device controls\n"
        "  D-pad            arrow keys\n"
        "  A B X Y          X  Z  S  A\n"
        "  L2 L1 R1 R2      Q  W  E  R\n"
        "  Select Start     Right Shift, Enter\n"
        "  Home  Coin       H, C\n"
        "  Keypad 0-9       number row or numpad;  * = [ or numpad *,  # = ] or numpad /\n"
        "  Paddle           mouse wheel, , and . keys, drag knob, gamepad left stick\n"
        "  Trackball        middle-click to capture mouse (Esc releases), drag ball, gamepad right stick\n"
        "  Volume           - and =  (also reported to carts as volume keys)\n"
        "  Thumb L / R      F, G  (BTN_THUMBL/R; physical control unconfirmed)\n"
        "  Trackball keys   with mouse captured: left = A + ball left, right = B + ball right\n"
        "  Any control      click or hold it on device skin\n"
        "Lights\n"
        "  L                switch skin between cart view and Go view (lights routed through gsg-leds.txt)\n"
        "Simulator menu     right-click (Menu key or Shift+F10 also open it)\n"
        "  Load from...     pick any cart (.so/.dll) or .gsgrec recording\n"
        "  Diagnostic Cart  Input Lab;   Lumen  demo game\n"
        "  Export for Go    build the loaded cart's source for the device (WSL2 on Windows)\n"
        "Debugger\n"
        "  F1 inspector   F2 pause   F3 step frame   F4 slow motion   ` (hold) fast forward\n"
        "  Backspace (hold) rewind   F5 save state   F9 load state   F6 next memory region\n"
        "  F7 start/stop recording   F8 play last recording   F10 reset   F11 fullscreen\n"
        "  F12 screenshot   Tab device/screen view   PgUp/PgDn scroll memory\n");
}

// Scripted input: "--input 120:start", "--input 300:a+left", "--input 200:paddle=9000",
// "--input 210:ball=12,-4", "--input 400:key=5", "--input 50-250:spin=1" (spinner
// detents per frame, negative for counter-clockwise). Buttons hold for 2 frames,
// or for a whole range with "--input 100-160:left" (frames 100..160 inclusive).
struct ScriptEvent {
    uint64_t frame, last;
    uint32_t buttons = 0;
    uint16_t keys = 0;
    uint16_t aux = 0;
    bool set_paddle = false;
    int32_t paddle = 0, dx = 0, dy = 0, spin = 0;
};

bool parse_script(const std::string &arg, ScriptEvent &ev)
{
    size_t colon = arg.find(':');
    if (colon == std::string::npos) return false;
    char *end = nullptr;
    ev.frame = strtoull(arg.c_str(), &end, 10);
    ev.last = ev.frame + 1;
    if (end && *end == '-') {
        ev.last = strtoull(end + 1, &end, 10);
        if (ev.last < ev.frame) return false;
    }
    if (end != arg.c_str() + colon) return false;
    std::string rest = arg.substr(colon + 1);
    static const char *names[GSG_BTN_COUNT] = {"up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1",
                                               "l2", "r2", "select", "start", "home", "coin"};
    static const char *aux_names[GSG_AUX_COUNT] = {"thumbl", "thumbr", "voldown", "volup",
                                                   "ballleft", "ballright", "ballmid"};
    size_t pos = 0;
    while (pos <= rest.size()) {
        size_t plus = rest.find('+', pos);
        std::string tok = rest.substr(pos, plus == std::string::npos ? std::string::npos : plus - pos);
        bool ok = false;
        for (int i = 0; i < GSG_BTN_COUNT; i++)
            if (tok == names[i]) { ev.buttons |= 1u << i; ok = true; }
        for (int i = 0; i < GSG_AUX_COUNT; i++)
            if (tok == aux_names[i]) { ev.aux |= (uint16_t)(1u << i); ok = true; }
        if (tok.rfind("paddle=", 0) == 0) { ev.set_paddle = true; ev.paddle = atoi(tok.c_str() + 7); ok = true; }
        if (tok.rfind("spin=", 0) == 0) { ok = sscanf(tok.c_str() + 5, "%d", &ev.spin) == 1; }
        if (tok.rfind("ball=", 0) == 0) { ok = sscanf(tok.c_str() + 5, "%d,%d", &ev.dx, &ev.dy) == 2; }
        if (tok.rfind("key=", 0) == 0) {
            char c = tok.size() > 4 ? tok[4] : 0;
            if (c >= '0' && c <= '9') ev.keys |= (uint16_t)GSG_KEY(c - '0');
            else if (c == '*') ev.keys |= GSG_KEY_STAR;
            else if (c == '#') ev.keys |= GSG_KEY_POUND;
            ok = c != 0;
        }
        if (!ok) return false;
        if (plus == std::string::npos) break;
        pos = plus + 1;
    }
    return true;
}

void apply_script(const std::vector<ScriptEvent> &script, uint64_t frame, gsg::RawInput &raw, int32_t &paddle)
{
    for (const ScriptEvent &ev : script) {
        if (frame >= ev.frame && frame <= ev.last) {
            raw.held |= ev.buttons;
            raw.keys |= ev.keys;
            raw.aux |= ev.aux;
            paddle = gsg::InputBuilder::wrap16(paddle + ev.spin * GSG_SPINNER_DETENT);
        }
        if (frame == ev.frame) {
            if (ev.set_paddle) paddle = ev.paddle;
            raw.trackball_dx += ev.dx;
            raw.trackball_dy += ev.dy;
        }
    }
    raw.paddle = paddle;
}

struct Options {
    std::vector<ScriptEvent> script;
    long exit_after = -1;
    std::string ui_shot;
    std::string content, core, data_dir = "gsg-data", record, replay, screenshot;
    std::vector<std::pair<std::string, std::string>> core_opts;
    long headless = -1;
    bool screen_only = false, inspector = false;
    bool lights_go = false;
    std::string leds;
    bool export_go = false, export_plan = false;
    std::string export_to;
    int key_mode = 12;   // simulated firmware key mode (docs/INPUT-MODES.md)
    std::string throttle;   // profile id, "off", or empty for gsg-perf.txt's default
    std::string perf;       // explicit gsg-perf.txt
};

// Firmware key modes gsgsim simulates (docs/INPUT-MODES.md), all verified on hardware:
// 12 sends spinner (ABS_Z position) and keypad; 18 and 21 send the keypad, no spinner;
// 25 sends spinner (REL_X), keypad silent.
struct KeyModeInfo { int mode; const char *label, *hint; };
const KeyModeInfo kKeyModes[] = {
    {12, "Mode 12", "spinner + keypad"},
    {18, "Mode 18", "keypad, no spinner"},
    {21, "Mode 21", "keypad, no spinner"},
    {25, "Mode 25", "spinner, no keypad"},
};

bool key_mode_known(int mode)
{
    for (const KeyModeInfo &k : kKeyModes)
        if (k.mode == mode) return true;
    return false;
}

// paddle: the caller's spinner accumulator; held: the paddle value last delivered.
// In a mode without a spinner, the accumulator stays where it was, so the spinner
// neither moves nor jumps when the mode changes back.
void apply_key_mode(int mode, gsg::RawInput &raw, int32_t &paddle, int32_t held)
{
    raw.paddle_position = mode != 25;   // mode 25 reports REL_X detents
    if (mode == 25) raw.keys = 0;       // keypad is silent in mode 25
    if (mode == 18 || mode == 21) paddle = raw.paddle = held;   // spinner switched off
}

bool parse_args(int argc, char **argv, Options &o)
{
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&](std::string &dst) {
            if (i + 1 >= argc) { fprintf(stderr, "%s needs a value\n", a.c_str()); return false; }
            dst = argv[++i];
            return true;
        };
        if (a == "-h" || a == "--help") { usage(); exit(0); }
        else if (a == "--keys") { print_keys(); exit(0); }
        else if (a == "--version") { printf("gsgsim %s\n", kVersion); exit(0); }
        else if (a == "--core") { if (!next(o.core)) return false; }
        else if (a == "--data") { if (!next(o.data_dir)) return false; }
        else if (a == "--record") { if (!next(o.record)) return false; }
        else if (a == "--replay") { if (!next(o.replay)) return false; }
        else if (a == "--screenshot") { if (!next(o.screenshot)) return false; }
        else if (a == "--headless") { std::string n; if (!next(n)) return false; o.headless = atol(n.c_str()); }
        else if (a == "--screen-only") o.screen_only = true;
        else if (a == "--key-mode") {
            std::string n;
            if (!next(n)) return false;
            o.key_mode = atoi(n.c_str());
            if (!key_mode_known(o.key_mode)) { fprintf(stderr, "--key-mode must be 12, 18, 21 or 25\n"); return false; }
        }
        else if (a == "--input") {
            std::string v;
            ScriptEvent ev;
            if (!next(v) || !parse_script(v, ev)) { fprintf(stderr, "bad --input %s\n", v.c_str()); return false; }
            o.script.push_back(ev);
        }
        else if (a == "--exit-after") { std::string n; if (!next(n)) return false; o.exit_after = atol(n.c_str()); }
        else if (a == "--ui-shot") { if (!next(o.ui_shot)) return false; }
        else if (a == "--inspector") o.inspector = true;
        else if (a == "--leds") { if (!next(o.leds)) return false; }
        else if (a == "--throttle") { if (!next(o.throttle)) return false; }
        else if (a == "--perf") { if (!next(o.perf)) return false; }
        else if (a == "--lights") {
            std::string v;
            if (!next(v)) return false;
            if (v != "go" && v != "cart") { fprintf(stderr, "--lights expects cart or go\n"); return false; }
            o.lights_go = v == "go";
        }
        else if (a == "--export-go") o.export_go = true;
        else if (a == "--export-plan") o.export_plan = true;
        else if (a == "--export-to") { if (!next(o.export_to)) return false; o.export_go = true; }
        else if (a == "--opt") {
            std::string kv;
            if (!next(kv)) return false;
            size_t eq = kv.find('=');
            if (eq == std::string::npos) { fprintf(stderr, "--opt expects KEY=VALUE\n"); return false; }
            o.core_opts.push_back({kv.substr(0, eq), kv.substr(eq + 1)});
        }
        else if (!a.empty() && a[0] == '-') { fprintf(stderr, "unknown option %s\n", a.c_str()); return false; }
        else o.content = a;
    }
    return true;
}

std::unique_ptr<Machine> open_machine(const Options &o, std::string *err)
{
    if (!o.core.empty())
        return make_retro_machine(o.core, o.content, o.core_opts, join_path(o.data_dir, "system"),
                                  join_path(o.data_dir, "saves"), err);
    return make_cart_machine(o.content, o.data_dir, err);
}

// Share of a full 1024x600 frame the device uploads each present (set_view shrinks it).
double view_fraction(const FrameView &fv)
{
    return (double)fv.width * fv.height / ((double)GSG_SCREEN_W * GSG_SCREEN_H);
}

bool save_bmp(const FrameView &fv, const std::string &path)
{
    uint32_t fmt = fv.format == PixelFormat::RGB565 ? SDL_PIXELFORMAT_RGB565 : SDL_PIXELFORMAT_ARGB8888;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom((void *)fv.pixels, fv.width, fv.height,
                                                        fv.format == PixelFormat::RGB565 ? 16 : 32, fv.pitch_bytes, fmt);
    if (!s) return false;
    if (fv.screen_w > 0) {   // cart view: save what the device screen shows
        SDL_Surface *full = SDL_CreateRGBSurfaceWithFormat(0, GSG_SCREEN_W, GSG_SCREEN_H, 16, SDL_PIXELFORMAT_RGB565);
        if (full) {
            SDL_FillRect(full, nullptr, 0);
            SDL_Rect dst = {(GSG_SCREEN_W - fv.screen_w) / 2, (GSG_SCREEN_H - fv.screen_h) / 2, fv.screen_w, fv.screen_h};
            SDL_BlitScaled(s, nullptr, full, &dst);
            SDL_FreeSurface(s);
            s = full;
        }
    }
    bool ok = SDL_SaveBMP(s, path.c_str()) == 0;
    SDL_FreeSurface(s);
    return ok;
}

// ---------------------------------------------------------------------------
// Headless: deterministic batch run for CI and automated tests.
int run_headless(Options &o)
{
    std::string err;
    auto m = open_machine(o, &err);
    if (!m) { fprintf(stderr, "gsgsim: %s\n", err.c_str()); return 1; }
    Recording rec;
    bool replay = !o.replay.empty();
    if (replay) {
        if (!rec.load(o.replay) || !m->load_state(rec.snapshot)) {
            fprintf(stderr, "gsgsim: cannot load recording %s\n", o.replay.c_str());
            return 1;
        }
    }
    Recording out;
    if (!o.record.empty()) {
        out.title = m->title();
        if (!m->save_state(out.snapshot)) { fprintf(stderr, "gsgsim: machine cannot snapshot\n"); return 1; }
    }
    InputBuilder ib;
    RawInput raw;
    int32_t paddle = 0, last_paddle = 0;
    std::vector<int16_t> audio;
    size_t audio_samples = 0;
    Throttle throttle;
    if (o.throttle != "off") {
        throttle.locate(o.perf, o.core.empty() ? o.content : "");
        std::string id = o.throttle.empty() ? throttle.default_id() : o.throttle;
        if (!throttle.select(id)) { fprintf(stderr, "gsgsim: no throttle profile '%s'\n", id.c_str()); return 2; }
        throttle.restart(0);
    }
    // With Go Speed on, ticks run in passes as gsgrun runs them; time is virtual, so nothing waits.
    int pass_left = 0, pass_size = 0;
    for (long i = 0; i < o.headless; i++) {
        if (throttle.active() && pass_left == 0) pass_left = pass_size = throttle.begin_pass(throttle.busy_until(), m->fps());
        raw = RawInput();
        apply_script(o.script, m->frame_count, raw, paddle);
        apply_key_mode(o.key_mode, raw, paddle, last_paddle);
        bool replayed = replay && (size_t)i < rec.inputs.size();
        gsg_input in = replayed ? rec.inputs[i] : ib.build(raw, m->frame_count);
        if (!replayed && pass_left > 1) in.frame_flags |= GSG_FRAME_NO_PRESENT;   // catch-up tick
        last_paddle = in.paddle;
        if (!o.record.empty()) out.inputs.push_back(in);
        double t0 = Throttle::clock();
        m->run_frame(in);
        if (throttle.active()) {
            throttle.tick(Throttle::clock() - t0);
            if (--pass_left == 0 || i + 1 == o.headless) { throttle.end_pass(view_fraction(m->frame())); pass_left = 0; }
        }
        audio.clear();
        m->drain_audio(audio);
        audio_samples += audio.size() / 2;
        if (m->quit_requested) { printf("gsgsim: cart asked to quit at frame %llu\n", (unsigned long long)m->frame_count); o.headless = i + 1; }
    }
    printf("gsgsim: ran %ld frames of %s (%zu audio frames)\n", o.headless, m->title().c_str(), audio_samples);
    if (const PerfProfile *p = throttle.active()) {
        printf("gsgsim: Go speed [%s] %s (%s) from %s, this desktop is x%.1f a Go\n", p->id.c_str(), p->label.c_str(),
               p->source.c_str(), throttle.path().empty() ? "built-in profiles" : throttle.path().c_str(), throttle.scale());
        for (const std::string &w : throttle.warnings()) printf("  warning %s\n", w.c_str());
        double secs = std::max(1e-6, throttle.total_device_s());
        printf("gsgsim: on a Go: simulation %.1f Hz (%llu ticks dropped), screen %.1f fps over %.2f s\n",
               throttle.total_ticks() / secs, (unsigned long long)throttle.total_dropped(), throttle.total_presents() / secs, secs);
        printf("gsgsim: Go tick est. avg %.2f ms, peak %.2f ms of %.2f ms; upload %.2f ms per shown frame\n",
               throttle.total_tick_avg_us() / 1000, throttle.total_tick_peak_us() / 1000,
               throttle.tick_budget_us(m->fps()) / 1000, throttle.total_upload_avg_us() / 1000);
    }
    if (!o.record.empty()) {
        if (!out.save(o.record)) { fprintf(stderr, "gsgsim: cannot write %s\n", o.record.c_str()); return 1; }
        printf("gsgsim: recorded %zu frames to %s\n", out.inputs.size(), o.record.c_str());
    }
    for (auto &w : m->watches()) printf("  watch %s = %s\n", w.name.c_str(), w.value.c_str());
    if ((o.lights_go || !o.leds.empty()) && m->leds()) {
        LedRouter router;
        router.locate(o.leds, o.core.empty() ? o.content : "", o.data_dir);
        router.apply(m->leds());
        printf("gsgsim: lights through %s\n", router.path().empty() ? "(no gsg-leds.txt)" : router.path().c_str());
        for (const std::string &w : router.warnings()) printf("  warning %s\n", w.c_str());
        for (int i = 0; i < GSG_LED_COUNT; i++) {
            std::string to;
            for (const LedRoute &r : router.routes(i)) to += " " + r.sysfs + (r.verified ? "(verified)" : r.known_light >= 0 ? "(wrong LED)" : "(unverified)");
            printf("  light %s cart=%u go=%u ->%s\n", GSG_LEDMAP_NAMES[i], m->leds()[i], router.go_view()[i],
                   to.empty() ? " unmapped" : to.c_str());
        }
        for (const auto &kv : router.physical()) printf("  sysfs %s = %u\n", kv.first.c_str(), kv.second);
    }
    if (!o.screenshot.empty()) {
        if (!save_bmp(m->frame(), o.screenshot)) { fprintf(stderr, "gsgsim: screenshot failed\n"); return 1; }
        printf("gsgsim: wrote %s\n", o.screenshot.c_str());
    }
    return 0;
}

// Carts that ship with AGSGE: release zips keep them in carts/, build trees next to gsgsim.
std::string find_builtin_cart(const std::string &name)
{
    std::string file = name + dl_suffix(), d = exe_dir();
    for (const std::string &dir : {d, join_path(d, "carts"), join_path(d, "../carts"), join_path(d, "../lib/agsge")}) {
        std::string p = join_path(dir, file);
        if (file_exists(p)) return absolute_path(p);
    }
    return "";
}

bool same_file(const std::string &a, const std::string &b)
{
    return !a.empty() && !b.empty() && absolute_path(a) == absolute_path(b);
}

// ---------------------------------------------------------------------------
struct RewindEntry {
    std::vector<uint8_t> pre;
    gsg_input in;
};

class App {
public:
    explicit App(Options o) : opt_(std::move(o)) {}
    int run();

private:
    bool init_sdl();
    void open_audio();
    void handle_event(const SDL_Event &e);
    void update_host_input();
    void tick_machine(bool rewinding);
    void step_once(const gsg_input &in, bool keep_audio);
    void render(bool present = true);
    void draw_screen(float x, float y, float w, float h);
    void draw_inspector(float x, float y, float w, float h);
    float draw_lights_panel(float x, float y);
    void update_lights();
    void toggle_record();
    void start_replay(const std::string &path);
    void screenshot();
    void status(const std::string &s, uint32_t ms = 2500, int level = 0)
    {
        status_ = s;
        status_until_ = SDL_GetTicks() + ms;
        global_log().add(m_ ? m_->frame_count : 0, level, s);
    }

    // Right-click menu
    enum MenuId { kLoadFrom = 1, kDiagnostic, kLumen, kExport, kOpenExport, kReset, kKeyModeBase = 100,
                  kSpeedOff = 199, kSpeedBase = 200 };
    bool modal() const { return menu_.is_open() || prompt_.is_open() || notice_.is_open(); }
    void open_menu(float x, float y);
    void menu_choose(int id);
    void load_from_dialog();
    bool load_path(const std::string &path);
    void begin_export();
    void pick_export_source(const std::string &message);
    void choose_export_destination(const ExportPlan &plan);
    void start_export(const ExportPlan &plan);
    void poll_export();
    void error_box(const std::string &title, const std::string &text);
    void draw_export_badge(float sx, float sy);

    Options opt_;
    std::unique_ptr<Machine> m_;
    SDL_Window *win_ = nullptr;
    SDL_Renderer *ren_ = nullptr;
    SDL_Texture *screen_tex_ = nullptr;
    int tex_w_ = 0, tex_h_ = 0;
    PixelFormat tex_fmt_ = PixelFormat::RGB565;
    SDL_AudioDeviceID audio_ = 0;
    double audio_rate_open_ = 0;
    std::unique_ptr<Draw> draw_;
    Skin skin_;
    SkinState skin_state_;
    LedRouter leds_;
    bool lights_go_ = false;
    std::string lights_caption_;
    uint32_t leds_poll_at_ = 0;
    void locate_leds() { leds_.locate(opt_.leds, opt_.core.empty() ? opt_.content : "", opt_.data_dir); }

    // Go speed (throttle.h)
    Throttle throttle_;
    // gsgrun's loop replayed on a device clock (us) that advances with wall time x speed.
    bool throttle_running_ = false; // timeline live; false while paused, rewinding or in a menu
    double dev_now_ = 0;
    double present_at_ = -1;        // device time the pending picture reaches the screen
    bool catchup_ = false;          // current tick is a catch-up tick: GSG_FRAME_NO_PRESENT
    bool screen_held_ = false;      // keep showing the last presented picture
    uint32_t slow_notice_at_ = 0;
    void locate_throttle();
    void note_slow_frames();

    // Input
    InputBuilder ib_;
    RawInput raw_;
    uint32_t mouse_buttons_ = 0;   // from clicking skin
    uint16_t mouse_keys_ = 0;
    uint16_t mouse_aux_ = 0;       // trackball buttons while mouse is captured
    bool drag_paddle_ = false, drag_ball_ = false, captured_ = false;
    float drag_last_x_ = 0, drag_last_y_ = 0, drag_angle_ = 0;
    int32_t paddle_ = 0;
    float ball_accum_x_ = 0, ball_accum_y_ = 0;
    SDL_GameController *pad_ = nullptr;
    int volume_ = 7;
    gsg_input last_in_{};

    // Debugger
    bool running_ = true, paused_ = false, step_ = false, inspector_ = false, screen_only_ = false;
    int slow_ = 0;                       // 0:1x 1:1/2 2:1/4 3:1/8
    std::deque<RewindEntry> rewind_;
    size_t rewind_bytes_ = 0;
    std::vector<uint8_t> slot_;
    bool recording_ = false;
    Recording rec_;
    bool replaying_ = false;
    Recording play_;
    size_t play_pos_ = 0;
    std::string last_rec_path_;
    int mem_region_ = 0;
    size_t mem_scroll_ = 0;
    std::vector<uint8_t> mem_prev_;
    std::vector<uint8_t> mem_age_;
    std::string status_;
    uint32_t status_until_ = 0;
    double fps_measured_ = 0;
    uint64_t perf_last_ = 0;
    int frames_since_ = 0;
    double frame_ms_ = 0;
    bool vsync_ = false;
    int layout_w_ = 0, layout_h_ = 0;

    ContextMenu menu_;
    PathPrompt prompt_;
    NoticeDialog notice_;
    enum class PromptFor { Cart, Source, ExportDir } prompt_for_ = PromptFor::Cart;
    ExportPlan pending_export_;
    ExportJob export_;
    std::string export_line_, last_export_dir_;
    float mouse_x_ = 0, mouse_y_ = 0;
};

bool App::init_sdl()
{
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    float lw = (opt_.screen_only ? GSG_SCREEN_W : Skin::W) + (opt_.inspector ? 600.f : 0.f);
    float lh = opt_.screen_only && !opt_.inspector ? GSG_SCREEN_H : Skin::H;
    SDL_DisplayMode dm;
    float scale = 0.8f;
    if (SDL_GetDesktopDisplayMode(0, &dm) == 0)
        scale = std::min({1.0f, dm.w * 0.9f / lw, dm.h * 0.85f / lh});
    win_ = SDL_CreateWindow("gsgsim", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (int)(lw * scale), (int)(lh * scale),
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win_) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return false; }
    ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_SOFTWARE);
    if (!ren_) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return false; }
    draw_ = std::make_unique<Draw>(ren_);
    SDL_RendererInfo ri;
    if (SDL_GetRendererInfo(ren_, &ri) == 0) vsync_ = (ri.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i) && !pad_) pad_ = SDL_GameControllerOpen(i);
    return true;
}

void App::open_audio()
{
    double rate = m_->audio_rate();
    if (audio_ && rate == audio_rate_open_) return;
    if (audio_) SDL_CloseAudioDevice(audio_);
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = (int)std::lround(rate);
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    audio_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);   // SDL converts rate for us
    audio_rate_open_ = rate;
    if (!audio_) global_log().add(0, 1, std::string("no audio device: ") + SDL_GetError());
    else SDL_PauseAudioDevice(audio_, 0);
}

uint32_t key_to_button(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return GSG_BTN_UP;
    case SDLK_DOWN: return GSG_BTN_DOWN;
    case SDLK_LEFT: return GSG_BTN_LEFT;
    case SDLK_RIGHT: return GSG_BTN_RIGHT;
    case SDLK_x: return GSG_BTN_A;
    case SDLK_z: return GSG_BTN_B;
    case SDLK_s: return GSG_BTN_X;
    case SDLK_a: return GSG_BTN_Y;
    case SDLK_q: return GSG_BTN_L2;
    case SDLK_w: return GSG_BTN_L1;
    case SDLK_e: return GSG_BTN_R1;
    case SDLK_r: return GSG_BTN_R2;
    case SDLK_RSHIFT: return GSG_BTN_SELECT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return GSG_BTN_START;
    case SDLK_h: return GSG_BTN_HOME;
    case SDLK_c: return GSG_BTN_COIN;
    }
    return 0;
}

uint16_t key_to_keypad(SDL_Keycode k)
{
    if (k >= SDLK_0 && k <= SDLK_9) return (uint16_t)GSG_KEY(k - SDLK_0);
    switch (k) {
    case SDLK_KP_0: return GSG_KEY(0);
    case SDLK_KP_1: case SDLK_KP_2: case SDLK_KP_3: case SDLK_KP_4: case SDLK_KP_5:
    case SDLK_KP_6: case SDLK_KP_7: case SDLK_KP_8: case SDLK_KP_9:
        return (uint16_t)GSG_KEY(k - SDLK_KP_1 + 1);
    case SDLK_KP_MULTIPLY: case SDLK_LEFTBRACKET: return GSG_KEY_STAR;
    case SDLK_KP_DIVIDE: case SDLK_RIGHTBRACKET: return GSG_KEY_POUND;
    }
    return 0;
}

void App::handle_event(const SDL_Event &e)
{
    if (e.type == SDL_MOUSEMOTION) { mouse_x_ = (float)e.motion.x; mouse_y_ = (float)e.motion.y; }
    if (e.type == SDL_QUIT) { running_ = false; return; }
    if (notice_.is_open()) {
        if (notice_.handle_event(e) == NoticeDialog::kOpenLog && !open_folder(notice_.log_path()))
            status("log path copied to clipboard", 3000);
        return;
    }
    if (prompt_.is_open()) {
        int r = prompt_.handle_event(e);
        if (r == 1) {
            std::string path = prompt_.text();
            if (prompt_for_ == PromptFor::Cart) load_path(path);
            else if (prompt_for_ == PromptFor::ExportDir) {
                if (!make_dirs(path)) status("cannot use folder " + path, 4000, 2);
                else {
                    ExportPlan p = pending_export_;
                    remember_export_parent(opt_.data_dir, path);
                    deliver_to(p, path);
                    start_export(p);
                }
            }
            else if (!file_exists(path)) status("not found: " + path, 4000, 1);
            else if (write_sidecar(opt_.content, opt_.data_dir, path).empty()) status("cannot save source map", 4000, 2);
            else begin_export();
        }
        return;
    }
    if (menu_.is_open()) {
        if (int id = menu_.handle_event(e)) menu_choose(id);
        // A click outside the menu only closes it; it does not reach the device.
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP || e.type == SDL_KEYDOWN ||
            e.type == SDL_TEXTINPUT || e.type == SDL_MOUSEWHEEL)
            return;
    }
    switch (e.type) {
    case SDL_CONTROLLERDEVICEADDED:
        if (!pad_) pad_ = SDL_GameControllerOpen(e.cdevice.which);
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (pad_ && SDL_GameControllerFromInstanceID(e.cdevice.which) == pad_) {
            SDL_GameControllerClose(pad_);
            pad_ = nullptr;
        }
        break;
    case SDL_DROPFILE: {
        std::string path = e.drop.file;
        SDL_free(e.drop.file);
        std::string ext = extension_lower(path);
        if (ext == ".gsgrec" || ext == ".so" || ext == ".dll") load_path(path);
        else status("drop a cart (.so/.dll) or a .gsgrec recording");
        break;
    }
    case SDL_KEYDOWN: {
        SDL_Keycode k = e.key.keysym.sym;
        if (e.key.repeat) break;
        if (k == SDLK_APPLICATION || (k == SDLK_F10 && (e.key.keysym.mod & KMOD_SHIFT))) {
            int lw, lh;
            SDL_RenderGetLogicalSize(ren_, &lw, &lh);
            open_menu(lw / 2.f - 160, lh / 3.f);
            return;
        }
        switch (k) {
        case SDLK_F1: inspector_ = !inspector_; return;
        case SDLK_F2: paused_ = !paused_; status(paused_ ? "paused" : "running"); return;
        case SDLK_F3: paused_ = true; step_ = true; return;
        case SDLK_F4: slow_ = (slow_ + 1) % 4; status(slow_ ? "slow motion 1/" + std::to_string(1 << slow_) : "speed 1x"); return;
        case SDLK_F5:
            if (m_->save_state(slot_)) {
                write_file(join_path(opt_.data_dir, "quick.gsgs"), slot_.data(), slot_.size());
                status("state saved (" + std::to_string(slot_.size()) + " bytes)");
            }
            return;
        case SDLK_F9: {
            if (slot_.empty()) read_file(join_path(opt_.data_dir, "quick.gsgs"), slot_);
            if (!slot_.empty() && m_->load_state(slot_)) { status("state loaded"); step_ = paused_; }
            else status("no saved state");
            return;
        }
        case SDLK_F6: mem_region_++; mem_scroll_ = 0; mem_prev_.clear(); return;
        case SDLK_F7: toggle_record(); return;
        case SDLK_F8: if (!last_rec_path_.empty()) start_replay(last_rec_path_); else status("no recording yet (F7)"); return;
        case SDLK_F10: m_->reset(); leds_.reset(); rewind_.clear(); rewind_bytes_ = 0; status("reset"); return;
        case SDLK_l:
            lights_go_ = !lights_go_;
            status(lights_go_ ? "lights: Go view, through " + (leds_.path().empty() ? std::string("no gsg-leds.txt")
                                                                                    : base_name(leds_.path()))
                              : "lights: cart view, as the cart sets them");
            return;
        case SDLK_F11: {
            bool fs = SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN_DESKTOP;
            SDL_SetWindowFullscreen(win_, fs ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            return;
        }
        case SDLK_F12: screenshot(); return;
        case SDLK_TAB: screen_only_ = !screen_only_; return;
        case SDLK_PAGEUP: mem_scroll_ = mem_scroll_ >= 256 ? mem_scroll_ - 256 : 0; return;
        case SDLK_PAGEDOWN: mem_scroll_ += 256; return;
        case SDLK_MINUS: volume_ = std::max(0, volume_ - 1); return;
        case SDLK_EQUALS: volume_ = std::min(10, volume_ + 1); return;
        case SDLK_ESCAPE:
            if (captured_) { captured_ = false; SDL_SetRelativeMouseMode(SDL_FALSE); }
            return;
        }
        break;
    }
    case SDL_MOUSEWHEEL:
        paddle_ += (e.wheel.y - e.wheel.x) * GSG_SPINNER_DETENT;   // one notch = one detent
        break;
    case SDL_MOUSEBUTTONDOWN: {
        if (e.button.button == SDL_BUTTON_MIDDLE) {
            captured_ = !captured_;
            SDL_SetRelativeMouseMode(captured_ ? SDL_TRUE : SDL_FALSE);
            status(captured_ ? "mouse drives trackball (Esc or middle-click releases)" : "mouse released");
            break;
        }
        if (captured_) {
            // Captured: mouse buttons act as A / B (fire on trackball games)
            if (e.button.button == SDL_BUTTON_LEFT) { mouse_buttons_ |= GSG_BTN_A; mouse_aux_ |= GSG_AUX_BALL_LEFT; }
            if (e.button.button == SDL_BUTTON_RIGHT) { mouse_buttons_ |= GSG_BTN_B; mouse_aux_ |= GSG_AUX_BALL_RIGHT; }
            break;
        }
        if (e.button.button == SDL_BUTTON_RIGHT) { open_menu((float)e.button.x, (float)e.button.y); break; }
        if (screen_only_ || e.button.button != SDL_BUTTON_LEFT) break;
        Hit h = skin_.hit((float)e.button.x, (float)e.button.y);
        if (h.kind == HitKind::Button) mouse_buttons_ |= h.bit;
        else if (h.kind == HitKind::Key) mouse_keys_ |= (uint16_t)h.bit;
        else if (h.kind == HitKind::Paddle) {
            drag_paddle_ = true;
            drag_angle_ = std::atan2((float)e.button.y - Skin::PADDLE_Y, (float)e.button.x - Skin::PADDLE_X);
        } else if (h.kind == HitKind::Trackball) {
            drag_ball_ = true;
            drag_last_x_ = (float)e.button.x;
            drag_last_y_ = (float)e.button.y;
        }
        break;
    }
    case SDL_MOUSEBUTTONUP:
        if (e.button.button == SDL_BUTTON_LEFT) {
            mouse_buttons_ &= captured_ ? ~(uint32_t)GSG_BTN_A : 0;
            mouse_aux_ &= (uint16_t)~GSG_AUX_BALL_LEFT;
            mouse_keys_ = 0;
            drag_paddle_ = drag_ball_ = false;
        }
        if (e.button.button == SDL_BUTTON_RIGHT) {
            mouse_buttons_ &= ~(uint32_t)GSG_BTN_B;
            mouse_aux_ &= (uint16_t)~GSG_AUX_BALL_RIGHT;
        }
        break;
    case SDL_MOUSEMOTION:
        if (captured_) {
            raw_.trackball_dx += e.motion.xrel;
            raw_.trackball_dy += e.motion.yrel;
        } else if (drag_ball_) {
            raw_.trackball_dx += (int32_t)(e.motion.x - drag_last_x_);
            raw_.trackball_dy += (int32_t)(e.motion.y - drag_last_y_);
            drag_last_x_ = (float)e.motion.x;
            drag_last_y_ = (float)e.motion.y;
        } else if (drag_paddle_) {
            float a = std::atan2((float)e.motion.y - Skin::PADDLE_Y, (float)e.motion.x - Skin::PADDLE_X);
            float d = a - drag_angle_;
            if (d > 3.14159f) d -= 6.28318f;
            if (d < -3.14159f) d += 6.28318f;
            paddle_ += (int32_t)(d * 9000.f);
            drag_angle_ = a;
        }
        break;
    }
}

void App::update_host_input()
{
    const Uint8 *ks = SDL_GetKeyboardState(nullptr);
    uint32_t held = mouse_buttons_;
    uint16_t keys = mouse_keys_;
    static const SDL_Keycode watch[] = {SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT, SDLK_x, SDLK_z, SDLK_s, SDLK_a,
                                        SDLK_q, SDLK_w, SDLK_e, SDLK_r, SDLK_RSHIFT, SDLK_RETURN, SDLK_KP_ENTER,
                                        SDLK_h, SDLK_c, SDLK_0, SDLK_1, SDLK_2, SDLK_3, SDLK_4, SDLK_5, SDLK_6,
                                        SDLK_7, SDLK_8, SDLK_9, SDLK_KP_0, SDLK_KP_1, SDLK_KP_2, SDLK_KP_3,
                                        SDLK_KP_4, SDLK_KP_5, SDLK_KP_6, SDLK_KP_7, SDLK_KP_8, SDLK_KP_9,
                                        SDLK_KP_MULTIPLY, SDLK_KP_DIVIDE, SDLK_LEFTBRACKET, SDLK_RIGHTBRACKET};
    for (SDL_Keycode k : watch) {
        if (!ks[SDL_GetScancodeFromKey(k)]) continue;
        held |= key_to_button(k);
        keys |= key_to_keypad(k);
    }
    uint16_t aux = mouse_aux_;
    if (ks[SDL_SCANCODE_F]) aux |= GSG_AUX_THUMBL;
    if (ks[SDL_SCANCODE_G]) aux |= GSG_AUX_THUMBR;
    if (ks[SDL_SCANCODE_MINUS]) aux |= GSG_AUX_VOL_DOWN;
    if (ks[SDL_SCANCODE_EQUALS]) aux |= GSG_AUX_VOL_UP;
    if (ks[SDL_SCANCODE_COMMA]) paddle_ -= GSG_SPINNER_DETENT;   // one detent per frame, like a fast spin
    if (ks[SDL_SCANCODE_PERIOD]) paddle_ += GSG_SPINNER_DETENT;

    if (pad_) {
        auto b = [&](SDL_GameControllerButton x) { return SDL_GameControllerGetButton(pad_, x) != 0; };
        if (b(SDL_CONTROLLER_BUTTON_DPAD_UP)) held |= GSG_BTN_UP;
        if (b(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) held |= GSG_BTN_DOWN;
        if (b(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) held |= GSG_BTN_LEFT;
        if (b(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) held |= GSG_BTN_RIGHT;
        // By position: bottom=B, right=A, left=Y, top=X (matches skin)
        if (b(SDL_CONTROLLER_BUTTON_A)) held |= GSG_BTN_B;
        if (b(SDL_CONTROLLER_BUTTON_B)) held |= GSG_BTN_A;
        if (b(SDL_CONTROLLER_BUTTON_X)) held |= GSG_BTN_Y;
        if (b(SDL_CONTROLLER_BUTTON_Y)) held |= GSG_BTN_X;
        if (b(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) held |= GSG_BTN_L1;
        if (b(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) held |= GSG_BTN_R1;
        if (b(SDL_CONTROLLER_BUTTON_BACK)) held |= GSG_BTN_SELECT;
        if (b(SDL_CONTROLLER_BUTTON_START)) held |= GSG_BTN_START;
        if (b(SDL_CONTROLLER_BUTTON_GUIDE)) held |= GSG_BTN_HOME;
        if (b(SDL_CONTROLLER_BUTTON_MISC1)) held |= GSG_BTN_COIN;
        if (SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 12000) held |= GSG_BTN_L2;
        if (SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 12000) held |= GSG_BTN_R2;
        int lx = SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_LEFTX);
        if (std::abs(lx) > 4000) paddle_ += lx / 64;   // stick tilt sets spin speed: the Go's spinner is endless
        int rx = SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_RIGHTX);
        int ry = SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_RIGHTY);
        if (std::abs(rx) > 6000) raw_.trackball_dx += rx / 1500;
        if (std::abs(ry) > 6000) raw_.trackball_dy += ry / 1500;
    }
    paddle_ = InputBuilder::wrap16(paddle_);   // endless spinner: wrap, never stop
    if (modal()) { held = 0; keys = 0; aux = 0; }   // typing a path must not press buttons
    raw_.held = held;
    raw_.keys = keys;
    raw_.aux = aux;
    raw_.paddle = paddle_;
}

void App::step_once(const gsg_input &in, bool keep_audio)
{
    double t0 = Throttle::clock();
    m_->run_frame(in);
    double host_us = Throttle::clock() - t0;
    if (keep_audio && throttle_running_) throttle_.tick(host_us);   // rewind replays don't count
    std::vector<int16_t> a;
    m_->drain_audio(a);
    if (keep_audio && audio_ && !a.empty()) {
        float g = volume_ / 10.f;
        g = g * g;
        for (int16_t &s : a) s = (int16_t)(s * g);
        if (SDL_GetQueuedAudioSize(audio_) < (Uint32)(audio_rate_open_ * 4 * 0.15))
            SDL_QueueAudio(audio_, a.data(), (Uint32)(a.size() * 2));
    }
}

void App::tick_machine(bool rewinding)
{
    if (rewinding) {
        if (rewind_.empty()) { paused_ = true; status("rewind buffer empty"); return; }
        RewindEntry e = std::move(rewind_.back());
        rewind_.pop_back();
        rewind_bytes_ -= e.pre.size();
        if (recording_ && !rec_.inputs.empty()) rec_.inputs.pop_back();
        m_->load_state(e.pre);
        step_once(e.in, false);
        ib_.reset_edges(e.in);
        last_in_ = e.in;
        return;
    }

    gsg_input in;
    if (replaying_) {
        if (play_pos_ >= play_.inputs.size()) {
            replaying_ = false;
            paused_ = true;
            status("replay finished at frame " + std::to_string(m_->frame_count) + " (paused)");
            return;
        }
        in = play_.inputs[play_pos_++];
        ib_.reset_edges(in);
    } else {
        RawInput r = raw_;
        if (!opt_.script.empty()) {
            int32_t p = paddle_;
            apply_script(opt_.script, m_->frame_count, r, p);
            if (p != paddle_) { paddle_ = p; r.paddle = p; }
        }
        apply_key_mode(opt_.key_mode, r, paddle_, last_in_.paddle);
        in = ib_.build(r, m_->frame_count);
        if (catchup_) in.frame_flags |= GSG_FRAME_NO_PRESENT;   // as gsgrun flags catch-up ticks
    }
    raw_.trackball_dx = raw_.trackball_dy = 0;

    // Rewind history: snapshot before running.
    RewindEntry e;
    if (m_->save_state(e.pre)) {
        e.in = in;
        rewind_bytes_ += e.pre.size();
        rewind_.push_back(std::move(e));
        const size_t budget = 256u << 20;
        while (!rewind_.empty() && (rewind_bytes_ > budget || rewind_.size() > 60 * 30)) {
            rewind_bytes_ -= rewind_.front().pre.size();
            rewind_.pop_front();
        }
    }
    if (recording_) rec_.inputs.push_back(in);
    step_once(in, true);
    last_in_ = in;
    ball_accum_x_ += in.trackball_dx;
    ball_accum_y_ += in.trackball_dy;
    if (m_->break_requested) {
        m_->break_requested = false;
        paused_ = true;
        status("break: " + m_->break_reason);
    }
}

void App::toggle_record()
{
    if (!recording_) {
        rec_ = Recording();
        rec_.title = m_->title();
        if (!m_->save_state(rec_.snapshot)) { status("machine cannot snapshot; recording unavailable"); return; }
        recording_ = true;
        status("recording...");
        return;
    }
    recording_ = false;
    make_dirs(join_path(opt_.data_dir, "recordings"));
    char name[64];
    time_t t = time(nullptr);
    strftime(name, sizeof name, "%Y%m%d-%H%M%S.gsgrec", localtime(&t));
    std::string path = !opt_.record.empty() ? opt_.record : join_path(join_path(opt_.data_dir, "recordings"), name);
    opt_.record.clear();
    if (rec_.save(path)) {
        last_rec_path_ = path;
        status("saved " + std::to_string(rec_.inputs.size()) + " frames to " + path);
    } else status("cannot write " + path);
}

void App::start_replay(const std::string &path)
{
    Recording r;
    if (!r.load(path)) { status("cannot read " + path); return; }
    if (!m_->load_state(r.snapshot)) { status("recording does not match this machine"); return; }
    play_ = std::move(r);
    play_pos_ = 0;
    replaying_ = true;
    paused_ = false;
    rewind_.clear();
    rewind_bytes_ = 0;
    status("replaying " + base_name(path) + " (" + std::to_string(play_.inputs.size()) + " frames)");
}

// ---------------------------------------------------------------------------
// Right-click menu

void App::open_menu(float x, float y)
{
    if (captured_) return;   // captured right button is B on the trackball
    bool is_cart = m_->kind() == "cart";
    std::string diag = find_builtin_cart("inputlab"), lumen = find_builtin_cart("lumen");
    std::vector<MenuItem> items;
    MenuItem head;
    head.header = true;
    head.label = (is_cart ? base_name(opt_.content) : m_->title() + " (libretro)").substr(0, 40);
    items.push_back(head);

    auto item = [&](int id, const std::string &label, const std::string &hint, bool enabled, bool checked = false) {
        MenuItem it;
        it.id = id; it.label = label; it.hint = hint; it.enabled = enabled; it.checked = checked;
        items.push_back(it);
    };
    auto sep = [&] { MenuItem it; it.separator = true; items.push_back(it); };

    item(kLoadFrom, "Load from...", "", true);
    sep();
    item(kDiagnostic, "Diagnostic Cart", diag.empty() ? "not found" : "Input Lab", !diag.empty(),
         is_cart && same_file(diag, opt_.content));
    item(kLumen, "Lumen", lumen.empty() ? "not found" : "demo", !lumen.empty(), is_cart && same_file(lumen, opt_.content));
    sep();
    if (export_.running()) item(kExport, "Export for Go...", "building...", false);
    else item(kExport, "Export for Go...", is_cart ? "WSL2" : "carts only", is_cart);
#ifndef _WIN32
    items.back().hint = is_cart ? "ARM gcc" : "carts only";
#endif
    if (!last_export_dir_.empty()) item(kOpenExport, "Open export folder", "", true);
    sep();
    MenuItem modes;
    modes.label = "Input Mode";
    modes.hint = "mode " + std::to_string(opt_.key_mode);
    for (const KeyModeInfo &k : kKeyModes) {
        MenuItem it;
        it.id = kKeyModeBase + k.mode;
        it.label = k.label;
        it.hint = k.hint;
        it.checked = k.mode == opt_.key_mode;
        modes.sub.push_back(it);
    }
    items.push_back(modes);
    MenuItem speed;
    speed.label = "Go Speed";
    const PerfProfile *ap = throttle_.active();
    speed.hint = ap ? (ap->measured() ? "measured" : "estimate") : "off";
    for (size_t i = 0; i < throttle_.profiles().size() && i < 50; i++) {
        const PerfProfile &p = throttle_.profiles()[i];
        MenuItem it;
        it.id = kSpeedBase + (int)i;
        it.label = p.label.substr(0, 28);
        it.hint = p.source;
        it.checked = ap == &p;
        speed.sub.push_back(it);
    }
    MenuItem off;
    off.id = kSpeedOff;
    off.label = "Off";
    off.hint = "desktop speed";
    off.checked = !ap;
    speed.sub.push_back(off);
    items.push_back(speed);
    item(kReset, "Reset", "F10", true);

    int lw, lh;
    SDL_RenderGetLogicalSize(ren_, &lw, &lh);
    menu_.open(std::move(items), x, y, (float)lw, (float)lh);
}

void App::menu_choose(int id)
{
    switch (id) {
    case kLoadFrom: load_from_dialog(); break;
    case kDiagnostic: load_path(find_builtin_cart("inputlab")); break;
    case kLumen: load_path(find_builtin_cart("lumen")); break;
    case kExport: begin_export(); break;
    case kOpenExport:
        if (!open_folder(last_export_dir_)) status("open " + last_export_dir_ + " in your file manager", 5000);
        break;
    case kReset: m_->reset(); rewind_.clear(); rewind_bytes_ = 0; status("reset"); break;
    case kSpeedOff:
        throttle_.select("off");
        status("Go speed off: frames run at desktop speed", 4000);
        break;
    default:
        if (id >= kSpeedBase && id - kSpeedBase < (int)throttle_.profiles().size()) {
            const PerfProfile &p = throttle_.profiles()[id - kSpeedBase];
            throttle_.select(p.id);
            throttle_running_ = false;
            char buf[200];
            snprintf(buf, sizeof buf, "Go speed: %s (%s), this desktop runs x%.1f faster", p.label.c_str(),
                     p.source.c_str(), throttle_.scale());
            status(buf, 5000);
        } else if (id > kKeyModeBase && key_mode_known(id - kKeyModeBase)) {
            opt_.key_mode = id - kKeyModeBase;
            status(opt_.key_mode == 12   ? "input mode 12: spinner reports ABS_Z positions, keypad works"
                   : opt_.key_mode == 25 ? "input mode 25: spinner reports REL_X detents, keypad silent"
                                         : "input mode " + std::to_string(opt_.key_mode) +
                                               ": keypad works, spinner off",
                   5000);
        }
        break;
    }
}

void App::load_from_dialog()
{
    std::string start = m_->kind() == "cart" ? absolute_path(opt_.content) : exe_dir();
    std::string path;
    render();   // the dialog blocks this loop; do not leave the closed menu on screen
    DialogResult r = open_file_dialog(win_, "Load GameStation Go cart", start, "GameStation Go carts",
                                      {dl_suffix(), ".gsgrec"}, path);
    if (audio_) SDL_ClearQueuedAudio(audio_);
    if (r == DialogResult::Picked) load_path(path);
    else if (r == DialogResult::Unavailable) {
        prompt_for_ = PromptFor::Cart;
        prompt_.open("Load cart from path", m_->kind() == "cart" ? join_path(dir_name(start), "") : join_path(start, ""));
    }
}

bool App::load_path(const std::string &path)
{
    if (path.empty()) return false;
    std::string ext = extension_lower(path);
    if (ext == ".gsgrec") { start_replay(path); return true; }
    if (!file_exists(path)) { status("not found: " + path, 4000, 1); return false; }
    std::string err;
    auto nm = make_cart_machine(path, opt_.data_dir, &err);
    if (!nm) {
        status("cannot load " + base_name(path) + ": " + err, 5000, 2);
        return false;
    }
    if (recording_) toggle_record();   // a recording belongs to the cart it started on
    replaying_ = false;
    m_ = std::move(nm);
    opt_.content = path;
    opt_.core.clear();
    locate_leds();
    locate_throttle();
    rewind_.clear();
    rewind_bytes_ = 0;
    mem_prev_.clear();
    mem_region_ = 0;
    mem_scroll_ = 0;
    paused_ = false;
    open_audio();
    SDL_SetWindowTitle(win_, ("gsgsim - " + m_->title()).c_str());
    status("loaded " + base_name(path));
    return true;
}

void App::locate_throttle()
{
    bool first = throttle_.profiles().empty();
    std::string keep = throttle_.selected_id();
    throttle_running_ = false;
    throttle_.locate(opt_.perf, opt_.core.empty() ? opt_.content : "");
    std::string want = !first ? keep : opt_.throttle.empty() ? throttle_.default_id() : opt_.throttle;
    if (!throttle_.select(want)) {
        if (first) global_log().add(0, 1, "no Go speed profile '" + want + "'; using " + throttle_.default_id());
        throttle_.select(throttle_.default_id());
    }
    for (const std::string &w : throttle_.warnings()) global_log().add(m_->frame_count, 1, "gsg-perf.txt " + w);
    if (first && throttle_.active()) {
        char buf[200];
        snprintf(buf, sizeof buf, "Go speed %s (%s): this desktop is x%.1f a Go; right-click > Go Speed to change",
                 throttle_.active()->label.c_str(), throttle_.active()->source.c_str(), throttle_.scale());
        global_log().add(0, 0, buf);
    }
}

// Tell the developer once in a while when the cart is too heavy for the device.
void App::note_slow_frames()
{
    if (!throttle_.active() || !throttle_.struggling() || SDL_GetTicks() - slow_notice_at_ < 8000) return;
    slow_notice_at_ = SDL_GetTicks();
    char buf[200];
    snprintf(buf, sizeof buf, "too heavy for a Go: simulation %.0f Hz of 60, screen %.0f fps (tick %.1f ms, upload %.1f ms)",
             throttle_.sim_hz(), throttle_.screen_fps(), throttle_.avg_tick_us() / 1000, throttle_.avg_upload_us() / 1000);
    status(buf, 5000, 1);
}

void App::error_box(const std::string &title, const std::string &text)
{
    global_log().add(m_->frame_count, 2, title + ": " + text.substr(0, text.find('\n')));
    menu_.close();
    notice_.open(title, text);
}

void App::begin_export()
{
    if (m_->kind() != "cart") { status("Export for Go works on native carts", 4000, 1); return; }
    if (export_.running()) { status("an export is already running"); return; }
    ExportPlan plan;
    PlanProblem problem;
    std::string msg;
    if (!plan_export(opt_.content, opt_.data_dir, plan, problem, msg)) {
        if (problem == PlanProblem::NoSource) pick_export_source(msg);
        else error_box("Export for Go", msg);
        return;
    }
    choose_export_destination(plan);
}

// Ask before building: default folder (gsg-data/go/<cart>) or one the user picks.
void App::choose_export_destination(const ExportPlan &plan)
{
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Export here"},
        {0, 2, "Choose folder..."},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    std::string text = "Export " + plan.name + " for GameStation Go to:\n\n" + plan.out_dir +
                       "\n\nOr choose a folder, such as your SD card's bin folder; gsgsim puts the cart in a " +
                       plan.name + " folder inside it.";
    SDL_MessageBoxData box = {SDL_MESSAGEBOX_INFORMATION | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT, win_,
                              "Export for Go", text.c_str(), 3, buttons, nullptr};
    int choice = 0;
    render();
    if (SDL_ShowMessageBox(&box, &choice) != 0) choice = 1;   // no dialog available: use the default
    if (audio_) SDL_ClearQueuedAudio(audio_);
    if (choice == 1) { start_export(plan); return; }
    if (choice != 2) return;
    std::string parent;
    DialogResult r = choose_folder_dialog(win_, "Export " + plan.name + " for Go into...",
                                          remembered_export_parent(opt_.data_dir), parent);
    if (audio_) SDL_ClearQueuedAudio(audio_);
    if (r == DialogResult::Unavailable) {
        pending_export_ = plan;
        prompt_for_ = PromptFor::ExportDir;
        prompt_.open("Folder to export " + plan.name + " into", join_path(remembered_export_parent(opt_.data_dir), ""));
        return;
    }
    if (r != DialogResult::Picked) return;
    ExportPlan p = plan;
    remember_export_parent(opt_.data_dir, parent);
    deliver_to(p, parent);
    start_export(p);
}

void App::start_export(const ExportPlan &plan)
{
    std::string msg;
    if (!export_.start(plan, msg)) { error_box("Export for Go", msg); return; }
    export_line_ = "starting";
    global_log().add(m_->frame_count, 3, "export " + plan.name + " for Go: " + std::to_string(plan.sources.size()) +
                     " source(s) via " + plan.source_origin + ", to " + export_.result_dir());
    status("exporting " + plan.name + " to " + export_.result_dir(), 4000);
}

// No source known for this cart: let the user point at it once, and remember it in a sidecar.
void App::pick_export_source(const std::string &message)
{
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Choose source..."},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    std::string text = message + "\n\nChoose the cart's main .c file and gsgsim will remember it.";
    SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, win_, "Export for Go", text.c_str(), 2, buttons, nullptr};
    int choice = 0;
    if (SDL_ShowMessageBox(&box, &choice) != 0 || choice != 1) return;
    std::string start = dir_name(absolute_path(opt_.content)), src;
    render();
    DialogResult r = open_file_dialog(win_, "Choose cart source (.c)", start, "C source", {".c"}, src);
    if (audio_) SDL_ClearQueuedAudio(audio_);
    if (r == DialogResult::Unavailable) {
        prompt_for_ = PromptFor::Source;
        prompt_.open("Path to " + stem(opt_.content) + "'s main .c file", join_path(start, ""));
        return;
    }
    if (r != DialogResult::Picked) return;
    std::string saved = write_sidecar(opt_.content, opt_.data_dir, src);
    if (saved.empty()) { error_box("Export for Go", "Cannot save the source map for " + base_name(opt_.content)); return; }
    global_log().add(m_->frame_count, 0, "source map saved: " + saved);
    begin_export();
}

void App::poll_export()
{
    std::vector<std::string> lines;
    bool finished = export_.poll(lines);
    for (const std::string &l : lines) {
        if (l.rfind("GSG-", 0) == 0 || l.empty()) continue;
        global_log().add(m_->frame_count, 0, "  " + l);
        export_line_ = l;
    }
    if (!finished) return;
    const ExportPlan &p = export_.plan();
    if (export_.succeeded()) {
        last_export_dir_ = export_.result_dir();
        status("exported " + p.name + " for Go: " + last_export_dir_, 8000, 3);
        global_log().add(m_->frame_count, 3, "copy that folder to /sdcard/bin/" + p.name + "/ and start run-" + p.name + ".sh");
    } else {
        status("export failed (see log)", 5000, 2);
        error_box("Export for Go failed", export_.failure());
    }
}

void App::draw_export_badge(float sx, float sy)
{
    if (!export_.running()) return;
    std::string title = "EXPORTING " + export_.plan().name + " FOR GO";
    std::string dots(1 + (SDL_GetTicks() / 300) % 3, '.');
    std::string line = export_line_.size() > 56 ? export_line_.substr(0, 53) + "..." : export_line_;
    float w = std::max(Draw::text_width(title + "...", 1.5f), Draw::text_width(line, 1.f)) + 28;
    float x = sx + GSG_SCREEN_W - w - 12, y = sy + 12;
    draw_->round_rect(x, y, w, 46, 8, rgba(0x0F2A33, 225), rgba(0x0A1C22, 225));
    draw_->round_frame(x, y, w, 46, 8, 1.5f, rgba(0x38D6FF, 160));
    draw_->text(x + 14, y + 9, 1.5f, rgba(0x38D6FF), title + dots);
    draw_->text(x + 14, y + 30, 1.f, rgba(0x9AA3B5), line);
}

void App::screenshot()
{
    make_dirs(join_path(opt_.data_dir, "screenshots"));
    std::string path = join_path(join_path(opt_.data_dir, "screenshots"),
                                 "frame-" + std::to_string(m_->frame_count) + ".bmp");
    status(save_bmp(m_->frame(), path) ? "saved " + path : "screenshot failed");
}

void App::draw_screen(float x, float y, float w, float h)
{
    FrameView fv = m_->frame();
    if (!fv.pixels || fv.width <= 0) return;
    bool fresh = !screen_tex_ || tex_w_ != fv.width || tex_h_ != fv.height || tex_fmt_ != fv.format;
    if (fresh) {
        if (screen_tex_) SDL_DestroyTexture(screen_tex_);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        screen_tex_ = SDL_CreateTexture(ren_, fv.format == PixelFormat::RGB565 ? SDL_PIXELFORMAT_RGB565 : SDL_PIXELFORMAT_ARGB8888,
                                        SDL_TEXTUREACCESS_STREAMING, fv.width, fv.height);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        tex_w_ = fv.width; tex_h_ = fv.height; tex_fmt_ = fv.format;
    }
    // Go speed holds the last presented picture, as the device's screen does.
    if (!screen_held_ || fresh) SDL_UpdateTexture(screen_tex_, nullptr, fv.pixels, fv.pitch_bytes);
    draw_->rect(x, y, w, h, rgba(0x000000));
    float aspect = fv.aspect > 0 ? fv.aspect : (float)fv.width / fv.height;
    float dw = w, dh = w / aspect;
    if (dh > h) { dh = h; dw = h * aspect; }
    if (fv.width == GSG_SCREEN_W && fv.height == GSG_SCREEN_H) { dw = w; dh = h; }
    if (fv.screen_w > 0) { dw = w * fv.screen_w / GSG_SCREEN_W; dh = h * fv.screen_h / GSG_SCREEN_H; }
    SDL_FRect dst = {x + (w - dw) / 2, y + (h - dh) / 2, dw, dh};
    SDL_RenderCopyF(ren_, screen_tex_, nullptr, &dst);
}

static std::string hex2(uint8_t v)
{
    char b[4];
    snprintf(b, sizeof b, "%02X", v);
    return b;
}

void App::update_lights()
{
    uint32_t now = SDL_GetTicks();
    if (now >= leds_poll_at_) {   // pick up edits to gsg-leds.txt while the cart runs
        leds_poll_at_ = now + 1000;
        if (leds_.poll()) status("reloaded " + leds_.path());
    }
    leds_.apply(m_->leds());
    if (!m_->leds()) { lights_caption_.clear(); return; }
    char buf[96];
    if (!lights_go_) snprintf(buf, sizeof buf, "LIGHTS: CART VIEW   (L: GO VIEW)");
    else if (leds_.path().empty() || !file_exists(leds_.path()))
        snprintf(buf, sizeof buf, "LIGHTS: GO VIEW   NO GSG-LEDS.TXT   (L)");
    else
        snprintf(buf, sizeof buf, "LIGHTS: GO VIEW   %d/%d MAPPED, %d VERIFIED   (L)", leds_.mapped_count(), GSG_LED_COUNT,
                 leds_.verified_count());
    lights_caption_ = buf;
}

// Each light: what the cart set, what the Go would show, and where gsg-leds.txt sends it.
float App::draw_lights_panel(float cx, float cy)
{
    Draw &d = *draw_;
    const Color hi = rgba(0xE8ECF4), dim = rgba(0x7C8394), accent = rgba(0x38D6FF), warn = rgba(0xFFB547),
                good = rgba(0x5BE08A), bad = rgba(0xFF6A6A);
    const uint8_t *cart = m_->leds(), *go = leds_.go_view();
    d.text(cx, cy, 1.5f, accent, lights_go_ ? "LIGHTS  skin: Go view  (L)" : "LIGHTS  skin: cart view  (L)");
    cy += 20;
    std::string file = leds_.path();
    bool have = !file.empty() && file_exists(file);
    if (file.empty()) file = "none found: copy tools/gsg-leds.txt beside the cart";
    else if (file.size() > 52) file = "..." + file.substr(file.size() - 49);
    d.text(cx, cy, 1, have ? dim : warn, "map " + file + (have || leds_.path().empty() ? "" : " (missing)"));
    cy += 14;
    d.text(cx + 32, cy, 1, rgba(0x5A6070), "light       cart  go   route on device");
    cy += 13;
    char buf[32];
    for (int i = 0; i < GSG_LED_COUNT; i++) {
        Color cc = mix(rgba(0x1D2027), accent, cart[i] / 255.f), gc = mix(rgba(0x1D2027), accent, go[i] / 255.f);
        d.disc(cx + 6, cy + 4, 5, cc, cc);
        d.disc(cx + 20, cy + 4, 5, gc, gc);
        d.text(cx + 32, cy, 1, hi, GSG_LEDMAP_NAMES[i]);
        snprintf(buf, sizeof buf, "%3u", cart[i]);
        d.text(cx + 128, cy, 1, hi, buf);
        snprintf(buf, sizeof buf, "%3u", go[i]);
        d.text(cx + 168, cy, 1, go[i] == cart[i] ? hi : warn, buf);
        float rx = cx + 208;
        const auto &routes = leds_.routes(i);
        if (routes.empty())
            d.text(rx, cy, 1, i == GSG_LED_TRACKBALL ? dim : bad,
                   i == GSG_LED_TRACKBALL ? "unmapped: ring stays at power level" : "unmapped: dark on device");
        for (const LedRoute &r : routes) {
            rx += d.text(rx, cy, 1, hi, r.sysfs) + 4;
            Color tc = r.verified ? good : r.known_light >= 0 ? bad : warn;
            rx += d.text(rx, cy, 1, tc, r.verified ? "verified" : r.known_light >= 0 ? "wrong LED" : "unverified") + 10;
        }
        cy += 13;
    }
    for (const std::string &w : leds_.warnings()) {
        d.text(cx, cy, 1, bad, w.substr(0, 68));
        cy += 13;
    }
    std::string phys = "sysfs";
    for (const auto &kv : leds_.physical()) phys += " " + kv.first + "=" + std::to_string(kv.second);
    d.text(cx, cy, 1, dim, phys.substr(0, 68));
    cy += 14;
    return cy;
}

void App::draw_inspector(float x, float y, float w, float h)
{
    Draw &d = *draw_;
    d.rect_v(x, y, w, h, rgba(0x14161B), rgba(0x0D0E11));
    d.rect(x, y, 2, h, rgba(0x38D6FF, 120));
    float cx = x + 20, cy = y + 16;
    const Color hi = rgba(0xE8ECF4), dim = rgba(0x7C8394), accent = rgba(0x38D6FF), warn = rgba(0xFFB547);
    auto line = [&](const std::string &s, Color c, float scale = 1.5f) {
        d.text(cx, cy, scale, c, s);
        cy += 10 * scale + 4;
    };

    std::string mode = replaying_ ? "REPLAY" : paused_ ? "PAUSED" : "RUNNING";
    line(m_->title().substr(0, 40), hi, 2);
    char buf[160];
    snprintf(buf, sizeof buf, "%s  frame %llu  %.1f fps  %.2f ms", mode.c_str(), (unsigned long long)m_->frame_count,
             fps_measured_, frame_ms_);
    line(buf, paused_ ? warn : accent);
    snprintf(buf, sizeof buf, "speed %s  rewind %zu f / %zu KB%s", slow_ ? ("1/" + std::to_string(1 << slow_)).c_str() : "1x",
             rewind_.size(), rewind_bytes_ / 1024, recording_ ? "  REC" : "");
    line(buf, recording_ ? rgba(0xFF5A5A) : dim);
    if (const PerfProfile *p = throttle_.active()) {
        double budget = throttle_.tick_budget_us(m_->fps());
        snprintf(buf, sizeof buf, "GO SPEED %s %s  x%.1f", p->id.substr(0, 12).c_str(),
                 p->measured() ? "measured" : "estimate", throttle_.scale());
        line(buf, accent);
        snprintf(buf, sizeof buf, "on a Go: sim %.0f Hz  screen %.0f fps%s", throttle_.sim_hz(), throttle_.screen_fps(),
                 throttle_.dropped() ? "  DROPPING" : "");
        line(buf, throttle_.struggling() ? warn : accent);
        snprintf(buf, sizeof buf, "tick %.1f avg %.1f peak / %.1f ms  upload %.1f", throttle_.avg_tick_us() / 1000,
                 throttle_.peak_tick_us() / 1000, budget / 1000, throttle_.avg_upload_us() / 1000);
        line(buf, throttle_.peak_tick_us() > budget ? warn : dim);
        // Budget bar: average fill, peak tick, amber mark at one tick's budget.
        float bw = 520, frac = (float)std::min(1.5, throttle_.avg_tick_us() / budget) / 1.5f;
        float pk = (float)std::min(1.5, throttle_.peak_tick_us() / budget) / 1.5f;
        d.rect(cx, cy, bw, 6, rgba(0x262A33));
        d.rect(cx, cy, bw * frac, 6, throttle_.peak_tick_us() > budget ? rgba(0xFF5A5A) : rgba(0x38D6FF));
        d.rect(cx + bw * pk - 1, cy - 2, 2, 10, rgba(0xE8ECF4));
        d.rect(cx + bw / 1.5f, cy - 3, 1, 12, warn);   // 100% of budget
        cy += 12;
    } else {
        line("GO SPEED off: desktop speed, not device speed", warn);
    }
    cy += 6;

    // Input
    line("INPUT", accent);
    static const char *names[GSG_BTN_COUNT] = {"UP", "DN", "LT", "RT", "A", "B", "X", "Y", "L1", "R1", "L2", "R2",
                                               "SEL", "STA", "HOM", "COI"};
    float bx = cx;
    for (int i = 0; i < GSG_BTN_COUNT; i++) {
        bool on = last_in_.held & (1u << i);
        float bw = 30;
        d.round_rect(bx, cy, bw, 18, 4, on ? rgba(0x38D6FF) : rgba(0x262A33), on ? rgba(0x1F9FC0) : rgba(0x1D2027));
        d.text_center(bx + bw / 2, cy + 5, 1, on ? rgba(0x000000) : dim, names[i]);
        bx += bw + 3;
        if (i == 7) { bx = cx; cy += 22; }
    }
    cy += 26;
    std::string kp = "keypad ";
    static const char *kn = "0123456789*#";
    for (int i = 0; i < 12; i++) kp += (last_in_.keys_held & (1u << i)) ? kn[i] : '.';
    snprintf(buf, sizeof buf, "  ball %+4d %+4d  paddle %+6d", last_in_.trackball_dx, last_in_.trackball_dy, last_in_.paddle);
    line(kp + buf, hi, 1.25f);
    std::string ax = "aux ";
    static const char *an[GSG_AUX_COUNT] = {"thL", "thR", "vol-", "vol+", "bL", "bR", "bM"};
    for (int i = 0; i < GSG_AUX_COUNT; i++) {
        ax += (last_in_.aux_held & (1u << i)) ? an[i] : std::string(strlen(an[i]), '.');
        ax += ' ';
    }
    line(ax, dim, 1.25f);

    // Lights
    if (m_->leds()) cy = draw_lights_panel(cx, cy);
    cy += 4;

    // Watches
    auto ws = m_->watches();
    line(m_->kind() == "cart" ? "WATCHES" : "CORE OPTIONS", accent);
    int shown = 0;
    for (auto &wv : ws) {
        if (shown++ >= 8) { line("  ... " + std::to_string(ws.size() - 8) + " more", dim, 1.25f); break; }
        std::string nm = wv.name.substr(0, 30);
        d.text(cx + 8, cy, 1.25f, dim, nm);
        d.text(cx + 290, cy, 1.25f, hi, wv.value.substr(0, 20));
        cy += 16;
    }
    if (ws.empty()) line("  (none - call host->watch() in init)", dim, 1.25f);
    cy += 6;

    // Memory
    auto regions = m_->memory();
    if (!regions.empty()) {
        const MemoryRegion &r = regions[mem_region_ % regions.size()];
        if (mem_scroll_ >= r.size) mem_scroll_ = (r.size - 1) / 256 * 256;
        snprintf(buf, sizeof buf, "MEMORY %s  %zu bytes  (F6 next, PgUp/PgDn)", r.name.c_str(), r.size);
        line(buf, accent);
        if (mem_prev_.size() != r.size) { mem_prev_.assign(r.data, r.data + r.size); mem_age_.assign(r.size, 255); }
        for (size_t i = 0; i < r.size; i++) {
            if (r.data[i] != mem_prev_[i]) { mem_age_[i] = 0; mem_prev_[i] = r.data[i]; }
            else if (mem_age_[i] < 255 && !paused_) mem_age_[i]++;
        }
        int rows = (int)std::min<size_t>(16, (r.size - mem_scroll_ + 15) / 16);
        float rows_room = (y + h - 170 - cy) / 14.f;
        rows = std::min(rows, (int)rows_room);
        for (int row = 0; row < rows; row++) {
            size_t base = mem_scroll_ + row * 16;
            snprintf(buf, sizeof buf, "%06zX", base);
            d.text(cx, cy, 1, dim, buf);
            for (int c = 0; c < 16 && base + c < r.size; c++) {
                uint8_t age = mem_age_[base + c];
                Color col = age < 60 ? mix(rgba(0xFFB547), hi, age / 60.f) : (r.data[base + c] ? hi : rgba(0x4A5060));
                d.text(cx + 56 + c * 24 + (c >= 8 ? 6 : 0), cy, 1, col, hex2(r.data[base + c]));
            }
            cy += 14;
        }
        cy += 6;
    }

    // Log
    float log_top = y + h - 160;
    if (cy < log_top) cy = log_top;
    line("LOG", accent);
    const auto &lines = global_log().lines();
    int n = (int)std::min<size_t>(lines.size(), (size_t)((y + h - 30 - cy) / 13));
    for (int i = (int)lines.size() - n; i < (int)lines.size(); i++) {
        const LogLine &l = lines[i];
        Color c = l.level == 2 ? rgba(0xFF5A5A) : l.level == 1 ? warn : l.level == 3 ? rgba(0xB58CFF) : dim;
        snprintf(buf, sizeof buf, "%6llu %s", (unsigned long long)l.frame, l.text.c_str());
        d.text(cx, cy, 1, c, std::string(buf).substr(0, 66));
        cy += 13;
    }
    d.text(cx, y + h - 18, 1, rgba(0x5A6070), "F1 panel F2 pause F3 step BKSP rewind F7 rec F12 shot RMB menu");
}

void App::render(bool present)
{
    const float panel_w = inspector_ ? 600.f : 0.f;
    float lw, lh;
    if (screen_only_) { lw = GSG_SCREEN_W + panel_w; lh = inspector_ ? 820.f : GSG_SCREEN_H; }
    else { lw = Skin::W + panel_w; lh = Skin::H; }
    if ((int)lw != layout_w_ || (int)lh != layout_h_) {
        // Keep current vertical scale and resize window to new layout aspect.
        if (layout_w_ && !(SDL_GetWindowFlags(win_) & (SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_MAXIMIZED))) {
            int ww, wh;
            SDL_GetWindowSize(win_, &ww, &wh);
            float scale = std::min((float)ww / layout_w_, (float)wh / layout_h_);
            SDL_SetWindowSize(win_, (int)(lw * scale), (int)(lh * scale));
        }
        layout_w_ = (int)lw;
        layout_h_ = (int)lh;
    }
    SDL_RenderSetLogicalSize(ren_, (int)lw, (int)lh);
    SDL_SetRenderDrawColor(ren_, 10, 11, 13, 255);
    SDL_RenderClear(ren_);
    draw_->rect_v(0, 0, lw, lh, rgba(0x1B1D22), rgba(0x0A0B0D));
    update_lights();

    if (screen_only_) {
        draw_screen(0, (lh - GSG_SCREEN_H) / 2, GSG_SCREEN_W, GSG_SCREEN_H);
    } else {
        skin_state_.held = last_in_.held | raw_.held;
        skin_state_.keys = last_in_.keys_held | raw_.keys;
        skin_state_.paddle_angle = paddle_ / 32768.f * 3.14159265f;   // wraps with the spinner, no jump
        skin_state_.ball_x = ball_accum_x_;
        skin_state_.ball_y = ball_accum_y_;
        skin_state_.leds = lights_go_ && m_->leds() ? leds_.go_view() : m_->leds();
        skin_state_.lights_go = lights_go_;
        skin_state_.lights_caption = lights_caption_.c_str();
        skin_state_.mouse_captured = captured_;
        skin_state_.volume = volume_;
        skin_.draw(*draw_, skin_state_, 0, 0);
        draw_screen(Skin::SCREEN_X, Skin::SCREEN_Y, GSG_SCREEN_W, GSG_SCREEN_H);
    }
    float sx = screen_only_ ? 0 : Skin::SCREEN_X, sy = screen_only_ ? (lh - GSG_SCREEN_H) / 2 : Skin::SCREEN_Y;
    // On-screen badges
    if (paused_ || replaying_ || recording_) {
        std::string b = replaying_ ? "REPLAY" : paused_ ? "PAUSED" : "REC";
        Color c = replaying_ ? rgba(0xB58CFF, 220) : paused_ ? rgba(0xFFB547, 220) : rgba(0xFF4A4A, 220);
        draw_->round_rect(sx + 12, sy + 12, Draw::text_width(b, 2) + 24, 32, 8, c, c);
        draw_->text(sx + 24, sy + 20, 2, rgba(0x000000), b);
    }
    if (!status_.empty() && SDL_GetTicks() < status_until_) {
        float tw = Draw::text_width(status_, 1.5f) + 24;
        draw_->round_rect(sx + (GSG_SCREEN_W - tw) / 2, sy + GSG_SCREEN_H - 44, tw, 30, 8, rgba(0x000000, 190), rgba(0x000000, 190));
        draw_->text_center(sx + GSG_SCREEN_W / 2, sy + GSG_SCREEN_H - 36, 1.5f, rgba(0xE8ECF4), status_);
    }
    draw_export_badge(sx, sy);
    if (inspector_) draw_inspector(lw - panel_w, 0, panel_w, lh);
    menu_.draw(*draw_);
    prompt_.draw(*draw_, lw, lh);
    notice_.draw(*draw_, lw, lh);
    if (present) SDL_RenderPresent(ren_);
}

int App::run()
{
    if (!init_sdl()) return 1;
    std::string err;
    m_ = open_machine(opt_, &err);
    if (!m_) {
        fprintf(stderr, "gsgsim: %s\n", err.c_str());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "gsgsim", err.c_str(), win_);
        return 1;
    }
    SDL_SetWindowTitle(win_, ("gsgsim - " + m_->title()).c_str());
    inspector_ = opt_.inspector;
    screen_only_ = opt_.screen_only;
    lights_go_ = opt_.lights_go;
    locate_leds();
    locate_throttle();
    open_audio();
    if (!opt_.replay.empty()) start_replay(opt_.replay);
    if (!opt_.record.empty()) toggle_record();
    global_log().add(0, 0, "gsgsim " + std::string(kVersion) + " running " + m_->title() + "  (--keys lists controls)");
    status("right-click for menu: load carts, Export for Go", 4000);

    uint64_t freq = SDL_GetPerformanceFrequency();
    uint64_t prev = SDL_GetPerformanceCounter();
    perf_last_ = prev;
    double acc = 0;
    uint32_t reload_check = 0;
    while (running_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle_event(e);
        update_host_input();
        poll_export();

        if (SDL_GetTicks() - reload_check > 400) {
            reload_check = SDL_GetTicks();
            if (m_->poll_reload()) status("hot reload: " + base_name(opt_.content));
            if (throttle_.poll()) status("Go speed profiles reloaded: " + base_name(throttle_.path()));
        }

        uint64_t now = SDL_GetPerformanceCounter();
        double dt = (double)(now - prev) / freq;
        prev = now;
        const Uint8 *ks = SDL_GetKeyboardState(nullptr);
        bool rewinding = ks[SDL_SCANCODE_BACKSPACE] != 0;
        bool fast = ks[SDL_SCANCODE_GRAVE] != 0;
        double speed = fast ? 4.0 : 1.0 / (1 << slow_);
        double frame_dt = 1.0 / m_->fps();

        int ran = 0;
        bool throttled = throttle_.active() && !modal() && !rewinding && !paused_;
        if (!throttled) { throttle_running_ = false; present_at_ = -1; }
        if (modal()) {
            acc = 0;   // menu or prompt open: hold the machine still
        } else if (rewinding) {
            acc += dt;
            while (acc >= frame_dt && ran < 2) { acc -= frame_dt; tick_machine(true); ran++; }
            if (acc > frame_dt * 2) acc = 0;
        } else if (paused_) {
            acc = 0;
            if (step_) { step_ = false; uint64_t t0 = SDL_GetPerformanceCounter(); tick_machine(false);
                         frame_ms_ = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / freq; ran = 1; }
            if (audio_) SDL_ClearQueuedAudio(audio_);
        } else if (throttled) {
            // Go speed: run gsgrun's loop on the device clock. Each pass runs the ticks
            // that are due, then the picture appears when its upload and vsync are done.
            acc = 0;
            dev_now_ += dt * speed * 1e6;
            if (!throttle_running_) { throttle_.restart(dev_now_); throttle_running_ = true; }
            if (present_at_ >= 0 && dev_now_ >= present_at_) { screen_held_ = false; present_at_ = -1; }
            for (int passes = 0; present_at_ < 0 && dev_now_ >= throttle_.busy_until() && passes < (fast ? 8 : 4) &&
                                 !paused_; passes++) {
                int due = throttle_.begin_pass(dev_now_, m_->fps());
                for (int k = 0; k < due && !paused_; k++) {
                    catchup_ = k < due - 1;
                    uint64_t t0 = SDL_GetPerformanceCounter();
                    tick_machine(false);
                    frame_ms_ = frame_ms_ * 0.9 + 0.1 * (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / freq;
                    ran++;
                }
                catchup_ = false;
                present_at_ = throttle_.end_pass(view_fraction(m_->frame()));
                if (dev_now_ >= present_at_) { screen_held_ = false; present_at_ = -1; }
            }
            note_slow_frames();
        } else {
            acc += dt * speed;
            while (acc >= frame_dt && ran < (fast ? 8 : 4) && !paused_) {
                acc -= frame_dt;
                uint64_t t0 = SDL_GetPerformanceCounter();
                tick_machine(false);
                frame_ms_ = frame_ms_ * 0.9 + 0.1 * (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / freq;
                ran++;
            }
            if (acc > frame_dt * 4) acc = 0;   // fell behind: drop, don't spiral
        }
        frames_since_ += ran;
        if (now - perf_last_ > freq / 2) {
            fps_measured_ = frames_since_ * (double)freq / (double)(now - perf_last_);
            frames_since_ = 0;
            perf_last_ = now;
        }
        render();
        screen_held_ = throttle_running_;   // until the next present, the device screen keeps this picture
        if (!vsync_) SDL_Delay(1);
        if (opt_.exit_after >= 0 && (long)m_->frame_count >= opt_.exit_after) running_ = false;
        if (m_->quit_requested) running_ = false;   // host->request_quit(), as gsgrun exits
    }
    if (!opt_.ui_shot.empty()) {
        render(false);
        int w, h;
        SDL_GetRendererOutputSize(ren_, &w, &h);
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (s && SDL_RenderReadPixels(ren_, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0)
            SDL_SaveBMP(s, opt_.ui_shot.c_str());
        if (s) SDL_FreeSurface(s);
    }
    if (recording_) toggle_record();
    m_.reset();
    if (audio_) SDL_CloseAudioDevice(audio_);
    if (screen_tex_) SDL_DestroyTexture(screen_tex_);
    draw_.reset();
    SDL_DestroyRenderer(ren_);
    SDL_DestroyWindow(win_);
    SDL_Quit();
    return 0;
}

}  // namespace

int main(int argc, char **argv)
{
    Options o;
    if (!parse_args(argc, argv, o)) { usage(); return 2; }
    if (o.export_go || o.export_plan) {
        if (o.content.empty()) { fprintf(stderr, "gsgsim: --export-go needs a cart path\n"); return 2; }
        return export_cli(o.content, o.data_dir, o.export_plan, o.export_to);
    }
    // Started with no cart (double-clicked): open Lumen, then the menu loads anything else.
    if (o.content.empty() && o.core.empty() && o.headless < 0) o.content = find_builtin_cart("lumen");
    if (o.content.empty()) { usage(); return 2; }
    if (o.headless >= 0) return run_headless(o);
    App app(o);
    return app.run();
}
