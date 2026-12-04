# THPS-Paint: brief for the implementing agent (Google Antigravity / `agy`)

Read `/AGENTS.md` first: its rules are not negotiable. Fill in `HANDBACK.md` in this folder when you stop, even if you are not done.

## What THPS-Paint is

As the skater skates, he lays paint: a coloured ribbon on the ground (and on rails and ramps) that stays in the level, so a run draws a picture.
It is a toy on top of the sandbox, not a game mode. The skeleton you are starting from already:

- registers the `paint` experiment (`paint.cpp`, `THPS_REGISTER_EXPERIMENT`);
- lays a dab every 24 world units along the skater's path on every 30 Hz tick (`paint_trail.h`, `PaintTrail`: bounded, deterministic, colour cycles
  every 24 dabs through an eight-colour palette, a respawn lifts the brush so no ribbon crosses the level);
- draws the strokes as thin prisms through `FxLine` and `Renderer::set_fx`, merged with the particles the main loop already set (no core change:
  `render_overlay` runs after the main loop set the particles and before the frame is drawn);
- shows `PAINT: N dabs` in the top-right text panel;
- has `tests/paint_trail_headless.cpp` (trail logic and registration).

Run it: build, then `thps_viewer <your thps1.thpkg> --skate` (a pink / multi-colour ribbon trails the skater). `--list-experiments` lists it,
`--experiment paint` runs only it.

## What is left (in this order; stop after any step that passes the gate)

1. **Controls.** A key to toggle painting and a key to clear the paint. Hooks get no key events: read `SDL_GetKeyboardState(nullptr)` inside the
   experiment (edge-detect it yourself; SDL is already linked). Suggested: `P` toggle, `O` clear, and pad Select (`SDL_GAMEPAD_BUTTON_BACK` is
   already the camera, so use a different button or skip the pad). Show `PAINT ON/OFF` in the overlay. Keep the toggle out of the deterministic
   state (`PaintTrail::add(..., painting)` already takes the flag).
2. **Look.** A ribbon of one-pixel prisms is a start. Make it read as paint: width that follows speed, a brighter edge, a colour picker (keys `[` and `]`
   step the palette; keep `kPalette` the only place colours live). Stay inside `FxLine` (flat colour prisms); a real decal needs a core change, see 5.
3. **Surfaces.** Paint only while the skater is on a surface (`c.session->skater().s.state`: ground, rail, wallride; not in the air), and lift the ribbon
   to follow ramps (it uses the skater's own Y, so it already follows them).
4. **Budget.** The trail is capped (4096 dabs). Measure the frame cost of the merged `FxLine` list at the cap with `--frames 600`; keep a
   comfortable margin (target under 1 ms on a mid laptop GPU) by merging collinear dabs or lowering the cap. Do not allocate per frame in a loop that can
   grow without bound (a runaway log once filled the disk: guard every loop and cap every repeated message).
5. **Decals (only if 2 is not enough).** True ground decals need a renderer API the core does not have. Do **not** edit `renderer.cpp` for this on your own:
   write the proposal (the function, where it is drawn, why `FxLine` is not enough, a measured cost) in `HANDBACK.md` under "Core change requests" and
   stop there for that item. Claude decides whether the base grows it.

## Done means

- `./scripts/verify_slice.sh` ends with `=== slice verified ===` (add your tests to `tests/*_headless.cpp` in this folder; they become ctests by themselves).
- Every new shader (there should be none for steps 1 to 4) is GLES 3.0 clean.
- Nothing outside `engine/src/experiments/paint/` changed, or each such change is listed with its reason in `HANDBACK.md`.
- A real run with your own package looks right: `thps_viewer thps1.thpkg --skate`, and a headless
  `thps_viewer thps1.thpkg --skate --ticks 200 --hold up --screenshot out.png` shows the ribbon. Never commit the screenshot or the package.
