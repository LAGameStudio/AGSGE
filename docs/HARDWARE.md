# GameStation Go hardware: what is known

Atari and My Arcade publish no technical specifications for GameStation Go. Everything below comes from reviews, community firmware work and source code of community ports. Each fact carries a confidence level so nobody builds on a guess by accident.

**Confidence levels.** *Verified*: stated in source code or documentation that ran on real hardware. *Reported*: stated by a reviewer or community member without supporting code. *Inferred*: concluded by AGSGE from indirect evidence.

Research date: 8 December 2026.

## Platform

| Fact | Confidence | Source |
|---|---|---|
| Linux on ARMv7-A, hard-float ABI with NEON (`arm-linux-gnueabihf`) | Verified | [EnsignRutherford/jtekwar-agsg `platform/gamestation-go.md`][jtek], [NYC0DEV/Joystick_Go_Store][store] |
| Firmware userland matches Debian Stretch (glibc 2.24); binaries built against newer glibc fail to start | Verified | [jtek] build notes |
| Display controller is a Rockchip VOP, so SoC is Rockchip | Inferred | [jtek] `sdlayer.cpp` comments on VOP scaling |
| SoC is Rockchip RK3032 (dual Cortex-A7, Mali-400) | Reported, unconfirmed | [Tom's Hardware review][toms] speculates from GameStation Pro; [4096kb][rk3032] confirms RK3032 on a sibling My Arcade device |
| RAM up to 512 MB DDR3 | Reported, unconfirmed | [toms] |
| CPU clock 600 MHz to 1.0 GHz | Inferred, unconfirmed | Sibling RK3032 device's U-Boot sets the CPU PLL to 600 MHz [rk3032]; closest documented part, RK3036, runs dual Cortex-A7 up to 1.0 GHz with 16-bit DDR3-1066 ([Wikipedia][rkwiki]). gsgsim's Go Speed estimates span this range |
| Display refresh 60 Hz | Assumed, unmeasured | gsgrun requests vsync and paces to 60 Hz; `gsgrun --bench` reads the real rate |
| Kernel 4.4-series | Inferred | Sibling My Arcade RK3032 device boots Linux 4.4.194 [rk3032] |

## Display and audio

| Fact | Confidence | Source |
|---|---|---|
| 7-inch IPS panel | Reported | [toms], [Notebookcheck][nbc] |
| Panel mode 1024×600 | Verified | [jtek] `sdlayer.cpp` ("1024x600 panel"); [kefren68/AGSG_CCF_FE][fe] uses 1024×600 logical size |
| Ports scan out RGB565 through DRM page flips | Verified | [jtek] |
| HDMI output; HDMI appears as SDL display 1 and needs ALSA card 0 device 1 | Verified | [jtek] `run-nblood.sh` |
| Full-resolution software rendering at 1920×1080 is too slow; ports render at half and upscale | Verified | [jtek] |
| Stereo speakers, 3.5 mm headphone jack | Reported | [toms] |

## Controls

| Control | Linux source | Evdev code | Confidence |
|---|---|---|---|
| D-pad | `agpio-keys` | `KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT` | Verified [jtek] |
| A | `agpio-keys` | `BTN_EAST` (305) | Verified |
| B | `agpio-keys` | `BTN_NORTH` (307) | Verified |
| X | `agpio-keys` | `BTN_SOUTH` (304) | Verified |
| Y | `agpio-keys` | `BTN_WEST` (308) | Verified |
| L1 / R1 | `agpio-keys` | `BTN_C` (306) / `BTN_Z` (309) | Verified |
| L2 / R2 | `agpio-keys` | `BTN_TL2` (312) / `BTN_TR2` (313) | Verified |
| Select | `agpio-keys` | `BTN_MODE` (316) | Verified |
| Start | `agpio-keys` | `BTN_TR` (311) | Verified |
| Home | `agpio-keys` | `KEY_HOME` | Verified |
| Keypad 0–9 | `agpio-keys` | `KEY_KP0`–`KEY_KP9` | Verified on hardware in key modes 12, 18 and 21; silent in mode 25 ([INPUT-MODES.md](INPUT-MODES.md)) |
| Keypad \* / # | `agpio-keys` | `KEY_9` / `KEY_0` (quirk) | Verified on hardware, same modes as keypad 0–9 |
| Trackball | USB "XC Track Ball" (ff11:fe01), mouse-class | `REL_Z`, `REL_RX` | Verified [jtek] |
| Wireless trackball | LiteStar PC-GamePad receiver | `REL_Z`, `REL_RX` on the relative-motion interface | Verified [jtek] |
| Volume rocker | `zadc-keys` | `KEY_VOLUMEDOWN` (114) / `KEY_VOLUMEUP` (115) | Verified |
| Spinner (SDK paddle) | `agpio-keys` | Mode 12: `ABS_Z` position, steps of ±1, wrapping 80 ↔ 0 (kernel wrongly advertises 0–255). Mode 25: signed `REL_X` detents. Modes 18 and 21: silent. Endless, no stops | Verified on hardware |
| Coin / credit button | unknown | unknown | **Unconfirmed** |
| Thumb L / Thumb R | `agpio-keys` | `BTN_THUMBL` (317) / `BTN_THUMBR` (318) | **Unconfirmed**: in [jtek]'s button map as "left/right stick" with no named physical control |
| Trackball buttons | trackball device | `BTN_LEFT` (272), `BTN_RIGHT` (273), `BTN_MIDDLE` (274) | **Unconfirmed**: [jtek] handles them for menus; physical buttons unnamed |
| SmartGlow lights | `/sys/class/leds/key_ledN/brightness` | `key_led13` controls trackball light and power | Verified on hardware. Other indices can be identified with the LED probe. |

Notes that matter when writing input code:

- Firmware creates two `agpio-keys` instances with different key sets; read both.
- The firmware key mode (`/sys/devices/platform/usb_control/key_mode`) decides which codes the built-in controls send. Mode 12 sends spinner and keypad together; see [INPUT-MODES.md](INPUT-MODES.md).
- In game mode, firmware remaps volume keys onto other inputs, which produces phantom presses. Drop game input that arrives while a volume key is held, as [jtek] does.
- SDL button numbering differs between firmware SDL and SDL 2.28.5 bundled by ports, so do not hard-code SDL joystick indices. gsgrun reads evdev codes for this reason.
- A wireless gamepad pairs through a proprietary receiver as "LiteStar PC-GamePad" and emits no hotplug event [jtek].
- On the tested firmware, setting `key_led13` to zero disconnects the internal USB trackball. Nonzero brightness restores USB enumeration.

## Software and storage

| Fact | Confidence | Source |
|---|---|---|
| Built-in library runs on libretro cores via RetroArch | Verified for community firmware; Reported for stock | [Community firmware site][cfw] names RetroArch; Lon.TV calls it "an open-source emulator framework" [lon] |
| Core set on sibling My Arcade firmware: stella2014, prosystem, a5200, mame2003/2014/2016, genesis_plus_gx, fceumm, snes9x, mgba, mednafen_pce_fast, vice | Verified on sibling device, Inferred for GameStation Go | [rk3032] |
| microSD mounts at `/mnt/sdcard` (also `/sdcard`); ROM folders under `/sdcard/Games/<System>/` | Verified | [store], [fe], [jtek] |
| Native apps live under `/sdcard/bin/<app>/`, launched from `start_local_sd.sh` | Verified | [store], [fe] |
| Running native code requires community custom firmware (1.2 patcher, SD card package 2.x); stock firmware updates arrive over Wi-Fi | Verified | [cfw], [store] |
| Custom firmware 1.2 adds SSH access with personal keys | Reported | [cfw] |
| Vendor firmware images use Rockchip `Loader.bin` + `Firmware.img`, squashfs root, flashable with `rkdeveloptool` | Verified on sibling device | [rk3032] |

## What reviews add

Reviewers ran Genesis, SNES, Lynx and Neo Geo Pocket Color ROMs from microSD, while PlayStation, N64, PSP and Dreamcast failed or crawled [toms], [nbc], [lon].

## Gaps and how to close them

1. **Coin, thumb and trackball buttons**: run [Input Lab](INPUTLAB.md) and fill in [INPUTLAB-CHECKLIST.md](INPUTLAB-CHECKLIST.md); its raw event page names the device and code of anything gsgrun does not recognise. Launcher `--probe` output gives the same facts as text.
2. **SmartGlow mapping**: `gsgrun --probe` lights each `/sys/class/leds` entry in turn; note which control glows, fill in `tools/gsg-leds.txt`, then confirm on Input Lab's lights page.
3. **SoC, CPU clock, RAM and display refresh**: `gsgrun --bench` prints all four and the speed numbers gsgsim's Go Speed throttle needs ([GO-SPEED.md](GO-SPEED.md)). Until then the throttle uses estimates.
4. AtariAge forum threads on custom firmware likely hold more detail, but their bot protection blocked automated reading during research; read [main CFW thread][aa] by hand.

[jtek]: https://github.com/EnsignRutherford/JTEKWar-AGSG
[store]: https://github.com/NYC0DEV/Joystick_Go_Store
[fe]: https://github.com/kefren68/AGSG_CCF_FE
[toms]: https://www.tomshardware.com/video-games/handheld-gaming/atari-gamestation-go-review
[nbc]: https://www.notebookcheck.net/Atari-Gamestation-Go-Review-How-to-play-with-the-retro-gaming-handheld.1148236.0.html
[lon]: https://blog.lon.tv/2025/10/14/my-arcade-atari-gamestation-go-review/
[cfw]: https://sites.google.com/view/agsg-community-firmware/firmware
[rk3032]: https://4096kb.pages.dev/posts/myarcadedoom
[rkwiki]: https://en.wikipedia.org/wiki/List_of_Rockchip_products
[aa]: https://forums.atariage.com/topic/385593-atari-gamestation-go-custom-firmware-product-enhancement/
