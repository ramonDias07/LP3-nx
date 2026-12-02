// portsetup - DKSH variant cache writer (port of the writer of lp3-nx tools\deko3d_variant_cache.py).
// The list (data\lp3_variants.txt) names each cache record by shader and by the constants that differ from the shader's defaults,
// taken from the tested cache. A variant's text is the GLSL after glsl_opt with "#define SPIRV_CROSS_CONSTANT_ID_<id> <value>u"
// lines after its first line; the record key is FNV-1a 64 of that text (checked against the list); the DKSH is what uam makes.
// File: "BDKC", u32 1, the 16-byte compiler tag, records (u64 key, u32 size, DKSH) sorted by key.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "dksh_cache.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <sstream>

#include "comum.h"

namespace ps {
namespace {
using pc::Bytes;
void P32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void P64(Bytes& b, uint64_t v) { for (int k = 0; k < 8; ++k) b.push_back(uint8_t(v >> (8 * k))); }
uint64_t Fnv1a64(const std::string& s) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (unsigned char c : s) { h ^= c; h *= 0x100000001b3ull; }
  return h;
}
}  // namespace

void BuildDkshCache(const fs::path& list, const std::vector<fs::path>& glsl_dirs, const fs::path& uam, const std::string& tag_txt, const fs::path& outfile, const fs::path& tmp_in, int jobs) {
  if (tag_txt.size() > 15) pc::Erro("recipe error: dksh.tag has more than 15 characters");
  struct Var { uint64_t key; std::string stem, defines; };
  std::vector<Var> vars;
  {
    std::istringstream in(pc::LerTexto(list));
    std::string line;
    while (std::getline(in, line)) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      const size_t a = line.find(' '), b = line.find(' ', a + 1);
      if (a != 16) pc::Erro("the variant list " + pc::U8(list) + " has a broken line");
      Var v;
      v.key = std::stoull(line.substr(0, 16), nullptr, 16);
      v.stem = b == std::string::npos ? line.substr(a + 1) : line.substr(a + 1, b - a - 1);
      std::string rest = b == std::string::npos ? std::string() : line.substr(b + 1);
      size_t p = 0;
      while (p < rest.size()) {
        size_t c = rest.find(',', p);
        if (c == std::string::npos) c = rest.size();
        const std::string item = rest.substr(p, c - p);
        const size_t eq = item.find('=');
        if (eq == std::string::npos) pc::Erro("the variant list has a broken constant");
        v.defines += "#define SPIRV_CROSS_CONSTANT_ID_" + item.substr(0, eq) + " " + item.substr(eq + 1) + "u\n";
        p = c + 1;
      }
      vars.push_back(std::move(v));
    }
  }
  // where each shader's GLSL is
  std::map<std::string, fs::path> glsl;
  for (const auto& d : glsl_dirs)
    for (const auto& f : fs::directory_iterator(d)) glsl[pc::U8(f.path().stem())] = f.path();
  const fs::path tmp = fs::absolute(tmp_in);
  fs::create_directories(tmp);
  pc::Log("dksh cache: %zu variants, %d jobs", vars.size(), jobs);
  std::vector<Bytes> dksh(vars.size());
  std::vector<std::string> falhas(vars.size());
  std::atomic<size_t> feitos{0};
  const double t0 = pc::Agora();
  pc::EmParalelo(vars.size(), std::max(1, jobs), [&](size_t i) {
    const Var& v = vars[i];
    auto g = glsl.find(v.stem);
    if (g == glsl.end()) { falhas[i] = v.stem + ": no GLSL"; return; }
    std::string text = pc::LerTexto(g->second);
    if (!v.defines.empty()) {
      const size_t nl = text.find('\n');
      if (nl != std::string::npos) text = text.substr(0, nl + 1) + v.defines + text.substr(nl + 1);
    }
    if (Fnv1a64(text) != v.key) { falhas[i] = v.stem + ": the variant text does not give its key (a different shader text)"; return; }
    const fs::path src = tmp / pc::P8("v" + std::to_string(i) + ".glsl"), out = tmp / pc::P8("v" + std::to_string(i) + ".dksh");
    pc::GravarTexto(src, text);
    const int r = pc::Rodar(uam, {L"-s", v.stem[0] == 'v' ? L"vert" : L"frag", L"-o", out.wstring(), src.wstring()}, {});
    std::error_code ec;
    fs::remove(src, ec);
    if (r != 0 || !fs::is_regular_file(out)) { falhas[i] = v.stem + ": uam exit " + std::to_string(r); return; }
    dksh[i] = pc::LerArq(out);
    fs::remove(out, ec);
    const size_t n = ++feitos;
    if (n % 2000 == 0) pc::Log("dksh cache: %zu of %zu (%.0f s)", n, vars.size(), pc::Agora() - t0);
  });
  size_t nf = 0;
  for (auto& f : falhas) if (!f.empty() && nf++ < 5) pc::Log("  %s", f.c_str());
  if (nf) pc::Erro(std::to_string(nf) + " cache variants did not compile");
  std::vector<size_t> ord(vars.size());
  for (size_t i = 0; i < ord.size(); ++i) ord[i] = i;
  std::sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return vars[a].key < vars[b].key; });
  Bytes out;
  const char magic[4] = {'B', 'D', 'K', 'C'};
  out.insert(out.end(), magic, magic + 4);
  P32(out, 1);
  Bytes tag(16, 0);
  std::memcpy(tag.data(), tag_txt.data(), tag_txt.size());
  out.insert(out.end(), tag.begin(), tag.end());
  for (size_t i : ord) {
    if (dksh[i].size() < 64 || std::memcmp(dksh[i].data(), "DKSH", 4) != 0) pc::Erro("uam made no DKSH for " + vars[i].stem);
    P64(out, vars[i].key);
    P32(out, uint32_t(dksh[i].size()));
    out.insert(out.end(), dksh[i].begin(), dksh[i].end());
  }
  pc::GravarArq(outfile, out.data(), out.size());
  std::error_code ec;
  fs::remove_all(tmp, ec);
  pc::Log("dksh cache: %zu variants, %.1f MB written in %.0f s", vars.size(), double(out.size()) / 1048576.0, pc::Agora() - t0);
}

}  // namespace ps
