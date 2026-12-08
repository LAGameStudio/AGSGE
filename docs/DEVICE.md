# Running carts on GameStation Go

**Status:** gsgrun and both example carts build for device and pass an emulated ARM run against glibc 2.23, but nobody has run them on real hardware yet. Expect a first session of probing and small fixes. Please report what works.

## Prerequisites

1. A GameStation Go running community custom firmware 1.2 with its SD card package. Stock firmware does not launch native code. Follow the [community firmware guide](https://sites.google.com/view/agsg-community-firmware/firmware); it requires firmware 1.20 from My Arcade first.
2. A Linux machine, or WSL on Windows, with `gcc-arm-linux-gnueabihf`, `curl` and `binutils`.

Custom firmware is a community project. Patching firmware carries a risk of bricking; recovery instructions for Rockchip MaskROM mode exist for a sibling device ([4096kb](https://4096kb.pages.dev/posts/myarcadedoom)) but have not been confirmed for GameStation Go.

## Build

```
tools/build-device.sh out examples/lumen/lumen.c
```

First run downloads two things into `.gsg-cache/`, each checked against a SHA-256 hash:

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

Hold Home for one second to exit.

## Probe unconfirmed controls

```
/sdcard/bin/lumen/gsgrun --probe 30
```

Probe mode does three things:

1. Lists every input device with name, event types and axis ranges.
2. Lights each `/sys/class/leds` entry for 0.7 seconds while printing its name, so you can see which control glows.
3. Prints every input event for 30 seconds while you move paddle, roll trackball and press coin.

Then configure gsgrun:

| Setting | How |
|---|---|
| Paddle on an absolute axis | `GSG_PADDLE_DEVICE="<device name>"` and `GSG_PADDLE_AXIS=<abs code>` in `run-<cart>.sh` |
| Paddle on a relative wheel or dial | detected automatically from `REL_DIAL` or `REL_WHEEL` on any non-trackball device |
| Coin button | `GSG_COIN_CODE=<key code>` |
| SmartGlow | edit `gsg-leds.txt`, one `<light> <led name>` pair per line |

Please send probe output back so AGSGE can ship verified defaults.

## How gsgrun reads input

gsgrun opens `/dev/input/event*` directly and identifies devices by name: `agpio-keys` for buttons and keypad, any name containing "track" and "ball" for trackball, `zadc-keys` for volume. It grabs trackball exclusively so firmware SDL does not move a cursor. It ignores volume keys as game input and passes them to `amixer` instead, because firmware remaps them in game mode. It rescans devices every two seconds, which picks up a wireless gamepad after pairing.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `GLIBC_2.xx not found` | Binary built without `build-device.sh`; rebuild with it |
| `libSDL2-2.0.so.0: cannot open shared object` | Firmware keeps SDL elsewhere; add its folder to `LD_LIBRARY_PATH` in `run-<cart>.sh` |
| Black screen, input works | Another process holds DRM; quit launcher first, or start from SSH after stopping it |
| No paddle response | Run probe mode and set `GSG_PADDLE_DEVICE` |
| Picture on TV but not panel, or reverse | gsgrun uses SDL's default display; see HDMI notes in [jtek port docs](https://github.com/EnsignRutherford/JTEKWar-AGSG) |
