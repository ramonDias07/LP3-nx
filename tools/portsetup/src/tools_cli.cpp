// portsetup - development / verification tools reachable with `portsetup --tool <name> ...` (not part of an installation):
//   --tool glsl-opt <in dir> <out dir> [jobs]        run the built-in GLSL optimiser over a folder of vs_/ps_<HASH>.glsl
//   --tool early-alpha <hlsl dir> [trials] [jobs]    run the built-in early-alpha pass over a folder of ps_*.hlsl
//   --tool compare-pak <a.pak> <b.pak> [report.txt] [dump dir]   compare two shader packages shader by shader
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <algorithm>
#include <map>
#include <regex>
#include <set>

#include "comum.h"
#include "dksh_cache.h"
#include "early_alpha.h"
#include "glsl_opt.h"
#include "xxh.h"

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

using namespace pc;

namespace ps {

namespace {

std::string Narrow(const std::wstring& w) { return U8(fs::path(w)); }

std::string ReadPy(const fs::path& p) {  // Python text mode: universal newlines
  std::string t = LerTexto(p), o;
  o.reserve(t.size());
  for (size_t i = 0; i < t.size(); ++i) {
    if (t[i] == '\r') {
      o.push_back('\n');
      if (i + 1 < t.size() && t[i + 1] == '\n') ++i;
    } else {
      o.push_back(t[i]);
    }
  }
  return o;
}

int ToolGlslOpt(const std::vector<std::wstring>& a) {
  if (a.size() < 2) return 1;
  const fs::path in = a[0], out = a[1];
  const int jobs = a.size() > 2 ? std::stoi(a[2]) : 4;
  fs::create_directories(out);
  std::vector<std::string> names;
  const std::regex re(R"((vs|ps)_[0-9A-F]{16}\.glsl)");
  for (const auto& f : fs::directory_iterator(in)) {
    std::string n = U8(f.path().filename());
    if (std::regex_match(n, re)) names.push_back(n);
  }
  std::sort(names.begin(), names.end());
  EmParalelo(names.size(), jobs, [&](size_t i) {
    const std::string& n = names[i];
    const std::string text = ReadPy(in / P8(n));
    GravarTexto(out / P8(n), GlslOptimise(text, n[0] == 'p', n.substr(3, 16)));
  });
  std::printf("glsl-opt: %zu shaders -> %s\n", names.size(), U8(out).c_str());
  return 0;
}

int ToolEarlyAlpha(const std::vector<std::wstring>& a) {
  if (a.empty()) return 1;
  const int trials = a.size() > 1 ? std::stoi(a[1]) : 24;
  const int jobs = a.size() > 2 ? std::stoi(a[2]) : 4;
  const std::string s = EarlyAlphaFolder(fs::path(a[0]), trials, jobs);
  std::printf("%s\n", s.c_str());
  return 0;
}

// ---- package reading (format: see backend_renut.cpp)
struct Pak {
  Bytes part0;
  std::vector<Bytes> parts;
  Bytes dict;
  uint32_t count = 0;
};
uint32_t G32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
uint64_t G64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }
uint16_t G16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }

struct Rec {
  uint64_t hash;
  uint8_t stage;
  uint32_t gsize;
  std::string glsl;
  std::string meta;  // the record bytes without its frame size and frame
};

std::map<uint64_t, Rec> ReadPak(const fs::path& path, uint32_t& layout, std::string& tag, uint32_t& pak_id_out, uint64_t& total_glsl) {
  Pak pk;
  Bytes p0 = LerArq(path);
  if (p0.size() < 96 || std::memcmp(p0.data(), "LP3P", 4) != 0) Erro("not a shader package: " + U8(path));
  pk.count = G32(&p0[8]);
  const uint32_t parts = G32(&p0[12]), dict_off = G32(&p0[16]), dsz = G32(&p0[20]), index_off = G32(&p0[24]), pak_id = G32(&p0[36]);
  layout = G32(&p0[56]);
  tag.assign(reinterpret_cast<const char*>(&p0[64]), 16);
  while (!tag.empty() && tag.back() == '\0') tag.pop_back();
  total_glsl = G64(&p0[80]);
  pak_id_out = pak_id;
  std::vector<Bytes> partes;
  partes.push_back(std::move(p0));
  for (uint32_t k = 1; k < parts; ++k) partes.push_back(LerArq(path.parent_path() / P8(U8(path.filename()) + std::to_string(k))));
  ZSTD_DCtx* d = ZSTD_createDCtx();
  ZSTD_DCtx_loadDictionary(d, &partes[0][dict_off], dsz);
  std::map<uint64_t, Rec> out;
  for (uint32_t i = 0; i < pk.count; ++i) {
    const uint8_t* e = &partes[0][index_off + size_t(i) * 24];
    const uint64_t h = G64(e);
    const uint32_t off = G32(e + 8), size = G32(e + 12), gsize = G32(e + 16);
    const uint16_t part = G16(e + 20);
    const uint8_t stage = e[22];
    const uint8_t* rec = &partes[part][off];
    const uint32_t fsz = G32(rec + 4), vi = G32(rec + 92), li = G32(rec + 96);
    const size_t frame_at = 136 + 8 * size_t(vi) + 20 * size_t(li);
    Rec r;
    r.hash = h;
    r.stage = stage;
    r.gsize = gsize;
    r.glsl.resize(gsize);
    const size_t got = ZSTD_decompressDCtx(d, r.glsl.data(), r.glsl.size(), rec + frame_at, fsz);
    if (ZSTD_isError(got) || got != gsize) Erro("bad record " + Hex16(h) + " in " + U8(path));
    r.meta.assign(reinterpret_cast<const char*>(rec) + 8, frame_at - 8);
    (void)size;
    out.emplace(h, std::move(r));
  }
  ZSTD_freeDCtx(d);
  return out;
}

int ToolDksh(const std::vector<std::wstring>& a) {
  if (a.size() < 6) return 1;
  BuildDkshCache(a[0], {fs::path(a[1])}, a[2], Narrow(a[3]), a[4], fs::path(a[4]).parent_path() / "dksh_tmp", std::stoi(a[5]));
  return 0;
}

int ToolCompareDksh(const std::vector<std::wstring>& a) {
  if (a.size() < 2) return 1;
  auto rd = [](const fs::path& p, std::string& head) {
    Bytes d = LerArq(p);
    if (d.size() < 24 || std::memcmp(d.data(), "BDKC", 4) != 0) Erro("not a DKSH cache: " + U8(p));
    head.assign(reinterpret_cast<const char*>(d.data()), 24);
    std::map<uint64_t, Bytes> r;
    size_t o = 24;
    while (o + 12 <= d.size()) {
      uint64_t k = G64(&d[o]);
      uint32_t s = G32(&d[o + 8]);
      if (o + 12 + s > d.size()) break;
      r[k] = Bytes(d.begin() + long(o + 12), d.begin() + long(o + 12 + s));
      o += 12 + s;
    }
    return r;
  };
  std::string ha, hb;
  auto A = rd(a[0], ha);
  auto B = rd(a[1], hb);
  size_t same = 0, diff = 0, only_a = 0, only_b = 0;
  for (auto& kv : A) {
    auto it = B.find(kv.first);
    if (it == B.end()) ++only_a;
    else if (it->second == kv.second) ++same;
    else ++diff;
  }
  for (auto& kv : B) if (!A.count(kv.first)) ++only_b;
  std::string rep = "A: " + Narrow(a[0]) + "  " + std::to_string(A.size()) + " records\nB: " + Narrow(a[1]) + "  " + std::to_string(B.size()) + " records\nheader equal: " + (ha == hb ? "yes" : "NO") +
                    "\nkeys only in A: " + std::to_string(only_a) + ", only in B: " + std::to_string(only_b) + "\nrecords with the same key: " + std::to_string(same + diff) + ", DKSH identical: " + std::to_string(same) +
                    ", different: " + std::to_string(diff) + "\n";
  std::printf("%s", rep.c_str());
  if (a.size() > 2) GravarTexto(a[2], rep);
  return 0;
}

int ToolCmpDirs(const std::vector<std::wstring>& a) {
  if (a.size() < 2) return 1;
  size_t same = 0, diff = 0, miss = 0, shown = 0;
  std::vector<std::string> names;
  for (const auto& f : fs::directory_iterator(a[0])) if (f.is_regular_file()) names.push_back(U8(f.path().filename()));
  std::sort(names.begin(), names.end());
  for (const auto& n : names) {
    const fs::path pb = fs::path(a[1]) / P8(n);
    if (!fs::is_regular_file(pb)) { ++miss; if (shown++ < 30) std::printf("MISSING %s\n", n.c_str()); continue; }
    if (LerArq(fs::path(a[0]) / P8(n)) == LerArq(pb)) ++same;
    else { ++diff; if (shown++ < 30) std::printf("DIFF %s\n", n.c_str()); }
  }
  std::printf("cmp-dirs: same=%zu diff=%zu missing=%zu (of %zu)\n", same, diff, miss, names.size());
  return diff || miss ? 2 : 0;
}

int ToolComparePak(std::vector<std::wstring> a) {
  bool subset = false;  // --subset: A is a part of B, so hashes only in B are not differences
  for (size_t i = 0; i < a.size();) { if (a[i] == L"--subset") { subset = true; a.erase(a.begin() + long(i)); } else ++i; }
  if (a.size() < 2) return 1;
  uint32_t la, lb, ida, idb;
  std::string ta, tb;
  uint64_t ga, gb;
  auto A = ReadPak(a[0], la, ta, ida, ga);
  auto B = ReadPak(a[1], lb, tb, idb, gb);
  std::string rep;
  auto line = [&](const std::string& s) { rep += s + "\n"; std::printf("%s\n", s.c_str()); };
  line("A: " + Narrow(a[0]) + "  shaders " + std::to_string(A.size()) + "  layout " + std::to_string(la) + "  tag '" + ta + "'");
  line("B: " + Narrow(a[1]) + "  shaders " + std::to_string(B.size()) + "  layout " + std::to_string(lb) + "  tag '" + tb + "'");
  size_t only_a = 0, only_b = 0, same = 0, glsl_diff = 0, meta_diff = 0, stage_diff = 0;
  std::vector<uint64_t> diffs;
  std::vector<std::string> samples;
  for (auto& kv : A) {
    auto it = B.find(kv.first);
    if (it == B.end()) { ++only_a; if (samples.size() < 20) samples.push_back("only in A: " + Hex16(kv.first)); continue; }
    const Rec& x = kv.second;
    const Rec& y = it->second;
    bool g = x.glsl == y.glsl, m = x.meta == y.meta, s = x.stage == y.stage;
    if (g && m && s) ++same;
    if (!g) { ++glsl_diff; diffs.push_back(kv.first); }
    if (!m) ++meta_diff;
    if (!s) ++stage_diff;
  }
  for (auto& kv : B) if (!A.count(kv.first)) { ++only_b; if (!subset && samples.size() < 40) samples.push_back("only in B: " + Hex16(kv.first)); }
  line("hashes only in A: " + std::to_string(only_a) + ", only in B: " + std::to_string(only_b));
  line("same shader (GLSL, table row and stage identical): " + std::to_string(same) + " of " + std::to_string(A.size()));
  line("GLSL different: " + std::to_string(glsl_diff) + ", table row different: " + std::to_string(meta_diff) + ", stage different: " + std::to_string(stage_diff));
  for (auto& s : samples) line(s);
  const size_t show = std::min<size_t>(diffs.size(), 30);
  for (size_t i = 0; i < show; ++i) line("GLSL differs: " + Hex16(diffs[i]) + (A[diffs[i]].stage == 4 ? " (ps)" : " (vs)"));
  if (a.size() > 3) {
    const fs::path dump = a[3];
    fs::create_directories(dump);
    for (size_t i = 0; i < std::min<size_t>(diffs.size(), 40); ++i) {
      GravarTexto(dump / P8(Hex16(diffs[i]) + ".A.glsl"), A[diffs[i]].glsl);
      GravarTexto(dump / P8(Hex16(diffs[i]) + ".B.glsl"), B[diffs[i]].glsl);
    }
  }
  if (a.size() > 2) GravarTexto(a[2], rep);
  return (only_a || (only_b && !subset) || glsl_diff || meta_diff || stage_diff) ? 2 : 0;
}

}  // namespace

int ToolMain(int argc, wchar_t** argv) {
  std::vector<std::wstring> a;
  for (int i = 1; i < argc; ++i) a.push_back(argv[i]);
  try {
    const std::wstring t = argc > 0 ? argv[0] : L"";
    int r = 1;
    if (t == L"glsl-opt") r = ToolGlslOpt(a);
    else if (t == L"early-alpha") r = ToolEarlyAlpha(a);
    else if (t == L"compare-pak") r = ToolComparePak(a);
    else if (t == L"cmp-dirs") r = ToolCmpDirs(a);
    else if (t == L"dksh-cache") r = ToolDksh(a);
    else if (t == L"compare-dksh") r = ToolCompareDksh(a);
    if (r == 1) std::fprintf(stderr, "usage: portsetup --tool glsl-opt <in> <out> [jobs] | early-alpha <dir> [trials] [jobs] | compare-pak <a> <b> [report] [dump dir]\n");
    return r;
  } catch (const pc::Falha& f) {
    std::fprintf(stderr, "error: %s\n", f.msg.c_str());
    return 2;
  }
}

}  // namespace ps
