# Running carts on GameStation Go

**Status:** Lumen has been built for ARM and run on a GameStation Go with community firmware and the community frontend.

## Prerequisites

1. A GameStation Go running community custom firmware 1.2 with its SD card package. Stock firmware does not launch native code. Follow the [community firmware guide](https://sites.google.com/view/agsg-community-firmware/firmware); it requires firmware 1.20 from My Arcade first.
2. A Linux machine, or WSL on Windows, with `gcc-arm-linux-gnueabihf`, `curl` and `binutils`.

Custom firmware is a community project. Patching firmware carries a risk of bricking; recovery instructions for Rockchip MaskROM mode exist for a sibling device ([4096kb](https://4096kb.pages.dev/posts/myarcadedoom)) but have not been confirmed for GameStation Go.

## Build

From gsgsim, right-click and choose **Export for Go**: it builds whatever cart is loaded into `gsg-data/go/<cart>/` (through WSL2 on Windows). From a terminal:

```
tools/build-device.sh out examples/lumen/lumen.c
```

First run downloads two things into `.gsg-cache/` (or `$GSG_CACHE`; gsgsim's export uses `~/.cache/agsge-device`), each checked against a SHA-256 hash:

- Ubuntu 16.04 cross packages for glibc 2.23 and Linux 4.4 headers, from archive.ubuntu.com
- SDL 2.30.9 headers, from libsdl.org's GitHub releases

Linking against glibc 2.23 matters: firmware carries glibc 2.24, and a binary built against a modern toolchain refuses to start with "GLIBC_2.34 not found". Script output lists the highest glibc version each file needs; anything at or below 2.24 is safe.

gsgrun links to firmware `libSDL2-2.0.so.0` at run time and uses only SDL calls present since SDL 2.0.5.

## Install

Copy `out/` to microSD as `/sdcard/bin/lumen/` (path on device: `/mnt/sdcard/bin/lumen/`). It contains:

```
gsgrun          runner
lumen.so        cart
run-lumen.sh    launcher script
gsg-leds.txt    SmartGlow mapping (edit after probing)
```

Start it over SSH with `/sdcard/bin/lumen/run-lumen.sh`, or hook `run-lumen.sh` into whichever launcher your custom firmware uses. Community launchers start native apps from `start_local_sd.sh` or a `.zip` placeholder under `/sdcard/Games/`; see [AGSG_CCF_FE](https://github.com/kefren68/AGSG_CCF_FE) and [Joystick Go Store](https://github.com/NYC0DEV/Joystick_Go_Store) for working patterns.

Hold Home for one second to exit. A cart may take Home over with `set_home_quit(0)` and give its own way out ([SDK.md](SDK.md#exit-control)).

The generated launch script selects the firmware key mode the cart declares (`gsg:key-mode N` in its source, default 12, which sends spinner and keypad together) and restores the previous mode when it exits. Set `GSG_KEY_MODE=keep` to use the launcher's current mode, or set it to a different mode number for a custom setup.

## Probe unconfirmed controls

```
/sdcard/bin/lumen/run-lumen.sh --probe 30
```

Probe mode does three things:

1. Lists every input device with name, event types and axis ranges.
2. Lights each `/sys/class/leds` entry for 0.7 seconds while printing its name. The trackball light stays on to power the USB device.
3. Prints every input event for 30 seconds while you turn the spinner, roll the trackball and press buttons.

Then configure gsgrun:

| Setting | How |
|---|---|
| Built-in spinner | Detected automatically on `agpio-keys`: a wrapping `ABS_Z` position in mode 12, `REL_X` detents in mode 25 |
| External paddle on an absolute axis | `GSG_PADDLE_DEVICE="<device name>"` and `GSG_PADDLE_AXIS=<abs code>` in `run-<cart>.sh` |
| External controller wheel or dial | Detected from `REL_DIAL`, `REL_WHEEL` or `REL_HWHEEL` on a recognized controller |
| Coin button | `GSG_COIN_CODE=<key code>` |
| SmartGlow | edit `gsg-leds.txt`, one `<light> <led name>` pair per line |

Please send probe output back so AGSGE can ship verified defaults.

## Measure speed

```
/sdcard/bin/lumen/run-lumen.sh --bench
```

prints the CPU model, clock, core count, RAM and display refresh, then a `[measured]` section to paste into `tools/gsg-perf.txt`, after which gsgsim paces carts at this Go's measured speed instead of an estimate. Compare a cart's `GSG_STATS` timings (below) with gsgsim's inspector for the same scene. See [GO-SPEED.md](GO-SPEED.md).

## How gsgrun reads input

gsgrun reads buttons, keypad and spinner from `agpio-keys` through evdev. It accepts D-pad key codes and hat axes, and merges held inputs from each controller. It opens the built-in XC Track Ball exclusively and reads the wireless LiteStar trackball axes without taking over the receiver. It passes volume keys to `amixer` and rescans every two seconds for devices that appear after startup.

gsgrun also opens input devices it does not recognise, reading them passively without a grab. Their events reach carts only through `host->raw_events()`, which lets [Input Lab](INPUTLAB.md) show the code of an undocumented control such as Coin.

On the Go, brightness on `key_led13` also powers the built-in USB trackball. gsgrun keeps the light at a nonzero level while the cart runs and restores the previous brightness when it exits. A request to turn this light off dims it during gameplay.

## Measure timing

```
GSG_STATS=/sdcard/bin/<cart>/stats.csv /sdcard/bin/<cart>/run-<cart>.sh
```

gsgrun writes one line per second: simulation and present rates, cart, upload, present and loop times (median and 95th percentile, ms), presents missed, ticks dropped after a stall, audio queue minimum and maximum (ms) and counts of audio starvation, trims, pads and overflows. A healthy run shows `sim_hz` near 60, `dropped_ticks` 0 and `audio_starve` 0 after the first second. On start, gsgrun also prints renderer name, vsync and texture formats to stderr; `(RGB565 converted by SDL)` means each upload is converted in software, which `set_view` keeps cheap. `GSG_VSYNC=0` turns vsync off for comparison.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `GLIBC_2.xx not found` | Binary built without `build-device.sh`; rebuild with it |
| `libSDL2-2.0.so.0: cannot open shared object` | Firmware keeps SDL elsewhere; add its folder to `LD_LIBRARY_PATH` in `run-<cart>.sh` |
| Black screen, input works | Another process holds DRM; quit launcher first, or start from SSH after stopping it |
| No spinner response | Use the generated launcher with the default key mode and check for `agpio-keys` and `rel0` in probe output |
| No trackball response | Check for `XC Track Ball` in probe output and confirm the trackball ring lights up |
| Choppy play, gaps in sound | Run with `GSG_STATS` (above); `cart_ms_p95` over 16 means cart draws too slowly; large `upload_ms` means cart should call `set_view` |
| Picture on TV but not panel, or reverse | gsgrun uses SDL's default display; see HDMI notes in [jtek port docs](https://github.com/EnsignRutherford/JTEKWar-AGSG) |
