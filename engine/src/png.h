#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace thps {
// Writes an 8-bit RGBA image (top row first) as an uncompressed PNG. Returns false on I/O error.
bool write_png(const std::string& path, const std::vector<uint8_t>& rgba, int width, int height);
}  // namespace thps
