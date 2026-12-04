# Experiments

Put your experiment here as one `.cpp` file (see `experiment_hook.h` for the interface and a ten-line example). Every `*.cpp` in this
folder is compiled into `thps_viewer` automatically (re-run CMake after adding one) and registers itself with
`THPS_REGISTER_EXPERIMENT(YourClass)`. The core engine files stay untouched, so your fork can pull updates from the base without conflicts.

`thps_viewer --list-experiments` shows what is registered; `--experiment NAME` runs only the named ones.
