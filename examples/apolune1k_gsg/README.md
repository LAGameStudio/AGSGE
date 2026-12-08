# Apolune 1K GSG

![Apolune 1K GSG at echelon 18 in gsgsim](../../docs/img/apolune1k-gsg.png)

Single-player GameStation Go adaptation of Apolune 1K, a procedural evolutionary shoot-em-up. You start as a slow, fragile spore with one blaster. Kills feed your hull: at fixed milestones it climbs an echelon, of which there are a hundred, gaining turn rate, thrust, hull, energy, armour and a new gun, and every three echelons it becomes a new hull generation. Swarm genomes evolve alongside you, from two drifters at echelon 0 to forty mixed hulls at echelon 20.

Everything is generated in code: ships, aliens, locales, font, sound and music. Cart has no asset files.

## Build and run

Built with other examples:

```sh
cmake -S . -B build && cmake --build build
build/bin/gsgsim build/bin/apolune1k_gsg.so
```

For a device: `tools/build-device.sh out examples/apolune1k_gsg/apolune1k_gsg.c`. `apolune1k_gsg.c` includes every other source file, so cart builds as one translation unit.

## Controls

| Action | GameStation Go control |
|---|---|
| Turn | D-pad left/right, paddle, or trackball left/right |
| Thrust / brake | D-pad up / down (trackball forward also thrusts) |
| Jump | Double tap up (echelon 10), down (14), left or right (20) |
| Fire primary / secondary | Y (left face button) / X (top face button) |
| Shield (hold) | B or A (bottom or right face button) |
| Next primary / secondary gun | R1 / L1 |
| Pick primary gun 1 to 10 | Keypad 1 to 9, then 0 |
| Step secondary gun | Keypad `*` and `#` |
| Pause / end run | Start / Select while paused |

Face buttons follow position, not legend: primary fire sits where Apolune 1K put it on a modern pad, under the left thumb position.

On title screen, typing an echelon on keypad starts a practice run there. Practice runs are not ranked. Select opens leaderboard.

SmartGlow lights only controls a run uses: D-pad and face buttons light up in play, shoulders join once a second gun exists, keypad once a third does. Face buttons pulse when hull drops under 30%, and every light flares on each echelon.

## What changed from Apolune 1K

Removed, because this cart is single-player and offline:

- Friend drop-in: second-pad tethered astronaut and its Friends Leaderboard
- Astronaut Mode: canister crew with one astronaut per pad, and its O2 Crew Leaderboard
- VCS pad server client (`PadClient.gd`) and controller remapping screens
- Online Firebase leaderboard. Local top ten stays, saved as `apolune1k_gsg_board.txt` in cart's data folder.

Adapted:

- Playfield keeps original 480×270 design resolution, doubled to 960×540 and centred on 1024×600 screen.
- Controls map onto D-pad, paddle, trackball, keypad and shoulders as above. Rumble has no GameStation Go equivalent and is gone.
- Ported from GDScript to C under AGSGE's cart rules: all state in one host-owned block, so rewind, save states, hot reload and deterministic replay work.

## What this stage includes

- Full 100-rung ladder: milestones, stat curve, titles and score multiplier from `Echelons.gd`
- All 45 guns from `Weapons.gd`, with homing, pierce, charge, fuse, blast, beams, wedge, point defence, freeze, slow, push, pull, ricochet and damage-over-time
- 20 swarm genomes from `Enemy.gd` with their flight patterns, 14 fire patterns including telegraphed beams, splitters and brood carriers
- Seven player hull generations, nesting rebirth into a smaller hull, overshield and directional hit marks
- Drops: energy, nanites, shield charge, super nanite, ward, gold coins, low-energy relief fans and echelon vacuum
- 31 locales with their palettes and parallax layers, hyperspace jump between echelons
- Synthesised effects and a nine-stem music loop that adds stems as echelons climb, with a lead phrase per locale
- Attract mode behind title screen, results panel, initials entry and local top-ten board

## Not yet ported

Planned for later stages: locale hazards (asteroids, meteors, comets, eggs, lightning), star merchant, specials (lightning, Giant Homer, fatman, boarding spike), linker networks and mines, pirates, crates, K-mode, summit escalation and celebration, hull guns on larger generations, and per-locale instruments in music.
