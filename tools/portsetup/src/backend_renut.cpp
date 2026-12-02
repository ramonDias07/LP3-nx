// portsetup - backend "renut-pak" (ports na base renut_nx: Lost Planet 3, e os proximos): shaders_all.pak.
// Port de tools\lp3_shaders_all.ps1 (lotes de XenosRecomp) + tools\deko3d_shaders.py (SPIR-V -> GLSL) + tools\lp3_shader_pak.py
// (formato .pak com zstd). Formato do .pak: veja o cabecalho de lp3_shader_pak.py e docs\diag\shader-pak.md do lp3-nx.
//
// Cadeia por lote de `batch_size` containers (ordem alfabetica):
//   1. [early_alpha] XenosRecomp com BANJO_HLSL_DUMP_ONLY=1 grava o HLSL; a ferramenta early_alpha reescreve os pixel shaders
//      (copia "early alpha"); XenosRecomp de novo com BANJO_HLSL_OVERRIDE usa o texto reescrito.
//   2. XenosRecomp com BANJO_DEKO3D_SPIRV_DIR: SPIR-V + shader_cache_deko3d.cpp (tabela layout 7: entradas, entradas de
//      vertice, literais).
//   3. SPIRV-Cross + ConverterGlslDeko (palavras de sampler em forma de handle) -> glsl\.
//   4. [glsl_opt] otimizador de GLSL -> glsl_opt\.
// No fim os lotes viram o .pak (dicionario zstd treinado numa amostra do GLSL, indice ordenado por hash, partes < 4 GiB).
//
// Passos 1 e 4: portes em C++ dentro do programa (early_alpha.cpp = renut_early_alpha.py + early_alpha.py; glsl_opt_*.cpp =
// deko3d_glsl_opt.py), ligados com `translate.early_alpha = "builtin"` e `translate.glsl_opt = "builtin"`. Tambem aceitam um
// programa externo (`tools/early_alpha.exe <pasta com os ps_*.hlsl>`, `tools/glsl_opt.exe --in <glsl> --out <glsl_opt> --jobs N`).
// Sem nenhuma das duas chaves o pacote sai SEM a copia early-alpha e com o GLSL sem otimizar (aviso no log): nao e o testado.
// Receita:
//   [translate]  backend = "renut-pak"; xenosrecomp, shader_common, spirv_cross; opcionais early_alpha, glsl_opt;
//                batch_size = 6000; tries = 2
//   [pack]       pak = "shaders_all.pak"; tag = "lp3pak-renut7-1"; layout = 7; level = 19; dict_size = 131072;
//                dict_samples = 4000; part_limit = 4000000000; expect = 0 (numero de shaders; 0 = qualquer)
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <algorithm>
#include <array>
#include <cstring>
#include <atomic>
#include <regex>
#include <sstream>
#include <set>

#include "cripto.h"
#include "dksh_cache.h"
#include "early_alpha.h"
#include "glsl_opt.h"
#include "glslconv.h"
#include "plugin.h"
#include "xxh.h"

#define ZSTD_STATIC_LINKING_ONLY
#define ZDICT_STATIC_LINKING_ONLY
#include "zdict.h"
#include "zstd.h"

namespace ps {
namespace {

constexpr size_t kHeader = 96, kPartHeader = 32, kIndex = 24, kRecord = 136, kInput = 8, kLiteral = 20;
constexpr uint64_t kFat32Max = 0xFFFFFFFFull;
// Limites do leitor do NRO (lp3_shader_pak.cpp OpenPak): uma entrada alem disso e o pacote inteiro e recusado.
constexpr uint32_t kMaxRecord = 4u << 20, kMaxGlsl = 16u << 20;
constexpr uint32_t kMaxCount = 1u << 22, kMaxParts = 64, kMaxDict = 4u << 20;

void P16(Bytes& b, uint16_t v) { for (int k = 0; k < 2; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void P32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void P64(Bytes& b, uint64_t v) { for (int k = 0; k < 8; ++k) b.push_back(uint8_t(v >> (8 * k))); }
uint32_t G32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
uint64_t G64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }
uint16_t G16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }

struct Entrada {
  uint64_t hash = 0;
  uint32_t nums[20] = {};  // specConstantsMask, vertexFetchMemoryMask, textureFetchMask, memExport[8], float[8], shaderFlags
  std::vector<std::array<uint32_t, 7>> inputs;
  std::vector<std::array<uint32_t, 5>> literals;
  uint8_t stage = 0;       // 0 vertex, 4 fragment
  fs::path glsl;
};

std::vector<uint64_t> Numeros(const std::string& linha) {
  static const std::regex re(R"(0x[0-9A-Fa-f]+|\d+)");
  std::vector<uint64_t> r;
  for (auto it = std::sregex_iterator(linha.begin(), linha.end(), re); it != std::sregex_iterator(); ++it) {
    const std::string s = it->str();
    r.push_back(std::stoull(s, nullptr, s.rfind("0x", 0) == 0 ? 16 : 10));
  }
  return r;
}

// shader_cache_deko3d.cpp (layout 7) -> {hash: entrada}. Port de read_table.
std::map<uint64_t, Entrada> LerTabela(const fs::path& path, int layout) {
  const std::string text = pc::LerTexto(path);
  static const std::regex lay(R"(g_shaderCacheLayout\s*=\s*(\d+)\s*;)");
  std::smatch m;
  if (!std::regex_search(text, m, lay) || std::stoi(m[1]) != layout)
    pc::Erro("the translated shader table " + pc::U8(path) + " is not layout " + std::to_string(layout) + " (the XenosRecomp build is not the one this recipe expects)");
  auto bloco = [&](const std::string& nome) {
    const std::string cab = nome + "[]";
    size_t a = text.find(cab);
    if (a == std::string::npos) pc::Erro("the translated shader table has no " + nome);
    a = text.find("{\n", a);
    const size_t b = text.find("\n};", a);
    if (a == std::string::npos || b == std::string::npos) pc::Erro("the translated shader table has a broken " + nome);
    std::vector<std::vector<uint64_t>> r;
    size_t p = a + 2;
    while (p < b) {
      size_t nl = text.find('\n', p);
      if (nl == std::string::npos || nl > b) nl = b;
      const std::string linha = text.substr(p, nl - p);
      if (linha.find_first_not_of(" \t\r") != std::string::npos) r.push_back(Numeros(linha));
      p = nl + 1;
    }
    return r;
  };
  const auto entries = bloco("ShaderCacheEntry g_shaderCacheEntries");
  const auto inputs = bloco("ShaderVertexInput g_shaderVertexInputs");
  const auto literals = bloco("ShaderLiteral g_shaderLiterals");
  for (const auto& e : entries) if (e.size() != 29) pc::Erro("the translated shader table rows are not the layout this tool reads");
  for (const auto& e : inputs) if (e.size() != 7) pc::Erro("the translated shader table rows are not the layout this tool reads");
  for (const auto& e : literals) if (e.size() != 5) pc::Erro("the translated shader table rows are not the layout this tool reads");
  std::map<uint64_t, Entrada> out;
  for (const auto& e : entries) {
    Entrada x;
    x.hash = e[0];
    for (int k = 0; k < 19; ++k) x.nums[k] = uint32_t(e[5 + size_t(k)]);
    x.nums[19] = uint32_t(e[28]);
    const size_t vo = size_t(e[24]), vn = size_t(e[25]), lo = size_t(e[26]), ln = size_t(e[27]);
    if (vo + vn > inputs.size() || lo + ln > literals.size()) pc::Erro("entry " + pc::Hex16(x.hash) + " of the shader table indexes past its arrays");
    for (size_t k = 0; k < vn; ++k) { std::array<uint32_t, 7> a; for (int j = 0; j < 7; ++j) a[size_t(j)] = uint32_t(inputs[vo + k][size_t(j)]); x.inputs.push_back(a); }
    for (size_t k = 0; k < ln; ++k) { std::array<uint32_t, 5> a; for (int j = 0; j < 5; ++j) a[size_t(j)] = uint32_t(literals[lo + k][size_t(j)]); x.literals.push_back(a); }
    if (!out.emplace(x.hash, x).second) pc::Erro("a shader hash appears twice in one shader table");
  }
  return out;
}

// Mascara das constantes bool (ids 1000..1255) que o GLSL define.
std::array<uint32_t, 8> BoolMask(const std::string& glsl) {
  std::array<uint32_t, 8> mask{};
  static const std::string key = "#define SPIRV_CROSS_CONSTANT_ID_";
  for (size_t p = 0; (p = glsl.find(key, p)) != std::string::npos; p += key.size()) {
    size_t q = p + key.size();
    size_t e = q;
    while (e < glsl.size() && std::isdigit((unsigned char)glsl[e])) ++e;
    if (e == q || e >= glsl.size() || glsl[e] != ' ') continue;
    const int i = std::stoi(glsl.substr(q, e - q));
    if (i >= 1000 && i < 1256) mask[size_t((i - 1000) / 32)] |= 1u << ((i - 1000) % 32);
  }
  return mask;
}

std::string PartName(const std::string& base, size_t k) { return k == 0 ? base : base + std::to_string(k); }

struct BackendRenut : Backend {
  bool use_early_builtin = false, use_opt_builtin = false;
  const char* Nome() const override { return "renut-pak"; }

  // ---------------------------------------------------------------------------------------------------------------
  void Traduzir(Contexto& ctx) override {
    const fs::path xeno = ctx.Ferramenta("translate.xenosrecomp"), common = ctx.Ferramenta("translate.shader_common");
    const fs::path scross = ctx.Ferramenta("translate.spirv_cross");
    const std::string ea_key = ctx.Texto("translate.early_alpha"), opt_key = ctx.Texto("translate.glsl_opt");
    // "builtin" = the C++ ports in this program (early_alpha.cpp, glsl_opt*.cpp); a path = an external tool as before
    const bool ea_builtin = ea_key == "builtin", opt_builtin = opt_key == "builtin";
    const fs::path early_tool = (ea_key.empty() || ea_builtin) ? fs::path() : ctx.Ferramenta("translate.early_alpha");
    const fs::path opt_tool = (opt_key.empty() || opt_builtin) ? fs::path() : ctx.Ferramenta("translate.glsl_opt");
    if (early_tool.empty() && !ea_builtin) pc::Log("WARNING: no early-alpha tool configured; the pixel shaders get no early-alpha copy (slower than the console-tested package)");
    if (opt_tool.empty() && !opt_builtin) pc::Log("WARNING: no GLSL optimizer configured; the package holds unoptimized GLSL (not the console-tested package)");
    use_early_builtin = ea_builtin;
    use_opt_builtin = opt_builtin;
    const size_t batch_size = size_t(std::max<int64_t>(1, ctx.rec->Inteiro("translate.batch_size", 6000)));
    const int tries = int(std::max<int64_t>(1, ctx.rec->Inteiro("translate.tries", 2)));
    const int layout = int(ctx.rec->Inteiro("pack.layout", 7));

    std::vector<fs::path> todos;
    for (const auto& f : fs::directory_iterator(ctx.containers))
      if (f.path().extension() == ".bin") todos.push_back(f.path());
    std::sort(todos.begin(), todos.end(), [](const fs::path& a, const fs::path& b) { return pc::Minusc(pc::U8(a.filename())) < pc::Minusc(pc::U8(b.filename())); });
    if (todos.empty()) pc::Erro("no shader containers found (run the extract stage first)");
    const size_t n = (todos.size() + batch_size - 1) / batch_size;
    pc::Log("renut-pak: %zu shaders, %zu batches of %zu, %d jobs", todos.size(), n, batch_size, ctx.jobs);
    const fs::path raiz = ctx.work / "renut";
    fs::create_directories(raiz);
    for (size_t i = 0; i < n; ++i) {
      char nome[16];
      std::snprintf(nome, sizeof(nome), "b%02zu", i);
      const fs::path b = raiz / nome;
      if (fs::exists(b / "done.txt")) { pc::Log("batch %zu/%zu already done", i + 1, n); continue; }
      std::string err = "not run";
      for (int t = 1; t <= tries && !err.empty(); ++t) {
        err = Lote(ctx, b, std::vector<fs::path>(todos.begin() + long(i * batch_size), todos.begin() + long(std::min(todos.size(), (i + 1) * batch_size))),
                   xeno, common, scross, early_tool, opt_tool, layout);
        if (!err.empty()) pc::Log("batch %zu/%zu try %d FAILED: %s", i + 1, n, t, err.c_str());
      }
      if (!err.empty()) pc::Erro("batch " + std::to_string(i + 1) + " failed " + std::to_string(tries) + " times (" + err + "). Finished batches are kept; run again to resume.");
      pc::Log("batch %zu/%zu done", i + 1, n);
    }
  }

  std::string Lote(Contexto& ctx, const fs::path& b, const std::vector<fs::path>& arquivos, const fs::path& xeno, const fs::path& common,
                   const fs::path& scross, const fs::path& early_tool, const fs::path& opt_tool, int layout) {
    const fs::path dump = b / "dump", early = b / "early_alpha_hlsl", spirv = b / "spirv", glsl = b / "glsl", opt = b / "glsl_opt";
    std::error_code ec;
    for (const auto& d : {dump, early, spirv, glsl, opt}) fs::remove_all(d, ec);
    fs::create_directories(dump);
    fs::create_directories(early);
    fs::create_directories(spirv);
    fs::create_directories(glsl);
    for (const auto& f : arquivos) fs::copy_file(f, dump / f.filename(), fs::copy_options::overwrite_existing);
    const fs::path logs = ctx.logs / "renut" / pc::U8(b.filename());
    fs::create_directories(logs);

    pc::Ambiente amb;
    amb.sem_banjo = true;
    if (!early_tool.empty() || use_early_builtin) {
      pc::Ambiente a1 = amb;
      a1.definir.push_back({L"BANJO_HLSL_DUMP_ONLY", L"1"});
      int r = pc::Rodar(xeno, {dump.wstring(), (b / "early_alpha_pass1.cpp").wstring(), common.wstring(), early.wstring()}, logs / "xenosrecomp_pass1.log", INFINITE, &a1);
      if (r != 0) return "XenosRecomp (early-alpha dump) exit " + std::to_string(r);
      if (use_early_builtin) {
        try {
          const std::string sum = EarlyAlphaFolder(early, 24, ctx.jobs);
          pc::GravarTexto(logs / "early_alpha.log", sum + "\n");
          pc::Log("  %s", sum.c_str());
        } catch (const std::exception& e) {
          return std::string("early-alpha pass: ") + e.what();
        }
      } else {
        r = pc::Rodar(early_tool, {early.wstring()}, logs / "early_alpha.log");
        if (r != 0) return "early-alpha tool exit " + std::to_string(r);
      }
      amb.definir.push_back({L"BANJO_HLSL_OVERRIDE", early.wstring()});
    }
    amb.definir.push_back({L"BANJO_DEKO3D_SPIRV_DIR", spirv.wstring()});
    int r = pc::Rodar(xeno, {dump.wstring(), (b / "shader_cache_deko3d.cpp").wstring(), common.wstring()}, logs / "xenosrecomp_pass2.log", INFINITE, &amb);
    if (r != 0) return "XenosRecomp (deko3d SPIR-V) exit " + std::to_string(r);
    if (!fs::is_regular_file(b / "shader_cache_deko3d.cpp")) return "XenosRecomp wrote no shader_cache_deko3d.cpp";

    // SPIR-V -> GLSL (deko3d_shaders.py sem a checagem do uam)
    std::vector<fs::path> spvs;
    for (const auto& f : fs::directory_iterator(spirv))
      if (f.path().extension() == ".spv") spvs.push_back(f.path());
    std::sort(spvs.begin(), spvs.end());
    std::vector<std::string> falhas(spvs.size());
    pc::EmParalelo(spvs.size(), ctx.jobs, [&](size_t i) {
      const std::string stem = pc::U8(spvs[i].stem());
      const std::string stage = stem.rfind("ps_", 0) == 0 ? "frag" : "vert";
      const fs::path vk = b / "vk" / pc::P8(stem + ".vk.glsl");
      std::error_code e2;
      fs::create_directories(vk.parent_path(), e2);
      const int rr = pc::Rodar(scross, {spvs[i].wstring(), L"--version", L"460", L"--vulkan-semantics", L"--relax-nan-checks", L"--output", vk.wstring()}, {});
      if (rr != 0) { falhas[i] = stem + ": spirv-cross exit " + std::to_string(rr); return; }
      try {
        pc::GravarTexto(glsl / pc::P8(stem + ".glsl"), ConverterGlslDeko(pc::LerTexto(vk), stage, {{5, 0}, {6, 1}, {7, 2}}, true));
      } catch (const GlslNaoSuportado& e) {
        falhas[i] = stem + ": convert: " + e.msg.substr(0, 200);
      }
      fs::remove(vk, e2);
    });
    size_t nf = 0;
    for (const auto& f : falhas)
      if (!f.empty()) { if (nf++ < 5) pc::Log("  %s", f.c_str()); }
    if (nf) return std::to_string(nf) + " shaders did not convert to GLSL";
    fs::remove_all(b / "vk", ec);

    if (use_opt_builtin) {
      fs::create_directories(opt);
      std::vector<fs::path> gl;
      static const std::regex gre(R"((vs|ps)_[0-9A-F]{16}\.glsl)");
      for (const auto& f : fs::directory_iterator(glsl)) {
        const std::string n = pc::U8(f.path().filename());
        if (std::regex_match(n, gre)) gl.push_back(f.path());
      }
      std::sort(gl.begin(), gl.end());
      std::vector<std::string> errs(gl.size());
      pc::EmParalelo(gl.size(), std::max(1, ctx.jobs), [&](size_t i) {
        try {
          const std::string n = pc::U8(gl[i].filename());
          std::string t = pc::LerTexto(gl[i]);
          // Python reads text with universal newlines
          if (t.find('\r') != std::string::npos) { std::string o; for (size_t k = 0; k < t.size(); ++k) { if (t[k] == '\r') { o.push_back('\n'); if (k + 1 < t.size() && t[k + 1] == '\n') ++k; } else o.push_back(t[k]); } t = o; }
          pc::GravarTexto(opt / pc::P8(n), GlslOptimise(t, n[0] == 'p', n.substr(3, 16)));
        } catch (const std::exception& e) {
          errs[i] = e.what();
        }
      });
      for (size_t i = 0; i < errs.size(); ++i) if (!errs[i].empty()) return "GLSL optimizer: " + pc::U8(gl[i].filename()) + ": " + errs[i];
    } else if (!opt_tool.empty()) {
      r = pc::Rodar(opt_tool, {L"--in", glsl.wstring(), L"--out", opt.wstring(), L"--jobs", std::to_wstring(ctx.jobs)}, logs / "glsl_opt.log");
      if (r != 0) return "GLSL optimizer exit " + std::to_string(r);
    } else {
      fs::create_directories(opt);
      for (const auto& f : fs::directory_iterator(glsl)) fs::copy_file(f.path(), opt / f.path().filename(), fs::copy_options::overwrite_existing);
    }
    size_t g = 0, o = 0;
    for (const auto& f : fs::directory_iterator(glsl)) { (void)f; ++g; }
    for (const auto& f : fs::directory_iterator(opt)) { (void)f; ++o; }
    if (!o || o != g) return "glsl_opt " + std::to_string(o) + " vs glsl " + std::to_string(g);
    // a tabela tem de cobrir exatamente os shaders do lote
    const auto tabela = LerTabela(b / "shader_cache_deko3d.cpp", layout);
    if (tabela.size() != g) return "the shader table has " + std::to_string(tabela.size()) + " entries for " + std::to_string(g) + " shaders";
    pc::GravarTexto(b / "done.txt", "shaders " + std::to_string(arquivos.size()) + " spirv " + std::to_string(spvs.size()) + " glsl " + std::to_string(g) + "\n");
    fs::remove_all(dump, ec);
    fs::remove_all(early, ec);
    return "";
  }

  // ---------------------------------------------------------------------------------------------------------------
  void Empacotar(Contexto& ctx) override {
    const fs::path raiz = ctx.work / "renut";
    const int layout = int(ctx.rec->Inteiro("pack.layout", 7));
    const std::string tag_txt = ctx.Obrig("pack.tag");
    if (tag_txt.size() > 15) pc::Erro("recipe error: pack.tag has more than 15 characters");
    const int level = int(ctx.rec->Inteiro("pack.level", 19));
    const size_t dict_size = size_t(ctx.rec->Inteiro("pack.dict_size", 131072));
    const size_t dict_samples = size_t(ctx.rec->Inteiro("pack.dict_samples", 4000));
    const uint64_t part_limit = uint64_t(ctx.rec->Inteiro("pack.part_limit", 4000000000LL));
    const int64_t expect = ctx.rec->Inteiro("pack.expect", 0);
    if (part_limit > kFat32Max || part_limit < (1u << 20)) pc::Erro("recipe error: pack.part_limit must be between 1 MB and 4294967295");

    // ---- gather: as tabelas e o GLSL de cada lote
    std::vector<fs::path> lotes;
    for (const auto& f : fs::directory_iterator(raiz))
      if (f.is_directory() && f.path().filename().string().size() >= 2 && f.path().filename().string()[0] == 'b') lotes.push_back(f.path());
    std::sort(lotes.begin(), lotes.end());
    if (lotes.empty()) pc::Erro("no translated batches found (run the translate stage first)");
    std::map<uint64_t, Entrada> shaders;
    static const std::regex nome_re(R"((vs|ps)_([0-9A-Fa-f]{16})\.glsl)");
    for (const auto& b : lotes) {
      if (!fs::exists(b / "done.txt")) pc::Erro("batch " + pc::U8(b.filename()) + " is not done (run the translate stage again to resume)");
      std::map<uint64_t, std::string> nomes;
      for (const auto& f : fs::directory_iterator(b / "glsl_opt")) {
        const std::string n = pc::U8(f.path().filename());
        std::smatch m;
        if (std::regex_match(n, m, nome_re)) nomes[std::stoull(m[2], nullptr, 16)] = n;
      }
      auto tabela = LerTabela(b / "shader_cache_deko3d.cpp", layout);
      for (auto& kv : tabela) {
        auto nm = nomes.find(kv.first);
        if (nm == nomes.end()) pc::Erro("shader " + pc::Hex16(kv.first) + " has no GLSL in " + pc::U8(b / "glsl_opt"));
        Entrada& e = kv.second;
        e.stage = nm->second.rfind("ps_", 0) == 0 ? 4 : 0;
        e.glsl = b / "glsl_opt" / pc::P8(nm->second);
        auto old = shaders.find(kv.first);
        if (old != shaders.end()) {
          if (old->second.stage != e.stage || std::memcmp(old->second.nums, e.nums, sizeof(e.nums)) || old->second.inputs != e.inputs || old->second.literals != e.literals)
            pc::Erro("shader " + pc::Hex16(kv.first) + " is in two batches with different numbers");
          continue;
        }
        shaders.emplace(kv.first, std::move(e));
      }
      if (nomes.size() != tabela.size()) pc::Erro("batch " + pc::U8(b.filename()) + ": " + std::to_string(nomes.size()) + " GLSL files for " + std::to_string(tabela.size()) + " table entries");
    }
    std::vector<const Entrada*> rows;
    for (const auto& kv : shaders) rows.push_back(&kv.second);  // std::map: ordenado por hash
    pc::Log("renut-pak: %zu shaders from %zu batches", rows.size(), lotes.size());
    if (expect && int64_t(rows.size()) != expect)
      pc::Erro(std::to_string(rows.size()) + " shaders were translated, the recipe expects " + std::to_string(expect) + " (different game version or files?)");

    // ---- dicionario zstd treinado numa amostra do GLSL (como zstandard.train_dictionary com threads)
    const double t0 = pc::Agora();
    const size_t step = std::max<size_t>(1, rows.size() / dict_samples);
    std::vector<size_t> sizes;
    std::string cat;
    for (size_t i = 0; i < rows.size() && sizes.size() < dict_samples; i += step) {
      const std::string t = pc::LerTexto(rows[i]->glsl);
      cat += t;
      sizes.push_back(t.size());
    }
    Bytes dictionary(dict_size);
    {
      ZDICT_fastCover_params_t p;
      std::memset(&p, 0, sizeof(p));
      p.nbThreads = unsigned(std::max(1, ctx.jobs));
      p.zParams.compressionLevel = 0;
      const size_t r = ZDICT_optimizeTrainFromBuffer_fastCover(dictionary.data(), dictionary.size(), cat.data(), sizes.data(), unsigned(sizes.size()), &p);
      if (ZDICT_isError(r)) pc::Erro(std::string("zstd dictionary training failed: ") + ZDICT_getErrorName(r));
      dictionary.resize(r);
    }
    cat.clear();
    cat.shrink_to_fit();
    pc::Log("renut-pak: dictionary %zu KB from %zu samples (%.0f s)", dictionary.size() >> 10, sizes.size(), pc::Agora() - t0);

    // ---- registros
    const size_t count = rows.size();
    const uint64_t dict_off = kHeader;
    uint64_t index_off = dict_off + dictionary.size();
    index_off += (8 - index_off % 8) % 8;
    uint64_t data_off = index_off + kIndex * count;
    data_off += (8 - data_off % 8) % 8;
    fs::create_directories(ctx.saida);
    const std::string pak_name = ctx.Obrig("pack.pak");
    std::vector<fs::path> tmps;
    std::vector<FILE*> partes;
    auto abrir_parte = [&]() {
      tmps.push_back(ctx.saida / pc::P8(PartName(pak_name, tmps.size()) + ".tmp"));
      FILE* f = _wfopen(tmps.back().wstring().c_str(), L"wb");
      if (!f) pc::Erro("cannot write " + pc::U8(tmps.back()) + " (disk full?)");
      partes.push_back(f);
    };
    auto escrever = [&](FILE* f, const void* d, size_t n) {
      if (n && std::fwrite(d, 1, n, f) != n) pc::Erro("cannot write the shader package (disk full?)");
    };
    abrir_parte();
    {
      Bytes zero(size_t(data_off), 0);
      escrever(partes[0], zero.data(), zero.size());
    }
    uint64_t at = data_off;
    Bytes index;
    struct Tot { uint64_t inputs = 0, literals = 0, max_inputs = 0, max_literals = 0, glsl = 0; } tot;
    struct Esperado { uint64_t xxh; uint32_t gsize; std::array<uint32_t, 8> mask; };
    std::vector<Esperado> esperado(count);
    const size_t chunk = 2048;
    struct Frame { Bytes frame; uint32_t size = 0; uint64_t xxh = 0; std::array<uint32_t, 8> mask{}; };
    for (size_t base = 0; base < count; base += chunk) {
      const size_t fim = std::min(count, base + chunk);
      std::vector<Frame> frames(fim - base);
      pc::EmParalelo(frames.size(), std::max(1, ctx.jobs), [&](size_t k) {
        thread_local ZSTD_CCtx* cctx = nullptr;
        thread_local const void* dict_ptr = nullptr;
        if (!cctx || dict_ptr != dictionary.data()) {
          if (cctx) ZSTD_freeCCtx(cctx);
          cctx = ZSTD_createCCtx();
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, level);
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_contentSizeFlag, 1);
          ZSTD_CCtx_setParameter(cctx, ZSTD_c_checksumFlag, 0);
          ZSTD_CCtx_loadDictionary(cctx, dictionary.data(), dictionary.size());
          dict_ptr = dictionary.data();
        }
        const std::string t = pc::LerTexto(rows[base + k]->glsl);
        Frame& f = frames[k];
        f.size = uint32_t(t.size());
        f.xxh = XXH3_64bits(t.data(), t.size());
        f.mask = BoolMask(t);
        f.frame.resize(ZSTD_compressBound(t.size()));
        const size_t r = ZSTD_compress2(cctx, f.frame.data(), f.frame.size(), t.data(), t.size());
        if (ZSTD_isError(r)) pc::Erro(std::string("zstd failed: ") + ZSTD_getErrorName(r));
        f.frame.resize(r);
      });
      for (size_t k = 0; k < frames.size(); ++k) {
        const Entrada& e = *rows[base + k];
        Frame& f = frames[k];
        Bytes rec;
        rec.insert(rec.end(), {'L', 'P', '3', 'R'});
        P32(rec, uint32_t(f.frame.size()));
        P64(rec, e.hash);
        for (int j = 0; j < 19; ++j) P32(rec, e.nums[j]);
        P32(rec, uint32_t(e.inputs.size()));
        P32(rec, uint32_t(e.literals.size()));
        P32(rec, e.nums[19]);
        for (uint32_t m : f.mask) P32(rec, m);
        for (const auto& v : e.inputs) {
          for (int j = 0; j < 6; ++j) rec.push_back(uint8_t(v[size_t(j)]));
          P16(rec, uint16_t(v[6]));
        }
        for (const auto& v : e.literals) for (uint32_t x : v) P32(rec, x);
        rec.insert(rec.end(), f.frame.begin(), f.frame.end());
        if (!(0 < f.size && f.size <= kMaxGlsl)) pc::Erro("shader " + pc::Hex16(e.hash) + ": " + std::to_string(f.size) + " bytes of GLSL (the game reads 1 to " + std::to_string(kMaxGlsl) + ")");
        if (!(kRecord <= rec.size() && rec.size() <= kMaxRecord)) pc::Erro("shader " + pc::Hex16(e.hash) + ": a record of " + std::to_string(rec.size()) + " bytes is too large");
        const size_t pad = (8 - rec.size() % 8) % 8;
        if (kPartHeader + rec.size() + pad > part_limit) pc::Erro("shader " + pc::Hex16(e.hash) + ": a record passes the part size limit");
        if (at + rec.size() + pad > part_limit) {
          abrir_parte();
          Bytes h(kPartHeader, 0);
          escrever(partes.back(), h.data(), h.size());
          at = kPartHeader;
        }
        escrever(partes.back(), rec.data(), rec.size());
        const Bytes zeros(pad, 0);
        escrever(partes.back(), zeros.data(), pad);
        P64(index, e.hash); P32(index, uint32_t(at)); P32(index, uint32_t(rec.size())); P32(index, f.size);
        P16(index, uint16_t(partes.size() - 1)); index.push_back(e.stage); index.push_back(0);
        at += rec.size() + pad;
        esperado[base + k] = {f.xxh, f.size, f.mask};
        tot.inputs += e.inputs.size(); tot.literals += e.literals.size();
        tot.max_inputs = std::max<uint64_t>(tot.max_inputs, e.inputs.size());
        tot.max_literals = std::max<uint64_t>(tot.max_literals, e.literals.size());
        tot.glsl += f.size;
      }
      pc::Log("renut-pak: %zu of %zu records (%.0f s)", fim, count, pc::Agora() - t0);
    }
    if (!(0 < count && count <= kMaxCount) || partes.size() > kMaxParts || dictionary.size() > kMaxDict)
      pc::Erro("the package passes the limits the game reads (" + std::to_string(count) + " shaders, " + std::to_string(partes.size()) + " parts)");
    const auto sha = cripto::Sha256::Of(index.data(), index.size());
    const Bytes idhash = pc::DeHex(sha);
    const uint32_t pak_id = G32(idhash.data());
    Bytes head;
    head.insert(head.end(), {'L', 'P', '3', 'P'});
    for (uint32_t v : {1u, uint32_t(count), uint32_t(partes.size()), uint32_t(dict_off), uint32_t(dictionary.size()), uint32_t(index_off), uint32_t(kIndex),
                       uint32_t(data_off), pak_id, uint32_t(tot.inputs), uint32_t(tot.literals), uint32_t(tot.max_inputs), uint32_t(tot.max_literals),
                       uint32_t(layout), 0u})
      P32(head, v);
    Bytes tag(16, 0);
    std::memcpy(tag.data(), tag_txt.data(), tag_txt.size());
    head.insert(head.end(), tag.begin(), tag.end());
    P64(head, tot.glsl);
    P64(head, 0);
    std::fseek(partes[0], 0, SEEK_SET);
    escrever(partes[0], head.data(), head.size());
    std::fseek(partes[0], long(dict_off), SEEK_SET);
    escrever(partes[0], dictionary.data(), dictionary.size());
    std::fseek(partes[0], long(index_off), SEEK_SET);
    escrever(partes[0], index.data(), index.size());
    for (size_t k = 0; k < partes.size(); ++k) {
      if (k) {
        Bytes h;
        h.insert(h.end(), {'L', 'P', '3', 'D'});
        P32(h, 1); P32(h, uint32_t(k)); P32(h, pak_id);
        h.resize(kPartHeader, 0);
        std::fseek(partes[k], 0, SEEK_SET);
        escrever(partes[k], h.data(), h.size());
      }
      std::fseek(partes[k], 0, SEEK_END);
      const long long tam = _ftelli64(partes[k]);
      if (std::fclose(partes[k]) != 0) pc::Erro("cannot finish the shader package (disk full?)");
      if (uint64_t(tam) > part_limit || uint64_t(tam) > kFat32Max) pc::Erro("part " + std::to_string(k) + " passes the FAT32 limit");
    }
    for (size_t k = 0; k < tmps.size(); ++k) {
      const fs::path fim = ctx.saida / pc::P8(PartName(pak_name, k));
      fs::remove(fim);
      fs::rename(tmps[k], fim);
    }
    for (size_t k = tmps.size();; ++k) {  // partes antigas de um pacote anterior
      const fs::path velha = ctx.saida / pc::P8(PartName(pak_name, k));
      if (!fs::exists(velha)) break;
      fs::remove(velha);
    }
    pc::Log("renut-pak: written in %.0f s", pc::Agora() - t0);
    Verificar(ctx.saida, pak_name, dictionary, esperado, rows);
    if (!ctx.Texto("dksh.list").empty()) {
      std::vector<fs::path> dirs;
      for (const auto& b : lotes) dirs.push_back(b / "glsl_opt");
      BuildDkshCache(ctx.Ferramenta("dksh.list"), dirs, ctx.Ferramenta("dksh.uam"), ctx.Obrig("dksh.tag"), ctx.saida / pc::P8(ctx.Obrig("dksh.out")), ctx.work / "dksh_tmp", ctx.jobs);
    }
  }

  // Le de volta cada registro: indice, tamanhos, GLSL descomprimido (tamanho, XXH3, mascara bool).
  template <class E>
  void Verificar(const fs::path& dir, const std::string& pak, const Bytes& dictionary, const std::vector<E>& esperado, const std::vector<const Entrada*>& rows) {
    const Bytes p0 = pc::LerArq(dir / pc::P8(pak));
    if (p0.size() < kHeader || std::memcmp(p0.data(), "LP3P", 4) != 0) pc::Erro("verify: the package header is wrong");
    const uint32_t count = G32(&p0[8]), parts = G32(&p0[12]), index_off = G32(&p0[24]), pak_id = G32(&p0[36]);
    const uint32_t dsz = G32(&p0[20]);
    if (count != rows.size() || dsz != dictionary.size()) pc::Erro("verify: the package header disagrees with what was written");
    if (index_off + kIndex * size_t(count) > p0.size()) pc::Erro("verify: the index is past the end");
    std::vector<Bytes> partes{p0};
    for (uint32_t k = 1; k < parts; ++k) {
      Bytes pk = pc::LerArq(dir / pc::P8(PartName(pak, k)));
      if (pk.size() < kPartHeader || std::memcmp(pk.data(), "LP3D", 4) != 0 || G32(&pk[8]) != k || G32(&pk[12]) != pak_id) pc::Erro("verify: part " + std::to_string(k) + " is not this package's");
      partes.push_back(std::move(pk));
    }
    ZSTD_DCtx* d = ZSTD_createDCtx();
    ZSTD_DCtx_loadDictionary(d, dictionary.data(), dictionary.size());
    uint64_t last = 0;
    Bytes buf;
    for (uint32_t i = 0; i < count; ++i) {
      const uint8_t* e = &p0[index_off + size_t(i) * kIndex];
      const uint64_t h = G64(e);
      const uint32_t off = G32(e + 8), size = G32(e + 12), gsize = G32(e + 16);
      const uint16_t part = G16(e + 20);
      if ((i && h <= last) || part >= parts || off % 8 || uint64_t(off) + size > partes[part].size() || h != rows[i]->hash)
        pc::Erro("verify: index entry " + std::to_string(i) + " (" + pc::Hex16(h) + ") is not sound");
      last = h;
      const uint8_t* rec = &partes[part][off];
      if (std::memcmp(rec, "LP3R", 4) != 0 || G64(rec + 8) != h) pc::Erro("verify: record " + pc::Hex16(h) + " has no head");
      const uint32_t fsz = G32(rec + 4), vi = G32(rec + 92), li = G32(rec + 96);
      const size_t frame_at = kRecord + kInput * size_t(vi) + kLiteral * size_t(li);
      if (frame_at + fsz != size) pc::Erro("verify: record " + pc::Hex16(h) + " has the wrong sizes");
      buf.resize(gsize);
      const size_t got = ZSTD_decompressDCtx(d, buf.data(), buf.size(), rec + frame_at, fsz);
      if (ZSTD_isError(got) || got != gsize) pc::Erro("verify: shader " + pc::Hex16(h) + "'s GLSL does not unpack to its record");
      if (XXH3_64bits(buf.data(), buf.size()) != esperado[i].xxh) pc::Erro("verify: shader " + pc::Hex16(h) + " differs from its source");
    }
    ZSTD_freeDCtx(d);
    pc::Log("renut-pak: verify: %u shaders read back and unpacked, each equal to its source", count);
  }
};
PS_REGISTRAR_BACKEND("renut-pak", BackendRenut);

}  // namespace
}  // namespace ps
