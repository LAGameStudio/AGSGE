# Input Lab hardware verification checklist

This form is for a GameStation Go owner who runs Input Lab on a real unit. Your answers decide whether Input Lab, gsgrun and [HARDWARE.md](HARDWARE.md) describe the device accurately. Fill in each table, then send back this file together with `inputlab-report.txt` and probe output.

Mark each row **Y** (works as described), **N** (differs: say how in Notes) or **–** (control does not exist on your unit). An honest N or – is as useful as a Y.

## 1. About your unit

| Item | Answer |
|---|---|
| Model and colour | |
| Firmware and community firmware version | |
| Frontend used to launch carts | |
| Input Lab commit or release | |
| Date | |

## 2. Prepare

1. Build: `tools/build-device.sh out examples/inputlab/inputlab.c`
2. Copy `out/` to `/sdcard/bin/inputlab/`.
3. Over SSH, save probe output: `/sdcard/bin/inputlab/run-inputlab.sh --probe 30 > /sdcard/probe.txt 2>&1`. While it runs, press every control once, turn spinner both ways, roll trackball and press anything that might be Coin.
4. Start Input Lab with `run-inputlab.sh`, keeping hands off all controls until page 1 appears.

**Check:** header reads `raw events: direct evdev`, and Alerts reads `none`. A control listed as *held at start* now is stuck. Record it in section 7.

| Check | Y / N | Notes |
|---|---|---|
| Header shows `raw events: direct evdev` | | |
| No alerts at start | | |

## 3. Buttons and keys

Press each control once, firmly and slowly. On page 1 its tile must turn cyan while held and keep a green outline after release. On page 2 its newest line must show the expected code.

| Control | Expected code | Tile lights (Y/N) | Code matches (Y/N) | Notes |
|---|---|---|---|---|
| D-pad up | `KEY_UP` | | | |
| D-pad down | `KEY_DOWN` | | | |
| D-pad left | `KEY_LEFT` | | | |
| D-pad right | `KEY_RIGHT` | | | |
| A | `BTN_EAST` | | | |
| B | `BTN_NORTH` | | | |
| X | `BTN_SOUTH` | | | |
| Y | `BTN_WEST` | | | |
| L1 | `BTN_C` | | | |
| R1 | `BTN_Z` | | | |
| L2 | `BTN_TL2` | | | |
| R2 | `BTN_TR2` | | | |
| Select | `BTN_MODE` | | | |
| Start | `BTN_TR` | | | |
| Home (tap only) | `KEY_HOME` | | | |
| Keypad 0–9 | `KEY_KP0`–`KEY_KP9` | | | |
| Keypad \* | `KEY_9` | | | |
| Keypad # | `KEY_0` | | | |
| Volume down | `KEY_VOLUMEDOWN` | | | |
| Volume up | `KEY_VOLUMEUP` | | | |

If a D-pad direction arrives as `BTN_DPAD_*` or `ABS_HAT0X`/`ABS_HAT0Y` instead, write that down: gsgrun accepts all three, but defaults should match your unit.

## 4. Trackball and spinner

| Check | Expected | Y / N | Notes |
|---|---|---|---|
| Roll trackball left, right, up, down | Dot follows the ball; all four direction ticks turn green | | |
| Raw events while rolling | `REL_Z` (horizontal) and `REL_RX` (vertical) on device `XC Track Ball` | | |
| Roll fast, then slowly | Distance keeps rising; no direction jumps opposite way | | |
| Turn spinner clockwise 10 detents | `cw` count rises by about 10; raw shows `REL_X +1` on `agpio-keys` | | |
| Turn spinner counter-clockwise 10 detents | `ccw` count rises by about 10; raw shows `REL_X -1` | | |
| Spin quickly both ways | `blips` stays 0 | | |
| Spinner light (trackball ring) stays on | Trackball keeps working throughout | | |

Record exact counts if they differ from detents you felt: _______________________

| Check | Expected | Y / N | Notes |
|---|---|---|---|
| Turn spinner clockwise 100 detents or more without stopping | `cw` keeps rising; dial keeps turning (no end stop) | | |

## 4b. Firmware key modes

Go to page 6 (Key modes) and note the mode shown: ______. Press L1 and follow each prompt: turn the spinner both ways, then press keypad 1, 5, \*, # and A. The sweep takes about 35 seconds and restores the start mode. Copy the table, or send the report, which includes it.

| Mode | Applied | Spinner | Keypad | \* # | Buttons | Other codes |
|---|---|---|---|---|---|---|
| 12 | | | | | | |
| 18 | | | | | | |
| 21 | | | | | | |
| 25 | | | | | | |

## 5. Controls pending verification

These may not exist. Report what you see either way.

| Control | What to try | Result: tile lights / raw code / nothing | Notes |
|---|---|---|---|
| Coin | Press any button not listed in section 3 | | |
| Thumb L (`BTN_THUMBL`) | As above; also press sticks in, if any | | |
| Thumb R (`BTN_THUMBR`) | As above | | |
| Trackball button left (`BTN_LEFT`) | Press any button near trackball, or press ball itself | | |
| Trackball button right (`BTN_RIGHT`) | As above | | |
| Trackball button middle (`BTN_MIDDLE`) | As above | | |
| Anything in UNRECOGNISED CODES (page 2) | Copy each line exactly | | |

## 6. SmartGlow lights

Shipped `gsg-leds.txt` maps only the trackball ring (`key_led13`, which also powers the trackball), because no other LED is known yet. Before copying a filled-in file to the card, open it in gsgsim with `--leds FILE` and press L: the skin then lights exactly what the Go will. Mapping takes two passes.

**Pass A, from probe output.** Probe lights each `key_ledN` for 0.7 seconds while printing its name. For each name, write which physical control glowed.

| `key_ledN` | What glowed |
|---|---|
| | |
| | |
| | |
| | |
| | |
| | |
| | |
| | |

**Pass B, in Input Lab.** Add one line per light to `/sdcard/bin/inputlab/gsg-leds.txt`, such as `keypad key_led11`, using names `dpad abxy shoulders keypad trackball paddle start_select coin`. Restart Input Lab, go to page 4 and press keypad 1 through 8, then 9 for all on and 0 for chase.

| Light id (key) | Intended group | Glows correctly (Y/N) | Notes |
|---|---|---|---|
| 0 (1) | D-pad | | |
| 1 (2) | A B X Y | | |
| 2 (3) | Shoulders | | |
| 3 (4) | Keypad | | |
| 4 (5) | Trackball | | Never fully dark: gsgrun keeps it on to power the trackball |
| 5 (6) | Spinner | | |
| 6 (7) | Start/Select | | |
| 7 (8) | Coin | | |

Please include your finished `gsg-leds.txt` when sending results.

## 7. Fault hunt (optional)

Leave this for units suspected of a fault, or when a reading above looked wrong.

1. Tap each suspect button rapidly 20 times, then hold it for 3 seconds.
2. Page 3 shows chatter, bounce and hold times for every control.
3. Press a volume key, then immediately press A: `near-vol` should rise for A. That count reflects a firmware quirk, not a faulty A.

| Control | Chatter | Bounce | Stuck | Notes |
|---|---|---|---|---|
| | | | | |
| | | | | |

## 8. Accuracy sign-off

| Question | Answer |
|---|---|
| Did every control you own appear on screen? | |
| Did any control appear under a wrong name? | |
| Did Input Lab report a fault you could not feel or reproduce? | |
| Did a control fail without Input Lab noticing? | |
| Overall, is Input Lab 100% accurate for your unit? If not, what is wrong? | |

## 9. Send back

- this file, filled in
- `/sdcard/bin/inputlab/data/inputlab-report.txt` (saved when you open page 5 and on exit)
- `/sdcard/probe.txt`
- your `gsg-leds.txt`, if you filled it in
- optionally, phone photos of pages 1 and 4
