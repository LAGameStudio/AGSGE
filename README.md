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
- [Make your first GameStation Go game](#make-your-first-gamestation-go-game)
- [Run on a real GameStation Go](#run-on-a-real-gamestation-go)
- [Run Atari ROMs through libretro cores](#run-atari-roms-through-libretro-cores)
- [Project status](#project-status)
- [Repository layout](#repository-layout)
- [Credits](#credits)
- [License](#license)

## Why a simulator, not a CPU emulator

GameStation Go is not a custom console. Code from community ports shows an ARMv7 Linux handheld on a Rockchip SoC, with a 1024×600 panel and RetroArch-style libretro cores (Stella, ProSystem, a5200, MAME and others) playing its built-in library. Emulating that SoC would only reproduce a stock Linux computer.

A homebrew author needs the device's *contract* instead: its screen, controls, lights, file layout and timing. AGSGE reproduces that contract on a desktop. Code debugged there runs on device unchanged, because both hosts load the same cart through the same C interface.

Speed is part of that contract. gsgsim does not emulate ARM, so it scales instead: it times a fixed workload on the desktop, compares it with the same workload's time on a Go, and replays gsgrun's main loop at that speed, upload and vsync included. A cart too heavy for the device stutters and slows in the simulator too ([docs/GO-SPEED.md](docs/GO-SPEED.md)).

[docs/HARDWARE.md](docs/HARDWARE.md) lists every hardware fact with its source and a confidence level, including what remains unconfirmed.

## Features

| Component | What it does |
|---|---|
| **gsgsim** | Desktop simulator. Draws a GameStation Go-style body whose controls respond to keyboard, mouse and gamepad, and whose lights glow when a game turns them on. |
| **Debugger** | Pause, single-frame step, slow motion, fast forward, 30 seconds of rewind, save states, input recording with deterministic replay, value watches, live memory view, log and timeline markers. |
| **Go Speed** | Runs carts at GameStation Go speed, on by default: simulation rate, screen rate and dropped ticks follow the device. The inspector shows each tick's estimated device time against its 16.7 ms budget and the cost of uploading the picture; `gsgrun --bench` measures a real Go to replace the estimate. |
| **Hot reload** | Rebuild a cart while gsgsim runs. New code swaps in and game state survives. |
| **SDK** | `gsg.h`, a one-header C interface for carts, and `gfx.h`, a header-only RGB565 drawing library with blending, glow and bitmap text. |
| **libretro host** | Runs the same kind of cores firmware uses, with device controls mapped in, so Atari 2600, 5200 and 7800 homebrew can be tested with paddle and keypad. |
| **gsgrun** | Device runner for ARMv7 Linux. Reads device input codes directly, drives SmartGlow lights, and offers a probe mode for mapping controls nobody has documented yet. |
| **Device toolchain** | `tools/build-device.sh` links against glibc 2.23 so binaries start on firmware that ships glibc 2.24. |
| **Lumen** | A complete demo game in which paddle (or L1/R1) turns a shield, trackball (or D-pad) aims, A fires and keypad keys trigger area attacks. |
| **Input Lab** | A controller diagnostic cart. It shows every control's live state, counts presses, catches chatter, switch bounce, stuck keys and spinner glitches, logs raw hardware codes, tests SmartGlow lights and saves a report. |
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

Started without a cart, gsgsim opens Lumen. Drag another cart or a `.gsgrec` recording onto the window to load it. `gsgsim --keys` prints every binding.

### Simulator menu

Right-click anywhere in gsgsim (or press the Menu key) for its menu:

![gsgsim right-click menu](docs/img/gsgsim-menu.png)

| Item | Action |
|---|---|
| Load from... | Pick a cart (`.so`/`.dll`) or `.gsgrec` recording in a file dialog. Linux uses zenity or kdialog when installed and otherwise asks for a typed path. |
| Diagnostic Cart | Switch to Input Lab, the controller diagnostic. |
| Lumen | Switch to Lumen, the demo game. |
| Export for Go... | Rebuild the loaded cart from its C source as a device cart for community firmware. Asks first: export to `gsg-data/go/<cart>/`, or choose a folder. |
| Open export folder | Show that folder after a successful export. |
| Input Mode | Submenu: pick the firmware key mode to simulate. Mode 12 (default) sends spinner and keypad; mode 25 sends the spinner as `REL_X` and silences the keypad; modes 18 and 21 keep the keypad and switch the spinner off. All four match hardware. Same as `--key-mode N`. |
| Go Speed | Submenu: run at GameStation Go speed (default), at a worst-case Go speed, at a measured speed once `gsgrun --bench` has run on a Go, or Off for desktop speed. Same as `--throttle go\|worst\|measured\|off`. See [docs/GO-SPEED.md](docs/GO-SPEED.md). |
| Reset | Same as F10. |

A check mark marks the cart now running, the active input mode and the active speed. While mouse capture drives the trackball, right-click is still B; press Esc to release the mouse first.

#### Export for Go

Before building, gsgsim shows where the cart will go: **Export here** uses `gsg-data/go/<cart>/`, and **Choose folder...** opens a folder picker (starting at the last folder you chose) and puts the cart in `<chosen folder>/<cart>/`. Choosing your SD card's `bin` folder exports straight to the card. Export runs `tools/build-device.sh` in the background while the cart keeps running, then leaves `gsgrun`, `<cart>.so`, `run-<cart>.sh` and `gsg-leds.txt` in that folder, ready for `/sdcard/bin/<cart>/`. An existing `gsg-leds.txt` there is kept, since you may have edited it after probing.

- **Windows** builds inside WSL2's default distro, or the one named by `GSG_WSL_DISTRO`. One-time setup in PowerShell: `wsl --install -d Ubuntu` (as administrator), then `wsl -u root -e sh -c "apt-get update && apt-get install -y gcc-arm-linux-gnueabihf binutils-arm-linux-gnueabihf curl"`.
- **Linux** needs `gcc-arm-linux-gnueabihf`, `binutils-arm-linux-gnueabihf` and `curl`.

First export downloads a glibc 2.23 sysroot and SDL headers into `~/.cache/agsge-device` (inside WSL on Windows). gsgsim explains any missing piece in a panel whose commands each have a Copy button and writes a full log to `gsg-data/go/<cart>.export.log`; `gsg-data/go/<cart>.export.sh` repeats the build by hand.

Export finds a cart's source through its source map, `<cart>.gsgsrc`, which `gsg_add_cart()` writes beside every cart it builds ([docs/SDK.md](docs/SDK.md#source-maps)). Without one, gsgsim looks for `<cart>.c` near the cart and under `examples/`, and failing that asks you to pick the main `.c` file once. Export needs AGSGE's `tools/` and `include/` folders beside gsgsim or above it; otherwise set `AGSGE_DIR` to your AGSGE folder.

Same export from a terminal: `gsgsim --export-go build/bin/mygame.so`, with `--export-to DIR` to choose the folder. `--export-plan` lists the sources it would build without building.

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
| Spinner (paddle) | `,` and `.` | mouse wheel, drag knob, left stick sets spin speed |
| Trackball | none | middle-click captures mouse (Esc releases), drag ball, right stick |
| Volume | `-` and `=` | none |
| Thumb L, Thumb R | F, G | none |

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
| L | Switch skin lights between cart view and Go view (routed through `gsg-leds.txt`, as on device) |

![Inspector panel beside device skin](docs/img/gsgsim-inspector.png)

Inspector panel shows frame timing, the simulation and screen rates a GameStation Go would reach, every input bit, light levels, watched values and a hex view of memory in which recently changed bytes glow amber. For a cart, that memory is game state. For a libretro core, it is console RAM, so an Atari 2600's full 128 bytes fit on screen at once.

A recording stores one snapshot plus each frame's input. Carts keep all mutable data in memory the host owns, so replaying a recording reproduces a bug frame for frame on any machine.

Carts are ordinary shared libraries, which means Visual Studio, gdb or lldb can attach to gsgsim and stop at breakpoints in cart source.

## Make your first GameStation Go game

This section takes you from an empty folder to a game running in gsgsim, then explains how to design for GameStation Go's controls and how to debug with AGSGE's tools.

### 1. Set up tools

| Platform | Install |
|---|---|
| Windows | [Visual Studio 2022](https://visualstudio.microsoft.com/) with "Desktop development with C++" (includes CMake), or [MSYS2](https://www.msys2.org/) with `mingw-w64-x86_64-gcc` and `mingw-w64-x86_64-cmake` |
| Debian / Ubuntu | `sudo apt install build-essential cmake libsdl2-dev` |
| Fedora | `sudo dnf install gcc gcc-c++ cmake SDL2-devel` |

Then build AGSGE once, as shown in [Quick start](#quick-start), so you have `gsgsim`.

### 2. Start from the template

`templates/starter/` is a complete standalone project: one CMake file and one C file. Copy it anywhere and point it at AGSGE:

```sh
cp -r AGSGE/templates/starter mygame
cd mygame
cmake -S . -B build -DAGSGE_DIR=../AGSGE
cmake --build build
../AGSGE/build/bin/gsgsim build/mygame.so
```

On Windows, the cart is `build\mygame.dll` (Visual Studio puts it in `build\Debug\` or `build\Release\`). Use arrow keys or middle-click the trackball and move the mouse to collect dots.

### 3. Work in a fast loop

Leave gsgsim running. Edit `src/mygame.c`, then rebuild in a second terminal or from your IDE:

```sh
cmake --build build
```

gsgsim notices the new library within half a second, swaps the code in and keeps your game state: you keep your score and position while gameplay code changes underneath. If you change the size of your state struct, gsgsim restarts the cart from `init` and logs a warning.

### 4. Understand a cart in one minute

A cart is a shared library that hands gsgsim four functions:

| Function | Called | Your job |
|---|---|---|
| `init` | once | set up starting state, turn on lights, register watches |
| `frame` | 60 times per second | read input, update state, draw the whole screen, push audio |
| `reload` | after hot reload | register watches again |
| `shutdown` | before unload | optional cleanup |

Host allocates your state struct and zero-fills it, and it owns that memory. Three rules keep rewind, replay and hot reload working:

1. Put every changing value inside your state struct: no globals, no `static` locals.
2. Store indices, never pointers, inside state.
3. Use `in->frame` as your clock and a generator stored in state for randomness; never call `time()` or `rand()`.

### 5. Design for GameStation Go's controls

GameStation Go stands apart because of its controls. Games that use them well feel native; games that ignore them feel like ports.

| Control | Read it from | Design advice |
|---|---|---|
| Spinner | `in->paddle_delta`, `in->paddle` | It is an endless spinner with no stops. Steer or scroll by `paddle_delta`; `paddle` wraps around, so use it only as an angle. |
| Trackball | `in->trackball_dx`, `in->trackball_dy` | Counts since last frame. Add them to a cursor or aim point; multiply by a sensitivity setting your player can adjust. |
| Keypad | `in->keys_pressed & GSG_KEY(n)`, `GSG_KEY_STAR`, `GSG_KEY_POUND` | Twelve direct-access keys. Use them for menus, weapon slots, or a 3×3 map of screen regions as Lumen does. |
| D-pad, ABXY, shoulders | `in->held`, `in->pressed`, `in->released` with `GSG_BTN_*` | Use `pressed` for single actions such as fire or jump, and `held` for movement. |
| SmartGlow lights | `host->led_set(GSG_LED_KEYPAD, 255)` | Light only controls a screen uses. Dim everything else, so players see at a glance what to touch. Press **L** in gsgsim to preview them as the Go lights them through `gsg-leds.txt`. |

The built-in spinner sends relative detents and never runs out of travel. Spinner and keypad may need different firmware key modes; see [docs/INPUT-MODES.md](docs/INPUT-MODES.md). Lumen also turns its shield with the D-pad and shoulders. Coin support is still unconfirmed.

Screen and performance budget:

- Screen is 1024×600 RGB565. Keep text at scale 2 or larger (16 pixels tall) for a 7-inch panel, and keep important HUD elements 16 pixels from each edge.
- Device CPU is a low-power ARM core. A full-screen clear plus a few hundred sprites or glows fits easily; effects that touch every pixel every frame may not.
- gsgsim runs at Go speed by default, so a game that stutters there will stutter on hardware. Uploading a full 1024×600 picture costs about 34 ms on a Go; draw at a lower resolution with `set_view` to keep the screen at 60 fps ([docs/GO-SPEED.md](docs/GO-SPEED.md)).
- Audio is 48 kHz stereo; push 800 sample frames per `frame()` call.

### 6. Debug your game

| Problem | Tool |
|---|---|
| "What is this value right now?" | Register it with `GSG_WATCH(host, game, field, GSG_WATCH_I32)` and press F1. |
| "Something went wrong a moment ago." | Hold Backspace to rewind, then step forward with F3 one frame at a time. |
| "It only happens sometimes." | Press F7 to record while you play, and F7 again after the bug. F8 replays that exact session any number of times. |
| "Stop when this condition hits." | Call `host->breakpoint("reason")` in code; gsgsim pauses after that frame. |
| "I need a real debugger." | Attach Visual Studio, gdb or lldb to gsgsim and set breakpoints in your cart source. |
| "Will it run at full speed on a Go?" | Leave Go Speed on and watch the inspector's budget bar; switch to **Go, worst case** for headroom. `--headless` runs print the simulation and screen rates a Go would reach. Full-screen carts should call `set_view`. |
| "Did my change break something?" | Run gsgsim with `--headless` and scripted `--input`, then compare screenshots or printed watches in CI. See [docs/SDK.md](docs/SDK.md#automation). |

### 7. Learn from the examples

- `templates/starter/`: smallest complete game, about 100 lines
- `examples/hello/hello.c`: input, audio, lights and watches in one screen
- `examples/lumen/lumen.c`: full game with paddle, trackball, keypad, particles, synthesized sound, waves and a control-test overlay (press Select)
- `examples/inputlab/inputlab.c`: controller diagnostic with raw input events, fault detection, light test and a saved report ([docs/INPUTLAB.md](docs/INPUTLAB.md))

[docs/SDK.md](docs/SDK.md) documents every field and function.

### 8. Put it on hardware

When your game plays well in gsgsim, right-click and choose **Export for Go** ([Simulator menu](#export-for-go)), or build it from AGSGE's folder:

```sh
tools/build-device.sh out ../mygame/src/mygame.c
```

Next section explains deployment.

## Run on a real GameStation Go

```sh
tools/build-device.sh out examples/lumen/lumen.c
```

That command builds `gsgrun` and `lumen.so` for ARMv7 hard-float, with launcher scripts and a light-mapping file. Copy `out/` to `/sdcard/bin/lumen/` on a device running community custom firmware, then run `run-lumen.sh`. Hold Home for one second to exit.

To test a unit's controls, build Input Lab the same way with `examples/inputlab/inputlab.c`. [docs/INPUTLAB.md](docs/INPUTLAB.md) explains each measurement, and [docs/INPUTLAB-CHECKLIST.md](docs/INPUTLAB-CHECKLIST.md) is a form for an owner to verify it against real hardware.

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
| Device binaries | Lumen runs on GameStation Go with community firmware |
| Device controls | Built-in trackball, spinner, keypad and D-pad supported. Launchers select firmware key mode 12, which sends spinner and keypad together. Coin and remaining light mappings can be probed with the cart launcher's `--probe` option or Input Lab. |
| Device speed | Go Speed throttle uses estimates (Cortex-A7 at 1.0 GHz, and 600 MHz for worst case). Needs one `gsgrun --bench` run on a real Go to become a measurement. |
| Input Lab on hardware | Run on a real GameStation Go by JD Video Game Productions; key-mode sweep results in [docs/INPUT-MODES.md](docs/INPUT-MODES.md) |

Reports from real hardware are the most valuable contribution right now. Please open an issue with `gsgrun --probe` and `gsgrun --bench` output.

## Repository layout

```
include/gsg/      gsg.h (cart interface), gfx.h (drawing), font8x8.inc
src/sim/          gsgsim: cart and libretro machines, device skin, debugger, menu, Export for Go
src/device/       gsgrun for ARMv7 Linux
src/common/       shared platform helpers, LED map, perfbench workload
examples/         hello (feature tour), lumen (demo game), inputlab (controller diagnostic)
templates/        starter project for your own game
tests/            libretro test core, replay determinism, Lumen aim, Input Lab and Go Speed checks
tools/            build-device.sh, make-sysroot.sh, gsg-leds.txt, gsg-perf.txt
cmake/            AGSGECart.cmake (gsg_add_cart, source maps), MinGW-w64 cross toolchain
docs/             HARDWARE.md, SDK.md, DEVICE.md, GO-SPEED.md, INPUT-MODES.md, INPUTLAB.md, INPUTLAB-CHECKLIST.md
```

## Credits

- **[JD Video Game Productions](https://jdvideogameproductions.ca/)**: input testing on real GameStation Go hardware. Their Input Lab runs found the endless spinner and confirmed key mode 12, which sends spinner and keypad together.
- **jameeldebeer**: real-device controller fixes for the trackball, spinner and D-pad (PR 4).

## License

MIT, see [LICENSE](LICENSE). Third-party files keep their own terms: `third_party/libretro/libretro.h` (MIT, RetroArch team), `third_party/font8x8` (public domain, Daniel Hepper) and SDL2 when downloaded by CMake (zlib license).

AGSGE is an independent project. It is not affiliated with or endorsed by Atari or My Arcade, and it contains no firmware, ROMs or other copyrighted material from either.
