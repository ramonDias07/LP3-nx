// lp3-nx (2026-12-10, t88 zh): Chinese (Simplified) text, from chinese.dat next to the NRO (sdmc:/switch/lp3-nx/).
// Modelled on LP2's lp2_zh.cpp (same "LPZH" v1 container; traducao-zh/ferramentas/build_dat_lp3.py makes it).
//
// chinese.dat holds no game data, only recipes: COPY ops take a range of the source, LIT ops add our bytes (the
// Chinese strings and the structure bytes around them). T1 rebuilds one file:
//   LostPlanetGame/CookedXbox360/Coalesced_INT.bin   the English text and settings (UE3 Coalesced), with the values
//                                                    the 3DM PC patch translated in Chinese
// Lost Planet 3's Coalesced files are AES-256-ECB. The key is not in this file, nor in the dat, nor in any log: it is
// read from the game's loaded image (the pointer at kKeyPointer, the one the game's own decrypt, sub_824165C0, is
// given). Kind 3 sources are the disc file decrypted with it; the rebuilt plain file is padded with zeros to a multiple
// of 16 (the disc's shape) and encrypted again with the same key, so the game reads it like its own.
// The output goes to zh/<path> next to the NRO, written as a .tmp and renamed, then read back, decrypted and checked
// (CRC of the plain file, the Coalesced structure, the file count against the disc's, the zero tail) before the SDK's
// file tree serves it in place of the disc's (g_host_path_redirect, host_path_entry.h). zh/stamp names the dat, the
// disc file and the output (sizes and CRC-32): a later boot rebuilds only when one of them changed.
// Everything is asked at the first open of the file (the key exists only once the image is loaded; the VFS tree is
// built before that). Anything wrong leaves the game in plain English, with the reason in the log ([LP3 zh] lines).
// The startup preload (masseffect_io_preload, off in this port) reads the disc's file and must stay off with it.
//
// The language key "Chinese (Simplified)" (or "System" on a console set to it) turns it on; the game itself is told
// English (rex::system::GameLanguage), the menu keeps Chinese.
//
// T2 (2026-12-11) adds the fonts: LostPlanetGame/CookedXbox360/Startup.xxx, the package that holds the menus' GFx font
// library (Fonts.fonts_en: Continuum Medium/Bold and Eurasia Wide, with the Noto Sans SC glyphs of every character
// the translation uses grafted in; build_startup_zh.py). It is a UE3 "fully compressed" package (128 KB blocks, each
// its own Xbox LZX stream), so it is kind 4: per changed block, ops that rebuild the block's NEW decompressed bytes
// from the disc package's decompressed bytes (COPY) and ours (LIT). The port decompresses only the disc blocks the
// ops read (lp3x_xmem_block, the SDK's libmspack with the Xbox framing), compresses each new block again
// (lp3_lzxc.cpp, the same bytes as the tool's compressor) and copies every other block from the disc as it is. The
// file keeps the disc's decompressed size and its file size (zeros at the end), so Xbox360TOC.txt and
// Startup.xxx.uncompressed_size stay right.
//
// T3 (2026-12-11) adds the subtitle font: LostPlanetGame/CookedXbox360/Startup_LOC_INT.xxx (the UE3 MultiFont
// SubtitleMultifont, 3 resolutions, Noto Sans SC characters added through its CharRemap; build_subtitle_zh.py). The
// glyph pages do not fit in the disc's size, so the package grows: kind 5 = kind 4 with a u32 new raw size first, block
// records past the disc's last block, and no padding to the disc's size. The two files that tell the game the sizes
// come as kind 0 targets too: Startup_LOC_INT.xxx.uncompressed_size and LostPlanetGame/Xbox360TOC.txt (the 3DM patch
// changes both the same way). Targets may now be anywhere under LostPlanetGame/, and the first file opened there
// prepares zh/ (the TOC may be read before any cooked file).
//
// T4 (2026-12-12, t91) adds the spoken lines' subtitles: the AkEvent exports of 222 level packages (build_falas_zh.py;
// the 3DM PC patch's text where it has one, ours elsewhere). Those packages have a plain header and a chunk table, each
// chunk its own compressed stream, and together they are 1.4 GB: copying them to zh/ would fill the SD. So kind 6 does
// not write the package. Its record rebuilds only the changed blocks (COPY offsets inside the disc's same raw block),
// and the port writes zh/<path>.zhov: the new plain header, the chunks' new sub-headers and the recompressed blocks,
// plus a segment list that takes every other byte from the disc's file (rex/filesystem/overlay.h; the SDK serves it as
// the whole file). A package is built at its first open, not at boot (each is a few hundred ms of work, and a level
// opens a handful), and keeps a zh/<path>.zhov.stamp (its dat record, the disc file's size and header CRC, the .zhov's
// size and CRC); the global zh/stamp does not cover kind 6. A package that fails stays in English, alone.

#include <rex/diag/lp3_diag.h>
#include <rex/filesystem/devices/host_path_entry.h>
#include <rex/logging.h>
#include <rex/system/flags.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include <fmt/format.h>

// The SDK's AES (sdk/thirdparty/crypto/rijndael-alg-fst.c, compiled into the runtime with xex_module.cpp).
int rijndaelKeySetupEnc(unsigned int rk[], const unsigned char cipherKey[], int keyBits);
int rijndaelKeySetupDec(unsigned int rk[], const unsigned char cipherKey[], int keyBits);
void rijndaelEncrypt(const unsigned int rk[], int Nr, const unsigned char pt[16], unsigned char ct[16]);
void rijndaelDecrypt(const unsigned int rk[], int Nr, const unsigned char ct[16], unsigned char pt[16]);
// sdk/thirdparty/libmspack/lp3_xbox/lzxd_xbox.c: one block of a fully compressed package; 0 = dst_len bytes out.
extern "C" int lp3x_xmem_block(const unsigned char* src, size_t src_len, unsigned char* dst, size_t dst_len);
namespace lp3_lzxc {
bool Compress(const uint8_t* data, size_t size, std::vector<uint8_t>& out);  // lp3_lzxc.cpp
}

namespace lp3_zh {
namespace {

using Buf = std::vector<uint8_t>;

// The guest word that points to the 32 bytes of the Coalesced key (static data of the image; traducao-zh/PLANO.md).
constexpr uint32_t kKeyPointer = 0x836937A8;
constexpr uint32_t kImageLow = 0x82000000, kImageHigh = 0x84000000;

std::filesystem::path g_package;
std::once_flag g_once;
bool g_ready = false;

// The files chinese.dat rebuilds come from the dat itself (ListTargets, T2): any file under kGameDir, so a new font
// package needs a new chinese.dat, not a new NRO. Filled once, inside the call_once of the first game file opened.
constexpr std::string_view kGameDir = "LostPlanetGame/";
constexpr uint32_t kMaxTargets = 512;

struct Target {
  std::string rel;    // under game_root, as in the dat
  std::string lower;  // rel in lower case, for the path match
  std::filesystem::path out;
  bool built = false;  // listed in chinese.dat, written to zh/ and checked
  uint8_t kind = 0;
  // Kind 6 (built at its first open): the record's body in chinese.dat (after the 5 common u32s) and its CRC, and the
  // common fields: disc size, CRC of the disc's plain header, the file's size, CRC of the new header + sub-headers.
  size_t rec_at = 0, rec_len = 0;
  uint32_t rec_crc = 0, src_size = 0, src_crc = 0, out_size = 0, out_crc = 0, records = 0;
  bool failed = false;
};
std::vector<Target> g_targets;
std::filesystem::path g_game_root;

std::string Lower(std::string s) {
  for (auto& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

uint32_t Crc32(const uint8_t* p, size_t n) {
  static const auto table = [] {
    std::vector<uint32_t> t(256);
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
      t[i] = v;
    }
    return t;
  }();
  uint32_t c = ~0u;
  for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
  return ~c;
}

bool ReadFile(const std::filesystem::path& path, Buf& out) {
  FILE* f = std::fopen(path.string().c_str(), "rb");
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  const long n = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  out.resize(n > 0 ? size_t(n) : 0);
  const bool ok = n >= 0 && std::fread(out.data(), 1, out.size(), f) == out.size();
  std::fclose(f);
  return ok;
}

// Atomic: a .tmp, then a rename over the old file; never a half-written file under the real name.
bool WriteFile(const std::filesystem::path& path, const uint8_t* data, size_t n) {
  const std::filesystem::path tmp = path.string() + ".tmp";
  FILE* f = std::fopen(tmp.string().c_str(), "wb");
  if (!f) return false;
  bool ok = std::fwrite(data, 1, n, f) == n;
  ok = (std::fflush(f) == 0) && ok;
  ok = (std::fclose(f) == 0) && ok;
  std::error_code ec;
  if (ok) {
    std::filesystem::remove(path, ec);
    std::filesystem::rename(tmp, path, ec);
    ok = !ec;
  }
  if (!ok) std::filesystem::remove(tmp, ec);
  return ok;
}

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

void Wipe(void* p, size_t n) {
  volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
  while (n--) *v++ = 0;
}

// ---- the key, from the loaded image ----
struct Key {
  uint8_t bytes[32] = {};
  bool ok = false;
  ~Key() { Wipe(bytes, sizeof(bytes)); }
};

bool Readable(rex::memory::Memory* memory, uint32_t address, uint32_t length) {
  if (address < kImageLow || address >= kImageHigh || kImageHigh - address < length) return false;
  rex::memory::BaseHeap* const heap = memory->LookupHeap(address);
  return heap && heap->QueryRangeAccess(address, address + length - 1) != rex::memory::PageAccess::kNoAccess;
}

void ReadKey(Key& key) {
  rex::system::KernelState* const state = rex::system::kernel_state();
  rex::memory::Memory* const memory = state ? state->memory() : nullptr;
  if (!memory || !Readable(memory, kKeyPointer, 4)) {
    REXLOG_ERROR("[LP3 zh] the game's image is not loaded (no key)");
    return;
  }
  const uint32_t where = Be32(memory->TranslateVirtual<const uint8_t*>(kKeyPointer));
  if (!Readable(memory, where, 32)) {
    REXLOG_ERROR("[LP3 zh] the key pointer of this game image is not where this port expects it (another xex?)");
    return;
  }
  std::memcpy(key.bytes, memory->TranslateVirtual<const uint8_t*>(where), 32);
  key.ok = true;
}

// AES-256-ECB in place (the length is a multiple of 16).
void Ecb(const Key& key, Buf& data, bool encrypt) {
  unsigned int rk[4 * (14 + 1)];
  const int nr = encrypt ? rijndaelKeySetupEnc(rk, key.bytes, 256) : rijndaelKeySetupDec(rk, key.bytes, 256);
  uint8_t block[16];
  for (size_t at = 0; at + 16 <= data.size(); at += 16) {
    if (encrypt) rijndaelEncrypt(rk, nr, &data[at], block);
    else rijndaelDecrypt(rk, nr, &data[at], block);
    std::memcpy(&data[at], block, 16);
  }
  Wipe(rk, sizeof(rk));
  Wipe(block, sizeof(block));
}

// ---- UE3 Coalesced: u32 files; per file: FString name, u32 sections; per section: FString name, u32 keys; per
// key: FString key, FString value. FString: s32 n, n > 0 bytes ANSI or -n UTF-16 units (big-endian counts). ----
struct Shape {
  uint32_t files = 0;
  size_t end = 0;     // where the structure ends
  bool zero_tail = false;  // everything after it is zero
};

bool ParseCoalesced(const Buf& b, Shape& shape) {
  size_t o = 0;
  const size_t n = b.size();
  auto u32 = [&](uint32_t& v) {
    if (n - o < 4) return false;
    v = Be32(&b[o]);
    o += 4;
    return true;
  };
  auto fstring = [&] {
    uint32_t raw = 0;
    if (!u32(raw)) return false;
    const int32_t len = int32_t(raw);
    const uint64_t bytes = len >= 0 ? uint64_t(len) : uint64_t(-int64_t(len)) * 2;
    if (bytes > n - o) return false;
    o += size_t(bytes);
    return true;
  };
  uint32_t files = 0;
  if (!u32(files)) return false;
  for (uint32_t f = 0; f < files; f++) {
    uint32_t sections = 0;
    if (!fstring() || !u32(sections)) return false;
    for (uint32_t s = 0; s < sections; s++) {
      uint32_t keys = 0;
      if (!fstring() || !u32(keys)) return false;
      for (uint32_t k = 0; k < keys; k++)
        if (!fstring() || !fstring()) return false;
    }
  }
  shape.files = files;
  shape.end = o;
  shape.zero_tail = std::all_of(b.begin() + o, b.end(), [](uint8_t c) { return c == 0; });
  return true;
}

// ---- chinese.dat ----
struct Reader {
  const Buf& b;
  size_t p = 0;
  bool bad = false;
  explicit Reader(const Buf& buf) : b(buf) {}
  const uint8_t* take(size_t n) {
    if (bad || n > b.size() - p) {
      bad = true;
      return nullptr;
    }
    const uint8_t* r = &b[p];
    p += n;
    return r;
  }
  uint32_t u32() {
    const uint8_t* q = take(4);
    return q ? uint32_t(q[0]) | uint32_t(q[1]) << 8 | uint32_t(q[2]) << 16 | uint32_t(q[3]) << 24 : 0;
  }
  uint16_t u16() {
    const uint8_t* q = take(2);
    return q ? uint16_t(q[0] | q[1] << 8) : 0;
  }
  uint8_t u8() {
    const uint8_t* q = take(1);
    return q ? q[0] : 0;
  }
};

// ---- kind 4: a UE3 fully compressed package (big-endian header: tag, block size, compressed total, raw total; then
// (compressed, raw) per block; then the blocks). ----
constexpr uint32_t kPackageTag = 0x9E2A83C1;

struct Package {
  uint32_t block = 0, raw = 0;
  std::vector<uint32_t> csize, rsize;
  std::vector<size_t> at;  // where each block's bytes start in the file
  size_t end = 0;          // after the last block
};

bool ParsePackage(const Buf& f, Package& p) {
  if (f.size() < 16 || Be32(&f[0]) != kPackageTag) return false;
  p.block = Be32(&f[4]);
  const uint32_t ctotal = Be32(&f[8]);
  p.raw = Be32(&f[12]);
  if (p.block == 0 || p.block > (1u << 20) || p.raw == 0) return false;
  const size_t count = (size_t(p.raw) + p.block - 1) / p.block;
  if (16 + 8 * count > f.size()) return false;
  size_t pos = 16 + 8 * count;
  uint64_t csum = 0, rsum = 0;
  for (size_t i = 0; i < count; i++) {
    const uint32_t c = Be32(&f[16 + 8 * i]), u = Be32(&f[16 + 8 * i + 4]);
    if (u != std::min<uint64_t>(p.block, uint64_t(p.raw) - uint64_t(i) * p.block) || c == 0) return false;
    p.csize.push_back(c);
    p.rsize.push_back(u);
    p.at.push_back(pos);
    pos += c;
    csum += c;
    rsum += u;
  }
  if (csum != ctotal || rsum != p.raw || pos > f.size()) return false;
  p.end = pos;
  return true;
}

// Per record: u32 block, u32 crc of the new raw block, u32 op count, ops; COPY offsets are in the disc package's raw
// (decompressed) bytes. Fills out with the whole new file (kind 4: the disc's size, zeros after the last block; kind 5,
// grow: a u32 new raw size comes first, blocks past the disc's last one are records too, no padding).
bool RebuildPackage(const std::string& rel, const Buf& disc, Reader& r, uint32_t records, bool grow, Buf& out) {
  Package pk;
  if (!ParsePackage(disc, pk)) {
    REXLOG_ERROR("[LP3 zh] {}: not a fully compressed package", rel);
    return false;
  }
  const size_t disc_count = pk.csize.size();
  const uint32_t new_raw = grow ? r.u32() : pk.raw;
  if (r.bad || new_raw < pk.raw || new_raw > (256u << 20)) {
    REXLOG_ERROR("[LP3 zh] {}: bad new size {}", rel, new_raw);
    return false;
  }
  const size_t count = (size_t(new_raw) + pk.block - 1) / pk.block;
  auto new_rsize = [&](size_t i) { return uint32_t(std::min<uint64_t>(pk.block, uint64_t(new_raw) - uint64_t(i) * pk.block)); };
  std::vector<Buf> raw(disc_count);  // disc blocks decompressed on demand
  auto disc_block = [&](size_t i) -> const Buf* {
    if (raw[i].empty()) {
      raw[i].resize(pk.rsize[i]);
      if (lp3x_xmem_block(&disc[pk.at[i]], pk.csize[i], raw[i].data(), raw[i].size()) != 0) {
        REXLOG_ERROR("[LP3 zh] {}: block {} of the disc file does not decompress", rel, i);
        raw[i].clear();
        return nullptr;
      }
    }
    return &raw[i];
  };
  std::vector<Buf> fresh(count);  // the recompressed blocks; empty = the disc's
  uint32_t last = 0;
  size_t decompressed = 0;
  for (uint32_t n = 0; n < records; n++) {
    const uint32_t index = r.u32(), want_crc = r.u32(), ops = r.u32();
    if (r.bad || index >= count || (n && index <= last)) {
      REXLOG_ERROR("[LP3 zh] {}: bad block record", rel);
      return false;
    }
    last = index;
    Buf block;
    block.reserve(new_rsize(index));
    for (uint32_t o = 0; o < ops && !r.bad; o++) {
      const uint8_t op = r.u8();
      if (op == 0) {
        uint32_t off = r.u32(), len = r.u32();
        if (r.bad || uint64_t(off) + len > pk.raw) {
          REXLOG_ERROR("[LP3 zh] {}: a COPY reaches past the package", rel);
          return false;
        }
        while (len) {
          const size_t i = off / pk.block, in = off % pk.block;
          const Buf* src = disc_block(i);
          if (!src) return false;
          const size_t take = std::min<size_t>(len, src->size() - in);
          block.insert(block.end(), src->begin() + in, src->begin() + in + take);
          off += uint32_t(take);
          len -= uint32_t(take);
        }
      } else {
        const uint32_t len = r.u32();
        const uint8_t* q = r.take(len);
        if (!q) break;
        block.insert(block.end(), q, q + len);
      }
    }
    if (r.bad || block.size() != new_rsize(index) || Crc32(block.data(), block.size()) != want_crc) {
      REXLOG_ERROR("[LP3 zh] {}: block {} does not check out ({} bytes, expected {})", rel, index, block.size(),
                   new_rsize(index));
      return false;
    }
    if (!lp3_lzxc::Compress(block.data(), block.size(), fresh[index]) || fresh[index].empty()) {
      REXLOG_ERROR("[LP3 zh] {}: block {} does not compress", rel, index);
      return false;
    }
    // The compressor is checked by the file's CRC below; this tells a compressor fault apart in the log.
    Buf check(block.size());
    if (lp3x_xmem_block(fresh[index].data(), fresh[index].size(), check.data(), check.size()) != 0 || check != block) {
      REXLOG_ERROR("[LP3 zh] {}: block {} recompressed does not decompress to itself", rel, index);
      return false;
    }
  }
  for (const Buf& b : raw) decompressed += b.empty() ? 0 : 1;
  // Every block the dat does not rebuild must be a disc block of the same raw size.
  for (size_t i = 0; i < count; i++)
    if (fresh[i].empty() && (i >= disc_count || pk.rsize[i] != new_rsize(i))) {
      REXLOG_ERROR("[LP3 zh] {}: block {} is neither rebuilt nor the disc's", rel, i);
      return false;
    }
  uint64_t ctotal = 0;
  for (size_t i = 0; i < count; i++) ctotal += fresh[i].empty() ? pk.csize[i] : fresh[i].size();
  const size_t total = 16 + 8 * count + size_t(ctotal);
  if (!grow && total > disc.size()) {
    REXLOG_ERROR("[LP3 zh] {}: the rebuilt package ({} bytes) is larger than the disc's ({})", rel, total, disc.size());
    return false;
  }
  out.assign(grow ? total : disc.size(), 0);
  auto put32 = [&](size_t at, uint32_t v) {
    out[at] = uint8_t(v >> 24);
    out[at + 1] = uint8_t(v >> 16);
    out[at + 2] = uint8_t(v >> 8);
    out[at + 3] = uint8_t(v);
  };
  put32(0, kPackageTag);
  put32(4, pk.block);
  put32(8, uint32_t(ctotal));
  put32(12, new_raw);
  size_t pos = 16 + 8 * count;
  for (size_t i = 0; i < count; i++) {
    const bool changed = !fresh[i].empty();
    const uint32_t c = changed ? uint32_t(fresh[i].size()) : pk.csize[i];
    put32(16 + 8 * i, c);
    put32(16 + 8 * i + 4, new_rsize(i));
    std::memcpy(&out[pos], changed ? fresh[i].data() : &disc[pk.at[i]], c);
    pos += c;
  }
  REXLOG_INFO("[LP3 zh] {}: {} of {} blocks rebuilt ({} disc blocks decompressed); raw {} -> {} bytes, compressed {} "
              "-> {} bytes, file {} -> {} bytes",
              rel, records, count, decompressed, pk.raw, new_raw, pk.end - (16 + 8 * disc_count), ctotal, disc.size(),
              out.size());
  return true;
}

// One line per file: the dat, the disc file and the output, by size and CRC-32. Equal to the stored stamp = zh/ is
// the build of this dat for this disc, untouched since.
std::string StampLine(const std::string& rel, uint32_t dat_crc, const Buf& disc, const Buf& out) {
  return fmt::format("{} dat {:08x} disc {} {:08x} out {} {:08x}\n", rel, dat_crc, disc.size(),
                     Crc32(disc.data(), disc.size()), out.size(), Crc32(out.data(), out.size()));
}

bool UpToDate(const std::filesystem::path& game_root, const std::filesystem::path& stamp_path, uint32_t dat_crc) {
  Buf stamp;
  if (!ReadFile(stamp_path, stamp) || stamp.empty()) return false;
  std::string expected;
  for (auto& t : g_targets) {
    if (t.kind == 6) continue;  // its own stamp, checked at its first open
    Buf disc, out;
    if (!ReadFile(t.out, out)) continue;  // a file the dat does not list (the stamp then differs if it should)
    if (!ReadFile(game_root / t.rel, disc)) return false;
    expected += StampLine(t.rel, dat_crc, disc, out);
  }
  if (expected.empty() || expected != std::string(stamp.begin(), stamp.end())) return false;
  for (auto& t : g_targets) {
    if (t.kind == 6) continue;
    std::error_code ec;
    t.built = std::filesystem::is_regular_file(t.out, ec);
  }
  return true;
}

// Skips one file's ops (kind 0/3: count ops; kind 4/5: count block records, each u32 block, u32 crc, u32 ops, ops;
// kind 5 has a u32 new raw size before them; kind 6: u32 header size, u32 chunk table, u32 chunks, then records of
// u32 chunk, u32 block, u32 crc, u32 ops, ops).
bool SkipOps(Reader& r, uint8_t kind, uint32_t count) {
  auto ops = [&](uint32_t n) {
    for (uint32_t o = 0; o < n && !r.bad; o++) {
      const uint8_t op = r.u8();
      if (op == 0) {
        r.take(8);
      } else {
        r.take(r.u32());
      }
    }
  };
  if (kind == 4 || kind == 5) {
    if (kind == 5) r.u32();
    for (uint32_t b = 0; b < count && !r.bad; b++) {
      r.take(8);
      ops(r.u32());
    }
  } else if (kind == 6) {
    r.take(12);
    for (uint32_t b = 0; b < count && !r.bad; b++) {
      r.take(12);
      ops(r.u32());
    }
  } else {
    ops(count);
  }
  return !r.bad;
}

// The file list of chinese.dat: paths under kGameDir, no "..", no repeats, known kinds.
bool ListTargets(const Buf& dat) {
  g_targets.clear();
  Reader r(dat);
  const uint8_t* magic = r.take(4);
  if (!magic || std::memcmp(magic, "LPZH", 4) != 0 || r.u32() != 1) return false;
  const uint32_t files = r.u32();
  r.u32();
  if (r.bad || files == 0 || files > kMaxTargets) return false;
  for (uint32_t f = 0; f < files; f++) {
    const uint8_t kind = r.u8();
    const uint16_t plen = r.u16();
    const uint8_t* pd = r.take(plen);
    Target t;
    t.src_size = r.u32();
    t.src_crc = r.u32();
    t.out_size = r.u32();
    t.out_crc = r.u32();
    const uint32_t count = r.u32();
    if (r.bad || (kind != 0 && kind != 3 && kind != 4 && kind != 5 && kind != 6)) return false;
    t.kind = kind;
    t.records = count;
    t.rec_at = r.p;
    t.rel.assign(reinterpret_cast<const char*>(pd), plen);
    if (t.rel.size() <= kGameDir.size() || t.rel.compare(0, kGameDir.size(), kGameDir) != 0 ||
        t.rel.find("..") != std::string::npos || t.rel.find('\\') != std::string::npos)
      return false;
    t.lower = Lower(t.rel);
    for (const auto& o : g_targets)
      if (o.lower == t.lower) return false;
    if (!SkipOps(r, kind, count)) return false;
    t.rec_len = r.p - t.rec_at;
    t.rec_crc = Crc32(&dat[t.rec_at], t.rec_len);
    g_targets.push_back(std::move(t));
  }
  return r.p == dat.size();
}

bool Build(const std::filesystem::path& game_root, const Buf& dat, uint32_t dat_crc) {
  Reader r(dat);
  const uint8_t* magic = r.take(4);
  if (!magic || std::memcmp(magic, "LPZH", 4) != 0 || r.u32() != 1) {
    REXLOG_ERROR("[LP3 zh] chinese.dat is not a version 1 file");
    return false;
  }
  const uint32_t files = r.u32();
  const uint32_t body_crc = r.u32();
  if (r.bad || files == 0 || files != g_targets.size() || Crc32(&dat[r.p], dat.size() - r.p) != body_crc) {
    REXLOG_ERROR("[LP3 zh] chinese.dat is damaged (crc)");
    return false;
  }
  const std::filesystem::path dir = g_package / "zh";
  const std::filesystem::path stamp_path = dir / "stamp";
  if (UpToDate(game_root, stamp_path, dat_crc)) {
    REXLOG_INFO("[LP3 zh] zh/ is up to date (stamp matches chinese.dat, the disc file and the output)");
    return true;
  }
  // A rebuild: the stamp goes first and comes back last, so an interrupted one is redone on the next boot.
  std::error_code ec;
  std::filesystem::remove(stamp_path, ec);
  for (auto& t : g_targets) {
    if (t.kind == 6) continue;  // own stamp: a changed record is rebuilt at its open, an unchanged one stays
    t.built = false;
    std::filesystem::remove(t.out, ec);
  }
  rex::lp3diag::Phase("zh build", "rebuilding zh/ from chinese.dat (a crash right after this line is the build's)");
  Key key;
  std::string stamp;
  for (uint32_t f = 0; f < files; f++) {
    const uint8_t kind = r.u8();
    const uint16_t plen = r.u16();
    const uint8_t* pd = r.take(plen);
    const uint32_t src_size = r.u32(), src_crc = r.u32(), out_size = r.u32(), out_crc = r.u32(), ops = r.u32();
    if (r.bad) {
      REXLOG_ERROR("[LP3 zh] chinese.dat is short");
      return false;
    }
    const std::string rel(reinterpret_cast<const char*>(pd), plen);
    Target* target = nullptr;
    for (auto& t : g_targets)
      if (rel == t.rel) target = &t;
    const bool package = kind == 4 || kind == 5;
    if (!target || target->built || target->kind != kind || (kind != 0 && kind != 3 && kind != 6 && !package)) {
      REXLOG_ERROR("[LP3 zh] chinese.dat names an unknown file {} (kind {})", rel, kind);
      return false;
    }
    if (kind == 6) {  // built at its first open (BuildOverlay)
      if (!SkipOps(r, kind, ops)) {
        REXLOG_ERROR("[LP3 zh] chinese.dat is short");
        return false;
      }
      continue;
    }
    Buf disc;
    if (!ReadFile(game_root / rel, disc)) {
      REXLOG_ERROR("[LP3 zh] cannot read {}", (game_root / rel).string());
      return false;
    }
    Buf plain_disc;  // kind 3: the disc file decrypted
    Shape disc_shape;
    if (kind == 3) {
      if (!key.ok) ReadKey(key);
      if (!key.ok) return false;
      if (disc.size() % 16 != 0) {
        REXLOG_ERROR("[LP3 zh] {}: {} bytes is not whole AES blocks; not this game's file", rel, disc.size());
        return false;
      }
      plain_disc = disc;
      Ecb(key, plain_disc, false);
      if (!ParseCoalesced(plain_disc, disc_shape)) disc_shape = {};
    }
    const Buf& src = kind == 3 ? plain_disc : disc;
    if (src.size() != src_size || Crc32(src.data(), src.size()) != src_crc) {
      REXLOG_ERROR("[LP3 zh] {} is not the file this chinese.dat was made for (size {}, expected {}{})", rel,
                   src.size(), src_size, kind == 3 ? "; or another key" : "");
      return false;
    }
    Buf out;
    if (package) {
      if (!RebuildPackage(rel, disc, r, ops, kind == 5, out)) return false;
    } else {
      out.reserve(out_size);
    }
    for (uint32_t o = 0; !package && o < ops && !r.bad; o++) {
      const uint8_t op = r.u8();
      if (op == 0) {
        const uint32_t off = r.u32(), len = r.u32();
        if (r.bad || uint64_t(off) + len > src.size()) {
          REXLOG_ERROR("[LP3 zh] {}: a COPY reaches past the source", rel);
          return false;
        }
        out.insert(out.end(), src.begin() + off, src.begin() + off + len);
      } else {
        const uint32_t len = r.u32();
        const uint8_t* q = r.take(len);
        if (!q) break;
        out.insert(out.end(), q, q + len);
      }
    }
    if (r.bad || out.size() != out_size || Crc32(out.data(), out.size()) != out_crc) {
      REXLOG_ERROR("[LP3 zh] {}: the rebuilt file does not check out ({} bytes, expected {})", rel, out.size(),
                   out_size);
      return false;
    }
    if (package) {
      // The shape against the disc's: same tag and block size; kind 4: same raw size and file size (the TOC's);
      // kind 5: not smaller (the dat's TOC and .uncompressed_size targets carry the new sizes).
      Package a, b;
      if (!ParsePackage(out, b) || !ParsePackage(disc, a) || a.block != b.block ||
          (kind == 4 ? (a.raw != b.raw || out.size() != disc.size()) : (b.raw < a.raw || b.end != out.size()))) {
        REXLOG_ERROR("[LP3 zh] {}: the rebuilt package's shape differs from the disc's; not used", rel);
        return false;
      }
    }
    Buf encrypted;  // kind 3: what goes to the SD
    if (kind == 3) {
      Buf& write = encrypted;
      write = out;
      // The shape against the disc's (LP2 E3: not only "it decodes"): a Coalesced with the same file count, its
      // structure ending in the last block, zeros after it, and not larger than the disc's file (LP2 E1: the game
      // may read it into a buffer sized for its own file).
      Shape shape;
      if (!ParseCoalesced(out, shape)) {
        REXLOG_ERROR("[LP3 zh] {}: the rebuilt file is not a Coalesced", rel);
        return false;
      }
      write.resize((write.size() + 15) / 16 * 16, 0);
      REXLOG_INFO("[LP3 zh] {}: {} files, structure {} bytes, file {} bytes; the disc's: {} files, structure {} bytes, "
                  "file {} bytes",
                  rel, shape.files, shape.end, write.size(), disc_shape.files, disc_shape.end, disc.size());
      if (shape.files != disc_shape.files || !shape.zero_tail || write.size() - shape.end >= 16 ||
          write.size() > disc.size()) {
        REXLOG_ERROR("[LP3 zh] {}: the rebuilt file's shape differs from the disc's; not used", rel);
        return false;
      }
      Ecb(key, write, true);
    }
    const Buf& write = kind == 3 ? encrypted : out;
    if (!WriteFile(target->out, write.data(), write.size())) {
      REXLOG_ERROR("[LP3 zh] cannot write {}", target->out.string());
      return false;
    }
    // The stamp line now (the bytes on the SD, encrypted for kind 3), then the buffers go before the read back: the
    // Startup.xxx build alone holds ~11 MB per copy.
    const std::string line = StampLine(target->rel, dat_crc, disc, write);
    const size_t written = write.size();
    Buf().swap(out);
    Buf().swap(encrypted);
    Buf().swap(plain_disc);
    Buf().swap(disc);
    // Read back what the SD holds and check it again, decrypted.
    Buf back;
    if (!ReadFile(target->out, back) || back.size() != written) {
      REXLOG_ERROR("[LP3 zh] {}: reading it back failed", target->out.string());
      std::filesystem::remove(target->out, ec);
      return false;
    }
    if (kind == 3) Ecb(key, back, false);
    const Buf& plain = back;
    Shape check;
    if (Crc32(plain.data(), out_size) != out_crc ||
        !std::all_of(plain.begin() + out_size, plain.end(), [](uint8_t c) { return c == 0; }) ||
        (kind == 3 && (!ParseCoalesced(plain, check) || check.files != disc_shape.files))) {
      REXLOG_ERROR("[LP3 zh] {}: the file read back does not check out; not used", target->out.string());
      std::filesystem::remove(target->out, ec);
      return false;
    }
    REXLOG_INFO("[LP3 zh] wrote {} ({} bytes{})", target->out.string(), back.size(),
                kind == 3 ? ", encrypted like the disc's; read back and checked" : "; read back and checked");
    stamp += line;
    target->built = true;
  }
  if (r.p != dat.size()) {
    REXLOG_ERROR("[LP3 zh] chinese.dat has {} extra bytes", dat.size() - r.p);
    for (auto& t : g_targets) t.built = false;
    return false;
  }
  if (!WriteFile(stamp_path, reinterpret_cast<const uint8_t*>(stamp.data()), stamp.size()))
    REXLOG_WARN("[LP3 zh] cannot write {}; zh/ is rebuilt on the next boot", stamp_path.string());
  return true;
}

// ---- kind 6 (T4): the .zhov of a package with a chunk table ----
bool ReadAt(FILE* f, uint64_t at, size_t n, Buf& out) {
  out.resize(n);
  return std::fseek(f, long(at), SEEK_SET) == 0 && (n == 0 || std::fread(out.data(), 1, n, f) == n);
}

void Put32Be(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

void PutLe(Buf& b, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; i++) b.push_back(uint8_t(v >> (8 * i)));
}

struct Chunk {
  uint32_t uo = 0, us = 0, bs = 0;
  uint64_t co = 0, cs = 0;
  std::vector<uint32_t> c, u;  // per block: compressed and raw size
  std::vector<uint64_t> at;    // per block: where its compressed bytes are in the disc file
  std::vector<Buf> fresh;      // per block: recompressed; empty = the disc's
};

struct Segment {
  uint64_t start, size;
  uint32_t source;  // 0 disc, 1 the .zhov (offset relative to the blobs here, made absolute when written), 2 zeros
  uint64_t offset;
};

std::string OverlayStamp(const Target& t, const Buf& zhov) {
  return fmt::format("{} rec {:08x} disc {} {:08x} zhov {} {:08x}\n", t.rel, t.rec_crc, t.src_size, t.src_crc,
                     zhov.size(), Crc32(zhov.data(), zhov.size()));
}

bool BuildOverlayLocked(Target& t) {
  const auto t0 = std::chrono::steady_clock::now();
  const std::filesystem::path disc_path = g_game_root / t.rel;
  const std::filesystem::path stamp_path = t.out.string() + ".stamp";
  // The record, from chinese.dat again (Prepare keeps only where it is): the same bytes as when the dat was listed.
  Buf rec;
  {
    FILE* df = std::fopen((g_package / "chinese.dat").string().c_str(), "rb");
    const bool ok = df && ReadAt(df, t.rec_at, t.rec_len, rec);
    if (df) std::fclose(df);
    if (!ok || Crc32(rec.data(), rec.size()) != t.rec_crc) {
      REXLOG_ERROR("[LP3 zh] {}: chinese.dat changed since the boot; this package stays in English", t.rel);
      return false;
    }
  }
  Reader r(rec);
  const uint32_t hdr = r.u32(), table = r.u32(), nch = r.u32();
  if (r.bad || nch == 0 || nch > 4096 || hdr > (64u << 20) || uint64_t(table) + 16ull * nch > hdr) {
    REXLOG_ERROR("[LP3 zh] {}: bad kind 6 record", t.rel);
    return false;
  }
  FILE* f = std::fopen(disc_path.string().c_str(), "rb");
  if (!f) {
    REXLOG_ERROR("[LP3 zh] cannot read {}", disc_path.string());
    return false;
  }
  struct Closer {
    FILE* f;
    ~Closer() { std::fclose(f); }
  } closer{f};
  std::fseek(f, 0, SEEK_END);
  const long disc_size = std::ftell(f);
  Buf head;
  if (disc_size != long(t.src_size) || !ReadAt(f, 0, hdr, head) || Crc32(head.data(), head.size()) != t.src_crc) {
    REXLOG_ERROR("[LP3 zh] {} is not the file this chinese.dat was made for (size {}, expected {})", t.rel, disc_size,
                 t.src_size);
    return false;
  }
  // Up to date: the .zhov there is the one this record made from this disc file.
  {
    Buf stamp, zhov;
    if (ReadFile(stamp_path, stamp) && ReadFile(t.out, zhov) &&
        std::string(stamp.begin(), stamp.end()) == OverlayStamp(t, zhov))
      return true;
  }
  std::error_code ec;
  std::filesystem::remove(stamp_path, ec);
  // The disc's chunks: back to back from hdr, each a compressed stream (tag, block size, compressed sum, raw sum,
  // (compressed, raw) per block, blocks).
  std::vector<Chunk> ch(nch);
  uint64_t next = hdr;
  for (uint32_t k = 0; k < nch; k++) {
    Chunk& c = ch[k];
    const uint8_t* e = &head[table + 16 * k];
    c.uo = Be32(e);
    c.us = Be32(e + 4);
    c.co = Be32(e + 8);
    c.cs = Be32(e + 12);
    Buf sub;
    if (c.co != next || c.cs < 16 || c.co + c.cs > t.src_size || !ReadAt(f, c.co, 16, sub) || Be32(&sub[0]) != kPackageTag) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} is not where the disc's table says", t.rel, k);
      return false;
    }
    c.bs = Be32(&sub[4]);
    const uint32_t csum = Be32(&sub[8]), usum = Be32(&sub[12]);
    if (c.bs == 0 || c.bs > (1u << 20) || usum != c.us || c.us == 0) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} has a bad stream header", t.rel, k);
      return false;
    }
    const size_t nb = (size_t(c.us) + c.bs - 1) / c.bs;
    Buf tab;
    if (16 + 8 * uint64_t(nb) > c.cs || !ReadAt(f, c.co + 16, 8 * nb, tab)) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} has a bad block table", t.rel, k);
      return false;
    }
    uint64_t q = c.co + 16 + 8 * nb, sum = 0;
    for (size_t i = 0; i < nb; i++) {
      const uint32_t cz = Be32(&tab[8 * i]), uz = Be32(&tab[8 * i + 4]);
      if (cz == 0 || uz != std::min<uint64_t>(c.bs, uint64_t(c.us) - uint64_t(i) * c.bs)) {
        REXLOG_ERROR("[LP3 zh] {}: chunk {} block {} has a bad size", t.rel, k, i);
        return false;
      }
      c.c.push_back(cz);
      c.u.push_back(uz);
      c.at.push_back(q);
      q += cz;
      sum += cz;
    }
    if (sum != csum || q != c.co + c.cs) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} sizes do not add up", t.rel, k);
      return false;
    }
    c.fresh.resize(nb);
    next = q;
  }
  // The records: each block rebuilt from the disc's same raw block (COPY) and the dat's bytes (LIT), then compressed.
  uint64_t last = 0;
  size_t rebuilt = 0;
  for (uint32_t n = 0; n < t.records; n++) {
    const uint32_t k = r.u32(), i = r.u32(), want_crc = r.u32(), ops = r.u32();
    const uint64_t key = uint64_t(k) << 32 | i;
    if (r.bad || k >= nch || i >= ch[k].c.size() || (n && key <= last)) {
      REXLOG_ERROR("[LP3 zh] {}: bad block record", t.rel);
      return false;
    }
    last = key;
    Chunk& c = ch[k];
    Buf packed, raw(c.u[i]);
    if (!ReadAt(f, c.at[i], c.c[i], packed) ||
        lp3x_xmem_block(packed.data(), packed.size(), raw.data(), raw.size()) != 0) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} block {} of the disc file does not decompress", t.rel, k, i);
      return false;
    }
    Buf block;
    block.reserve(raw.size());
    for (uint32_t o = 0; o < ops && !r.bad; o++) {
      if (r.u8() == 0) {
        const uint32_t off = r.u32(), len = r.u32();
        if (r.bad || uint64_t(off) + len > raw.size()) {
          REXLOG_ERROR("[LP3 zh] {}: a COPY reaches past its block", t.rel);
          return false;
        }
        block.insert(block.end(), raw.begin() + off, raw.begin() + off + len);
      } else {
        const uint32_t len = r.u32();
        const uint8_t* q = r.take(len);
        if (!q) break;
        block.insert(block.end(), q, q + len);
      }
    }
    if (r.bad || block.size() != raw.size() || Crc32(block.data(), block.size()) != want_crc) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} block {} does not check out", t.rel, k, i);
      return false;
    }
    Buf& fresh = c.fresh[i];
    if (!lp3_lzxc::Compress(block.data(), block.size(), fresh) || fresh.empty()) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} block {} does not compress", t.rel, k, i);
      return false;
    }
    if (lp3x_xmem_block(fresh.data(), fresh.size(), raw.data(), raw.size()) != 0 || raw != block) {
      REXLOG_ERROR("[LP3 zh] {}: chunk {} block {} recompressed does not decompress to itself", t.rel, k, i);
      return false;
    }
    rebuilt++;
  }
  if (r.p != rec.size()) {
    REXLOG_ERROR("[LP3 zh] {}: the record has {} extra bytes", t.rel, rec.size() - r.p);
    return false;
  }
  // The new file: the plain header (chunk table rewritten), then per chunk its new sub-header and its blocks; zeros
  // up to the size the TOC gives it. Header and sub-headers are what the record's out_crc covers.
  Buf blobs, covered;
  std::vector<Segment> segs;
  uint64_t vpos = 0;
  auto add = [&](uint64_t size, uint32_t source, uint64_t offset) {
    if (size == 0) return;
    if (!segs.empty()) {
      Segment& s = segs.back();
      if (s.source == source && (source == 2 || s.offset + s.size == offset)) {
        s.size += size;
        vpos += size;
        return;
      }
    }
    segs.push_back({vpos, size, source, offset});
    vpos += size;
  };
  std::vector<Buf> subs(nch);
  uint64_t at = hdr;
  for (uint32_t k = 0; k < nch; k++) {
    Chunk& c = ch[k];
    const size_t nb = c.c.size();
    Buf& sub = subs[k];
    sub.assign(16 + 8 * nb, 0);
    uint64_t csum = 0;
    for (size_t i = 0; i < nb; i++) {
      const uint32_t cz = c.fresh[i].empty() ? c.c[i] : uint32_t(c.fresh[i].size());
      Put32Be(&sub[16 + 8 * i], cz);
      Put32Be(&sub[16 + 8 * i + 4], c.u[i]);
      csum += cz;
    }
    Put32Be(&sub[0], kPackageTag);
    Put32Be(&sub[4], c.bs);
    Put32Be(&sub[8], uint32_t(csum));
    Put32Be(&sub[12], c.us);
    const uint64_t cs = sub.size() + csum;
    uint8_t* e = &head[table + 16 * k];
    Put32Be(e, c.uo);
    Put32Be(e + 4, c.us);
    Put32Be(e + 8, uint32_t(at));
    Put32Be(e + 12, uint32_t(cs));
    at += cs;
  }
  covered = head;
  for (const Buf& s : subs) covered.insert(covered.end(), s.begin(), s.end());
  if (Crc32(covered.data(), covered.size()) != t.out_crc || at > t.out_size) {
    REXLOG_ERROR("[LP3 zh] {}: the new header does not check out ({} bytes, room for {})", t.rel, at, t.out_size);
    return false;
  }
  Buf().swap(covered);
  blobs = head;
  add(hdr, 1, 0);
  for (uint32_t k = 0; k < nch; k++) {
    Chunk& c = ch[k];
    add(subs[k].size(), 1, blobs.size());
    blobs.insert(blobs.end(), subs[k].begin(), subs[k].end());
    for (size_t i = 0; i < c.c.size(); i++) {
      if (c.fresh[i].empty()) {
        add(c.c[i], 0, c.at[i]);
      } else {
        add(c.fresh[i].size(), 1, blobs.size());
        blobs.insert(blobs.end(), c.fresh[i].begin(), c.fresh[i].end());
      }
    }
  }
  if (vpos != at) {
    REXLOG_ERROR("[LP3 zh] {}: the segments do not add up", t.rel);
    return false;
  }
  add(uint64_t(t.out_size) - at, 2, 0);
  // .zhov: "ZHOV", u32 1, u64 size, u64 disc size, u32 segments, u32 0; per segment u64 start, u64 size, u32 source,
  // u32 0, u64 offset (in the .zhov: absolute); then the blobs. Little-endian.
  const uint64_t base = 32 + 32 * uint64_t(segs.size());
  Buf zhov;
  zhov.reserve(base + blobs.size());
  zhov.insert(zhov.end(), {'Z', 'H', 'O', 'V'});
  PutLe(zhov, 1, 4);
  PutLe(zhov, t.out_size, 8);
  PutLe(zhov, t.src_size, 8);
  PutLe(zhov, segs.size(), 4);
  PutLe(zhov, 0, 4);
  for (const Segment& s : segs) {
    PutLe(zhov, s.start, 8);
    PutLe(zhov, s.size, 8);
    PutLe(zhov, s.source, 4);
    PutLe(zhov, 0, 4);
    PutLe(zhov, s.source == 1 ? base + s.offset : s.offset, 8);
  }
  zhov.insert(zhov.end(), blobs.begin(), blobs.end());
  Buf back;
  if (!WriteFile(t.out, zhov.data(), zhov.size()) || !ReadFile(t.out, back) || back != zhov) {
    REXLOG_ERROR("[LP3 zh] {}: writing or reading back {} failed", t.rel, t.out.string());
    std::filesystem::remove(t.out, ec);
    return false;
  }
  const std::string line = OverlayStamp(t, zhov);
  if (!WriteFile(stamp_path, reinterpret_cast<const uint8_t*>(line.data()), line.size()))
    REXLOG_WARN("[LP3 zh] cannot write {}; it is rebuilt at its next open", stamp_path.string());
  const long long ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  REXLOG_INFO("[LP3 zh] {}: {} blocks rebuilt in {} chunks; .zhov {} bytes, {} segments, file {} bytes (disc {}); {} ms",
              t.rel, rebuilt, nch, zhov.size(), segs.size(), t.out_size, t.src_size, ms);
  return true;
}

bool BuildOverlay(Target& t) {
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  if (t.built) return true;
  if (t.failed) return false;
  t.built = BuildOverlayLocked(t);
  t.failed = !t.built;
  if (t.failed) REXLOG_WARN("[LP3 zh] {} stays in English (see above)", t.rel);
  return t.built;
}

void Prepare(const std::filesystem::path& game_root) {
  if (!rex::system::ChineseRequested()) return;
  const std::filesystem::path dat_path = g_package / "chinese.dat";
  Buf dat;
  if (!ReadFile(dat_path, dat)) {
    REXLOG_WARN("[LP3 zh] Chinese (Simplified) was chosen, but {} is missing; the game runs in English",
                dat_path.string());
    rex::lp3diag::Phase("zh", "chinese.dat missing: English");
    return;
  }
  if (!ListTargets(dat)) {
    g_targets.clear();
    REXLOG_ERROR("[LP3 zh] chinese.dat is damaged or names a file outside {}; the game runs in English", kGameDir);
    rex::lp3diag::Phase("zh", "chinese.dat damaged: English");
    return;
  }
  std::error_code ec;
  g_game_root = game_root;
  size_t overlays = 0;
  for (auto& t : g_targets) {
    if (t.kind == 6) {
      overlays++;
      t.out = g_package / "zh" / std::filesystem::path(t.rel + ".zhov");
    } else {
      REXLOG_INFO("[LP3 zh] chinese.dat rebuilds {}", t.rel);
      t.out = g_package / "zh" / std::filesystem::path(t.rel);
    }
    std::filesystem::create_directories(t.out.parent_path(), ec);
  }
  if (overlays) REXLOG_INFO("[LP3 zh] chinese.dat changes {} level packages (built at their first open)", overlays);
  const uint32_t dat_crc = Crc32(dat.data(), dat.size());
  g_ready = Build(game_root, dat, dat_crc);
  if (!g_ready)
    for (auto& t : g_targets) t.built = false;
  REXLOG_INFO("[LP3 zh] Chinese text {} (chinese.dat {} bytes, crc {:08x})",
              g_ready ? "on" : "off (see above); the game runs in English", dat.size(), dat_crc);
  rex::lp3diag::Phase("zh", g_ready ? "Chinese text on" : "Chinese text off (see the [LP3 zh] lines): English");
}

bool Redirect(std::string_view, const std::filesystem::path& host_path, std::filesystem::path* out) {
  const std::string root = host_path.generic_string();
  const std::string host = Lower(root);  // same length as root
  static const std::string dir = "/" + Lower(std::string(kGameDir));
  const size_t at = host.find(dir);
  if (at == std::string::npos) return false;
  // The first file opened under LostPlanetGame/ prepares zh/ (Xbox360TOC.txt, or the Coalesced and Startup).
  std::call_once(g_once, [&] { Prepare(std::filesystem::path(root.substr(0, at))); });
  if (!g_ready) return false;
  const std::string_view rel = std::string_view(host).substr(at + 1);
  for (auto& t : g_targets) {
    if (t.lower != rel) continue;
    if (t.kind == 6 && !BuildOverlay(t)) return false;
    if (!t.built) return false;
    *out = t.out;
    return true;
  }
  return false;
}

}  // namespace

// Called from OnConfigurePaths with the folder of the NRO (chinese.dat and zh/ live there). Nothing is read here: the
// language key and the key are only asked at the first open of a file under LostPlanetGame/.
void Install(const std::filesystem::path& package) {
  g_package = package;
  rex::filesystem::g_host_path_redirect = &Redirect;
}

}  // namespace lp3_zh
