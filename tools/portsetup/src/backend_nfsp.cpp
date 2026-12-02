// portsetup - backend "nfsp" (Budokai 3, renderizador Deko): b3_shaders.nfsp + shadercache_dksh.bin.
// Port de tools\shaders.py (build_shaders, write_library, write_cache, reduced_dof, vertex_probe) e convert_dksh.py do B3.
//
// Cadeia: containers -> XenosRecomp (SPIR-V, por perfil de codegen do layout) -> SPIRV-Cross -> ConverterGlslDeko ->
// (ligacao dos slots de textura do jogo) -> uam (DKSH) -> biblioteca NFSP + cache NFDK.
//
// Receita:
//   [translate]
//   backend       = "nfsp"
//   xenosrecomp   = "tools/XenosRecomp.exe"     # precisa de dxcompiler.dll ao lado
//   shader_common = "data/shader_common_b3.h"
//   spirv_cross   = "tools/spirv-cross.exe"
//   uam           = "tools/uam.exe"
//   layout        = "data/b3_shader_layout.json"  # codegen {profiles, shaders}, vertex_probes
//   [pack]
//   library       = "b3_shaders.nfsp"
//   cache         = "shadercache_dksh.bin"
//   texture_prefix = "b3_guest_texture"
//   compiler_id   = "uam 1.1.0 + ..."           # texto cujo XXH3 e o id do compilador do cache (igual ao do NRO)
//   dof_shader    = "63E1987853442D42"          # opcional: pixel shader de DOF reduzido (variante 0x10000000)
//   dof_variant   = 0x10000000
//   probe_variant = 0x20000000
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <algorithm>
#include <cstring>
#include <mutex>
#include <regex>
#include <set>

#include "glslconv.h"
#include "nfdk.h"
#include "plugin.h"
#include "xxh.h"

namespace ps {
namespace {

uint64_t ParseHex(const std::string& s) { return std::stoull(s, nullptr, 16); }
uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

bool EhPalavra(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// ---- B3: ligacao dos slots de textura (convert_dksh.py::bind_guest_texture_slots) -----------------------------------
std::string BindGuestTextureSlots(const std::string& text, const std::string& prefix) {
  const size_t mpos = text.find(" texb=");
  if (mpos == std::string::npos) return text;
  size_t mend = mpos + 6;
  while (mend < text.size() && !std::isspace((unsigned char)text[mend])) ++mend;
  const std::string meta_val = text.substr(mpos + 6, mend - mpos - 6);
  struct E { int binding, tex, samp; };
  std::vector<E> entries;
  {
    size_t a = 0;
    while (a <= meta_val.size()) {
      size_t b = meta_val.find(',', a);
      if (b == std::string::npos) b = meta_val.size();
      const std::string item = meta_val.substr(a, b - a);
      int x = 0, y = 0, z = 0;
      if (std::sscanf(item.c_str(), "%d:%d:%d", &x, &y, &z) != 3) throw GlslNaoSuportado{"bad texb entry"};
      entries.push_back({x, y, z});
      a = b + 1;
    }
  }
  std::map<int, std::vector<std::pair<int, int>>> by_slot;
  std::map<int, int> remap;
  for (const auto& e : entries) {
    const int slot = e.tex / 4 % 32;
    if (e.tex % 4 || e.tex >= 384 || slot >= 16) throw GlslNaoSuportado{"unsupported B3 texture binding " + std::to_string(e.binding) + ": " + std::to_string(e.tex)};
    if (e.samp != 384 + 4 * slot && e.samp != 65535)
      throw GlslNaoSuportado{"B3 texture " + std::to_string(slot) + " uses a separate sampler: " + std::to_string(e.samp)};
    by_slot[slot].push_back({e.binding, e.samp});
    remap[e.binding] = slot;
  }
  // Declaracoes: ^layout\(binding = (\d+)\) uniform (\w+) dk_tex_b\d+;\n  (unifica as de mesmo slot, conferindo o tipo)
  std::map<int, std::string> declarations;
  static const std::regex decl(R"(^layout\(binding = (\d+)\) uniform (\w+) dk_tex_b\d+;$)");
  std::string out;
  size_t p = 0;
  while (p < text.size()) {
    size_t nl = text.find('\n', p);
    const bool tem_nl = nl != std::string::npos;
    if (!tem_nl) nl = text.size();
    const std::string line = text.substr(p, nl - p);
    std::smatch m;
    if (tem_nl && std::regex_match(line, m, decl)) {
      const int binding = std::stoi(m[1]);
      const std::string st = m[2];
      auto r = remap.find(binding);
      if (r == remap.end()) throw GlslNaoSuportado{"texture binding " + std::to_string(binding) + " has no slot"};
      const int slot = r->second;
      auto d = declarations.find(slot);
      if (d != declarations.end()) {
        if (d->second != st) throw GlslNaoSuportado{"conflicting sampler types for B3 texture " + std::to_string(slot)};
      } else {
        declarations[slot] = st;
        out += "layout(binding = " + std::to_string(slot) + ") uniform " + st + " " + prefix + "_" + std::to_string(slot) + ";\n";
      }
    } else {
      out += line;
      if (tem_nl) out += '\n';
    }
    p = nl + 1;
  }
  if (declarations.size() != by_slot.size()) throw GlslNaoSuportado{"missing GLSL declarations for B3 texture slots"};
  // \bdk_tex_b(\d+)\b -> prefix_slot
  std::string res;
  const std::string key = "dk_tex_b";
  size_t i = 0;
  while (i < out.size()) {
    const size_t f = out.find(key, i);
    if (f == std::string::npos) { res += out.substr(i); break; }
    size_t e = f + key.size();
    while (e < out.size() && std::isdigit((unsigned char)out[e])) ++e;
    const bool ok = e > f + key.size() && (f == 0 || !EhPalavra(out[f - 1])) && (e >= out.size() || !EhPalavra(out[e]));
    res += out.substr(i, f - i);
    if (ok) res += prefix + "_" + std::to_string(remap.at(std::stoi(out.substr(f + key.size(), e - f - key.size()))));
    else res += out.substr(f, e - f);
    i = e;
  }
  std::string mappings;
  for (const auto& kv : by_slot) {
    int menor = INT32_MAX;
    for (const auto& a : kv.second) menor = std::min(menor, a.second);
    mappings += (mappings.empty() ? "" : ",") + std::to_string(kv.first) + ":" + std::to_string(kv.first * 4) + ":" + std::to_string(menor);
  }
  const size_t at = res.find(" texb=" + meta_val);
  if (at == std::string::npos) throw GlslNaoSuportado{"texb metadata lost"};
  res.replace(at, 6 + meta_val.size(), " texb=" + mappings);
  return res;
}

// ---- DOF reduzido (shaders.py::reduced_dof) --------------------------------------------------------------------------
// "texture(PREFIX_N, <args>)SUFIXO": args = ate o primeiro ')' sem par, com no maximo um nivel de parenteses.
struct Amostra { size_t inicio, fim; std::string arg; };
bool AcharAmostra(const std::string& g, size_t desde, const std::string& cabeca, const std::string& sufixo, bool fronteira, Amostra& r) {
  size_t at = desde;
  while ((at = g.find(cabeca, at)) != std::string::npos) {
    size_t i = at + cabeca.size();
    int depth = 0;
    bool falhou = false;
    for (; i < g.size(); ++i) {
      if (g[i] == '(') { if (++depth > 1) { falhou = true; break; } }
      else if (g[i] == ')') { if (depth == 0) break; --depth; }
    }
    if (!falhou && i < g.size() && g.compare(i + 1, sufixo.size(), sufixo) == 0) {
      const size_t fim = i + 1 + sufixo.size();
      if (!fronteira || fim >= g.size() || !EhPalavra(g[fim])) {
        r = {at, fim, g.substr(at + cabeca.size(), i - at - cabeca.size())};
        return true;
      }
    }
    ++at;
  }
  return false;
}

std::string ReducedDof(const std::string& glsl, const std::string& prefix) {
  std::vector<Amostra> taps;
  for (size_t pos = 0;;) {
    Amostra a;
    if (!AcharAmostra(glsl, pos, "texture(" + prefix + "_0, ", ".xyz", false, a)) break;
    taps.push_back(a);
    pos = a.fim;
  }
  if (taps.size() != 9) throw GlslNaoSuportado{"The original blur shader no longer matches its nine-sample pattern"};
  const size_t nl = glsl.rfind('\n', taps[0].inicio);
  const size_t start = nl == std::string::npos ? 0 : nl + 1;
  const size_t semi = glsl.find(";\n", taps.back().fim);
  if (semi == std::string::npos) throw GlslNaoSuportado{"The original blur shader no longer matches its nine-sample pattern"};
  const size_t end = semi + 2;
  const std::string stmt = glsl.substr(start, end - start);
  static const std::regex head(R"(^    vec3 (_\d+) = vec3\()");
  std::smatch m;
  Amostra center;
  if (!std::regex_search(stmt, m, head) || stmt.size() < 4 || stmt.compare(stmt.size() - 3, 3, ");\n") != 0 ||
      !AcharAmostra(glsl, 0, "texture(" + prefix + "_1, ", ".x", true, center))
    throw GlslNaoSuportado{"The original blur shader no longer matches its nine-sample pattern"};
  const std::string pad = "    ", name = m[1];
  std::vector<std::string> axial;
  for (size_t k = 5; k < 9; ++k) axial.push_back("texture(" + prefix + "_0, " + taps[k].arg + ").xyz");
  const std::string block = pad + "// Keep the game's depth-dependent radius and center. Use the center\n" +
                            pad + "// and four full-radius axial taps, with weights that preserve DC gain.\n" +
                            pad + "vec3 " + name + " = (texture(" + prefix + "_0, " + center.arg + ").xyz * 0.2\n" +
                            pad + "           + (" + axial[0] + "\n" + pad + "           + " + axial[1] + "\n" + pad + "           + " + axial[2] +
                            "\n" + pad + "           + " + axial[3] + ") * 0.2);\n";
  return glsl.substr(0, start) + block + glsl.substr(end);
}

// ---- sonda de vertices (shaders.py::vertex_probe) --------------------------------------------------------------------
std::string VertexProbe(const std::string& glsl, const Bytes& c) {
  auto rd = [&](size_t o) -> uint32_t {
    if (o + 4 > c.size()) throw GlslNaoSuportado{"container too short for the probe tables"};
    return Be32(&c[o]);
  };
  const uint32_t header = rd(24);
  const size_t table = size_t(header) + 36 + 4 * (size_t(rd(header + 24)) + rd(header + 28));
  std::map<int, std::string> dense;
  static const std::map<int, std::string> sem = {{5, "TEXCOORD"}, {10, "COLOR"}, {11, "FOG"}, {3, "NORMAL"}, {6, "TANGENT"}, {7, "BINORMAL"}};
  for (uint32_t i = 0, n = rd(header + 32); i < n; ++i) {
    const uint32_t desc = rd(table + 4 * size_t(i));
    auto s = sem.find(int((desc >> 4) & 15));
    if (s == sem.end()) continue;
    const std::string output = "out_var_" + s->second + std::to_string(desc & 15);
    if (glsl.find("out vec4 " + output + ";") != std::string::npos) dense[int((desc >> 8) & 15)] = output;
  }
  // O export de posicao antes da transformacao XY opcional do host: o ramo else e o export Xenos cru em ordem XYZW.
  static const std::regex pos(R"(else\s*\{\s*(_\d+) = (_\d+(?:\.\w+)?);\s*\}\s*gl_Position = \1;)");
  std::vector<std::string> positions;
  for (auto it = std::sregex_iterator(glsl.begin(), glsl.end(), pos); it != std::sregex_iterator(); ++it) positions.push_back((*it)[2]);
  const size_t nl = glsl.find('\n');
  if (nl == std::string::npos) throw GlslNaoSuportado{"A probed vertex shader no longer has the expected shape"};
  const std::string version = glsl.substr(0, nl), body = glsl.substr(nl + 1);
  size_t fim = body.size();
  while (fim > 0 && std::isspace((unsigned char)body[fim - 1])) --fim;
  static const std::regex ret(R"(\breturn\s*;)");
  if (positions.size() != 1 || std::regex_search(glsl, ret) || fim == 0 || body[fim - 1] != '}')
    throw GlslNaoSuportado{"A probed vertex shader no longer has the expected shape"};
  const std::string declaration =
      "\nstruct B3VertexProbe {\n    uvec4 marker;\n    vec4 exports[17];\n};\nlayout(std430, binding = 13) buffer B3ProbeStorage { B3VertexProbe b3_probe[8]; };\n";
  std::string lines = "    uint b3_id = uint(gl_VertexID);\n    if (b3_id < 8u) {\n        b3_probe[b3_id].exports[16] = " + positions[0] + ";";
  uint32_t mask = 0x10000;
  for (const auto& kv : dense) {
    lines += "\n        b3_probe[b3_id].exports[" + std::to_string(kv.first) + "] = " + kv.second + ";";
    mask |= 1u << kv.first;
  }
  lines += "\n        b3_probe[b3_id].marker = uvec4(0x42335653u, " + std::to_string(mask) + "u, b3_id, 0u);\n    }\n}";
  return version + "\n" + declaration + body.substr(0, fim - 1) + lines + "\n";
}

struct Item { std::string stem, status, info; };

struct BackendNfsp : Backend {
  const char* Nome() const override { return "nfsp"; }

  // Containers do disco: {chave -> bytes}. Os nomes sao {vs,ps}_<CHAVE>.bin.
  static std::map<uint64_t, Bytes> Carregar(const Contexto& ctx) {
    std::map<uint64_t, Bytes> r;
    for (const auto& f : fs::directory_iterator(ctx.containers)) {
      const std::string n = pc::U8(f.path().filename());
      if (n.size() != 3 + 16 + 4 || n.substr(n.size() - 4) != ".bin") continue;
      r[ParseHex(n.substr(3, 16))] = pc::LerArq(f.path());
    }
    if (r.empty()) pc::Erro("no shader containers found (run the extract stage first)");
    return r;
  }

  void Traduzir(Contexto& ctx) override {
    const fs::path xeno = ctx.Ferramenta("translate.xenosrecomp"), common = ctx.Ferramenta("translate.shader_common");
    const fs::path scross = ctx.Ferramenta("translate.spirv_cross"), uam = ctx.Ferramenta("translate.uam");
    const valor::Valor layout = LerJsonArq(ctx.Rel(ctx.Obrig("translate.layout")));
    const std::string prefix = ctx.Texto("pack.texture_prefix", "b3_guest_texture");
    const auto shaders = Carregar(ctx);

    // Perfis de codegen: cada container usa os switches da revisao do tradutor que gerou o modulo da biblioteca testada.
    std::map<uint64_t, std::string> profile_of;
    const valor::Valor* cg = layout.Achar("codegen");
    if (cg) {
      if (const valor::Valor* sh = cg->Achar("shaders"))
        for (const auto& kv : *sh->m)
          for (const auto& k : *kv.second.v) {
            const uint64_t key = ParseHex(k.s);
            if (!shaders.count(key) || profile_of.count(key)) pc::Erro("recipe layout error: bad codegen entry for shader " + k.s);
            profile_of[key] = kv.first;
          }
    }
    std::map<std::string, std::vector<uint64_t>> groups;
    for (const auto& kv : shaders) {
      auto p = profile_of.find(kv.first);
      groups[p == profile_of.end() ? "default" : p->second].push_back(kv.first);
    }
    const fs::path spirv = ctx.work / "spirv";
    std::error_code ec;
    fs::remove_all(ctx.work / "nfsp", ec);
    fs::remove_all(spirv, ec);
    fs::create_directories(spirv);
    for (const auto& g : groups) {
      const fs::path in = ctx.work / "nfsp" / "containers" / pc::P8(g.first);
      fs::create_directories(in);
      for (uint64_t key : g.second) pc::GravarArq(in / pc::P8(pc::Hex16(key) + ".bin"), shaders.at(key).data(), shaders.at(key).size());
    }
    pc::Log("prepared %zu shader containers in %zu codegen profile(s)", shaders.size(), groups.size());

    for (const auto& g : groups) {
      const fs::path hlsl = ctx.work / "nfsp" / "hlsl" / pc::P8(g.first);
      fs::create_directories(hlsl);
      pc::Ambiente amb;
      amb.sem_banjo = true;
      amb.definir.push_back({L"BANJO_DEKO3D_SPIRV_DIR", spirv.wstring()});
      if (cg)
        if (const valor::Valor* pr = cg->Caminho("profiles." + g.first))
          if (pr->tipo == valor::Valor::Mapa)
            for (const auto& kv : *pr->m) amb.definir.push_back({pc::P8(kv.first).wstring(), pc::P8(kv.second.s).wstring()});
      const fs::path log = ctx.logs / ("xenosrecomp_" + g.first + ".log");
      const int r = pc::Rodar(xeno, {(ctx.work / "nfsp" / "containers" / pc::P8(g.first)).wstring(),
                                     (ctx.work / "nfsp" / ("shader_translations_" + g.first + ".cpp")).wstring(), common.wstring(), hlsl.wstring()},
                              log, INFINITE, &amb);
      if (r != 0) pc::Erro("XenosRecomp failed (exit code " + std::to_string(r) + "). See " + pc::U8(log));
    }
    size_t n_spv = 0;
    for (const auto& f : fs::directory_iterator(spirv)) n_spv += f.path().extension() == ".spv";
    if (n_spv != shaders.size()) pc::Erro("XenosRecomp produced " + std::to_string(n_spv) + " SPIR-V modules for " + std::to_string(shaders.size()) + " containers (see work\\logs)");
    pc::Log("XenosRecomp: %zu SPIR-V modules", n_spv);

    // SPIR-V -> GLSL (SPIRV-Cross + conversao) -> DKSH (uam)
    const fs::path vkdir = ctx.work / "nfsp" / "vk", dksh = ctx.work / "nfsp" / "dksh";
    fs::create_directories(vkdir);
    fs::create_directories(dksh);
    std::vector<fs::path> spvs;
    for (const auto& f : fs::directory_iterator(spirv))
      if (f.path().extension() == ".spv") spvs.push_back(f.path());
    std::sort(spvs.begin(), spvs.end(), [](const fs::path& a, const fs::path& b) { return pc::Minusc(pc::U8(a.filename())) < pc::Minusc(pc::U8(b.filename())); });
    std::vector<Item> res(spvs.size());
    std::atomic<size_t> feitos{0};
    pc::EmParalelo(spvs.size(), ctx.jobs, [&](size_t i) {
      const fs::path& spv = spvs[i];
      const std::string stem = pc::U8(spv.stem());
      const std::string stage = stem.rfind("vs_", 0) == 0 ? "vert" : "frag";
      const fs::path vk = vkdir / pc::P8(stem + ".vk.glsl"), glsl = dksh / pc::P8(stem + ".glsl"), bin = dksh / pc::P8(stem + ".dksh");
      const fs::path logt = ctx.logs / "tools" / pc::P8(stem + ".log");
      int r = pc::Rodar(scross, {spv.wstring(), L"--version", L"460", L"--vulkan-semantics", L"--relax-nan-checks", L"--output", vk.wstring()}, logt);
      if (r != 0) { res[i] = {stem, "spirv-cross", "exit " + std::to_string(r)}; return; }
      try {
        std::string text = ConverterGlslDeko(pc::LerTexto(vk), stage, {{5, 0}, {6, 1}, {7, 2}}, true);
        if (stage == "frag") text = BindGuestTextureSlots(text, prefix);
        pc::GravarTexto(glsl, text);
      } catch (const GlslNaoSuportado& e) {
        res[i] = {stem, "glsl-convert", e.msg.substr(0, 300)};
        return;
      }
      std::error_code e2;
      fs::remove(bin, e2);
      r = pc::Rodar(uam, {L"-s", pc::P8(stage).wstring(), L"-o", bin.wstring(), glsl.wstring()}, logt);
      if (r != 0 || !fs::is_regular_file(bin)) { res[i] = {stem, "uam", "exit " + std::to_string(r) + " (see work\\logs\\tools\\" + stem + ".log)"}; return; }
      res[i] = {stem, "ok", ""};
      fs::remove(vk, e2);
      const size_t f = ++feitos;
      if (f % 25 == 0) pc::Log("  %zu/%zu shaders converted", f, spvs.size());
    });
    std::map<std::string, int> contagem;
    for (const auto& r : res) ++contagem[r.status];
    size_t ruins = 0;
    for (const auto& r : res)
      if (r.status != "ok") {
        if (ruins++ < 10) pc::Log("  %s: %s %s", r.stem.c_str(), r.status.c_str(), r.info.c_str());
      }
    if (ruins) pc::Erro(std::to_string(ruins) + " shaders failed to convert (" + (contagem.count("uam") ? "uam" : "SPIRV-Cross/GLSL") + "). See the log.");
    pc::Log("shaders=%zu all converted to DKSH", spvs.size());
  }

  void Empacotar(Contexto& ctx) override {
    const fs::path uam = ctx.Ferramenta("translate.uam");
    const valor::Valor layout = LerJsonArq(ctx.Rel(ctx.Obrig("translate.layout")));
    const std::string prefix = ctx.Texto("pack.texture_prefix", "b3_guest_texture");
    const auto shaders = Carregar(ctx);
    const fs::path spirv = ctx.work / "spirv", dksh = ctx.work / "nfsp" / "dksh";
    fs::create_directories(ctx.saida);

    // ---- biblioteca NFSP (write_library)
    {
      Bytes body;
      auto p32 = [&](Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); };
      auto p64 = [&](Bytes& b, uint64_t v) { for (int k = 0; k < 8; ++k) b.push_back(uint8_t(v >> (8 * k))); };
      for (const auto& kv : shaders) {
        const Bytes& source = kv.second;
        const std::string stage = source[3] == 1 ? "vs" : "ps";
        const Bytes spv = pc::LerArq(spirv / pc::P8(stage + "_" + pc::Hex16(kv.first) + ".spv"));
        if (spv.size() < 4 || std::memcmp(spv.data(), "\x03\x02\x23\x07", 4) != 0 || spv.size() % 4)
          pc::Erro("invalid SPIR-V module for " + pc::Hex16(kv.first));
        p32(body, uint32_t(source.size()));
        p32(body, uint32_t(spv.size() / 4));
        p64(body, kv.first);
        body.insert(body.end(), source.begin(), source.end());
        body.insert(body.end(), spv.begin(), spv.end());
      }
      Bytes out(reinterpret_cast<const uint8_t*>("NFSSPV\0\0"), reinterpret_cast<const uint8_t*>("NFSSPV\0\0") + 8);
      p32(out, 1);
      p32(out, uint32_t(shaders.size()));
      p64(out, XXH3_64bits(body.data(), body.size()));
      out.insert(out.end(), body.begin(), body.end());
      pc::GravarArq(ctx.saida / pc::P8(ctx.Obrig("pack.library")), out.data(), out.size());
    }

    // ---- cache NFDK (write_cache)
    nfdk::Cache records;
    std::vector<fs::path> spvs;
    for (const auto& f : fs::directory_iterator(spirv))
      if (f.path().extension() == ".spv") spvs.push_back(f.path());
    std::sort(spvs.begin(), spvs.end(), [](const fs::path& a, const fs::path& b) { return pc::Minusc(pc::U8(a.filename())) < pc::Minusc(pc::U8(b.filename())); });
    auto digest = [](const Bytes& b) { return uint64_t(XXH3_64bits(b.data(), b.size())); };
    for (const auto& p : spvs) {
      const std::string stem = pc::U8(p.stem());
      const bool vs = stem.rfind("vs_", 0) == 0;
      const nfdk::Chave k{digest(pc::LerArq(p)), 0, vs ? 0xFFFFFFFFu : 0u};
      const Bytes bin = pc::LerArq(dksh / pc::P8(stem + ".dksh"));
      auto it = records.find(k);
      if (bin.size() < 4 || std::memcmp(bin.data(), "DKSH", 4) != 0 || (it != records.end() && it->second != bin))
        pc::Erro("invalid or conflicting shader in the cache: " + stem);
      records.emplace(k, bin);
    }
    const std::string dof = ctx.Texto("pack.dof_shader");
    if (!dof.empty()) {
      const uint32_t dof_variant = uint32_t(ctx.rec->Inteiro("pack.dof_variant", 0x10000000));
      const std::string stem = "ps_" + dof;
      const std::string text = ReducedDof(pc::LerTexto(dksh / pc::P8(stem + ".glsl")), prefix);
      const fs::path g = dksh / "ps_dof_leve.glsl", b = dksh / "ps_dof_leve.dksh";
      pc::GravarTexto(g, text);
      const int r = pc::Rodar(uam, {L"-s", L"frag", L"-o", b.wstring(), g.wstring()}, ctx.logs / "tools" / "ps_dof_leve.log");
      if (r != 0 || !fs::is_regular_file(b)) pc::Erro("uam failed on the reduced depth-of-field shader");
      records[nfdk::Chave{digest(pc::LerArq(spirv / pc::P8(stem + ".spv"))), 0, dof_variant}] = pc::LerArq(b);
    }
    if (const valor::Valor* pr = layout.Achar("vertex_probes")) {
      const uint32_t probe_variant = uint32_t(ctx.rec->Inteiro("pack.probe_variant", 0x20000000));
      for (const auto& k : *pr->v) {
        const uint64_t key = ParseHex(k.s);
        const std::string stem = "vs_" + pc::Hex16(key);
        auto sh = shaders.find(key);
        if (sh == shaders.end()) pc::Erro("recipe layout error: vertex probe " + k.s + " is not a known shader");
        const fs::path g = dksh / pc::P8(stem + ".probe.glsl"), b = dksh / pc::P8(stem + ".probe.dksh");
        try {
          pc::GravarTexto(g, VertexProbe(pc::LerTexto(dksh / pc::P8(stem + ".glsl")), sh->second));
        } catch (const GlslNaoSuportado& e) {
          pc::Erro("the shader data does not match this game version: " + e.msg);
        }
        const int r = pc::Rodar(uam, {L"-s", L"vert", L"-o", b.wstring(), g.wstring()}, ctx.logs / "tools" / pc::P8(stem + ".probe.log"));
        if (r != 0 || !fs::is_regular_file(b)) pc::Erro("uam failed on the probe of " + stem);
        records[nfdk::Chave{digest(pc::LerArq(spirv / pc::P8(stem + ".spv"))), 0, probe_variant}] = pc::LerArq(b);
      }
    }
    const std::string cid = ctx.Obrig("pack.compiler_id");
    const uint64_t compiler_id = XXH3_64bits(cid.data(), cid.size());
    const Bytes cache = nfdk::Montar(compiler_id, records);
    pc::GravarArq(ctx.saida / pc::P8(ctx.Obrig("pack.cache")), cache.data(), cache.size());
    pc::Log("built %zu shader entries, with %zu precompiled Deko cache entries", shaders.size(), records.size());
  }
};
PS_REGISTRAR_BACKEND("nfsp", BackendNfsp);

}  // namespace
}  // namespace ps
