// Tier 2: C++/Rust FFI validation (struct layout, null handling, round-trip).
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "thpkg_core.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static_assert(sizeof(ThpkgHeader) == 32, "header size");
static_assert(offsetof(ThpkgHeader, toc_offset) == 8, "toc_offset offset");
static_assert(sizeof(ThpkgTocEntry) == 48, "toc entry size");
static_assert(offsetof(ThpkgTocEntry, asset_type) == 32, "asset_type offset");
static_assert(alignof(ThpkgHeader) <= 8, "alignment");

int main() {
  CHECK(thpkg_abi_version() == 1);

  ThpkgHeader h{};
  std::memcpy(h.magic, "THPK", 4);
  h.major = 1; h.game_id = 3; h.toc_count = 9; h.toc_offset = 0x123456789ULL;

  uint8_t buf[32];
  CHECK(thpkg_header_write(&h, buf, sizeof buf) == THPKG_OK);
  ThpkgHeader out{};
  CHECK(thpkg_header_parse(buf, sizeof buf, &out) == THPKG_OK);
  CHECK(out.toc_offset == 0x123456789ULL && out.toc_count == 9 && out.game_id == 3);

  CHECK(thpkg_header_write(nullptr, buf, sizeof buf) == THPKG_ERR_NULL);
  CHECK(thpkg_header_write(&h, nullptr, sizeof buf) == THPKG_ERR_NULL);
  CHECK(thpkg_header_write(&h, buf, 8) == THPKG_ERR_TOO_SHORT);
  CHECK(thpkg_header_parse(nullptr, 32, &out) == THPKG_ERR_NULL);
  CHECK(thpkg_header_parse(buf, 31, &out) == THPKG_ERR_TOO_SHORT);
  buf[9] ^= 0xFF;
  CHECK(thpkg_header_parse(buf, sizeof buf, &out) == THPKG_ERR_BAD_CRC);

  // TOC: one header + two entries + 8 payload bytes, built via the C struct (native LE host).
  {
    ThpkgHeader fh{};
    std::memcpy(fh.magic, "THPK", 4);
    fh.major = 1; fh.toc_offset = 32; fh.toc_count = 2;
    uint8_t file[32 + 96 + 8] = {};
    CHECK(thpkg_header_write(&fh, file, sizeof file) == THPKG_OK);
    ThpkgTocEntry e0{}, e1{};
    e0.id = 1; e0.offset = 128; e0.size = 4; e0.raw_size = 4;
    e1.id = 2; e1.offset = 132; e1.size = 4; e1.raw_size = 4;
    std::memcpy(file + 32, &e0, 48);
    std::memcpy(file + 80, &e1, 48);
    ThpkgHeader ph{};
    CHECK(thpkg_header_parse(file, sizeof file, &ph) == THPKG_OK);
    CHECK(thpkg_toc_validate(file, sizeof file, &ph) == THPKG_OK);
    ThpkgTocEntry got{};
    CHECK(thpkg_toc_entry_read(file, sizeof file, &ph, 1, &got) == THPKG_OK && got.id == 2);
    CHECK(thpkg_toc_entry_read(file, sizeof file, &ph, 2, &got) == THPKG_ERR_RANGE);
    CHECK(thpkg_toc_entry_read(nullptr, 0, &ph, 0, &got) == THPKG_ERR_NULL);
    CHECK(thpkg_toc_validate(file, 100, &ph) == THPKG_ERR_RANGE);
  }

  std::puts(fails ? "ffi_roundtrip FAILED" : "ffi_roundtrip OK");
  return fails ? 1 : 0;
}
