// lp3-nx (2026-12-12, t91 zh): see rex/filesystem/overlay.h.

#include <rex/filesystem/overlay.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/string.h>

namespace rex::filesystem {
namespace {

constexpr size_t kHeaderSize = 32;
constexpr size_t kSegmentSize = 32;
constexpr uint32_t kMaxSegments = 1u << 20;

uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t Le64(const uint8_t* p) { return uint64_t(Le32(p)) | uint64_t(Le32(p + 4)) << 32; }

bool ReadExactly(FileHandle& f, uint64_t offset, void* buffer, size_t length) {
  size_t got = 0;
  return f.Read(size_t(offset), buffer, length, &got) && got == length;
}

struct Header {
  uint64_t size = 0;
  uint64_t disc_size = 0;
  uint32_t count = 0;
};

bool ParseHeader(const uint8_t* h, Header* out) {
  if (std::memcmp(h, "ZHOV", 4) != 0 || Le32(h + 4) != 1) return false;
  out->size = Le64(h + 8);
  out->disc_size = Le64(h + 16);
  out->count = Le32(h + 24);
  return out->count != 0 && out->count <= kMaxSegments;
}

void LogBad(const std::filesystem::path& path, const char* why) {
  REXFS_ERROR("[LP3 zh] {}: {}", rex::path_to_utf8(path), why);
}

struct Segment {
  uint64_t start;
  uint64_t size;
  uint32_t source;
  uint64_t offset;
};

class OverlayHandle final : public FileHandle {
 public:
  OverlayHandle(std::unique_ptr<FileHandle> overlay, std::unique_ptr<FileHandle> disc, uint64_t size,
                std::vector<Segment> segments)
      : FileHandle(overlay->path()),
        overlay_(std::move(overlay)),
        disc_(std::move(disc)),
        size_(size),
        segments_(std::move(segments)) {}

  bool Read(size_t file_offset, void* buffer, size_t buffer_length, size_t* out_bytes_read) override {
    *out_bytes_read = 0;
    if (file_offset >= size_) return true;
    size_t left = size_t(std::min<uint64_t>(buffer_length, size_ - file_offset));
    uint64_t pos = file_offset;
    uint8_t* out = static_cast<uint8_t*>(buffer);
    // The segment holding pos: the last one starting at or before it.
    auto it = std::upper_bound(segments_.begin(), segments_.end(), pos,
                               [](uint64_t p, const Segment& s) { return p < s.start; });
    --it;
    while (left) {
      const Segment& s = *it;
      const uint64_t in = pos - s.start;
      const size_t n = size_t(std::min<uint64_t>(left, s.size - in));
      bool ok = true;
      if (s.source == 2) {
        std::memset(out, 0, n);
      } else {
        ok = ReadExactly(s.source == 0 ? *disc_ : *overlay_, s.offset + in, out, n);
      }
      if (!ok) return false;
      out += n;
      pos += n;
      left -= n;
      *out_bytes_read += n;
      ++it;
    }
    return true;
  }
  bool Write(size_t, const void*, size_t, size_t* out_bytes_written) override {
    *out_bytes_written = 0;
    return false;
  }
  bool SetLength(size_t) override { return false; }
  void Flush() override {}

 private:
  std::unique_ptr<FileHandle> overlay_;
  std::unique_ptr<FileHandle> disc_;
  uint64_t size_;
  std::vector<Segment> segments_;
};

}  // namespace

bool HasOverlaySuffix(std::string_view name) {
  if (name.size() < kOverlaySuffix.size()) return false;
  const std::string_view tail = name.substr(name.size() - kOverlaySuffix.size());
  for (size_t i = 0; i < tail.size(); ++i) {
    char c = tail[i];
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    if (c != kOverlaySuffix[i]) return false;
  }
  return true;
}

bool ReadOverlaySize(const std::filesystem::path& path, uint64_t* out_size) {
  auto f = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
  if (!f) return false;
  uint8_t h[kHeaderSize];
  Header header;
  if (!ReadExactly(*f, 0, h, sizeof(h)) || !ParseHeader(h, &header)) return false;
  *out_size = header.size;
  return true;
}

std::unique_ptr<FileHandle> OpenOverlay(std::unique_ptr<FileHandle> overlay, const std::filesystem::path& disc) {
  if (!overlay) return nullptr;
  const std::filesystem::path path = overlay->path();
  FileInfo info;
  if (!GetInfo(path, &info)) {
    LogBad(path, "cannot be read");
    return nullptr;
  }
  uint8_t h[kHeaderSize];
  Header header;
  if (!ReadExactly(*overlay, 0, h, sizeof(h)) || !ParseHeader(h, &header)) {
    LogBad(path, "not a .zhov file (header)");
    return nullptr;
  }
  FileInfo disc_info;
  if (!GetInfo(disc, &disc_info) || disc_info.total_size != header.disc_size) {
    LogBad(path, "the disc's file is missing or not the size the .zhov was made for");
    return nullptr;
  }
  std::vector<uint8_t> table(size_t(header.count) * kSegmentSize);
  if (kHeaderSize + table.size() > info.total_size || !ReadExactly(*overlay, kHeaderSize, table.data(), table.size())) {
    LogBad(path, "its segment table is cut short");
    return nullptr;
  }
  std::vector<Segment> segments(header.count);
  uint64_t next = 0;
  for (uint32_t i = 0; i < header.count; ++i) {
    const uint8_t* p = table.data() + size_t(i) * kSegmentSize;
    Segment& s = segments[i];
    s = {Le64(p), Le64(p + 8), Le32(p + 16), Le64(p + 24)};
    const uint64_t limit = s.source == 0 ? header.disc_size : s.source == 1 ? info.total_size : UINT64_MAX;
    if (s.start != next || s.size == 0 || s.source > 2 || (s.source != 2 && (s.offset > limit || s.size > limit - s.offset))) {
      LogBad(path, "a segment is out of order or points outside its file");
      return nullptr;
    }
    next += s.size;
  }
  if (next != header.size) {
    LogBad(path, "its segments do not add up to its size");
    return nullptr;
  }
  auto disc_handle = FileHandle::OpenExisting(disc, FileAccess::kFileReadData);
  if (!disc_handle) {
    LogBad(path, "the disc's file could not be opened");
    return nullptr;
  }
  return std::make_unique<OverlayHandle>(std::move(overlay), std::move(disc_handle), header.size,
                                         std::move(segments));
}

}  // namespace rex::filesystem
