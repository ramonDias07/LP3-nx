// lp3-nx (2026-11-27, shader_pak): every game shader on demand from a package on the SD card, shaders_all.pak beside
// the NRO (tools/lp3_shader_pak.py, docs/diag/shader-pak.md). The NRO's own table and GLSL stay the fast path; a shader
// they lack is looked up in the package's index (in memory, 24 bytes a shader), and its record (the table numbers, its
// vertex inputs and literals, its GLSL as one zstd frame) is read from the card with one read the first time
// FindShaderEntry asks for it (the guest thread creating the shader, or a prebuild worker), then kept: the entry for good,
// the compressed GLSL pinned until its first unpack (lp3_renut_shader_pak_pinned_kb), then within
// lp3_renut_shader_pak_cache_kb. The render thread only unpacks that frame (CreateGameShader, plume's GLSL loader); it
// reads the card only for a frame dropped from the budget (or never pinned, the pinned budget full): one small read and
// one unpack.
//
// Format (little endian; tools/lp3_shader_pak.py writes and verifies it):
//   part 0 (shaders_all.pak): PakHeader (96 bytes), the zstd dictionary at dictOffset, the index at indexOffset (count x
//     PakIndexEntry, sorted by hash, unique), then records from dataOffset;
//   part k >= 1 (shaders_all.pak<k>, when part 0 would pass 4 GiB: FAT32): PakPartHeader (32 bytes), then records;
//   record (8-byte aligned in its part, 'size' bytes): PakRecordHead (136 bytes), vertexInputCount x ShaderVertexInput
//     (8 bytes), literalCount x ShaderLiteral (20 bytes), then the GLSL: one zstd frame made with the dictionary.
#include "renut_engine/gpu/banjo_renut_deko3d.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <zstd.h>

#include "renut_engine/gpu/banjo_renut_tuning.h"  // NextToExecutable
#include "renut_engine/gpu/shaders/shader_cache.h"

REXCVAR_DEFINE_BOOL(lp3_renut_shader_pak, true, "Banjo/Renut",
                    "lp3-nx: game shaders the NRO lacks are read on demand from the shader package beside it "
                    "(lp3_renut_shader_pak_path, made by tools/lp3_shader_pak.py), so every shader of the game draws "
                    "instead of being dropped. Used only when the file is there. Off: the NRO's shaders only, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(lp3_renut_shader_pak_path, "shaders_all.pak", "Banjo/Renut",
                      "lp3-nx: the shader package (part 0; parts 1.. are the same name followed by 1, 2, ...). A relative "
                      "path is beside the NRO")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(lp3_renut_shader_pak_cache_kb, 8192, "Banjo/Renut",
                     "lp3-nx: KB of the package shaders' compressed GLSL kept in memory after they are read (about 4 KB "
                     "a shader), so making their variants unpacks it without reading the card; the oldest go first. "
                     "0: none kept (every unpack reads the card)")
    .range(0, 262144)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// lp3-nx (2026-11-27, shader_pak review 1): the frames found at a shader's creation are kept apart from the budget above
// until their first unpack (the render thread's first draw), so a level that creates thousands of new shaders before
// drawing them does not make those first draws read the card.
REXCVAR_DEFINE_INT32(lp3_renut_shader_pak_pinned_kb, 16384, "Banjo/Renut",
                     "lp3-nx: KB of compressed GLSL of package shaders created but not drawn yet, kept apart from "
                     "lp3_renut_shader_pak_cache_kb and never dropped before their first unpack (about 4 KB a shader: "
                     "16384 holds about 4,500). Past it, a new shader's frame goes into that budget like any other. "
                     "0: none pinned")
    .range(0, 262144)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(lp3_renut_shader_pak_max_loaded, 16384, "Banjo/Renut",
                     "lp3-nx: how many package shaders one run can load (about 200 bytes each, plus room reserved at "
                     "start for their vertex inputs and literals: twice the package's average per shader). Past it, "
                     "a new one is dropped as a missing shader and counted in the shader pak line")
    .range(0, 1 << 20)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace banjo::renut_gpu::deko3d {

namespace {

#pragma pack(push, 1)
struct PakHeader {
  char magic[4];  // "LP3P"
  uint32_t version;  // 1
  uint32_t count;
  uint32_t parts;
  uint32_t dictOffset, dictSize;
  uint32_t indexOffset, indexEntrySize;  // 24
  uint32_t dataOffset;  // the first record of part 0
  uint32_t pakId;  // the first 4 bytes of the index's SHA-256; every part carries it
  uint32_t totalInputs, totalLiterals;  // over all records
  uint32_t maxInputs, maxLiterals;  // the most one record has
  uint32_t layout;  // kShaderCacheLayout of the table the packer read
  uint32_t reserved0;
  char tag[16];  // kPakTag
  uint64_t glslBytes;  // the GLSL of every record, unpacked
  uint64_t reserved1;
};
struct PakPartHeader {
  char magic[4];  // "LP3D"
  uint32_t version, part, pakId;
  uint32_t reserved[4];
};
struct PakIndexEntry {
  uint64_t hash;
  uint32_t offset;  // in its part
  uint32_t size;  // the record's bytes
  uint32_t glslSize;  // the GLSL unpacked
  uint16_t part;
  uint8_t stage;  // 0 vertex, 4 fragment (DkStage)
  uint8_t flags;  // 0
};
struct PakRecordHead {
  char magic[4];  // "LP3R"
  uint32_t frameSize;
  uint64_t hash;
  uint32_t specConstantsMask, vertexFetchMemoryMask, textureFetchMask;
  uint32_t memExportConstants[8], floatConstants[8];
  uint32_t vertexInputCount, literalCount, shaderFlags;
  uint32_t boolMask[8];  // the boolean specialization constants (ids 1000..1255) the GLSL defines
};
#pragma pack(pop)
static_assert(sizeof(PakHeader) == 96 && sizeof(PakPartHeader) == 32, "tools/lp3_shader_pak.py's headers");
static_assert(sizeof(PakIndexEntry) == 24 && sizeof(PakRecordHead) == 136, "tools/lp3_shader_pak.py's index and record");
static_assert(sizeof(ShaderVertexInput) == 8 && sizeof(ShaderLiteral) == 20, "tools/lp3_shader_pak.py's record");

// The translator and GLSL chain the package was made with (tools/lp3_shader_pak.py PAK_TAG): change both together when
// either changes, so an old package is not read.
constexpr char kPakTag[16] = "lp3pak-renut7-1";

// A package shader loaded this run. Kept for good (in a deque: its entry's address is what the renderer holds).
struct Loaded {
  ShaderCacheEntry entry;
  uint32_t boolMask[8];
  uint32_t stage, glslSize;
  const PakIndexEntry *index;
  std::shared_ptr<const std::vector<uint8_t>> frame;  // the compressed GLSL while within the budget (map_mutex)
  // lp3-nx (2026-11-27, shader_pak review 1): the frame is pinned (never dropped) until its first unpack, so the render
  // thread's first draw of the shader unpacks it from memory; then it joins the budget's queue (map_mutex).
  bool pinned = false;
};

struct Pak {
  std::once_flag once;
  bool ok = false;  // set in the once
  std::atomic<bool> adopted{false};  // PakAdoptArrays made the active arrays the package's: entries can be given out
  PakHeader header{};
  std::string path;
  std::vector<FILE *> parts;
  std::vector<PakIndexEntry> index;
  ZSTD_DDict *ddict = nullptr;
  std::mutex file_mutex;  // the FILE*s (one read at a time; never held with map_mutex)
  std::mutex dctx_mutex;  // the decompression context
  ZSTD_DCtx *dctx = nullptr;
  std::mutex map_mutex;  // everything below
  std::unordered_map<uint64_t, Loaded *> loaded;
  std::deque<Loaded> store;
  std::unordered_set<uint64_t> failed;  // unreadable or no room: not read again
  std::unordered_set<uint64_t> absent;  // in neither the NRO's table nor the package
  std::deque<Loaded *> frame_order;  // the kept frames past their first unpack, oldest first
  uint64_t frame_bytes = 0, frame_budget = 0;
  uint64_t pinned_bytes = 0, pinned_budget = 0, pinned_count = 0;  // frames not unpacked yet (lp3_renut_shader_pak_pinned_kb)
  uint32_t max_loaded = 0;
  std::vector<ShaderVertexInput> inputs;  // the active arrays from PakAdoptArrays: reserved there, never reallocated
  std::vector<ShaderLiteral> literals;
  // The 10 s line's figures (PakReport): since the last report, then the totals.
  std::atomic<uint64_t> loads{0}, reads{0}, read_ns{0}, read_ns_max{0}, unpacks{0}, rereads{0};
  std::atomic<uint64_t> new_absent{0}, new_failed{0}, new_no_room{0}, evicted{0};
  std::atomic<uint64_t> unpinned_full{0};  // new frames not pinned: the pinned budget was full (they went to the queue)
  std::atomic<uint64_t> total_unpacks{0}, total_rereads{0};
};
Pak g_pak;

uint64_t NowNs() {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}

void StoreMax(std::atomic<uint64_t> &a, uint64_t v) {
  uint64_t cur = a.load(std::memory_order_relaxed);
  while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
  }
}

// Failures are logged 16 times at most in all (a broken card would say it for every shader).
bool LogFailure() {
  static std::atomic<uint32_t> logged{0};
  return logged.fetch_add(1, std::memory_order_relaxed) < 16;
}

long FileLength(FILE *f) {
  if (std::fseek(f, 0, SEEK_END) != 0)
    return -1;
  return std::ftell(f);
}

Pak &OpenPak() {
  std::call_once(g_pak.once, [] {
    Pak &p = g_pak;
    if (!REXCVAR_GET(lp3_renut_shader_pak)) {
      REXLOG_INFO("[deko3d] shader pak: off (lp3_renut_shader_pak false): the NRO's shaders only");
      return;
    }
    p.path = NextToExecutable(REXCVAR_GET(lp3_renut_shader_pak_path)).string();
    FILE *f = std::fopen(p.path.c_str(), "rb");
    if (!f) {
      REXLOG_INFO("[deko3d] shader pak: none at {}: the NRO's shaders only", p.path);
      return;
    }
    std::vector<FILE *> parts{f};
    const auto fail = [&](const std::string &why) {
      REXLOG_ERROR("[deko3d] shader pak {}: {}; not used (make it again with tools/lp3_shader_pak.py)", p.path, why);
      for (FILE *part : parts)
        std::fclose(part);
      p.index.clear();
      p.index.shrink_to_fit();
    };
    const long length = FileLength(f);
    PakHeader &h = p.header;
    if (length < long(sizeof(h)) || std::fseek(f, 0, SEEK_SET) != 0 || std::fread(&h, sizeof(h), 1, f) != 1 ||
        std::memcmp(h.magic, "LP3P", 4) != 0 || h.version != 1)
      return fail("not a version 1 shader package");
    if (std::memcmp(h.tag, kPakTag, sizeof(kPakTag)) != 0)
      return fail(fmt::format("made for another translator (\"{}\", this NRO reads \"{}\")",
                              std::string(h.tag, strnlen(h.tag, sizeof(h.tag))), kPakTag));
    if (h.layout != kShaderCacheLayout)
      return fail(fmt::format("table layout {}, this NRO's is {}", h.layout, kShaderCacheLayout));
    if (h.indexEntrySize != sizeof(PakIndexEntry) || h.count == 0 || h.count > (1u << 22) || h.parts == 0 ||
        h.parts > 64 || h.dictSize > (4u << 20) || uint64_t(h.dictOffset) + h.dictSize > uint64_t(length) ||
        uint64_t(h.indexOffset) + uint64_t(h.count) * sizeof(PakIndexEntry) > uint64_t(length) ||
        h.dataOffset > uint64_t(length))
      return fail("its header is not sound");
    std::vector<uint8_t> dictionary(h.dictSize);
    p.index.resize(h.count);
    if ((h.dictSize && (std::fseek(f, long(h.dictOffset), SEEK_SET) != 0 ||
                        std::fread(dictionary.data(), 1, dictionary.size(), f) != dictionary.size())) ||
        std::fseek(f, long(h.indexOffset), SEEK_SET) != 0 ||
        std::fread(p.index.data(), sizeof(PakIndexEntry), p.index.size(), f) != p.index.size())
      return fail("unreadable");
    std::vector<long> lengths{length};
    std::string base = p.path;
    for (uint32_t k = 1; k < h.parts; ++k) {
      const std::string name = base + std::to_string(k);
      FILE *pf = std::fopen(name.c_str(), "rb");
      if (!pf)
        return fail(fmt::format("part {} ({}) is missing", k, name));
      parts.push_back(pf);
      PakPartHeader ph{};
      const long part_length = FileLength(pf);
      if (part_length < long(sizeof(ph)) || std::fseek(pf, 0, SEEK_SET) != 0 || std::fread(&ph, sizeof(ph), 1, pf) != 1 ||
          std::memcmp(ph.magic, "LP3D", 4) != 0 || ph.version != 1 || ph.part != k || ph.pakId != h.pakId)
        return fail(fmt::format("part {} ({}) is not this package's", k, name));
      lengths.push_back(part_length);
    }
    for (size_t i = 0; i < p.index.size(); ++i) {
      const PakIndexEntry &e = p.index[i];
      if ((i && p.index[i - 1].hash >= e.hash) || e.part >= h.parts ||
          uint64_t(e.offset) + e.size > uint64_t(lengths[e.part]) || e.size < sizeof(PakRecordHead) ||
          e.size > (4u << 20) || e.glslSize == 0 || e.glslSize > (16u << 20) || (e.stage != 0 && e.stage != 4))
        return fail(fmt::format("index entry {} is not sound", i));
    }
    p.ddict = h.dictSize ? ZSTD_createDDict(dictionary.data(), dictionary.size()) : nullptr;
    p.dctx = ZSTD_createDCtx();
    if (!p.dctx || (h.dictSize && !p.ddict)) {
      // lp3-nx (2026-11-27, review): whichever of the two was made is freed with the rest.
      ZSTD_freeDDict(p.ddict);  // both accept null
      ZSTD_freeDCtx(p.dctx);
      p.ddict = nullptr;
      p.dctx = nullptr;
      return fail("no zstd context");
    }
    p.parts = std::move(parts);
    p.frame_budget = uint64_t(std::max<int32_t>(0, REXCVAR_GET(lp3_renut_shader_pak_cache_kb))) << 10;
    p.pinned_budget = uint64_t(std::max<int32_t>(0, REXCVAR_GET(lp3_renut_shader_pak_pinned_kb))) << 10;
    p.max_loaded = uint32_t(std::clamp<int32_t>(REXCVAR_GET(lp3_renut_shader_pak_max_loaded), 0, int32_t(h.count)));
    p.loaded.reserve(1024);
    p.ok = true;
    REXLOG_INFO("[deko3d] shader pak {}: {} shaders in {} part(s), {} MB on the card ({} MB of GLSL); index {} KB and "
                "dictionary {} KB in memory; up to {} loaded, compressed GLSL kept up to {} KB pinned until first use "
                "+ {} KB after",
                p.path, h.count, h.parts, (uint64_t(lengths[0]) >> 20), h.glslBytes >> 20,
                (p.index.size() * sizeof(PakIndexEntry)) >> 10, h.dictSize >> 10, p.max_loaded,
                p.pinned_budget >> 10, p.frame_budget >> 10);
  });
  return g_pak;
}

const PakIndexEntry *FindIndex(const Pak &p, uint64_t hash) {
  const auto it = std::lower_bound(p.index.begin(), p.index.end(), hash,
                                   [](const PakIndexEntry &e, uint64_t h) { return e.hash < h; });
  return (it != p.index.end() && it->hash == hash) ? &*it : nullptr;
}

// One record from the card, under file_mutex alone.
bool ReadRecord(Pak &p, const PakIndexEntry &e, std::vector<uint8_t> &out) {
  out.resize(e.size);
  const uint64_t t0 = NowNs();
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(p.file_mutex);
    FILE *f = p.parts[e.part];
    ok = std::fseek(f, long(e.offset), SEEK_SET) == 0 && std::fread(out.data(), 1, out.size(), f) == out.size();
  }
  const uint64_t took = NowNs() - t0;
  p.reads.fetch_add(1, std::memory_order_relaxed);
  p.read_ns.fetch_add(took, std::memory_order_relaxed);
  StoreMax(p.read_ns_max, took);
  return ok;
}

// The record's head checked against its index entry; 'frame_at': where its GLSL frame starts.
bool CheckRecord(const Pak &p, const PakIndexEntry &e, const std::vector<uint8_t> &rec, PakRecordHead &head,
                 size_t &frame_at) {
  if (rec.size() < sizeof(head))
    return false;
  std::memcpy(&head, rec.data(), sizeof(head));
  frame_at = sizeof(head) + size_t(head.vertexInputCount) * sizeof(ShaderVertexInput) +
             size_t(head.literalCount) * sizeof(ShaderLiteral);
  return std::memcmp(head.magic, "LP3R", 4) == 0 && head.hash == e.hash &&
         head.vertexInputCount <= p.header.maxInputs && head.literalCount <= p.header.maxLiterals &&
         head.frameSize != 0 && frame_at + head.frameSize == rec.size();
}

// The budget's queue: l (whose frame is kept and not pinned) appended, the oldest dropped past the budget. map_mutex held.
void QueueFrame(Pak &p, Loaded &l) {
  p.frame_bytes += l.frame->size();
  p.frame_order.push_back(&l);
  while (p.frame_bytes > p.frame_budget && !p.frame_order.empty()) {
    Loaded *old = p.frame_order.front();
    p.frame_order.pop_front();
    if (old->frame) {
      p.frame_bytes -= old->frame->size();
      old->frame.reset();
      p.evicted.fetch_add(1, std::memory_order_relaxed);
    }
  }
}

// A frame kept for l, which has none now (so l is in frame_order at most once). map_mutex held. 'pin': a new shader's,
// not unpacked yet: pinned within lp3_renut_shader_pak_pinned_kb (never dropped before the first unpack, so the render
// thread's first draw does not read the card), else into the budget's queue like any other.
void KeepFrame(Pak &p, Loaded &l, std::shared_ptr<const std::vector<uint8_t>> frame, bool pin) {
  l.frame = std::move(frame);
  if (pin && p.pinned_bytes + l.frame->size() <= p.pinned_budget) {
    l.pinned = true;
    p.pinned_bytes += l.frame->size();
    ++p.pinned_count;
    return;
  }
  if (pin)
    p.unpinned_full.fetch_add(1, std::memory_order_relaxed);
  QueueFrame(p, l);
}

// At l's first unpack: no longer pinned, its frame into the budget's queue. map_mutex held.
void Unpin(Pak &p, Loaded &l) {
  if (!l.pinned)
    return;
  l.pinned = false;
  p.pinned_bytes -= l.frame->size();
  --p.pinned_count;
  QueueFrame(p, l);
}

// A shader that finds no room (lp3_renut_shader_pak_max_loaded or the reserved arrays): remembered, logged once.
// map_mutex held.
void NoRoom(Pak &p, uint64_t hash) {
  if (!p.failed.insert(hash).second)
    return;
  p.new_no_room.fetch_add(1, std::memory_order_relaxed);
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXLOG_WARN("[deko3d] shader pak: no room for shader {:016X} ({} loaded, {} of {} vertex inputs, {} of {} "
                "literals): it and later ones are dropped (lp3_renut_shader_pak_max_loaded)", hash, p.store.size(),
                p.inputs.size(), p.inputs.capacity(), p.literals.size(), p.literals.capacity());
  }
}

Loaded *FindLoaded(Pak &p, uint64_t hash) {  // map_mutex held
  const auto it = p.loaded.find(hash);
  return it == p.loaded.end() ? nullptr : it->second;
}

}  // namespace

void PakAdoptArrays(const ShaderCacheEntry *entries, size_t count, const ShaderVertexInput **inputs,
                    const ShaderLiteral **literals) {
  Pak &p = OpenPak();
  if (!p.ok)
    return;
  // The arrays in use: as far as the table's entries reach into them (the generated arrays carry no count).
  size_t used_inputs = 0, used_literals = 0;
  for (size_t i = 0; i < count; ++i) {
    if (entries[i].vertexInputCount)
      used_inputs = std::max<size_t>(used_inputs, size_t(entries[i].vertexInputOffset) + entries[i].vertexInputCount);
    if (entries[i].literalCount)
      used_literals = std::max<size_t>(used_literals, size_t(entries[i].literalOffset) + entries[i].literalCount);
  }
  // Room for the package's: twice its average per shader for each shader that may be loaded, at most all of them.
  const PakHeader &h = p.header;
  const auto room = [&](uint32_t total) {
    const uint64_t average = (uint64_t(total) + h.count - 1) / h.count;
    return size_t(std::min<uint64_t>(total, uint64_t(p.max_loaded) * 2 * average));
  };
  const size_t room_inputs = room(h.totalInputs), room_literals = room(h.totalLiterals);
  std::lock_guard<std::mutex> lock(p.map_mutex);
  p.inputs.reserve(used_inputs + room_inputs);
  p.inputs.assign(*inputs, *inputs + used_inputs);
  p.literals.reserve(used_literals + room_literals);
  p.literals.assign(*literals, *literals + used_literals);
  *inputs = p.inputs.data();
  *literals = p.literals.data();
  p.adopted.store(true, std::memory_order_release);
  REXLOG_INFO("[deko3d] shader pak: the table's {} vertex inputs and {} literals moved to arrays with room for {} and {} "
              "more ({} KB)", used_inputs, used_literals, room_inputs, room_literals,
              (p.inputs.capacity() * sizeof(ShaderVertexInput) + p.literals.capacity() * sizeof(ShaderLiteral)) >> 10);
}

const ShaderCacheEntry *PakFindEntry(uint64_t hash) {
  Pak &p = g_pak;
  if (!p.adopted.load(std::memory_order_acquire))
    return nullptr;
  const PakIndexEntry *e = FindIndex(p, hash);
  {
    std::lock_guard<std::mutex> lock(p.map_mutex);
    if (!e) {
      if (p.absent.insert(hash).second)
        p.new_absent.fetch_add(1, std::memory_order_relaxed);
      return nullptr;
    }
    if (Loaded *l = FindLoaded(p, hash))
      return &l->entry;
    if (p.failed.count(hash))
      return nullptr;
    // lp3-nx (2026-11-27, shader_pak review 2): no card read for a shader that could not be kept anyway.
    if (p.store.size() >= p.max_loaded) {
      NoRoom(p, hash);
      return nullptr;
    }
  }
  std::vector<uint8_t> rec;
  PakRecordHead head{};
  size_t frame_at = 0;
  if (!ReadRecord(p, *e, rec) || !CheckRecord(p, *e, rec, head, frame_at)) {
    std::lock_guard<std::mutex> lock(p.map_mutex);
    if (p.failed.insert(hash).second) {
      p.new_failed.fetch_add(1, std::memory_order_relaxed);
      if (LogFailure())
        REXLOG_ERROR("[deko3d] shader pak: shader {:016X} could not be read (part {}, offset {}, {} bytes)", hash,
                     e->part, e->offset, e->size);
    }
    return nullptr;
  }
  auto frame = std::make_shared<const std::vector<uint8_t>>(rec.begin() + long(frame_at), rec.end());
  std::lock_guard<std::mutex> lock(p.map_mutex);
  if (Loaded *l = FindLoaded(p, hash))  // another thread loaded it meanwhile
    return &l->entry;
  if (p.store.size() >= p.max_loaded ||
      p.inputs.size() + head.vertexInputCount > p.inputs.capacity() ||
      p.literals.size() + head.literalCount > p.literals.capacity()) {  // (again: another thread may have loaded)
    NoRoom(p, hash);
    return nullptr;
  }
  Loaded &l = p.store.emplace_back();
  ShaderCacheEntry &n = l.entry;
  n = {};
  n.hash = hash;
  n.specConstantsMask = head.specConstantsMask;
  n.vertexFetchMemoryMask = head.vertexFetchMemoryMask;
  n.textureFetchMask = head.textureFetchMask;
  std::memcpy(n.memExportConstants, head.memExportConstants, sizeof(n.memExportConstants));
  std::memcpy(n.floatConstants, head.floatConstants, sizeof(n.floatConstants));
  n.shaderFlags = head.shaderFlags;
  // Appended within the capacity reserved by PakAdoptArrays (checked above), so the arrays never move: the elements of
  // entries given out before are not touched, and readers index them through the pointers taken there.
  n.vertexInputOffset = uint32_t(p.inputs.size());
  n.vertexInputCount = head.vertexInputCount;
  p.inputs.resize(p.inputs.size() + head.vertexInputCount);
  if (head.vertexInputCount)
    std::memcpy(p.inputs.data() + n.vertexInputOffset, rec.data() + sizeof(head),
                size_t(head.vertexInputCount) * sizeof(ShaderVertexInput));
  n.literalOffset = uint32_t(p.literals.size());
  n.literalCount = head.literalCount;
  p.literals.resize(p.literals.size() + head.literalCount);
  if (head.literalCount)
    std::memcpy(p.literals.data() + n.literalOffset,
                rec.data() + sizeof(head) + size_t(head.vertexInputCount) * sizeof(ShaderVertexInput),
                size_t(head.literalCount) * sizeof(ShaderLiteral));
  std::memcpy(l.boolMask, head.boolMask, sizeof(l.boolMask));
  l.stage = e->stage;
  l.glslSize = e->glslSize;
  l.index = e;
  KeepFrame(p, l, std::move(frame), /*pin=*/true);  // review 1: kept until its first unpack (the first draw)
  p.loaded.emplace(hash, &l);
  p.loads.fetch_add(1, std::memory_order_relaxed);
  return &l.entry;
}

bool PakGlsl(uint64_t hash, uint32_t &stage, std::string &text) {
  Pak &p = g_pak;
  if (!p.adopted.load(std::memory_order_acquire))
    return false;
  std::shared_ptr<const std::vector<uint8_t>> frame;
  Loaded *l = nullptr;
  {
    std::lock_guard<std::mutex> lock(p.map_mutex);
    l = FindLoaded(p, hash);
    if (!l)
      return false;
    frame = l->frame;
    if (frame)
      Unpin(p, *l);  // review 1: its first unpack; the frame (held here) joins the budget's queue
  }
  stage = l->stage;  // set once when it was loaded
  text.clear();
  if (!frame) {
    // Dropped from the budget: the record again (one read), its frame kept again.
    std::vector<uint8_t> rec;
    PakRecordHead head{};
    size_t frame_at = 0;
    if (!ReadRecord(p, *l->index, rec) || !CheckRecord(p, *l->index, rec, head, frame_at)) {
      if (LogFailure())
        REXLOG_ERROR("[deko3d] shader pak: the GLSL of shader {:016X} could not be read again", hash);
      return true;
    }
    p.rereads.fetch_add(1, std::memory_order_relaxed);
    p.total_rereads.fetch_add(1, std::memory_order_relaxed);
    frame = std::make_shared<const std::vector<uint8_t>>(rec.begin() + long(frame_at), rec.end());
    std::lock_guard<std::mutex> lock(p.map_mutex);
    if (!l->frame)
      KeepFrame(p, *l, frame, /*pin=*/false);
  }
  text.resize(l->glslSize);
  size_t n = 0;
  {
    std::lock_guard<std::mutex> lock(p.dctx_mutex);
    n = p.ddict ? ZSTD_decompress_usingDDict(p.dctx, text.data(), text.size(), frame->data(), frame->size(), p.ddict)
                : ZSTD_decompressDCtx(p.dctx, text.data(), text.size(), frame->data(), frame->size());
  }
  if (ZSTD_isError(n) || n != text.size()) {
    if (LogFailure())
      REXLOG_ERROR("[deko3d] shader pak: the GLSL of shader {:016X} did not unpack ({})", hash,
                   ZSTD_isError(n) ? ZSTD_getErrorName(n) : "short");
    text.clear();
    return true;
  }
  p.unpacks.fetch_add(1, std::memory_order_relaxed);
  p.total_unpacks.fetch_add(1, std::memory_order_relaxed);
  return true;
}

bool PakBoolSpecMask(uint64_t hash, uint32_t mask[8]) {
  Pak &p = g_pak;
  if (!p.adopted.load(std::memory_order_acquire))
    return false;
  std::lock_guard<std::mutex> lock(p.map_mutex);
  const Loaded *l = FindLoaded(p, hash);
  if (!l)
    return false;
  std::memcpy(mask, l->boolMask, sizeof(l->boolMask));
  return true;
}

std::string PakReport() {
  Pak &p = g_pak;
  if (!p.adopted.load(std::memory_order_acquire))
    return {};
  const auto take = [](std::atomic<uint64_t> &a) { return a.exchange(0, std::memory_order_relaxed); };
  const uint64_t loads = take(p.loads), reads = take(p.reads), read_ns = take(p.read_ns), read_max = take(p.read_ns_max);
  const uint64_t unpacks = take(p.unpacks), rereads = take(p.rereads), absent = take(p.new_absent);
  const uint64_t failed = take(p.new_failed), no_room = take(p.new_no_room), evicted = take(p.evicted);
  const uint64_t unpinned_full = take(p.unpinned_full);
  if (!loads && !reads && !unpacks && !absent && !failed && !no_room && !evicted && !unpinned_full)
    return {};
  size_t loaded = 0, frames_kb = 0, inputs = 0, inputs_cap = 0, literals = 0, literals_cap = 0;
  size_t pinned = 0, pinned_kb = 0;
  {
    std::lock_guard<std::mutex> lock(p.map_mutex);
    loaded = p.store.size();
    frames_kb = size_t(p.frame_bytes >> 10);
    pinned = size_t(p.pinned_count);
    pinned_kb = size_t(p.pinned_bytes >> 10);
    inputs = p.inputs.size();
    inputs_cap = p.inputs.capacity();
    literals = p.literals.size();
    literals_cap = p.literals.capacity();
  }
  return fmt::format("shader pak since the last report: {} shaders loaded ({} card reads, {:.1f} ms at most, {:.1f} ms "
                     "in all), {} GLSL unpacked ({} read again from the card), {} new shaders in neither the NRO nor "
                     "the pak, {} unreadable, {} with no room, {} frames dropped from the budget, {} new frames not "
                     "pinned (pinned budget full); in all {} of {} loaded, {} not unpacked yet pinned in {} KB of {} KB, "
                     "{} KB of compressed GLSL in the budget of {} KB, {} unpacks ({} card re-reads), vertex inputs {} "
                     "of {}, literals {} of {}",
                     loads, reads, double(read_max) / 1e6, double(read_ns) / 1e6, unpacks, rereads, absent, failed,
                     no_room, evicted, unpinned_full, loaded, p.header.count, pinned, pinned_kb, p.pinned_budget >> 10,
                     frames_kb, p.frame_budget >> 10, p.total_unpacks.load(std::memory_order_relaxed),
                     p.total_rereads.load(std::memory_order_relaxed), inputs, inputs_cap, literals, literals_cap);
}

}  // namespace banjo::renut_gpu::deko3d
