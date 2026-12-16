# Cart SDK reference

A cart is a shared library exporting one symbol, `gsg_cart_entry`, which returns a `gsg_cart` description. gsgsim loads carts on Windows and Linux; gsgrun loads them on device. Both pass identical `gsg_host` services and `gsg_input` data, so a cart needs no platform code.

Headers live in `include/gsg/`:

- `gsg.h` defines the ABI. It has no dependencies beyond `<stdint.h>`.
- `gfx.h` is an optional header-only drawing library for RGB565 framebuffers.

## Lifecycle

```
gsg_cart_entry()          once, right after loading
init(host, state)         once, with state zero-filled
frame(host, state, in)    60 times per second
reload(host, state)       after hot reload, when state_size is unchanged
shutdown(host, state)     before unloading, on exit or hot reload
```

Host allocates `state_size` bytes and owns them. Keep every piece of mutable game data inside that block. Three debugger features depend on this rule:

- **Hot reload** swaps code while keeping state, so a run in progress continues with new code.
- **Rewind and save states** copy state; anything outside it would not roll back.
- **Replay** reruns recorded input from a snapshot; frames match only if output depends on state and input alone.

Consequences for cart code:

1. Do not use mutable globals or `static` locals.
2. Do not store pointers inside state; store indices or offsets.
3. Do not read wall-clock time or call `rand()`; use `in->frame` and a generator seeded and stored in state, as Lumen does.
4. Do not allocate memory per frame; size fixed arrays inside state.

If a hot reload changes `state_size`, gsgsim logs a warning and restarts the cart from `init`.

## Input

`gsg_input` arrives fresh each frame.

| Field | Meaning |
|---|---|
| `frame` | Frames since `init`; use it as your clock |
| `held`, `pressed`, `released` | `GSG_BTN_*` bitmasks: current state, went down this frame, went up this frame |
| `keys_held`, `keys_pressed`, `keys_released` | Keypad bitmasks: `GSG_KEY(0)`…`GSG_KEY(9)`, `GSG_KEY_STAR`, `GSG_KEY_POUND` |
| `trackball_dx`, `trackball_dy` | Counts moved since last frame; +x is right, +y is down |
| `paddle` | Paddle position. On the Go's spinner it wraps around and never stops |
| `paddle_delta` | Movement since last frame, in `GSG_SPINNER_DETENT` (512) units per detent; never stops at an end |
| `paddle_flags` | `GSG_PADDLE_SPINNER` when the paddle is an endless spinner; clear for an absolute paddle with stops |

Buttons: `GSG_BTN_UP`, `DOWN`, `LEFT`, `RIGHT`, `A`, `B`, `X`, `Y`, `L1`, `R1`, `L2`, `R2`, `SELECT`, `START`, `HOME`, `COIN`.

`aux_held`, `aux_pressed` and `aux_released` report thumb buttons, volume keys and trackball buttons; see [Diagnostic inputs](#diagnostic-inputs).

gsgrun reserves a one-second hold on Home for exit unless the cart takes Home over (see [Exit control](#exit-control)). A tap still reaches the cart. On GameStation Go the built-in paddle is an endless spinner: read `paddle_delta` for movement, and treat `paddle` as an angle only if wrap-around suits the game. Each launcher sets the firmware key mode the game declares (`gsg:key-mode N` in its source, default 12) and restores the previous mode on exit; see [INPUT-MODES.md](INPUT-MODES.md). Coin is still unconfirmed (see [HARDWARE.md](HARDWARE.md)).

## Diagnostic inputs

Two additions serve diagnostics and controls whose physical identity is unconfirmed. Both occupy space that API version 1 reserved, so carts built earlier still load and hosts built earlier report zeros and `NULL`.

**Auxiliary inputs.** `aux_held`, `aux_pressed` and `aux_released` in `gsg_input` carry `GSG_AUX_*` bits:

| Bit | Source | Status |
|---|---|---|
| `GSG_AUX_THUMBL`, `GSG_AUX_THUMBR` | `BTN_THUMBL`, `BTN_THUMBR` on `agpio-keys` | In a community port's button walk; physical control unconfirmed |
| `GSG_AUX_VOL_DOWN`, `GSG_AUX_VOL_UP` | `zadc-keys` | Verified. gsgrun still changes volume; never treat these as game buttons, because firmware remaps them in game mode. |
| `GSG_AUX_BALL_LEFT`, `_RIGHT`, `_MIDDLE` | `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE` on trackball device | Handled by community port code; physical buttons unconfirmed. A left click also sets `GSG_BTN_A`. |

**Raw events.** `host->raw_events(&events)` returns how many `gsg_raw_event` records arrived since the previous frame and points `events` at them; `host->raw_device_name(device)` names a device. Each record holds evdev `type`, `code` and `value`, a microsecond timestamp, a `GSG_RAW_SRC_*` source and flags: `GSG_RAW_MAPPED` when host turned it into `gsg_input`, `GSG_RAW_SYNTHETIC` when a simulator made it up. gsgrun also opens input devices it does not recognise, passively and without grabbing them, so their events appear here unmapped.

```c
const gsg_raw_event *ev;
int n = host->raw_events ? host->raw_events(&ev) : 0;
for (int i = 0; i < n; i++)
    if (!(ev[i].flags & GSG_RAW_MAPPED)) host->log("unknown code %u", ev[i].code);
```

Raw events are not part of recorded input on hardware, so gameplay must never depend on them. gsgsim synthesizes them from simulated input with codes gsgrun expects, which keeps replays exact but proves nothing about real codes. [Input Lab](INPUTLAB.md) shows both features in use.

## Video

`host->fb` points at a 1024×600 RGB565 framebuffer, with `host->pitch` pixels per row. Draw a complete frame every call; host does not clear it. `gsg_rgb(r, g, b)` packs a color.

`gfx.h` provides:

| Function | Purpose |
|---|---|
| `gsgfx_from_host(host)` | Wrap host framebuffer |
| `gsgfx_clear`, `gsgfx_rect`, `gsgfx_frame` | Fill, blended rectangle, outline |
| `gsgfx_pixel`, `gsgfx_pixel_a`, `gsgfx_pixel_add` | Plain, alpha-blended and additive pixels |
| `gsgfx_line` | Bresenham line, optional additive mode |
| `gsgfx_circle`, `gsgfx_disc`, `gsgfx_glow` | Outline circle, filled disc, soft additive glow |
| `gsgfx_text`, `gsgfx_textf`, `gsgfx_text_width` | 8×8 bitmap text at integer scale |
| `gsgfx_blend`, `gsgfx_add`, `gsgfx_scale` | Color math |

All functions clip, so drawing off screen is safe.

Performance budget: device SoC is a low-power ARM core and the frame is 614,400 pixels. A full-screen clear plus a few hundred primitives fits easily; per-pixel effects across the whole screen every frame may not. Measure on device before relying on heavy effects.

Uploading a full 1024×600 frame to the GPU costs about 34 ms on a Go, measured by a tester, which by itself rules out 60 frames per second. Carts that draw at a lower resolution should say so:

```c
if (host->set_view && host->set_view(480, 270)) { /* draw 480x270 into fb at host->pitch */ }
```

`set_view(w, h)` tells host to show only the top-left w×h pixels of `fb`, keeping the same `pitch`, scaled by GPU at the largest whole multiple that fits and centred (480×270 shows at 960×540). Host uploads only those pixels, about a fifth of a full frame for 480×270. Call it from `init` and `reload`. It returns 0 on a host that refuses the size; it is NULL on hosts that predate it, so draw full screen in either case. gsgsim shows and saves screenshots exactly as the device shows them.

### Exit control

A cart can end its own session, and can take Home over from host:

```c
if (host->set_home_quit) host->set_home_quit(0);   /* in init(): Home is ours now */
...
if (exit_confirmed && host->request_quit) host->request_quit();
```

`request_quit()` ends the session after the current `frame()` returns; `shutdown()` still runs. gsgrun goes back to the launcher and gsgsim closes. `set_home_quit(0)` turns off gsgrun's one-second hold-Home exit, so Home can open a confirm dialog or need a longer hold; `set_home_quit(1)` gives it back. A cart that turns it off must offer its own way out, such as an Exit option that calls `request_quit()`. Each cart starts with hold-Home exit on. Both pointers are NULL on hosts that predate them; then leave Home to host.

### Frame flags

Simulation always runs at 60 ticks per second; host presents frames at display rate. When a tick runs late, host runs catch-up ticks with `in->frame_flags & GSG_FRAME_NO_PRESENT` set: that picture will not be shown. Advance game state and push audio as usual, and skip drawing to save time. Carts that ignore the flag stay correct. Never let the flag change game state, or replays recorded on different hardware will diverge.

## Audio

Call `host->audio_push(samples, frames)` with interleaved stereo signed 16-bit samples at 48 kHz. Push about `GSG_AUDIO_FRAMES_PER_TICK` (800) frames per `frame()` call, including catch-up ticks flagged `GSG_FRAME_NO_PRESENT`. gsgrun keeps a prefilled queue of about 4 ticks (67 ms) and corrects slow clock drift by trimming or repeating at most 2% of a push, so sound plays without gaps as long as simulation keeps 60 ticks per second. gsgsim applies its volume setting before playback.

## SmartGlow lights

`host->led_set(GSG_LED_*, brightness)` sets a light from 0 to 255. Logical lights are `DPAD`, `ABXY`, `SHOULDERS`, `KEYPAD`, `TRACKBALL`, `PADDLE`, `START_SELECT` and `COIN`. gsgrun maps lights to `/sys/class/leds` entries through `gsg-leds.txt`, because physical numbering is unpublished.

gsgsim backlights each control group on its skin: caps tint, rims and legends glow, and the trackball and paddle get light rings. Low levels show as a faint glow, as PWM does on a real backlight. The skin has two views, switched with **L** or `--lights cart|go`:

| View | Skin shows | Use it to |
|---|---|---|
| Cart (default) | Every light at the level the cart set | Design a screen's light scheme |
| Go | What gsgrun would write through `gsg-leds.txt`: unmapped lights stay dark, two lights on one LED fight over it, and `key_led13` never drops below 1 | Check a mapping before copying it to the card |

The Go view reads `gsg-leds.txt` from `--leds FILE`, else beside the cart, else `gsg-data/go/<cart>/` (where Export for Go puts it), else the SDK's `tools/`. It reloads the file within a second of an edit. The inspector (F1) lists each light's cart level, Go level and route, and marks each route **verified**, **unverified** or **wrong LED**. Only `key_led13` (trackball ring) is verified so far; when an owner confirms another LED, add it to `GSG_LEDMAP_KNOWN` in `src/common/ledmap.h`, which gsgrun and gsgsim share.

Light only controls a screen uses; that is what SmartGlow exists for.

## Debug hooks

| Call | gsgsim | gsgrun |
|---|---|---|
| `host->log(fmt, ...)` | Inspector log and stdout | stderr |
| `host->watch(name, type, offset)` | Adds a live value to inspector | ignored |
| `GSG_WATCH(host, state_type, field, type)` | Same, computing offset for you | ignored |
| `host->breakpoint(reason)` | Pauses after current frame | logs and continues |
| `host->marker(label)` | Logs label with frame number | logs |

Watch types: `GSG_WATCH_I32`, `U32`, `F32`, `U8`, `BOOL`, `HEX32`. Watches refer to offsets inside state, so they keep working across rewind and hot reload. Hot reload clears the watch list; register watches in both `init` and `reload`, as both examples do.

For source-level debugging, attach Visual Studio, gdb or lldb to the gsgsim process. Carts are ordinary shared libraries with debug symbols in `RelWithDebInfo` builds. gsgsim loads a copy of each cart from a temporary folder, so set breakpoints by function name or source line rather than by library path.

## Building carts

Inside this repository, add a line to `CMakeLists.txt`:

```cmake
gsg_add_cart(mygame games/mygame/mygame.c)
```

Outside it, compile any C or C++ file into a shared library with `include/` on the include path and export `gsg_cart_entry` (`GSG_EXPORT` handles visibility on every platform).

For device builds, `tools/build-device.sh OUT mygame.c` produces an ARM `.so`. Write device carts in C: firmware ships an old C++ runtime of unknown version, so C++ carts would need libstdc++ linked statically and tested on hardware.

A cart split over several files builds as one device cart with `--cart`:

```
tools/build-device.sh --cart mygame -I src/vendor -D MYGAME_DEVICE=1 out src/main.c src/level.c src/sound.c
```

### Source maps

gsgsim's **Export for Go** rebuilds whatever cart is loaded, so it needs to know which source produced a `.so` or `.dll`. `gsg_add_cart()` writes that down at build time in `<cart>.gsgsrc`, beside the cart:

```
sdk     /home/me/AGSGE
source  /home/me/mygame/src/main.c
source  /home/me/mygame/src/level.c
include /home/me/mygame/src/vendor
define  MYGAME_DEVICE=1
```

One entry per line; `#` starts a comment, and relative paths are relative to the `.gsgsrc` file. `source` lists files passed to `gsg_add_cart()`; `include` and `define` come from the target's include directories and compile definitions. Sources added later with `target_sources()` are not recorded, so pass every source to `gsg_add_cart()`.

Carts built another way can carry a hand-written `.gsgsrc`. Lacking one, gsgsim tries `<cart>.c` beside the cart, in `src/`, or in `examples/<cart>/`, then asks for the main `.c` file and saves your answer as `<cart>.gsgsrc` beside the cart, or in `gsg-data/go/` when the cart's folder is read-only.

## Automation

gsgsim runs without a window for continuous integration:

```
gsgsim --headless 600 --input 60:start --input 120:a+left --input 200:paddle=9000 \
       --input 240:ball=40,-10 --input 300:key=5 --record run.gsgrec --screenshot end.bmp mygame.so
gsgsim --headless 600 --replay run.gsgrec --screenshot replay.bmp mygame.so
```

`--input F:SPEC` presses buttons for two frames starting at frame F; `--input F-G:SPEC` holds them from frame F through frame G; specs combine with `+`. Auxiliary inputs use names `thumbl`, `thumbr`, `volup`, `voldown`, `ballleft`, `ballright` and `ballmid`; `spin=N` turns the spinner N detents per frame. `--key-mode 12|18|21|25` simulates a firmware key mode (default 12): mode 25 silences the keypad and reports the spinner as `REL_X`; modes 18 and 21 keep the keypad and switch the spinner off. Headless runs never wait, but they still replay the device loop: `--throttle go` (default), `worst` or `off`, and summary lines report the simulation rate, screen rate, dropped ticks, tick cost and upload cost a Go would show ([GO-SPEED.md](GO-SPEED.md)). After a headless run, gsgsim prints every watch value, which makes simple assertions possible from a shell script. `tests/replay_check.cmake` shows a complete determinism test, and `tests/lumen_aim.cmake` and `tests/inputlab_diag.cmake` assert on watch values.
