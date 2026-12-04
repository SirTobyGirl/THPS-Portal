# THPS + Portals (experiment `portal`)

A Blue / Orange portal pair for the skater, ported from the parent project's portal proof of concept. **Experimental.**

- **F** (gamepad **R2**, or a tap on Android) fires an orb along the skater's heading. The first shot is Orange, the second Blue (the queue only flips on a placement). An orb sticks to
  a flat wall only (a floor, ceiling, vert ramp or too-small wall makes it fizzle) and cuts the wall open so the skater can leave through it.
  It resolves at once (hitscan) and a shot near a corner slides along the wall.
- Skate through a portal: the skater and the chase camera come out of the other one with **momentum, combo and special meter kept**
  (the exact transform M = T_B R180 T_A^-1). Portals show the other side live: offscreen half-resolution views, clipped behind the exit
  portal in the level shader's fragment stage (strict GLES 3.0, no `gl_ClipDistance`), one level of recursion.
- Run: `thps_viewer thps1.thpkg --level warehouse --skate --experiment portal` (it is also on by default with the other experiments).
- Headless / demo capture, no keyboard: `THPS_PORTAL_FIRE=90,110 thps_viewer thps1.thpkg --skate --ticks 420 --hold up,left --experiment portal --screenshot out.png`
  fires at logic ticks 90 and 110. (Warehouse, `up,left`, those ticks: Orange and Blue are placed and the skater crosses once at 41 u/t in and out.)

## Files

| File | What |
|---|---|
| `portal.h/.cpp` | the rules, pure logic in `thps::phys`: portals, orb, wall placement and flatness check, the transform, the swept crossing test, wall apertures |
| `portal_render.h/.cpp`, `portal_shaders.h` | GLES 3.0 views and quads (the shaders are embedded here, not in the core shader list) |
| `portal_experiment.cpp` | the hook: input, shot, crossing, carrying the chase camera through, overlay |
| `tests/portal_logic_headless.cpp` | 95 checks on a synthetic box room (transform, orb and queue, hitscan, nudge and forgiveness, flatness, the skater through a pair with momentum, level-link records) |
| `tests/portal_gl_headless.cpp` | the shaders compile and link in a real ES 3.0 context, strict GLES 3.0, targets complete, views render (SKIP line, exit 0, when no context) |

## Not included (and why)

- **Level-to-level doors** (the pre-mapped network of three doors per level, the portal menu, crossing into another level): they need a pool of
  loaded scenes and sessions that the main loop swaps between, which the sandbox's single-scene loop does not have. Their records
  (`Portal::slot`, `place_link`, `link_portal`) are still in `portal.h` and tested, unused by the experiment.

## Core changes this needed (both additive, one commit)

- `SkateSession::mutable_camera()`: the chase camera must be carried through the portal with the skater.
- `ExperimentHook::after_tick(const Context&)`: called after the skater stepped, so a crossing is applied before the frame is drawn (without it the
  skater would be drawn one frame past the portal plane).
