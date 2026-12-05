# THPS-Portal

Skate through portals in the PlayStation Tony Hawk's Pro Skater engine: press **F** to shoot an Orange and then a Blue portal onto flat walls, and
skate through one to come out of the other with your speed, combo and special meter intact. The portals show the other side live.
This is a fork of [thps-sandbox-base](https://github.com/SirTobyGirl/thps-sandbox-base) (the clean-room engine slice and the experiment hook) with the
portal experiment as its main feature. It runs from **your own disc**: no game data is included.

> **Everything here is experimental.** It is unfinished software, provided as is, with no warranty. It may crash or behave unexpectedly,
> and the authors are not responsible for any damage or data loss from building or using it. It is not affiliated with the games'
> publishers.

**No game data is included, and none must ever be committed.** The repository contains only code. Levels, models, sounds and the physics
tables are read from a package you build yourself from a disc image you own. `.gitignore` already excludes `roms/`, `bios/`, `refs/`,
`*.thpkg` and build output. Comments that mention `ADR-n` refer to the decision log of the larger project this was cut from.

## What is in it

| Part | What |
|---|---|
| `rust/thpkg-core` | the `.thpkg` container format |
| `rust/thps-extract` | disc reader, format decoders and the `thps-extract` command line (pack a disc into a `.thpkg`) |
| `rust/thps-launcher` | quick UI: pick your disc image, Build, Play (egui; builds on demand, see below) |
| `rust/thps-ffi` | the C ABI the engine uses (`engine/include/thps_ffi.h` is generated from it) |
| `engine/` | C++20 engine: SDL3 + GLES 3.0 renderer, skater physics, camera, collision, sound, HUD, direct-boot viewer |
| `engine/src/experiments/portal/` | the portal experiment (the point of this fork); the folder is also the example of how to write an experiment |

Left out on purpose: the multi-mode menu, career / story / Spider-Man campaign code, the full builder GUI and the PS2 porter.

## Build

Needs Rust (stable), CMake 3.22+, a C++20 compiler, SDL3 and GLES 3.0 headers (Ninja optional).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # fetches Corrosion; if it cannot find rustc, add -DRust_COMPILER=$(rustup which rustc) -DRust_CARGO=$(rustup which cargo)
cmake --build build
```

This gives `build/engine/thps_viewer` and `build/thps-extract`.

## Quick UI: select a disc, Build, Play

```bash
cargo run -p thps-launcher --release      # first run compiles egui, a few minutes
```

Pick your own disc image (or drop it on the window), press **Build** (writes `thps1.thpkg` etc. to `~/.local/share/thps-sandbox/`), then **Play**
(choose the package and level; "Extra options" takes viewer flags such as `--experiment portal`). The launcher finds `build/engine/thps_viewer`
on its own, so build the engine first. It needs a desktop session; on a machine without one use the command line below.

## Pack your disc and run (command line)

```bash
build/thps-extract pack "Tony Hawk's Pro Skater.bin" -o thps1.thpkg        # your own disc image (.bin/.img/.cue)
build/engine/thps_viewer thps1.thpkg --list-levels
build/engine/thps_viewer thps1.thpkg --level warehouse --skate
```

Keyboard: arrows / WASD steer, Space or Enter ollie, Z grind, X flip, C grab, Q / E spin, R respawn, Tab camera, H hides the help, Esc quits.
A gamepad adds to the keyboard. Other games' levels need the skater tables of THPS 1: `--tables thps1.thpkg`.

Headless (for tests and screenshots): `thps_viewer thps1.thpkg --skate --ticks 150 --hold up,jump --screenshot out.png`
(`--hold` tokens: `up down left right jump flip grab grind special`; `--wav out.wav` renders the sound of the run, `--dump-frames DIR` every tick's frame).

## THPS-Portal

- **F** fires an orb along the skater's heading: Orange first, then Blue (the queue flips on a placement). An orb sticks to a flat wall only (a floor,
  ceiling, vert ramp or too-small wall makes it fizzle) and cuts the wall open.
- Skate through one portal and out of the other: the skater and the chase camera keep their momentum, combo and special meter.
- Run: `build/engine/thps_viewer thps1.thpkg --skate` opens the **start menu** (Play, How to play, Quit; Play lists the levels with the names from your disc). `--level warehouse` goes straight into a level. **Esc** (gamepad **Start**) opens the pause menu in game: Resume, Restart, **Change Level**, How to play, Main Menu, Quit. The portal experiment is on by default; `--experiment portal` runs only it.
- **Android** (test build): an APK for arm64 phones and handhelds; on first start it builds the game from your own THPS 1 disc image (a file picker, no copying), then play with a gamepad (R2 fires). See `android/README.md`.
- No keyboard (screenshots, demo captures): `THPS_PORTAL_FIRE=90,110 thps_viewer thps1.thpkg --skate --ticks 420 --hold up,left --screenshot out.png`
  fires at logic ticks 90 and 110.
- Not included: level-to-level doors (they need a pool of loaded scenes the single-level loop does not have) and gamepad fire.
- Details, files and tests: `engine/src/experiments/portal/README.md`. More experiments can live beside it; see `engine/src/experiments/experiment_hook.h`
  (`init`, `fixed_tick`, `after_tick`, `render_overlay`, `shutdown`) and `AGENTS.md`.

## Verify

```bash
./scripts/verify_slice.sh      # Rust tests + clippy, FFI round trip, headless skater / HUD / sound / hook tests, GLES 3.0 shader lint
```

Needs no game data. With your own package, `THPS_TEST_PKG=thps1.thpkg ./scripts/verify_slice.sh` also runs the real-Warehouse physics tests.

## Clean-room rule

The physics and formats here were written from format specifications and checked against recorded behaviour, never from another
project's source. Keep it that way: do not paste in code from decompilations or from other recompilation projects.

## License

[PolyForm Noncommercial License 1.0.0](LICENSE): you may use, change and share this code for **any non-commercial purpose** (personal use,
hobby projects, research, education, and so on). Commercial use is not allowed. Keep the `LICENSE` file and its `Required Notice:` line with any copy
you share. This is a source-available license, not an OSI "open source" one.

The license covers only the code in this repository. It gives you no rights to Tony Hawk's games or anything in them: you supply your own disc, and the
game data stays yours and the publishers'. Third-party dependencies (SDL3, egui, Corrosion and the Rust crates) keep their own licenses.
