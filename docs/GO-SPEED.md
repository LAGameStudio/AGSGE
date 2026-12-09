# Go Speed: run carts as fast as a GameStation Go, no faster

A desktop runs cart code natively, roughly 20 times faster than a GameStation Go. Without a brake, a game that plays smoothly in gsgsim can stutter on the device. Go Speed is that brake, and it is on by default.

![Lumen under the worst-case profile: the inspector shows each frame's estimated Go time against the 16.7 ms budget, and the game drops to 30 fps as it would on hardware](img/gsgsim-go-speed.png)

## What it does

Each frame, gsgsim measures how much desktop CPU time the cart's `frame()` used and converts it into an estimated Go time:

```
go_time = desktop_time × bench_us ÷ desktop_bench + present_us
```

- **desktop_bench** is a fixed workload ([src/common/perfbench.h](../src/common/perfbench.h)) timed on your desktop when gsgsim starts. It resembles a cart frame: a full-screen RGB565 clear, alpha-blended sprites, branchy entity logic and float steering.
- **bench_us** is the time the same workload takes on a Go.
- **present_us** is what gsgrun spends handing each finished frame to the display: copying 1.2 MB into a texture and the GPU driver's own copy.

A Go shows a new frame only on a display refresh. When `go_time` exceeds one refresh (16.7 ms at 60 Hz), the frame waits for the next one, so gsgsim holds it on screen for the same number of refreshes. A cart that needs 20 ms per frame runs at 30 fps, its music starves, and its controls feel heavy, as they would on the device.

Game state is never touched. Input, rewind, save states and `.gsgrec` replays stay frame-exact; only wall-clock pacing changes. gsgsim measures thread CPU time rather than wall time, so another program stealing the CPU is not mistaken for a heavy frame.

## Reading the inspector

Press F1. Under the frame counter:

| Line | Meaning |
|---|---|
| `GO SPEED go estimate x19.5 60 fps` | Active profile, whether its numbers are measured or estimated, how many times faster this desktop is, and the frame rate a Go would show. |
| `est 10.1 avg 15.0 peak / 16.7 ms 0% late` | Estimated Go time per frame over the last half second, against the frame budget, and how many frames missed it. |
| Bar | Fill is the average, the white tick is the peak, the amber tick is 100% of budget. The bar turns red when the peak is over budget. |

When frames run late, the status line says so every few seconds: `too heavy for a Go: peak 31.1 ms per frame vs 16.7 ms budget, a Go shows 30 fps`.

## Choosing a profile

Right-click > **Go Speed**:

![Go Speed submenu](img/gsgsim-go-speed-menu.png)

| Profile | Use it for |
|---|---|
| GameStation Go | Everyday development. Default unless a measured profile exists. |
| Go, worst case | Headroom. A game that holds 60 fps here survives the estimate being optimistic. |
| GameStation Go (measured) | Appears after you run `gsgrun --bench` on a Go and paste its output. Becomes the default. |
| Off | Desktop speed, for fast iteration on logic that has nothing to do with performance. |

Command line: `--throttle go|worst|measured|off`, and `--perf FILE` for a specific `gsg-perf.txt`. gsgsim looks for `gsg-perf.txt` beside the cart first, then in the SDK's `tools/`, and falls back to built-in copies of the two estimates. Edits take effect within a second.

Headless runs print a summary for CI:

```
gsgsim --headless 300 --throttle worst --input 30:start --input 31-299:right+a lumen.so
gsgsim: Go speed [worst] Go, worst case (estimate) from tools/gsg-perf.txt, this desktop is x39.4 a Go
gsgsim: Go frame time est. avg 16.36 ms, peak 23.75 ms, budget 16.67 ms; 136 of 300 frames over budget
```

## How accurate is it

Both shipped profiles are **estimates**. Atari publishes no specifications, and no one has yet run `gsgrun --bench` on a GameStation Go. [tools/gsg-perf.txt](../tools/gsg-perf.txt) shows each number's derivation in full:

| Value | GameStation Go | Worst case | Basis |
|---|---|---|---|
| CPU | Cortex-A7, 1.0 GHz | Cortex-A7, 600 MHz | SoC reported as Rockchip RK3032, unconfirmed ([HARDWARE.md](HARDWARE.md)). The closest documented part, RK3036, runs up to 1.0 GHz; a sibling My Arcade RK3032 boots at 600 MHz. |
| bench_us | 8090 | 16170 | 6.47 million ARM instructions, counted under qemu, at 1.25 and 1.5 cycles per instruction |
| present_us | 2300 | 4000 | Two 1.2 MB frame copies at peak, then at 55% of peak, 16-bit DDR3-1066 bandwidth |
| refresh_hz, vsync | 60, on | 60, on | gsgrun requests vsync and paces to 60 Hz; panel refresh not measured |

Limits of the model, each a reason to measure on hardware:

- One ratio cannot capture every difference between a desktop core and a Cortex-A7. Memory-bound code, such as full-screen blits, loses more on the Go than arithmetic does, and integer division and unaligned access cost more there.
- Carts are single-threaded, so the Go's second core is not modelled. The desktop's audio thread does not slow the cart either.
- libretro cores are throttled by the same ratio. On a Go, firmware RetroArch runs its own builds of those cores, which may be tuned differently.

## Measure a real Go

On a Go with community firmware, over SSH:

```
cd /sdcard/bin/lumen
./gsgrun --bench
```

It prints the CPU model, clock, core count and RAM (which also settles the open SoC question in [HARDWARE.md](HARDWARE.md)), times perfbench 15 times, measures 180 frame uploads and presents, and reads the refresh rate off vsync. Paste its `[measured]` section at the end of `tools/gsg-perf.txt` and gsgsim uses it from then on. Please also open an issue with the full output so AGSGE can ship it as the default.

To compare a specific cart, run it on the Go with timing on:

```
GSG_PERF=1 ./run-lumen.sh        # or: ./gsgrun --perf lumen.so
```

Once a second it prints a line of this form (figures illustrative, not measured):

```
gsgrun perf: 60.0 fps, cart avg 7.10 ms peak 9.30 ms, upload avg 2.04 ms, 0 frame(s) over 16.7 ms
```

and set those numbers beside gsgsim's inspector for the same scene. If they differ by more than about 20%, the profile needs measuring, and the issue is worth filing.

Changing perfbench invalidates every measured `bench_us`. Whoever changes it must bump `GSG_PERFBENCH_VERSION`; profiles carrying an older version are skipped with a warning in the log.
