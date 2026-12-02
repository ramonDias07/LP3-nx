// portsetup - extrator "ue3-xxx": todo container de shader Xbox 360 que os pacotes do Unreal Engine 3 guardam.
// Port de tools\lp3_extract_shaders.py (lp3-nx, 2026-11-26) + lp3_lzx.c. Veja la a explicacao longa do formato; resumo:
//   - *.xxx: pacotes UE3 (big-endian) comprimidos por chunks (CompressedChunks, chunk 0x9E2A83C1 de blocos LZX) ou
//     inteiros comprimidos (o arquivo e um chunk so). Cada pacote que desenha tem um export da classe ShaderCache;
//   - GlobalShaderCache-Xbox360.bin ("GSMB"): shaders globais, sem compressao de arquivo;
//   - no cache o codigo vem comprimido: mapa tipo de shader -> { id (16 bytes) -> (u16 chunk, u32 offset, u16 len) ;
//     chunks[] }, cada chunk = <u32 tam. descomprimido> <u32 tam. gravado> <um fluxo XMemCompress LZX> com containers
//     um atras do outro;
//   - o executavel (default.xex): containers inteiros na imagem decifrada.
// Tres buscas somadas, para um layout desconhecido nao esconder shaders: estrutura, padrao do cabecalho de chunk e
// containers soltos (magica 0x102A11xx).
//
// Receita:
//   [extract]
//   extractor       = "ue3-xxx"
//   roots           = ["LostPlanetGame"]      # pastas de game_root a varrer (padrao: tudo)
//   skip_ext        = [".bik", ".wmv", ".bnk", ".stm", ".tfc"]
//   skip_dirs       = ["$systemupdate"]
//   package_version = 860                     # so conferencia (aviso se diferente); 0 = nao confere
//   licensee        = 97
//   scan_xex        = true                    # tambem varre a imagem do default.xex
//   reference_dir   = ""                      # opcional: pasta de um extrator anterior, so para comparar nomes
// Saida: ctx.containers\{vs,ps}_<XXH3 MAIUSCULO>.bin (o Python grava minusculo).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>
#include <unordered_set>

#include "disco.h"
#include "lzx_xmem.h"
#include "plugin.h"
#include "xxh.h"

namespace ps {
namespace {

constexpr uint32_t kPackageTag = 0x9E2A83C1;
constexpr int kLzxWindowBits = 17;  // contexto padrao do XMemCompress, o que o UE3 usa

struct Malformed {
  std::string msg;
};

// Leitura big-endian com limites: fora do arquivo = Malformed (o que o struct.error do Python virava).
struct Dados {
  const uint8_t* p;
  size_t n;
  uint32_t U32(size_t o) const {
    if (o + 4 > n || o > n) throw Malformed{"read past the end"};
    return uint32_t(p[o]) << 24 | uint32_t(p[o + 1]) << 16 | uint32_t(p[o + 2]) << 8 | p[o + 3];
  }
  int32_t I32(size_t o) const { return int32_t(U32(o)); }
  uint16_t U16(size_t o) const {
    if (o + 2 > n || o > n) throw Malformed{"read past the end"};
    return uint16_t(p[o] << 8 | p[o + 1]);
  }
  uint8_t U8(size_t o) const {
    if (o >= n) throw Malformed{"read past the end"};
    return p[o];
  }
};

Bytes Lzx(const uint8_t* d, size_t n, size_t out_size) {
  Bytes out(out_size);
  const int err = LzxXmem(d, n, out.data(), out_size, kLzxWindowBits);
  if (err) throw Malformed{"LZX error " + std::to_string(err)};
  return out;
}

// Um chunk comprimido do UE3: tag, tam. de bloco, tam. comprimido, tam. descomprimido, tabela de blocos, blocos.
Bytes ChunkComprimido(const Dados& D, size_t off) {
  if (off + 16 > D.n) throw Malformed{"chunk header past the end"};
  const uint32_t tag = D.U32(off), block = D.U32(off + 4), usize = D.U32(off + 12);
  if (tag != kPackageTag || !(0 < block && block <= 0x100000)) throw Malformed{"not a compressed chunk"};
  const size_t count = (size_t(usize) + block - 1) / block;
  size_t pos = off + 16 + 8 * count;
  if (pos > D.n) throw Malformed{"block table past the end"};
  Bytes out;
  out.reserve(usize);
  for (size_t i = 0; i < count; ++i) {
    const uint32_t c = D.U32(off + 16 + 8 * i), u = D.U32(off + 16 + 8 * i + 4);
    if (pos + c > D.n) throw Malformed{"block past the end"};
    Bytes b = Lzx(D.p + pos, c, u);
    out.insert(out.end(), b.begin(), b.end());
    pos += c;
  }
  return out;
}

struct Pacote {
  Dados D{nullptr, 0};  // os dados em que as tabelas estao (o arquivo; depois, o pacote descomprimido)
  uint32_t flags = 0, name_count = 0, name_offset = 0, export_count = 0, export_offset = 0, import_count = 0, import_offset = 0;
  uint32_t compression = 0;
  struct Chunk { uint32_t uo, us, co, cs; };
  std::vector<Chunk> chunks;
  std::vector<std::string> names;
  uint32_t versao = 0, licenciado = 0;

  explicit Pacote(const Dados& d) : D(d) {
    size_t pos = 12;
    licenciado = d.U16(4);  // o u32 big-endian 0x0061035C: licensee 97 (alto), versao 860 (baixo)
    versao = d.U16(6);
    const int32_t n = d.I32(pos);
    pos += 4 + size_t(n >= 0 ? n : -2 * int64_t(n));
    flags = d.U32(pos);
    name_count = d.U32(pos + 4); name_offset = d.U32(pos + 8); export_count = d.U32(pos + 12);
    export_offset = d.U32(pos + 16); import_count = d.U32(pos + 20); import_offset = d.U32(pos + 24);
    pos += 4 + 44 + 16;  // contagens e offsets, depends, guids de import/export, thumbnails; guid do pacote
    const uint32_t generations = d.U32(pos);
    pos += 4 + 12 * size_t(generations);
    compression = d.U32(pos + 8);
    const uint32_t nchunks = d.U32(pos + 12);
    pos += 16;
    if (nchunks > 0x10000) throw Malformed{"package summary not understood"};
    for (uint32_t i = 0; i < nchunks; ++i)
      chunks.push_back({d.U32(pos + 16 * i), d.U32(pos + 16 * i + 4), d.U32(pos + 16 * i + 8), d.U32(pos + 16 * i + 12)});
  }

  // Pacote inteiro descomprimido (se nao tem chunks, o proprio arquivo).
  Bytes Descomprimido() const {
    if (chunks.empty()) return Bytes(D.p, D.p + D.n);
    size_t total = 0, first = SIZE_MAX;
    for (const auto& c : chunks) {
      total = std::max<size_t>(total, size_t(c.uo) + c.us);
      first = std::min<size_t>(first, c.uo);
    }
    Bytes out(total, 0);
    std::memcpy(out.data(), D.p, std::min(first, D.n));
    for (const auto& c : chunks) {
      Bytes b = ChunkComprimido(D, c.co);
      if (b.size() != c.us) throw Malformed{"chunk of " + std::to_string(b.size()) + " bytes, " + std::to_string(c.us) + " expected"};
      std::memcpy(out.data() + c.uo, b.data(), b.size());
    }
    return out;
  }

  // (offset, tamanho) de cada export da classe ShaderCache. `D` ja aponta para os dados descomprimidos.
  std::vector<std::pair<uint32_t, uint32_t>> ShaderCaches() {
    const Dados& d = D;
    names.clear();
    size_t pos = name_offset;
    for (uint32_t i = 0; i < name_count; ++i) {
      const int32_t n = d.I32(pos);
      pos += 4;
      std::string s;
      if (n >= 0) {
        if (n == 0 || pos + size_t(n) > d.n) throw Malformed{"name table past the end"};
        s.assign(reinterpret_cast<const char*>(d.p + pos), size_t(n) - 1);
        pos += size_t(n);
      } else {
        const size_t chars = size_t(-int64_t(n));
        if (pos + 2 * chars > d.n) throw Malformed{"name table past the end"};
        for (size_t k = 0; k + 1 < chars; ++k) s += char(d.p[pos + 2 * k + 1]);  // so ASCII importa ("ShaderCache", "None")
        pos += 2 * chars;
      }
      names.push_back(std::move(s));
      pos += 8;  // flags
    }
    std::vector<std::string> imports;
    for (uint32_t i = 0; i < import_count; ++i) {
      const int32_t idx = d.I32(import_offset + 28 * size_t(i) + 20);
      if (idx < 0 || size_t(idx) >= names.size()) throw Malformed{"import name out of range"};
      imports.push_back(names[size_t(idx)]);
    }
    std::vector<std::pair<uint32_t, uint32_t>> found;
    pos = export_offset;
    for (uint32_t i = 0; i < export_count; ++i) {
      const int32_t cls = d.I32(pos);
      const int32_t size = d.I32(pos + 32), off = d.I32(pos + 36);
      const int32_t gens = d.I32(pos + 44);
      if (!(0 <= gens && gens < 64)) throw Malformed{"export table not understood"};
      pos += 48 + 4 * size_t(gens) + 20;
      if (cls < 0 && size_t(-int64_t(cls) - 1) < imports.size() && imports[size_t(-int64_t(cls) - 1)] == "ShaderCache")
        found.push_back({uint32_t(off), uint32_t(size)});
    }
    return found;
  }
};

// Tamanho do container de shader em off (cabecalho conferido como renut_shader_dump.py), ou 0.
size_t TamContainer(const uint8_t* d, size_t n, size_t off) {
  if (off + 0x24 > n || d[off] != 0x10 || d[off + 1] != 0x2A || d[off + 2] != 0x11) return 0;
  auto be = [&](size_t o) { return uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | d[o + 3]; };
  const uint64_t virt = be(off + 4), phys = be(off + 8);
  const uint32_t ct = be(off + 0x10), dt = be(off + 0x14), so = be(off + 0x18);
  if (!(0x24 <= virt && virt < 0x10000 && 0 < phys && phys < 0x100000 && off + virt + phys <= n)) return 0;
  if (ct >= virt || dt >= virt || !(0x24 <= so && so < virt - 8)) return 0;
  if (off + so + 8 > n) return 0;
  const uint64_t poff = be(off + so), psize = be(off + so + 4);
  if (poff + psize != phys) return 0;
  return size_t(virt + phys);
}

// Resultado compartilhado entre as threads: nomes ja gravados e totais.
struct Global {
  fs::path destino;
  std::mutex mu;
  std::unordered_set<std::string> nomes;
  uint64_t novos_bytes = 0;
  struct Totais {
    uint64_t containers = 0, plain = 0, chunks_structure = 0, chunks_pattern = 0, chunks_both = 0, chunks_long = 0, caches = 0,
             records = 0, bytes = 0;
  } t;
  std::vector<std::string> erros;
  int versao_avisos = 0;
};

struct Varredura {
  Global& G;
  Global::Totais t;
  std::vector<std::string> erros;
  int pacote_versao, licensee;

  Varredura(Global& g, int v, int l) : G(g), pacote_versao(v), licensee(l) {}

  void Add(const uint8_t* b, size_t n) {
    const bool vs = b[3] & 1;
    const std::string nome = std::string(vs ? "vs_" : "ps_") + pc::Hex16(XXH3_64bits(b, n)) + ".bin";
    bool novo;
    {
      std::lock_guard<std::mutex> l(G.mu);
      novo = G.nomes.insert(nome).second;
      if (novo) G.novos_bytes += n;
    }
    if (novo) pc::GravarArq(G.destino / pc::P8(nome), b, n);
    ++t.containers;
  }

  // Chunk de codigo em off: descomprimido e cada container guardado. Devolve false se nao decodifica.
  bool Chunk(const Dados& D, size_t off, Bytes* plain_out) {
    if (off + 8 > D.n) return false;
    const uint32_t usize = D.U32(off), stored = D.U32(off + 4);
    if (!(0x24 <= usize && usize < 0x100000) || !(7 <= stored && stored < 0x100000) || off + 8 + stored > D.n) return false;
    Bytes plain;
    try {
      plain = Lzx(D.p + off + 8, stored, usize);
    } catch (const Malformed&) {
      return false;
    }
    std::vector<std::pair<size_t, size_t>> blobs;
    size_t pos = 0;
    while (pos < usize) {
      const size_t s = TamContainer(plain.data(), plain.size(), pos);
      if (!s) return false;
      blobs.push_back({pos, s});
      pos += s;
    }
    for (const auto& b : blobs) Add(plain.data() + b.first, b.second);
    if (plain_out) *plain_out = std::move(plain);
    return true;
  }

  // O mapa de codigo comprimido em pos. Devolve os offsets dos chunks.
  std::set<size_t> Cache(const Dados& D, size_t pos, size_t end, int key_size, const std::string& onde) {
    const uint32_t count = D.U32(pos);
    pos += 4;
    if (count > 0x10000) throw Malformed{onde + ": shader cache not understood"};
    std::set<size_t> offsets;
    for (uint32_t k = 0; k < count; ++k) {
      if (key_size) pos += size_t(key_size);  // nome do tipo de shader (indice)
      else {
        const int32_t n = D.I32(pos);  // nome do tipo de shader (texto)
        if (!(0 < n && n < 0x400)) throw Malformed{onde + ": shader type name not understood"};
        pos += 4 + size_t(n);
      }
      const uint32_t records = D.U32(pos);
      pos += 4;
      if (pos + 24 * size_t(records) + 4 > end) throw Malformed{onde + ": shader records past the end"};
      struct Info { uint16_t index; uint32_t offset; uint16_t length; };
      std::vector<Info> infos;
      for (uint32_t i = 0; i < records; ++i) {
        const size_t o = pos + 24 * size_t(i) + 16;
        infos.push_back({D.U16(o), D.U32(o + 2), D.U16(o + 6)});
      }
      pos += 24 * size_t(records);
      const uint32_t chunks = D.U32(pos);
      pos += 4;
      std::vector<Bytes> plains(chunks);
      std::vector<char> ok(chunks, 0);
      for (uint32_t c = 0; c < chunks; ++c) {
        if (pos + 8 > end) throw Malformed{onde + ": code chunks past the end"};
        const uint32_t stored = D.U32(pos + 4);
        if (!Chunk(D, pos, &plains[c])) erros.push_back(onde + ": code chunk does not decode to shader containers");
        else { offsets.insert(pos); ok[c] = 1; }
        pos += 8 + size_t(stored);
      }
      for (const auto& in : infos) {
        const bool tem = in.index < chunks && ok[in.index];
        if (!tem || TamContainer(plains[in.index].data(), plains[in.index].size(), in.offset) != in.length)
          erros.push_back(onde + ": shader record (chunk " + std::to_string(in.index) + ", offset " + std::to_string(in.offset) +
                          ", length " + std::to_string(in.length) + ") is not a container");
      }
      t.records += records;
    }
    ++t.caches;
    return offsets;
  }

  void Dados_(const Bytes& data, const std::string& onde, Pacote* pkg) {
    const Dados D{data.data(), data.size()};
    t.bytes += data.size();
    std::set<size_t> structure;
    try {
      if (pkg) {
        for (const auto& c : pkg->ShaderCaches()) {
          // NetIndex, fim da lista de propriedades ("None"), um inteiro (10 em todo cache), a plataforma (2 = Xbox 360),
          // depois o mapa de codigo comprimido com os nomes dos tipos como indices de 4 bytes.
          const uint32_t none = D.U32(c.first + 4);
          const uint8_t platform = D.U8(c.first + 16);
          if (none >= pkg->names.size() || pkg->names[none] != "None" || platform != 2)
            throw Malformed{onde + ": ShaderCache export not understood"};
          const auto s = Cache(D, c.first + 17, size_t(c.first) + c.second, 4, onde);
          structure.insert(s.begin(), s.end());
        }
      } else if (data.size() >= 4 && std::memcmp(data.data(), "GSMB", 4) == 0) {
        structure = Cache(D, 13, data.size(), 0, onde);
      }
    } catch (const Malformed& e) {
      erros.push_back(onde + ": " + e.msg);
    }
    // Padrao de cabecalho de chunk: 00 00 [00-7f]x 00 00 .. .. FF x x  (tamanho descomprimido < 0x8000, quadro FF repetindo-o)
    std::set<size_t> pattern;
    const uint8_t* d = data.data();
    const size_t n = data.size();
    size_t proximo = 0;  // re.finditer nao sobrepoe: o proximo candidato comeca depois deste, aceito ou nao
    for (size_t scan = 8; scan < n;) {
      const void* q = std::memchr(d + scan, 0xFF, n - scan);
      if (!q) break;
      const size_t ff = size_t(static_cast<const uint8_t*>(q) - d);
      scan = ff + 1;
      const size_t off = ff - 8;
      if (off < proximo || off + 11 > n) continue;
      if (d[off] || d[off + 1] || d[off + 2] >= 0x80 || d[off + 4] || d[off + 5] || d[off + 9] != d[off + 2] || d[off + 10] != d[off + 3])
        continue;
      proximo = off + 11;
      if (off + 13 > n) continue;
      const uint32_t stored = D.U32(off + 4);
      const uint32_t csize = D.U16(off + 11);
      if (stored != csize + 14) continue;
      if (structure.count(off) || Chunk(D, off, nullptr)) pattern.insert(off);
    }
    t.chunks_structure += structure.size();
    t.chunks_pattern += pattern.size();
    for (size_t o : structure) if (pattern.count(o)) ++t.chunks_both;
    std::vector<std::pair<size_t, size_t>> spans;
    for (size_t o : structure) spans.push_back({o, o + 8 + D.U32(o + 4)});
    for (size_t o : pattern) if (!structure.count(o)) spans.push_back({o, o + 8 + D.U32(o + 4)});
    // Chunks que o padrao nao ve: maiores que um quadro LZX (32 KiB), sem o cabecalho FF.
    for (size_t o : structure) if (!pattern.count(o) && D.U32(o) >= 0x8000) ++t.chunks_long;
    // Containers soltos. Nao os de dentro do fluxo de um chunk (o LZX guarda cru o que nao encolhe).
    std::sort(spans.begin(), spans.end());
    for (size_t i = 0; i + 3 <= n;) {
      const void* q = std::memchr(d + i, 0x10, n - 2 - i);
      if (!q) break;
      const size_t off = size_t(static_cast<const uint8_t*>(q) - d);
      i = off + 1;
      if (d[off + 1] != 0x2A || d[off + 2] != 0x11) continue;
      i = off + 3;
      // bisect_right(starts, off) - 1
      size_t lo = 0, hi = spans.size();
      while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (spans[mid].first <= off) lo = mid + 1; else hi = mid;
      }
      if (lo > 0 && off < spans[lo - 1].second) continue;
      const size_t s = TamContainer(d, n, off);
      if (s) { Add(d + off, s); ++t.plain; }
    }
  }
};

struct ExtratorUe3 : Extrator {
  const char* Nome() const override { return "ue3-xxx"; }

  void Executar(Contexto& ctx) override {
    const std::vector<std::string> roots = ctx.rec->Textos("extract.roots");
    std::set<std::string> skip_ext, skip_dirs;
    for (auto s : ctx.rec->Textos("extract.skip_ext")) skip_ext.insert(pc::Minusc(s));
    for (auto s : ctx.rec->Textos("extract.skip_dirs")) skip_dirs.insert(pc::Minusc(s));
    const int pv = int(ctx.rec->Inteiro("extract.package_version", 0)), lic = int(ctx.rec->Inteiro("extract.licensee", 0));

    std::error_code ec;
    fs::remove_all(ctx.containers, ec);
    fs::create_directories(ctx.containers);

    std::vector<fs::path> pastas;
    if (roots.empty()) pastas.push_back(ctx.game_root);
    else for (const auto& r : roots) pastas.push_back(ctx.game_root / pc::P8(r));
    struct Arq { fs::path caminho; std::string onde; uint64_t tam; };
    std::vector<Arq> arqs;
    uint64_t pulados = 0, pulados_sys = 0;
    for (const auto& pasta : pastas) {
      if (!fs::is_directory(pasta)) pc::Erro("folder to scan not found: " + pc::U8(pasta) + " (was the game copied to game_root?)");
      for (fs::recursive_directory_iterator it(pasta, ec), fim; !ec && it != fim; it.increment(ec)) {
        const std::string nome = pc::Minusc(pc::U8(it->path().filename()));
        if (it->is_directory(ec)) {
          if (skip_dirs.count(nome)) { it.disable_recursion_pending(); ++pulados_sys; }
          continue;
        }
        if (!it->is_regular_file(ec)) continue;
        if (skip_ext.count(pc::Minusc(pc::U8(it->path().extension())))) { ++pulados; continue; }
        arqs.push_back({it->path(), pc::U8(fs::relative(it->path(), ctx.game_root, ec)), it->file_size(ec)});
      }
    }
    if (arqs.empty()) pc::Erro("no game files to scan under game_root");
    std::sort(arqs.begin(), arqs.end(), [](const Arq& a, const Arq& b) { return a.tam > b.tam; });

    Bytes imagem;
    if (ctx.rec->Booleano("extract.scan_xex", true)) {
      const fs::path xexp = ctx.game_root / "default.xex";
      std::string info, e;
      if (fs::is_regular_file(xexp)) {
        if (disco::XexImagem(pc::LerArq(xexp), imagem, info, e)) pc::Log("default.xex: %s", info.c_str());
        else { pc::Log("warning: default.xex image not scanned (%s)", e.c_str()); imagem.clear(); }
      }
    }

    Global G;
    G.destino = ctx.containers;
    // Cada thread guarda um pacote inteiro descomprimido: limita pela RAM livre (2,5 GB cada).
    const int jobs = std::max(1, std::min(ctx.jobs, pc::JobsAuto(2.5)));
    pc::Log("ue3-xxx: scanning %zu files (%llu media/texture-cache files and %llu system-update folders skipped), %d threads", arqs.size(),
            (unsigned long long)pulados, (unsigned long long)pulados_sys, jobs);
    std::atomic<size_t> feitos{0};
    std::mutex mu_fim;
    Global::Totais total;
    std::vector<std::string> erros;
    bool versao_avisada = false;
    const size_t n_total = arqs.size() + (imagem.empty() ? 0 : 1);
    pc::EmParalelo(n_total, jobs, [&](size_t i) {
      Varredura V(G, pv, lic);
      std::string onde;
      try {
        Bytes dados;
        if (i < arqs.size()) {
          onde = arqs[i].onde;
          dados = pc::LerArq(arqs[i].caminho);
        } else {
          onde = "<xex image>";
          dados = imagem;
        }
        Pacote* pkg = nullptr;
        std::unique_ptr<Pacote> guarda;
        if (i < arqs.size() && dados.size() >= 16 && Dados{dados.data(), dados.size()}.U32(0) == kPackageTag) {
          if (Dados{dados.data(), dados.size()}.U32(4) == 0x20000) {  // inteiro comprimido: o arquivo e um chunk
            Bytes plano = ChunkComprimido(Dados{dados.data(), dados.size()}, 0);
            dados.swap(plano);
          }
          if (dados.size() >= 16 && Dados{dados.data(), dados.size()}.U32(0) == kPackageTag) {
            guarda = std::make_unique<Pacote>(Dados{dados.data(), dados.size()});
            Bytes desc = guarda->Descomprimido();
            dados.swap(desc);
            guarda->D = Dados{dados.data(), dados.size()};  // as tabelas valem para o pacote ja descomprimido
            pkg = guarda.get();
          }
        }
        if (pkg && pv && (int(pkg->versao) != pv || int(pkg->licenciado) != lic)) {
          std::lock_guard<std::mutex> l(mu_fim);
          if (!versao_avisada) {
            versao_avisada = true;
            pc::Log("warning: package %s is version %u licensee %u; the recipe expects %d/%d (the parser may not understand it)",
                    onde.c_str(), pkg->versao, pkg->licenciado, pv, lic);
          }
        }
        V.Dados_(dados, onde, pkg);
      } catch (const Malformed& e) {
        V.erros.push_back(onde + ": " + e.msg);
      } catch (const pc::Falha& f) {
        V.erros.push_back(onde + ": " + f.msg);
      }
      {
        std::lock_guard<std::mutex> l(mu_fim);
        total.containers += V.t.containers; total.plain += V.t.plain; total.chunks_structure += V.t.chunks_structure;
        total.chunks_pattern += V.t.chunks_pattern; total.chunks_both += V.t.chunks_both; total.chunks_long += V.t.chunks_long;
        total.caches += V.t.caches; total.records += V.t.records; total.bytes += V.t.bytes;
        erros.insert(erros.end(), V.erros.begin(), V.erros.end());
      }
      const size_t f = ++feitos;
      if (f % 100 == 0) pc::Log("  %zu/%zu files, %zu shaders so far", f, n_total, G.nomes.size());
    });

    size_t vs = 0;
    for (const auto& n : G.nomes) vs += n.rfind("vs_", 0) == 0;
    pc::Log("ue3-xxx: %zu files scanned, %.1f MiB decompressed", n_total, double(total.bytes) / 1048576.0);
    pc::Log("  shader caches parsed: %llu (%llu shader records); code chunks: %llu by structure, %llu by pattern, %llu by both (%llu longer than one LZX frame)",
            (unsigned long long)total.caches, (unsigned long long)total.records, (unsigned long long)total.chunks_structure,
            (unsigned long long)total.chunks_pattern, (unsigned long long)total.chunks_both, (unsigned long long)total.chunks_long);
    pc::Log("  containers found: %llu (%llu stored plain); unique shaders: %zu (%zu vertex, %zu pixel), %.1f MiB",
            (unsigned long long)total.containers, (unsigned long long)total.plain, G.nomes.size(), vs, G.nomes.size() - vs,
            double(G.novos_bytes) / 1048576.0);
    pc::Log("  decode errors: %zu", erros.size());
    for (size_t i = 0; i < erros.size() && i < 20; ++i) pc::Log("    %s", erros[i].c_str());
    if (!erros.empty())
      pc::Log("  (decode errors do not stop the install: the three searches are joined; the shader count and the expected hashes decide)");

    const int64_t minimo = ctx.rec->Inteiro("extract.min_shaders", 0);
    if (minimo && int64_t(G.nomes.size()) < minimo)
      pc::Erro("only " + std::to_string(G.nomes.size()) + " shaders were found, " + std::to_string(minimo) +
               " expected: the game files are incomplete or a different version");

    // Comparacao opcional com a pasta de um extrator anterior (so os nomes, sem diferenca de maiusculas).
    const std::string ref = ctx.Texto("extract.reference_dir");
    if (!ref.empty() && fs::is_directory(pc::P8(ref))) {
      std::unordered_set<std::string> r;
      for (const auto& f : fs::directory_iterator(pc::P8(ref)))
        if (f.path().extension() == ".bin") r.insert(pc::Minusc(pc::U8(f.path().filename())));
      std::unordered_set<std::string> meus;
      for (const auto& n : G.nomes) meus.insert(pc::Minusc(n));
      size_t achados = 0;
      for (const auto& n : r) achados += meus.count(n);
      pc::Log("  reference %s: %zu of its %zu shaders are in the result", ref.c_str(), achados, r.size());
    }
    pc::GravarTexto(ctx.work / "extract-report.txt",
                    "shaders " + std::to_string(G.nomes.size()) + " vs " + std::to_string(vs) + " errors " + std::to_string(erros.size()) + "\n");
  }
};
PS_REGISTRAR_EXTRATOR("ue3-xxx", ExtratorUe3);

}  // namespace
}  // namespace ps
