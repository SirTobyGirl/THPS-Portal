# THPS-Paint: hand-back to Claude

Fill this in when you stop, whether you finished or not, and keep it short and factual. Claude reads this before reviewing the diff, so write
what is true now, not what you intended. Leave a section as `none` rather than deleting it.

**Agent / date / base commit:** (who worked, when, `git rev-parse --short HEAD` of the base they started from)

## State

- [ ] Done: all steps of BRIEF.md that were asked for
- [ ] Partly done: steps finished (numbers from BRIEF.md): ...
- [ ] Blocked: why ...

## What changed

One line per file: path, what it does now. Include added tests.

## Verification (paste real output, do not paraphrase)

- `./scripts/verify_slice.sh` last lines (must show `=== slice verified ===`):
- Tests added and what each proves:
- Real-package run (own disc, never committed): what you saw, the command, the skater line printed (`skater after N ticks: ...`):
- Frame cost measurement (step 4), numbers and method:

## Core files touched (outside `engine/src/experiments/paint/`)

Path, the change, why no experiment-only route existed. `none` is the expected answer.

## Core change requests

Things the experiment needs from the core that you did **not** do. For each: the API you propose, where it would be called from, why `FxLine` / the
existing hooks are not enough, the measured cost or limitation. Claude decides.

## Shaders

New or changed shaders and how each was checked as strict GLES 3.0 (no `gl_ClipDistance`, dual-source blending or `GL_BGRA`). `none` if no shader was touched.

## Decisions and guesses

Choices you made that Claude may want to reverse (colours, spacing, keys, caps), and anything you inferred rather than checked.

## Open problems / next steps

What you saw but did not fix; what you would do next, in order.

## How to resume

The exact commands to build, run and test from a clean checkout, and anything that is not obvious (environment variables, a package you need).
