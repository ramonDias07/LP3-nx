// portsetup - extrator "xex": containers de shader guardados inteiros na imagem decifrada do default.xex, mais as
// variantes recriadas por patch de um container pai. Port de shaders.py::containers() do B3 (tools\shaders.py),
// usando o decifrador de XEX do disco.cpp (sem rexglue).
//
// Receita:
//   [extract]
//   extractor = "xex"
//   xex       = "default.xex"                  # em game_root (padrao)
//   layout    = "data/b3_shader_layout.json"   # originals (lista de XXH3 hex), variants {template, slices, xor}
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <cstring>
#include <set>

#include "disco.h"
#include "plugin.h"
#include "xxh.h"

namespace ps {
namespace {

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void PutBe32(Bytes& b, uint32_t v) {
  b.push_back(uint8_t(v >> 24)); b.push_back(uint8_t(v >> 16)); b.push_back(uint8_t(v >> 8)); b.push_back(uint8_t(v));
}
uint64_t ParseHex(const std::string& s) { return std::stoull(s, nullptr, 16); }

struct ExtratorXex : Extrator {
  const char* Nome() const override { return "xex"; }

  void Executar(Contexto& ctx) override {
    const fs::path xexp = ctx.game_root / pc::P8(ctx.Texto("extract.xex", "default.xex"));
    const valor::Valor layout = LerJsonArq(ctx.Rel(ctx.Obrig("extract.layout")));
    if (!fs::is_regular_file(xexp)) pc::Erro("the game executable was not found at " + pc::U8(xexp) + " (run the input stage first)");
    Bytes xex = pc::LerArq(xexp), img;
    std::string info, e;
    if (!disco::XexImagem(xex, img, info, e)) pc::Erro("cannot decode the game executable: " + e);
    pc::Log("default.xex: %s", info.c_str());

    std::set<uint64_t> wanted;
    if (const valor::Valor* o = layout.Achar("originals"))
      for (const auto& x : *o->v) wanted.insert(ParseHex(x.s));
    std::map<uint64_t, Bytes> found;
    // \x10\x2a\x11[\x00\x01] : header >III (flags, header bytes, code bytes)
    const uint8_t* d = img.data();
    const size_t n = img.size();
    for (size_t i = 0; i + 12 <= n;) {
      const void* q = std::memchr(d + i, 0x10, n - 12 + 1 - i);
      if (!q) break;
      const size_t b = size_t(static_cast<const uint8_t*>(q) - d);
      i = b + 1;
      if (d[b + 1] != 0x2A || d[b + 2] != 0x11 || d[b + 3] > 1) continue;
      const uint64_t len = uint64_t(Be32(d + b + 4)) + Be32(d + b + 8);
      if (len < 56 || len > 65536 || len % 4 || b + len > n) continue;
      const uint64_t key = XXH3_64bits(d + b, size_t(len));
      if (wanted.count(key)) found[key] = Bytes(d + b, d + b + len);
    }
    size_t faltam = 0;
    for (uint64_t k : wanted)
      if (!found.count(k)) ++faltam;
    if (faltam)
      pc::Erro("unsupported game executable: " + std::to_string(faltam) + " required shader containers are missing from it (different game version?)");

    // Variantes: o modelo pode ser outra variante, entao resolve em rodadas.
    std::map<std::string, const valor::Valor*> pend;
    if (const valor::Valor* v = layout.Achar("variants"))
      for (const auto& kv : *v->m) pend[kv.first] = &kv.second;
    while (!pend.empty()) {
      size_t feitos = 0;
      for (auto it = pend.begin(); it != pend.end();) {
        const valor::Valor& p = *it->second;
        auto pai = found.find(ParseHex(p.Texto("template")));
        if (pai == found.end()) { ++it; continue; }
        const Bytes& t = pai->second;
        std::vector<uint32_t> words;
        for (size_t k = 0; k + 4 <= t.size(); k += 4) words.push_back(Be32(&t[k]));
        std::vector<uint32_t> var;
        for (const auto& s : *p.Achar("slices")->v) {
          const size_t ini = size_t((*s.v)[0].i), cnt = size_t((*s.v)[1].i);
          for (size_t k = ini; k < ini + cnt && k < words.size(); ++k) var.push_back(words[k]);
        }
        for (const auto& x : *p.Achar("xor")->v) {
          const size_t idx = size_t((*x.v)[0].i);
          if (idx >= var.size()) pc::Erro("shader variant " + it->first + ": patch index out of range");
          var[idx] ^= uint32_t(ParseHex((*x.v)[1].s));
        }
        Bytes src;
        for (uint32_t w : var) PutBe32(src, w);
        if (XXH3_64bits(src.data(), src.size()) != ParseHex(it->first))
          pc::Erro("shader variant " + it->first + " does not match its source recipe");
        found[ParseHex(it->first)] = std::move(src);
        it = pend.erase(it);
        ++feitos;
      }
      if (!feitos) pc::Erro("shader variant " + pend.begin()->first + ": its template is not available");
    }

    std::error_code ec;
    fs::remove_all(ctx.containers, ec);
    fs::create_directories(ctx.containers);
    for (const auto& kv : found) pc::GravarArq(ctx.containers / pc::P8(NomeContainer(kv.second)), kv.second.data(), kv.second.size());
    pc::Log("xex: %zu originals from the executable image + %zu variants = %zu containers", wanted.size(), found.size() - wanted.size(), found.size());
  }
};
PS_REGISTRAR_EXTRATOR("xex", ExtratorXex);

}  // namespace
}  // namespace ps
