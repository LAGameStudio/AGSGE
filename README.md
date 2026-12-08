# AGSGE

**Build Atari GameStation Go games on your PC. Debug them with rewind and frame-perfect replay. Ship one binary interface to real hardware.**

AGSGE is a simulator, debugger and homebrew SDK for Atari GameStation Go. It runs on Windows and Linux, and it reproduces everything a game sees on device: a 1024×600 screen, paddle, trackball, D-pad, four face buttons, four shoulder buttons, a 12-key keypad, system buttons and SmartGlow lights.

![AGSGE simulator running Lumen, its demo game, on a working device skin](docs/img/gsgsim-device.png)

## Contents

- [Why a simulator, not a CPU emulator](#why-a-simulator-not-a-cpu-emulator)
- [Features](#features)
- [Quick start](#quick-start)
- [Controls](#controls)
- [Debugger](#debugger)
- [Write your first cart](#write-your-first-cart)
- [Run on a real GameStation Go](#run-on-a-real-gamestation-go)
- [Run Atari ROMs through libretro cores](#run-atari-roms-through-libretro-cores)
- [Project status](#project-status)
- [Repository layout](#repository-layout)
- [License](#license)

## Why a simulator, not a CPU emulator

GameStation Go is not a custom console. Code from community ports shows an ARMv7 Linux handheld on a Rockchip SoC, with a 1024×600 panel and RetroArch-style libretro cores (Stella, ProSystem, a5200, MAME and others) playing its built-in library. Emulating that SoC would only reproduce a stock Linux computer.

A homebrew author needs the device's *contract* instead: its screen, controls, lights, file layout and timing. AGSGE reproduces that contract on a desktop. Code debugged there runs on device unchanged, because both hosts load the same cart through the same C interface.

[docs/HARDWARE.md](docs/HARDWARE.md) lists every hardware fact with its source and a confidence level, including what remains unconfirmed.

## Features

| Component | What it does |
|---|---|
| **gsgsim** | Desktop simulator. Draws a GameStation Go-style body whose controls respond to keyboard, mouse and gamepad, and whose lights glow when a game turns them on. |
| **Debugger** | Pause, single-frame step, slow motion, fast forward, 30 seconds of rewind, save states, input recording with deterministic replay, value watches, live memory view, log and timeline markers. |
| **Hot reload** | Rebuild a cart while gsgsim runs. New code swaps in and game state survives. |
| **SDK** | `gsg.h`, a one-header C interface for carts, and `gfx.h`, a header-only RGB565 drawing library with blending, glow and bitmap text. |
| **libretro host** | Runs the same kind of cores firmware uses, with device controls mapped in, so Atari 2600, 5200 and 7800 homebrew can be tested with paddle and keypad. |
| **gsgrun** | Device runner for ARMv7 Linux. Reads device input codes directly, drives SmartGlow lights, and offers a probe mode for mapping controls nobody has documented yet. |
| **Device toolchain** | `tools/build-device.sh` links against glibc 2.23 so binaries start on firmware that ships glibc 2.24. |
| **Lumen** | A complete demo game in which paddle turns a shield, trackball aims, A fires and keypad keys trigger area attacks. |
| **Tests** | `ctest` builds a libretro test core and proves that a replay matches its live run byte for byte. |

## Quick start

### Build

Requirements: CMake 3.16 or newer, a C and C++17 compiler, and SDL2. On Windows, CMake downloads and builds SDL2 for you.

```sh
git clone https://github.com/LAGameStudio/AGSGE.git
cd AGSGE
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

On Debian or Ubuntu, install SDL2 first with `sudo apt install libsdl2-dev`.

### Run

```sh
build/bin/gsgsim build/bin/lumen.so        # Linux
build\bin\Release\gsgsim.exe build\bin\Release\lumen.dll   # Visual Studio
build\bin\gsgsim.exe build\bin\lumen.dll   # MinGW
```

Drag another cart or a `.gsgrec` recording onto the window to load it. `gsgsim --keys` prints every binding.

## Controls

| Device control | Keyboard | Mouse or gamepad |
|---|---|---|
| D-pad | arrow keys | gamepad D-pad |
| A, B, X, Y | X, Z, S, A | face buttons, matched by position |
| L2, L1, R1, R2 | Q, W, E, R | shoulders and triggers |
| Select, Start | Right Shift, Enter | Back, Start |
| Home, Coin | H, C | Guide, Misc |
| Keypad 0–9 | number row or numpad | click keys on skin |
| Keypad \*, # | `[` and `]`, or numpad \* and / | click keys on skin |
| Paddle | `,` and `.` | mouse wheel, drag knob, left stick |
| Trackball | none | middle-click captures mouse (Esc releases), drag ball, right stick |
| Volume | `-` and `=` | none |

Every control on the skin also responds to a click, so a laptop without a numpad can still press `#`.

## Debugger

| Key | Action |
|---|---|
| F1 | Toggle inspector panel |
| F2 | Pause or resume |
| F3 | Advance one frame |
| F4 | Cycle slow motion: 1×, ½, ¼, ⅛ |
| `` ` `` (hold) | Fast forward at 4× |
| Backspace (hold) | Rewind |
| F5 / F9 | Save state / load state |
| F6, PgUp, PgDn | Choose memory region, scroll it |
| F7 | Start or stop input recording |
| F8 | Replay last recording, then pause at its end |
| F10 | Reset |
| F11 | Fullscreen |
| F12 | Screenshot of game screen |
| Tab | Switch between device skin and bare screen |

![Inspector panel beside device skin](docs/img/gsgsim-inspector.png)

Inspector panel shows frame timing, every input bit, light levels, watched values and a hex view of memory in which recently changed bytes glow amber. For a cart, that memory is game state. For a libretro core, it is console RAM, so an Atari 2600's full 128 bytes fit on screen at once.

A recording stores one snapshot plus each frame's input. Carts keep all mutable data in memory the host owns, so replaying a recording reproduces a bug frame for frame on any machine.

Carts are ordinary shared libraries, which means Visual Studio, gdb or lldb can attach to gsgsim and stop at breakpoints in cart source.

## Write your first cart

```c
#include <gsg/gfx.h>

typedef struct { int32_t x; } state;

static void init(const gsg_host *h, void *mem)
{
    ((state *)mem)->x = 100;
    h->led_set(GSG_LED_DPAD, 255);
}

static void frame(const gsg_host *h, void *mem, const gsg_input *in)
{
    state *s = mem;
    gsgfx g = gsgfx_from_host(h);
    if (in->held & GSG_BTN_RIGHT) s->x += 4;
    s->x += in->trackball_dx;
    gsgfx_clear(&g, gsg_rgb(10, 10, 30));
    gsgfx_glow(&g, s->x, 300, 40, gsg_rgb(60, 160, 255));
}

static const gsg_cart cart = { GSG_API_VERSION, "Mine", "me", sizeof(state), init, NULL, frame, NULL };
GSG_EXPORT const gsg_cart *gsg_cart_entry(void) { return &cart; }
```

Add `gsg_add_cart(mine mine.c)` to `CMakeLists.txt`, build, then run `gsgsim mine.so`. Start from `examples/hello/hello.c` for a template with audio, lights and watches. [docs/SDK.md](docs/SDK.md) covers lifecycle, input fields, audio, lights, debug hooks and rules for deterministic replay.

Scripted runs without a window suit continuous integration:

```sh
gsgsim --headless 600 --input 60:start --input 120:a+left --input 200:paddle=9000 \
       --record run.gsgrec --screenshot end.bmp mine.so
```

## Run on a real GameStation Go

```sh
tools/build-device.sh out examples/lumen/lumen.c
```

That command builds `gsgrun` and `lumen.so` for ARMv7 hard-float, with launcher scripts and a light-mapping file. Copy `out/` to `/sdcard/bin/lumen/` on a device running community custom firmware, then run `run-lumen.sh`. Hold Home for one second to exit.

[docs/DEVICE.md](docs/DEVICE.md) explains prerequisites, deployment, probing for undocumented controls and troubleshooting.

## Run Atari ROMs through libretro cores

```sh
gsgsim --core stella2014_libretro.dll game.bin
gsgsim --core prosystem_libretro.so --opt KEY=VALUE game.a78
```

Device buttons map onto RetroPad by printed legend, paddle onto left analog X, trackball onto mouse, and keypad onto keyboard keypad keys. Cores are not bundled; download them from [libretro's buildbot](https://buildbot.libretro.com/nightly/). AGSGE runs software-rendered cores only, which covers every Atari system on device.

## Project status

Version 0.1.0.

| Area | State |
|---|---|
| Linux build and tests | Passing |
| Windows build (MinGW-w64) | Compiles cleanly; needs a first run on real Windows |
| Visual Studio and Clang builds | Expected to work, not yet tried |
| Device binaries | Build and run under emulated ARM with device-era glibc; not yet run on hardware |
| Paddle, Coin, light mapping on hardware | Unconfirmed; `gsgrun --probe` gathers what is needed |

Reports from real hardware are the most valuable contribution right now. Please open an issue with `gsgrun --probe` output.

## Repository layout

```
include/gsg/      gsg.h (cart interface), gfx.h (drawing), font8x8.inc
src/sim/          gsgsim: cart and libretro machines, device skin, debugger
src/device/       gsgrun for ARMv7 Linux
src/common/       shared platform helpers
examples/         hello (template), lumen (demo game)
tests/            libretro test core, replay determinism check
tools/            build-device.sh, make-sysroot.sh, gsg-leds.txt
cmake/            MinGW-w64 cross toolchain
docs/             HARDWARE.md, SDK.md, DEVICE.md
```

## License

MIT, see [LICENSE](LICENSE). Third-party files keep their own terms: `third_party/libretro/libretro.h` (MIT, RetroArch team), `third_party/font8x8` (public domain, Daniel Hepper) and SDL2 when downloaded by CMake (zlib license).

AGSGE is an independent project. It is not affiliated with or endorsed by Atari or My Arcade, and it contains no firmware, ROMs or other copyrighted material from either.
