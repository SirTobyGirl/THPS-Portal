// First-run setup: builds the game package from the player's own THPS 1 disc image. On Android the disc is chosen with the system file picker and read
// in place through a file descriptor (no copy, no storage permission); with `disc_path` (a developer / test option) the build starts at once from a path.
#pragma once
#include <string>

#include "gl_context.h"

namespace thps {

// Shows the setup screen on `win` until `out_package` has been built. Returns false when the player closed the window or the screen cannot run.
bool run_first_run_setup(GlWindow& win, const std::string& out_package, const std::string& disc_path, std::string* err);

}  // namespace thps
