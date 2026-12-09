# Spinner, keypad and firmware key modes

This page records what a tester found when running Input Lab on a real GameStation Go, what the evidence supports, and how AGSGE handles it now.

## Field report (2026-12-09)

A tester ran Input Lab from its generated launcher, which selects firmware key mode 25.

1. The paddle stopped registering after a number of turns in one direction. The control is an endless rotary spinner with no stops, not a dial with a 0 to 100 range.
2. None of the 12 keypad keys registered.

## Key-mode sweep (2026-12-09)

[JD Video Game Productions](https://jdvideogameproductions.ca/) ran Input Lab's Key Modes sweep on a GameStation Go (system firmware V1.20, community SD package 2.9.0, AGSGE `c2c42fc`). Every mode applied.

| Mode | Spinner | Keypad 0–9 | \* and # | Notes |
|---|---|---|---|---|
| 12 | 229 `ABS_Z` readings | 6 presses | 2 | Spinner sent as a position, so the first sweep counted it under "other" |
| 18 | none | 2 presses | 2 | The frontend's own mode on this unit |
| 21 | none | 2 presses | 2 | Same as 18 |
| 25 | 212 `REL_X` detents | none | none | |

A focused mode 12 capture recorded 1,394 `ABS_Z` samples on `agpio-keys` (`event1`). Every step was +1 or −1. The value wrapped 80 → 0 eleven times and 0 → 80 twelve times, so the spinner has 81 positions per lap. The kernel advertises the axis as 0–255, which is wrong, so AGSGE fixes the lap at 81 (`GSG_SPINNER_ABS_POSITIONS`) instead of reading it from the device. The keypad sent `KEY_KP0`–`KEY_KP9`, `KEY_9` for \* and `KEY_0` for #, exactly the codes gsgrun maps.

AGSGE therefore defaults to mode 12. gsgrun and Input Lab turn each `ABS_Z` change into detents the shorter way round the lap. Whether one step equals one felt click is not yet measured.

The sweep's report also flagged L1 as held. L1 started the sweep, and its release arrived while statistics were paused. Input Lab now closes such a hold when it resumes.

## Findings

### Spinner: an SDK bug, now fixed

The spinner sends signed `REL_X` detents on `agpio-keys` in key mode 25. This was verified on hardware in PR 4. gsgrun added 512 per detent to a position and clamped it to −32768…32767, so after 64 detents in one direction the position stopped moving and `paddle_delta` dropped to zero. gsgsim clamped the same way, which is why the problem never showed on a desktop.

The fault was in AGSGE, not in the device or its setup, and no launcher setting would have fixed it.

### Keypad: depends on the firmware key mode

gsgrun maps `KEY_KP0`–`KEY_KP9`, `KEY_9` (\*) and `KEY_0` (#). Those codes come from community ports ([NBlood-AGSG `sdlayer.cpp`][nblood], [Whaven2-AGSG `gsgstation.h`][whaven]) that read the keypad as passive evdev nodes. PR 4 tested keypad 7, \* and # by injecting events into the evdev node, which proves gsgrun's parsing but not what the physical keys send.

The tester's result, with the spinner working and every keypad key silent in the same run, points at the key mode. Two primary sources support that:

- NBlood-AGSG describes its keypad reader as reading "agpio-keys matrix keys, key_mode=all", which ties keypad codes to a key mode.
- The community frontend [AGSG_CCF_FE][ccf] reads keypad 1, 3, 7 and 9 as SDL joystick buttons 20, 22, 14 and 16 in whatever mode it runs in, not as `KEY_KP*` keyboard codes. The codes the keypad sends therefore change with the firmware's state.

### Key modes 12, 18, 21 and 25: unconfirmed

`/sys/devices/platform/usb_control/key_mode` selects how the firmware reports the built-in controls. The firmware sets it per game. What each number enables is not documented in any primary source reachable from here.

| Claim | Status |
|---|---|
| Mode 12 sends spinner (`ABS_Z`, wrapping 0–80) and all 12 keypad keys | **Verified on hardware** (JD Video Game Productions, Input Lab sweep) |
| Mode 25 sends the spinner as `REL_X` on `agpio-keys` | Verified on hardware (PR 4) |
| The keypad is silent in mode 25 | Verified on hardware (same tester) |
| Modes 18 and 21 keep the keypad and switch the spinner off | **Verified on hardware** (same sweep). AtariAge users report the same ([analogue games and setting tweaks][aa18], [Gemstone Warrior thread][aa21]); launch scripts use 18 for keypad systems such as Intellivision, 5200, 7800, ColecoVision and Atari 800, and 21 for TI-99/4A and keypad MAME games |

The AtariAge thread on these controls ([Configuring the GO's unique controls][aa]) could not be read from this environment.

## Recommended design

### 1. Spinner: relative and endless

- `paddle_delta` is the exact movement each frame and never stops at an end. Games read it for steering, menus and speed.
- `paddle` wraps around instead of clamping, so games that read it as an angle keep turning. One lap of the value is 128 detents, which is not one physical turn.
- `paddle_flags` reports `GSG_PADDLE_SPINNER`. An absolute paddle with stops, such as a USB paddle, clears the flag and keeps the clamped range.
- gsgsim models the spinner the same way. The mouse wheel and `,` `.` move one detent per notch or per frame, and a gamepad's left stick sets spin speed. `--input F-G:spin=N` scripts N detents per frame.

This adds no struct size and keeps API version 1. Older carts built against the clamped paddle keep working, and their paddle no longer goes dead.

### 2. Key mode: declared by the game, applied at launch, restored at exit

The key mode belongs to the launch step, as suspected, with one correction: installation must not set it.

The mode is global firmware state. The frontend and every emulator core depend on it, so a mode written at install time, or a udev rule, would change other games' controls and survive until the next reboot or launch. AGSGE does this instead:

- A game declares the mode it needs in its own source with a comment line, for example `/* gsg:key-mode 12 */`, or with `tools/build-device.sh --key-mode N`. Without either, the default is 12.
- `tools/build-device.sh` and gsgsim's Export for Go write that mode into `run-<cart>.sh`.
- `run-<cart>.sh` sets the mode for that run only and restores the previous mode when gsgrun exits, including on Home, a crash or a signal. `GSG_KEY_MODE=N` or `GSG_KEY_MODE=keep` overrides it for one run.

No udev or evdev configuration is needed. gsgrun opens the evdev nodes directly and rescans every two seconds for nodes the firmware creates late.

### 3. Games that need spinner and keypad together

Mode 12 sends both, so it is the default for every cart and no game needs to switch modes. Lumen's spinner shield and keypad novas work together in it. Runtime mode switching is not needed and was not added.

## Simulating key modes

gsgsim simulates the verified modes, so a game can be checked against each before it reaches hardware. Pick one from the right-click menu's **Input Mode** submenu, where a check mark shows the active mode, or pass `--key-mode N`.

| Mode | In gsgsim |
|---|---|
| 12 (default) | Keypad works; raw events report the spinner as an `ABS_Z` position wrapping 0–80 |
| 25 | Keypad silent; raw events report the spinner as `REL_X` detents |
| 18, 21 | Keypad works; spinner switched off |

`gsg_input` reports the mode's spinner form in `paddle_flags` (`GSG_PADDLE_POSITION` for `ABS_Z`), so recordings replay exactly.

## How the sweep was run

1. Build Input Lab from this branch: `tools/build-device.sh out examples/inputlab/inputlab.c`, copy `out/` to `/sdcard/bin/inputlab/` and start `run-inputlab.sh`.
2. Hold Select+Start five times to reach page 6, **Key Modes**.
3. Press L1. For each mode, follow the prompt: turn the spinner both ways, then press keypad 1, 5, \*, # and A. After about 35 seconds the start mode is restored.
4. Send `inputlab-report.txt` from `/sdcard/bin/inputlab/data/`. Its "Key mode sweep" table lists, per mode, spinner detents, keypad presses, other buttons and any new codes.

## Input Lab reads evdev directly

On the device, Input Lab now opens every `/dev/input/event*` node itself, read-only and never grabbed. It rebuilds button, keypad and spinner state from raw codes, so gsgrun's mapping cannot hide a control that sends an unexpected code. Unrecognised codes still appear on the Raw Events page with their device names.

The one exception is the built-in trackball. gsgrun grabs it, so its motion and buttons still come from gsgrun. On gsgsim, Input Lab uses the simulator's synthesized events as before.

[nblood]: https://github.com/EnsignRutherford/NBlood-AGSG/blob/HEAD/source/build/src/sdlayer.cpp
[whaven]: https://github.com/EnsignRutherford/Whaven2-AGSG/blob/HEAD/jfbuild/src/gsgstation.h
[ccf]: https://github.com/kefren68/AGSG_CCF_FE
[aa18]: https://forums.atariage.com/topic/388323-gamestation-go-working-analogue-games-and-setting-tweaks-for-custom-firmware/
[aa21]: https://forums.atariage.com/topic/390292-gemstone-warrior-for-atari-800-gsg-disk-error-message-when-starting-a-new-game/page/6/
[aa]: https://forums.atariage.com/topic/390257-configuring-the-atari-gamestation-gos-unique-controls-spinner-trackball-and-numpad/
