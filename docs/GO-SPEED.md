# Go Speed: run carts as fast as a GameStation Go, no faster

A desktop runs cart code natively, roughly 20 times faster than a GameStation Go, and uploads a frame to its GPU in a fraction of a millisecond where a Go needs about 34. Without a brake, a game that plays smoothly in gsgsim can crawl on the device. Go Speed is that brake, and it is on by default.

![Lumen under Go Speed: the inspector shows the simulation and screen rates a Go would reach, each tick's estimated cost against its 16.7 ms budget, and the 34 ms full-frame upload](img/gsgsim-go-speed.png)

## What it does

gsgsim replays gsgrun's main loop on a virtual device clock that runs at wall-clock speed:

1. Run every 60 Hz tick that is due. More than four due at once are dropped, which slows the game. Catch-up ticks carry `GSG_FRAME_NO_PRESENT`, as on the device.
2. Upload the picture to the GPU.
3. Present it on the next display refresh (vsync).

Each step costs what it would on a Go:

```
tick    = desktop CPU time × bench_us ÷ desktop_bench
present = upload_us × (shown pixels ÷ 1024×600) + present_us, then wait for the next refresh
```

- **desktop_bench** is a fixed workload ([src/common/perfbench.h](../src/common/perfbench.h)) timed on your desktop when gsgsim starts. It resembles a cart frame: a full-screen RGB565 clear, alpha-blended sprites, branchy entity logic and float steering.
- **bench_us** is the time the same workload takes on a Go.
- **upload_us** is the cost of uploading a full 1024×600 frame. A cart that calls `set_view` uploads only the pixels it shows.

The screen keeps showing the last presented picture until the next present, so you see the Go's frame rate, not the desktop's. When ticks are dropped, the game itself slows and its music starves, as it would on the device.

Game state is otherwise untouched: input, rewind, save states and `.gsgrec` replays stay frame-exact. gsgsim measures thread CPU time rather than wall time, so another program stealing the CPU is not mistaken for a heavy tick.

## Reading the inspector

Press F1. Under the frame counter:

| Line | Meaning |
|---|---|
| `GO SPEED go estimate x19.4` | Active profile, whether its numbers are measured or estimated, and how many times faster this desktop is. |
| `on a Go: sim 48 Hz screen 12 fps DROPPING` | Ticks per second (60 when the Go keeps up), pictures per second, and whether ticks are being dropped. Amber when the simulation falls below 57 Hz. |
| `tick 9.3 avg 13.7 peak / 16.7 ms upload 34.0` | Estimated Go time per tick against one tick's budget, and upload time per shown picture. |
| Bar | Fill is the average tick, the white tick is the peak, the amber tick is 100% of budget. Red when the peak is over budget. |

When the simulation falls behind, the status line says so every few seconds: `too heavy for a Go: simulation 48 Hz of 60, screen 12 fps (tick 9.3 ms, upload 34.0 ms)`.

Lumen draws full screen without `set_view`, so on the estimate its screen runs at about 12 to 15 fps and its simulation slips below 60 Hz. That is close to the 13 to 17 Hz a tester saw on hardware before gsgrun separated simulation from presentation (PR 11), and it shows why full-screen carts should call `set_view`.

## Choosing a profile

Right-click > **Go Speed**:

![Go Speed submenu](img/gsgsim-go-speed-menu.png)

| Profile | Use it for |
|---|---|
| GameStation Go | Everyday development. Default unless a measured profile exists. |
| Go, worst case | Headroom. A game that holds 60 Hz here survives the CPU estimate being optimistic. |
| GameStation Go (measured) | Appears after you run `gsgrun --bench` on a Go and paste its output. Becomes the default. |
| Off | Desktop speed, for fast iteration on logic that has nothing to do with performance. |

Command line: `--throttle go|worst|measured|off`, and `--perf FILE` for a specific `gsg-perf.txt`. gsgsim looks for `gsg-perf.txt` beside the cart first, then in the SDK's `tools/`, and falls back to built-in copies of the two profiles. Edits take effect within a second.

Headless runs replay the same loop on virtual time and print a summary for CI:

```
gsgsim --headless 600 --input 30:start --input 31-599:right+a lumen.so
gsgsim: Go speed [go] GameStation Go (estimate) from tools/gsg-perf.txt, this desktop is x19.4 a Go
gsgsim: on a Go: simulation 56.3 Hz (36 ticks dropped), screen 14.3 fps over 10.65 s
gsgsim: Go tick est. avg 7.43 ms, peak 15.65 ms of 16.67 ms; upload 34.00 ms per shown frame
```

## How accurate is it

| Value | GameStation Go | Worst case | Status |
|---|---|---|---|
| bench_us | 8090 | 16170 | **Estimate.** Cortex-A7 at 1.0 GHz and 600 MHz: 6.47 million ARM instructions, counted under qemu, at 1.25 and 1.5 cycles per instruction. |
| upload_us | 34000 | 34000 | **Measured** by a tester on a GameStation Go (full 1024×600 RGB565 upload, PR 11). |
| present_us | 0 | 0 | Unmeasured. |
| refresh_hz, vsync | 60, on | 60, on | Assumed. gsgrun requests vsync; panel refresh not measured. |

The CPU clock is unknown because the SoC is unconfirmed. Tom's Hardware reports Rockchip RK3032; the closest documented part, RK3036, runs up to 1.0 GHz, and a sibling My Arcade RK3032 boots at 600 MHz ([HARDWARE.md](HARDWARE.md)). [tools/gsg-perf.txt](../tools/gsg-perf.txt) shows every derivation.

Limits of the model, each a reason to measure on hardware:

- One ratio cannot capture every difference between a desktop core and a Cortex-A7. Memory-bound code, such as full-screen blits, loses more on the Go than arithmetic does.
- Carts are single-threaded, so the Go's second core is not modelled.
- libretro cores are throttled by the same ratio. On a Go, firmware RetroArch runs its own builds of those cores.

## Measure a real Go

On a Go with community firmware, over SSH:

```
cd /sdcard/bin/lumen
./run-lumen.sh --bench
```

It prints the CPU model, clock, core count and RAM (which also settles the open SoC question in [HARDWARE.md](HARDWARE.md)), times perfbench 15 times, times 180 full-frame uploads and presents, and reads the refresh rate off vsync. Paste its `[measured]` section at the end of `tools/gsg-perf.txt` and gsgsim uses it from then on. Please also open an issue with the full output so AGSGE can ship it as the default.

To compare a specific cart, run it with `GSG_STATS=stats.csv` ([DEVICE.md](DEVICE.md#measure-timing)) and set `sim_hz`, `present_hz`, `cart_ms_p50` and `upload_ms_p50` beside gsgsim's inspector for the same scene. If they differ by more than about 20%, the profile needs measuring, and the issue is worth filing.

Changing perfbench invalidates every measured `bench_us`. Whoever changes it must bump `GSG_PERFBENCH_VERSION`; profiles carrying an older version are skipped with a warning in the log.
