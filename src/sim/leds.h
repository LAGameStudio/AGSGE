// leds.h - SmartGlow lights as the GameStation Go would show them.
//
// A cart sets logical lights (gsg_led). On the device, gsgrun writes them to
// /sys/class/leds/key_ledN through gsg-leds.txt, so a light with no line there
// stays dark, two lights mapped to one LED fight over it, and the trackball
// LED (key_led13) never drops below 1 because it also powers the trackball.
// LedRouter replays those writes so the skin can show either what the cart
// asked for ("cart view") or what the Go would light ("Go view").
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "gsg/gsg.h"

namespace gsg {

struct LedRoute {
    std::string sysfs;   // e.g. "key_led11"
    bool verified;       // listed in GSG_LEDMAP_KNOWN for this light
    int known_light;     // light the LED is confirmed under, -1 if unconfirmed
};

class LedRouter {
public:
    // Finds gsg-leds.txt: explicit path, else beside the cart, else the cart's
    // Export for Go folder, else the SDK's tools/ copy. Resets device state.
    void locate(const std::string &explicit_path, const std::string &cart_path, const std::string &data_dir);
    // Reloads the file when it changes on disk. Returns true when it did.
    bool poll();
    // Replays gsgrun's writes for this frame's cart lights (nullptr: no lights).
    void apply(const uint8_t *cart);
    // Forget written values, as a fresh gsgrun would after reset or state load.
    void reset();

    // Brightness each control group shows on the Go, GSG_LED_COUNT entries.
    const uint8_t *go_view() const { return go_; }
    const std::vector<LedRoute> &routes(int light) const { return routes_[light]; }
    // Physical LEDs written so far, by sysfs name.
    const std::map<std::string, uint8_t> &physical() const { return phys_; }
    const std::string &path() const { return path_; }
    int mapped_count() const;
    int verified_count() const;
    // One-line problems in the file (a light routed to another control's LED).
    const std::vector<std::string> &warnings() const { return warnings_; }

private:
    void load();
    void compute_view();

    std::string path_;
    int64_t mtime_ = -1;
    std::vector<LedRoute> routes_[GSG_LED_COUNT];
    std::vector<std::string> warnings_;
    std::map<std::string, uint8_t> phys_;
    int cur_[GSG_LED_COUNT];
    uint8_t go_[GSG_LED_COUNT] = {};
};

}  // namespace gsg
