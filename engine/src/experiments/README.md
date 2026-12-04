# Experiments

One folder per experiment: `engine/src/experiments/<name>/`. Put the code (`*.cpp`, `*.h`) and the tests (`tests/<something>_headless.cpp`) inside it.
CMake picks them up on the next configure: the `.cpp` files become the object library `exp_<name>` linked into `thps_viewer`, and each
`tests/*_headless.cpp` becomes the ctest `exp_<name>_<something>_headless`. An experiment derives from `ExperimentHook` and registers itself with
`THPS_REGISTER_EXPERIMENT(YourClass)`; see `experiment_hook.h` for the interface and a ten-line example. The core engine files stay untouched.

`thps_viewer --list-experiments` shows what is registered; `--experiment NAME` runs only the named ones.

Experiments in this base:
- `paint/`: THPS-Paint, a skeleton waiting for an implementation (read its `BRIEF.md`).
- `portal/`: THPS + Portals, working (Blue / Orange pair; see its `README.md`).
Each experiment folder carries a `BRIEF.md` (what to build) and a `HANDBACK.md` (what was done, for the next agent or for Claude).
