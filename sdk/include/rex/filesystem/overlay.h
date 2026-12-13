#pragma once

/*
 * lp3-nx (2026-12-12, t91 zh): a NAME.zhov is a small file that stands for a disc file with some of its bytes
 * changed (LP3's level packages with Chinese subtitles: a few blocks of a 1.4 GB set change, so the SD keeps only
 * those). The guest reads a file of `virtual size` made of segments, each taken from the disc's file, from the
 * .zhov itself, or zeros. Little-endian:
 *   "ZHOV" u32 version (1) u64 virtual_size u64 disc_size u32 segment_count u32 0
 *   segment_count x { u64 start u64 size u32 source (0 disc, 1 .zhov, 2 zeros) u32 0 u64 offset }
 * The segments are in order, back to back, from 0 to virtual_size; the bytes they point at follow anywhere after.
 */

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

#include <rex/filesystem.h>

namespace rex::filesystem {

inline constexpr std::string_view kOverlaySuffix = ".zhov";

// Whether a host file name ends in .zhov (any case).
bool HasOverlaySuffix(std::string_view name);

// The size of the file a .zhov stands for. False if it is not one.
bool ReadOverlaySize(const std::filesystem::path& path, uint64_t* out_size);

// A handle that reads the file `overlay` stands for, taking the unchanged bytes from `disc` (the disc's file, which
// must be disc_size bytes), or nullptr when `overlay` is not a valid .zhov or `disc` does not match (logged).
std::unique_ptr<FileHandle> OpenOverlay(std::unique_ptr<FileHandle> overlay, const std::filesystem::path& disc);

}  // namespace rex::filesystem
