# Input Lab: controller diagnostic cart

Input Lab shows every GameStation Go control's live state and records evidence of faults while you press, roll and turn each one. It runs in gsgsim for development and under gsgrun on a device, where it reads hardware events directly.

![Input Lab overview page in gsgsim](img/inputlab-overview.png)

Use it to:

- confirm that each physical control reaches software with its expected code,
- find worn or faulty switches through chatter, bounce and stuck detection,
- check trackball and spinner in both directions,
- identify controls nobody has documented yet, such as Coin, from their raw codes,
- map SmartGlow lights to physical controls,
- produce a text report that a tester can send back.

## Run it

```sh
build/bin/gsgsim build/bin/inputlab.so                       # desktop
tools/build-device.sh out examples/inputlab/inputlab.c       # device build
```

On a device running community firmware, copy `out/` to `/sdcard/bin/inputlab/` and start `run-inputlab.sh`. Hold Home for one second to exit.

## Navigate

Every button is under test, so Input Lab uses chords that nobody presses by accident:

| Chord | Effect |
|---|---|
| Hold Select + Start for ⅔ second | Next page |
| Hold \* + # for 1½ seconds | Reset all statistics |
| Hold Home for 1 second | Exit (gsgrun only) |

A bar along the bottom edge fills while a chord is held. Presses that make up a chord still count toward the test.

## Pages

| Page | Shows |
|---|---|
| 1 Overview | Schematic of every control, live trackball and spinner readouts, a checklist of all inputs and an alert list |
| 2 Raw events | Last 40 hardware events with timing, device, evdev type, code and value, plus a table of every code the host did not recognise |
| 3 Statistics | One row per control: evdev code, presses, longest and shortest hold, chatter, bounce, near-volume presses and state |
| 4 Lights | SmartGlow test: chase through each light, all on, or one light held (keypad 1–8, 9 for all, 0 for chase) |
| 5 Report | Verdict and findings; entering this page saves `inputlab-report.txt` to cart data folder |
| 6 Key modes | Device only. Current firmware key mode; L1 sweeps modes 12, 18, 21 and 25 and records spinner, keypad, button and unknown codes for each; Left/Right and A try one mode, which reverts after 20 s unless A is pressed again; B restores the start mode |

Input Lab also saves its report when it exits, provided it ran for more than a second.

On GameStation Go, Input Lab reads every `/dev/input/event*` node itself and rebuilds control state from raw codes, so the header reads `raw events: direct evdev`. Trackball motion and buttons still come from gsgrun, which grabs that device. See [INPUT-MODES.md](INPUT-MODES.md).

### Colors

| Look | Meaning |
|---|---|
| Cyan fill | Held now |
| Green outline | Pressed and released at least once |
| Grey outline | Not exercised yet |
| Violet outline and `?` | Control not confirmed on hardware; it may not exist on a given unit |
| Red outline and `!` | Fault recorded |

## What each measurement means

| Measurement | Rule | Typical cause |
|---|---|---|
| **Chatter** | A press lasting 2 frames or less, released, then pressed again within 2 frames | Dirty or worn switch that makes and breaks contact |
| **Bounce** | Two raw transitions of one switch less than 15 ms apart, timed from hardware event timestamps | Switch bounce too fast for 60 Hz frames to show. Needs a host with raw events, so it reads zero in gsgsim. |
| **Stuck** | Held for 10 seconds without release | Jammed key, debris, or a short |
| **Held at start** | Already down when Input Lab started | Strong sign of a stuck switch, unless a finger was on it |
| **Near-volume press** | A game control pressed while a volume key is down, or within 15 frames after | Firmware remaps volume keys onto game inputs in game mode ([HARDWARE.md](HARDWARE.md)). A press counted here may be a phantom rather than a fault. |
| **Trackball directions** | At least 40 counts in each of left, right, up and down | A direction that never fills points at a dead sensor axis |
| **Spinner detents** | At least 8 detents each way | One direction missing points at a failed encoder channel |
| **Multi-detent events** | One event reporting more than one detent | Fast spinning; harmless alone |
| **Direction blips** | Within one fast run, a single detent reported backwards (`+ − +`) | Dirty or misaligned encoder |
| **Unrecognised codes** | Events from devices or codes gsgrun does not map | Undocumented controls such as Coin; also stray devices |

Faults that set verdict to **FAULTS FOUND**: chatter, bounce, stuck, held at start and direction blips. Near-volume presses appear as warnings. Verdict reads **INCOMPLETE** until all confirmed inputs are exercised, then **PASS**.

## Which inputs count

Confirmed inputs (31): D-pad, A, B, X, Y, L1, R1, L2, R2, Select, Start, Home, keypad 0–9, \*, #, both volume keys, trackball and spinner.

Pending verification (6): Coin, Thumb L and Thumb R (`BTN_THUMBL`/`BTN_THUMBR`, listed in a community port's button walk without a named physical control), and trackball buttons left, right and middle (`BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE` on trackball device, handled by community port code). These count separately, so a unit without them can still pass.

A trackball left click reaches games as A as well as Ball L. Input Lab credits only Ball L for it, so a working trackball button cannot hide a dead A button.

## What hosts provide

Input Lab uses two additions to the cart interface, both in space that was reserved, so older carts and hosts keep working (see [SDK.md](SDK.md#diagnostic-inputs)):

- `gsg_input.aux_held` and its edges carry Thumb L/R, volume keys and trackball buttons.
- `host->raw_events()` returns each frame's untranslated evdev events.

On gsgsim, raw events are synthesized from simulated input and flagged as such; they show codes gsgrun expects, not codes a device sends. Only a run under gsgrun on hardware verifies codes.

## Verifying on hardware

[INPUTLAB-CHECKLIST.md](INPUTLAB-CHECKLIST.md) is a step-by-step form for a device owner. It confirms each control and light, records unconfirmed ones and asks for the saved report file.
