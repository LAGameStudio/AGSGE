#include "leds.h"

#include <algorithm>
#include <cstdio>

#include "../common/ledmap.h"
#include "../common/platform.h"
#include "desktop.h"

namespace gsg {

void LedRouter::locate(const std::string &explicit_path, const std::string &cart_path, const std::string &data_dir)
{
    std::vector<std::string> tries;
    if (!explicit_path.empty()) tries.push_back(explicit_path);
    else {
        if (!cart_path.empty()) {
            tries.push_back(join_path(dir_name(absolute_path(cart_path)), "gsg-leds.txt"));
            tries.push_back(join_path(join_path(join_path(data_dir, "go"), stem(cart_path)), "gsg-leds.txt"));
        }
        std::string d = exe_dir();
        for (const char *rel : {"tools", "../tools", "../../tools"}) tries.push_back(join_path(join_path(d, rel), "gsg-leds.txt"));
    }
    path_.clear();
    for (const std::string &p : tries)
        if (file_exists(p)) { path_ = absolute_path(p); break; }
    if (path_.empty() && !explicit_path.empty()) path_ = explicit_path;   // show it as missing, pick it up once created
    load();
    reset();
}

bool LedRouter::poll()
{
    if (path_.empty() || file_mtime_ns(path_) == mtime_) return false;
    load();
    reset();
    return true;
}

void LedRouter::load()
{
    for (auto &r : routes_) r.clear();
    warnings_.clear();
    mtime_ = path_.empty() ? -1 : file_mtime_ns(path_);
    std::vector<uint8_t> bytes;
    if (path_.empty() || !read_file(path_, bytes)) return;
    std::string text(bytes.begin(), bytes.end());
    size_t pos = 0;
    int line_no = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        line_no++;
        int light;
        char name[64];
        if (!gsg_ledmap_parse_line(line.c_str(), &light, name, sizeof name)) continue;
        if (routes_[light].size() >= 4) continue;   // gsgrun keeps four per light
        LedRoute r{name, false, gsg_ledmap_known_light(name)};
        r.verified = r.known_light == light;
        if (r.known_light >= 0 && r.known_light != light) {
            char w[200];
            snprintf(w, sizeof w, "line %d: %s is the %s LED on real hardware, not %s", line_no, name,
                     GSG_LEDMAP_NAMES[r.known_light], GSG_LEDMAP_NAMES[light]);
            warnings_.push_back(w);
        }
        routes_[light].push_back(r);
    }
}

void LedRouter::reset()
{
    for (int &c : cur_) c = -1;
    phys_.clear();
    // gsgrun powers the trackball before the cart starts; firmware's own level is
    // unknown, so show the level gsgrun sets when it finds the LED off.
    phys_[GSG_LEDMAP_TRACKBALL_SYSFS] = GSG_LEDMAP_TRACKBALL_BOOT;
    compute_view();
}

void LedRouter::apply(const uint8_t *cart)
{
    if (cart) {
        // Same rule as gsgrun's cb_led: write only on change, every mapped LED in file order.
        for (int i = 0; i < GSG_LED_COUNT; i++) {
            if (cur_[i] == cart[i]) continue;
            cur_[i] = cart[i];
            for (const LedRoute &r : routes_[i])
                phys_[r.sysfs] = (uint8_t)gsg_ledmap_write_value(r.sysfs.c_str(), cart[i], 1);
        }
    }
    compute_view();
}

void LedRouter::compute_view()
{
    for (int g = 0; g < GSG_LED_COUNT; g++) {
        uint8_t v = 0;
        for (const auto &kv : phys_) {
            int known = gsg_ledmap_known_light(kv.first.c_str());
            bool lights_g = known == g;
            if (known < 0)   // unconfirmed LED: trust the file's claim about where it sits
                for (const LedRoute &r : routes_[g]) lights_g |= r.sysfs == kv.first;
            if (lights_g) v = std::max(v, kv.second);
        }
        go_[g] = v;
    }
}

int LedRouter::mapped_count() const
{
    int n = 0;
    for (const auto &r : routes_) n += !r.empty();
    return n;
}

int LedRouter::verified_count() const
{
    int n = 0;
    for (const auto &r : routes_)
        n += std::any_of(r.begin(), r.end(), [](const LedRoute &x) { return x.verified; });
    return n;
}

}  // namespace gsg
