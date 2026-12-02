// portsetup - instalador generico de shaders/dados para os ports de Switch de jogos de Xbox 360.
//   portsetup --recipe <arquivo.toml|nome> (--iso <imagem.iso> | --disc <pasta extraida>) --out <pasta>
//             [--jobs N] [--start S] [--until S] [--keep-work] [--verify] [--extras <pasta>]
// Etapas: entrada, extrair, traduzir, empacotar, conferir, montar (em ingles tambem: input, extract, translate, pack,
// verify, assemble). Sem argumentos (duplo clique): lista as receitas de receitas\ e pergunta a imagem e a saida.
// Codigos de saida: 0 ok, 1 uso/argumentos, 2 erro da instalacao (como o xmow_setup).
// Esqueleto do xmow_setup (X-Men): Rodar/EmParalelo/JobsAuto/Log, etapas --start/--until, disco.cpp/cripto.h.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "comum.h"

#include <conio.h>
#include <psapi.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <sstream>

#include "comum.h"
#include "cripto.h"
#include "fonte.h"
#include "plugin.h"

namespace {

using namespace ps;
using pc::Erro;
using pc::Log;
using pc::U8;
using valor::Valor;

constexpr int kNumEtapas = 6;
const char* kEtapas[kNumEtapas] = {"entrada", "extrair", "traduzir", "empacotar", "conferir", "montar"};
const char* kEtapasEn[kNumEtapas] = {"input", "extract", "translate", "pack", "verify", "assemble"};
const char* kVersao = "0.1";

struct Opcoes {
  std::wstring receita;
  fs::path iso, disc, out, extras;
  int jobs = 0;
  bool manter_work = false, verificar = false, interativo = false;
  int inicio = 0, fim = kNumEtapas - 1;
};

void Uso() {
  std::puts(
      "portsetup - builds the shader files and game data of a Switch port from your own Xbox 360 disc.\n"
      "usage: portsetup --recipe <recipe.toml | name> (--iso <image.iso> | --disc <extracted disc folder>) --out <folder>\n"
      "                 [--jobs N] [--start S] [--until S] [--keep-work] [--verify] [--extras <folder>]\n"
      "                 S = entrada|extrair|traduzir|empacotar|conferir|montar  (input|extract|translate|pack|verify|assemble)\n"
      "  --recipe     the game's recipe (TOML). A bare name looks in the receitas\\ folder next to the program\n"
      "  --iso        Xbox 360 disc image (XDVDFS; XGD2/XGD3/raw)\n"
      "  --disc       folder with the extracted disc (the same paths as on the disc)\n"
      "  --out        output folder; copy <out>\\switch to the root of the SD card\n"
      "  --jobs N     parallel processes (default: from the hardware threads and the free RAM)\n"
      "  --start S    resume from a stage (the earlier outputs in --out\\work must exist)\n"
      "  --until S    stop after a stage\n"
      "  --keep-work  keep <out>\\work (containers, HLSL, SPIR-V...) after a complete run\n"
      "  --verify     only check the hashes of an existing installation in <out>\\switch\\<folder>\n"
      "  --extras     folder with the release files named in the recipe ([[extra]]: the NRO, the toml...); default: the program's folder\n"
      "Run without arguments to be asked for the recipe and the paths.\n"
      "Exit codes: 0 ok, 1 wrong arguments, 2 install error (see portsetup.log).");
}

std::wstring Perguntar(const wchar_t* texto) {
  std::fputws(texto, stdout);
  std::fflush(stdout);
  wchar_t buf[4096];
  std::wstring r;
  DWORD lidos = 0, modo = 0;
  HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
  if (GetConsoleMode(in, &modo) && ReadConsoleW(in, buf, DWORD(std::size(buf) - 1), &lidos, nullptr)) r.assign(buf, lidos);
  else if (std::fgetws(buf, int(std::size(buf)), stdin)) r = buf;
  while (!r.empty() && (r.back() == L'\n' || r.back() == L'\r' || r.back() == L' ')) r.pop_back();
  while (!r.empty() && r.front() == L' ') r.erase(r.begin());
  if (r.size() >= 2 && r.front() == L'"' && r.back() == L'"') r = r.substr(1, r.size() - 2);
  return r;
}

void Pausar(const Opcoes& o) {
  DWORD modo = 0;
  if (!o.interativo || !GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &modo)) return;
  std::puts("Press any key to close.");
  _getch();
}

int NumeroEtapa(const std::wstring& s) {
  for (int k = 0; k < kNumEtapas; ++k)
    if (s == fs::path(kEtapas[k]).wstring() || s == fs::path(kEtapasEn[k]).wstring()) return k;
  Erro("unknown stage name (use --help)");
}

Valor LerReceita(const fs::path& p) {
  try {
    return valor::LerToml(pc::LerTexto(p));
  } catch (const valor::ErroSintaxe& e) {
    Erro("the recipe " + U8(p) + " is not valid: " + e.what());
  }
}

// ---- etapa 1: entrada -----------------------------------------------------------------------------------------------
void EtapaEntrada(Contexto& ctx, FonteDisco& fonte) {
  const Valor& rec = *ctx.rec;
  const std::string titulo = rec.Texto("game.title", rec.Texto("game.id"));
  const std::string dica = rec.Texto("disc.hint");
  const double t0 = pc::Agora();

  // espaco livre
  const double precisa_gb = double(rec.Inteiro("game.need_gb", 0));
  if (precisa_gb > 0) {
    const uint64_t livre = pc::LivreEm(ctx.out);
    if (livre < uint64_t(precisa_gb * double(1ull << 30)))
      Erro("not enough free disk space for the output folder: " + pc::FormatarBytes(livre) + " free, about " + std::to_string(int(precisa_gb)) +
           " GB needed (value from the recipe).");
  }

  // executavel: o hash decide se e o disco certo
  const std::string xex = rec.Texto("disc.xex");
  if (!xex.empty()) {
    const ArquivoDisco* a = fonte.Achar(xex);
    if (!a)
      Erro("this disc does not contain the expected game executable (" + xex + "). It is not the release this recipe supports of " + titulo + ". " + dica);
    const std::string esperado = pc::Minusc(rec.Texto("disc.xex_sha256"));
    if (!esperado.empty()) {
      const Bytes b = fonte.Ler(*a);
      const std::string h = cripto::Sha256::Of(b.data(), b.size());
      if (h != esperado)
        Erro("this is not the release of " + titulo + " that this installer supports (the game executable is different: SHA-256 " + h +
             "; a title update may have been applied). " + dica);
      Log("disc accepted: %s (executable SHA-256 matches the recipe)", titulo.c_str());
    } else {
      Log("note: the recipe has no executable hash; the disc was not checked against a tested release");
    }
  }

  // copias
  struct Copia { const ArquivoDisco* a; fs::path destino; };
  std::vector<Copia> copias;
  uint64_t bytes = 0;
  for (const Valor* c : rec.Tabelas("copy")) {
    const std::vector<std::string> froms = c->Textos("from");
    const std::string to = c->Texto("to");
    const bool opcional = c->Booleano("optional", false);
    if (froms.empty()) Erro("recipe error: a [[copy]] entry has no 'from'");
    for (std::string from : froms) {
      for (char& ch : from) if (ch == '\\') ch = '/';
      std::vector<const ArquivoDisco*> achados;
      for (const auto& a : fonte.Arquivos())
        if (pc::GlobCasa(from, a.caminho)) achados.push_back(&a);
      if (achados.empty()) {
        if (opcional) continue;
        Erro("this disc does not contain the expected game files (missing: " + from + "). " + dica);
      }
      // prefixo fixo: segmentos antes do primeiro com curinga
      std::string prefixo;
      {
        size_t pos = 0;
        while (true) {
          const size_t p = from.find('/', pos);
          if (p == std::string::npos) break;
          if (pc::TemCuringa(from.substr(pos, p - pos))) break;
          pos = p + 1;
        }
        prefixo = from.substr(0, pos);
      }
      const bool curinga = pc::TemCuringa(from);
      for (const auto* a : achados) {
        fs::path dest;
        if (curinga || (!to.empty() && (to.back() == '/' || to.back() == '\\'))) {
          std::string rel = curinga ? a->caminho.substr(std::min(prefixo.size(), a->caminho.size())) : a->caminho.substr(a->caminho.rfind('/') == std::string::npos ? 0 : a->caminho.rfind('/') + 1);
          dest = ctx.game_root / pc::P8(to) / pc::P8(rel);
        } else {
          dest = ctx.game_root / pc::P8(to.empty() ? a->caminho : to);
        }
        copias.push_back({a, dest});
        bytes += a->tamanho;
      }
    }
  }
  if (copias.empty()) Erro("the recipe lists no files to copy");
  Log("copying %zu files (%s) from the disc into %s", copias.size(), pc::FormatarBytes(bytes).c_str(), U8(ctx.game_root).c_str());
  fs::create_directories(ctx.game_root);
  if (pc::LivreEm(ctx.out) < bytes + (64ull << 20)) Erro("not enough free disk space on the output drive: " + pc::FormatarBytes(pc::LivreEm(ctx.out)) + " free, " + pc::FormatarBytes(bytes) + " needed for the game files.");
  size_t k = 0;
  uint64_t feito = 0;
  for (const auto& c : copias) {
    std::error_code ec;
    if (fs::is_regular_file(c.destino, ec) && fs::file_size(c.destino, ec) == c.a->tamanho) {  // retomada: ja copiado
      ++k;
      feito += c.a->tamanho;
      continue;
    }
    fonte.Extrair(*c.a, c.destino);
    feito += c.a->tamanho;
    ++k;
    if (c.a->tamanho >= (64u << 20) || k % 100 == 0) Log("  [%zu/%zu] %s (%s)", k, copias.size(), c.a->caminho.c_str(), pc::FormatarBytes(c.a->tamanho).c_str());
  }
  Log("game_root: %zu files, %s, %.0f s", copias.size(), pc::FormatarBytes(feito).c_str(), pc::Agora() - t0);
}

// ---- hashes esperados ----------------------------------------------------------------------------------------------
struct Resultado { int ok = 0, falhou = 0, sem_hash = 0; };

Resultado ConferirArquivos(const Valor& rec, const fs::path& base, bool fatal) {
  Resultado r;
  for (const Valor* e : rec.Tabelas("expect")) {
    const std::string nome = e->Texto("file");
    const std::string sha = pc::Minusc(e->Texto("sha256"));
    const fs::path f = base / pc::P8(nome);
    std::error_code ec;
    const bool existe = fs::is_regular_file(f, ec);
    const uint64_t tam = existe ? fs::file_size(f, ec) : 0;
    if (!existe) {
      Log("%s: MISSING", nome.c_str());
      ++r.falhou;
      if (fatal) Erro(nome + " was not produced");
      continue;
    }
    const int64_t esp_tam = e->Inteiro("size", -1);
    if (esp_tam >= 0 && uint64_t(esp_tam) != tam) {
      Log("%s: %llu bytes, expected %lld", nome.c_str(), (unsigned long long)tam, (long long)esp_tam);
      ++r.falhou;
      if (fatal) Erro(nome + " does not match the tested release (expected " + std::to_string(esp_tam) + " bytes, got " + std::to_string(tam) + ")");
      continue;
    }
    const std::string h = pc::ShaArq(f);
    if (sha.empty()) {
      Log("%s: %llu bytes, sha256 %s (no reference hash in the recipe)", nome.c_str(), (unsigned long long)tam, h.c_str());
      ++r.sem_hash;
    } else if (h != sha) {
      Log("%s: %llu bytes, sha256 %s DIFFERS from the recipe (%s)", nome.c_str(), (unsigned long long)tam, h.c_str(), sha.c_str());
      ++r.falhou;
      if (fatal) Erro(nome + " does not match the tested release (expected sha256 " + sha + ", got " + h + ")");
    } else {
      Log("%s: %llu bytes, sha256 %s OK", nome.c_str(), (unsigned long long)tam, h.c_str());
      ++r.ok;
    }
  }
  return r;
}

void CopiarArvore(const fs::path& de, const fs::path& para) {
  std::error_code ec;
  for (fs::recursive_directory_iterator it(de, ec), fim; !ec && it != fim; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    const fs::path alvo = para / fs::relative(it->path(), de, ec);
    fs::create_directories(alvo.parent_path(), ec);
    fs::copy_file(it->path(), alvo, fs::copy_options::overwrite_existing, ec);
    if (ec) Erro("cannot copy " + U8(it->path()) + " to " + U8(alvo) + ": " + ec.message());
  }
}

}  // namespace

namespace ps { int ToolMain(int argc, wchar_t** argv); }

int wmain(int argc, wchar_t** argv) {
  if (argc >= 3 && std::wstring(argv[1]) == L"--tool") return ps::ToolMain(argc - 2, argv + 2);
  Opcoes o;
  wchar_t exe[MAX_PATH * 4];
  GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
  const fs::path raiz = fs::path(exe).parent_path();
  try {
    for (int i = 1; i < argc; ++i) {
      const std::wstring a = argv[i];
      auto val = [&]() -> std::wstring {
        if (i + 1 >= argc) Erro("missing value after " + U8(fs::path(a)));
        return argv[++i];
      };
      if (a == L"--recipe") o.receita = val();
      else if (a == L"--iso") o.iso = val();
      else if (a == L"--disc") o.disc = val();
      else if (a == L"--out") o.out = val();
      else if (a == L"--extras") o.extras = val();
      else if (a == L"--keep-work") o.manter_work = true;
      else if (a == L"--verify") o.verificar = true;
      else if (a == L"--jobs") o.jobs = std::stoi(val());
      else if (a == L"--start") o.inicio = NumeroEtapa(val());
      else if (a == L"--until") o.fim = NumeroEtapa(val());
      else if (a == L"-h" || a == L"--help") { Uso(); return 0; }
      else Erro("unknown option '" + U8(fs::path(a)) + "' (use --help)");
    }
    if (argc == 1) {  // duplo clique: pergunta no console
      o.interativo = true;
      std::printf("portsetup %s - shader files and game data of a Switch port, from your own disc.\n\nRecipes available:\n", kVersao);
      std::vector<fs::path> lista;
      std::error_code ec;
      if (fs::is_directory(raiz / "receitas", ec))
        for (const auto& f : fs::directory_iterator(raiz / "receitas"))
          if (f.path().extension() == ".toml") lista.push_back(f.path());
      std::sort(lista.begin(), lista.end());
      if (lista.empty()) Erro("no recipes found in " + U8(raiz / "receitas") + ". The installer folder is damaged; download it again.");
      for (size_t k = 0; k < lista.size(); ++k) {
        std::string t = U8(lista[k].stem());
        try { t = LerReceita(lista[k]).Texto("game.title", t); } catch (...) {}
        std::printf("  %zu) %s\n", k + 1, t.c_str());
      }
      const std::wstring esc = Perguntar(L"Number of the game: ");
      size_t n = 0;
      try { n = size_t(std::stoul(esc)); } catch (...) {}
      if (n < 1 || n > lista.size()) Erro("no recipe chosen");
      o.receita = lista[n - 1].wstring();
      const std::wstring in = Perguntar(L"Path of your Xbox 360 disc image (.iso) or extracted disc folder: ");
      if (in.empty()) Erro("no input given");
      (fs::is_directory(in) ? o.disc : o.iso) = in;
      const fs::path padrao = raiz / (fs::path(o.receita).stem().wstring() + L"-SD");
      const std::wstring out = Perguntar((L"Output folder [" + padrao.wstring() + L"]: ").c_str());
      o.out = out.empty() ? padrao : fs::path(out);
    }
    if (o.receita.empty() || o.out.empty()) { Uso(); return 1; }
    if (!o.verificar && o.inicio == 0 && o.iso.empty() == o.disc.empty()) { Uso(); return 1; }
    if (!o.iso.empty() && !fs::is_regular_file(o.iso)) Erro("the image file does not exist: " + U8(o.iso));
    if (!o.disc.empty() && !fs::is_directory(o.disc)) Erro("the disc folder does not exist: " + U8(o.disc));
  } catch (const pc::Falha& f) {
    std::fprintf(stderr, "error: %s\n", f.msg.c_str());
    Pausar(o);
    return 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "error: bad arguments (%s)\n", e.what());
    return 1;
  }

  int rc = 0;
  try {
    o.out = fs::absolute(o.out);
    // receita: caminho, ou nome em receitas\ (com ou sem .toml)
    fs::path rpath = fs::path(o.receita);
    if (!fs::is_regular_file(rpath)) {
      fs::path alt = raiz / "receitas" / rpath;
      if (alt.extension() != ".toml") alt += ".toml";
      if (fs::is_regular_file(alt)) rpath = alt;
      else Erro("recipe not found: " + U8(rpath));
    }
    const Valor rec = LerReceita(rpath);
    const std::string id = rec.Texto("game.id"), pasta = rec.Texto("game.folder");
    if (id.empty() || pasta.empty()) Erro("recipe error: [game] needs 'id' and 'folder'");

    Contexto ctx;
    ctx.rec = &rec;
    ctx.exe_dir = raiz;
    ctx.out = o.out;
    ctx.work = o.out / "work";
    ctx.pkg = o.out / "switch" / pc::P8(pasta);
    ctx.game_root = ctx.pkg / "game_root";
    ctx.saida = ctx.work / "saida";
    ctx.containers = ctx.work / "containers";
    ctx.logs = ctx.work / "logs";
    fs::create_directories(ctx.out);

    if (o.verificar) {  // so confere os hashes da instalacao existente
      pc::LogAbrir(o.out / "portsetup.log", true);
      Log("portsetup %s --verify: %s in %s", kVersao, rec.Texto("game.title", id).c_str(), U8(ctx.pkg).c_str());
      const Resultado r = ConferirArquivos(rec, ctx.pkg, false);
      Log("verify: %d identical, %d different or missing, %d without a reference hash", r.ok, r.falhou, r.sem_hash);
      pc::LogFechar();
      Pausar(o);
      return r.falhou ? 2 : 0;
    }

    fs::create_directories(ctx.logs);
    pc::LogAbrir(o.out / "portsetup.log", o.inicio > 0);
    pc::g_job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(pc::g_job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    if (!cripto::Aes128Dec::SelfTest()) Erro("AES self test failed");
    ctx.jobs = o.jobs > 0 ? o.jobs : pc::JobsAuto(double(rec.Inteiro("translate.ram_per_job_mb", 1500)) / 1024.0);
    Log("portsetup %s: %s, recipe %s, %d parallel processes, output %s", kVersao, rec.Texto("game.title", id).c_str(), U8(rpath.filename()).c_str(), ctx.jobs,
        U8(o.out).c_str());

    const std::string nome_ext = rec.Texto("extract.extractor"), nome_back = rec.Texto("translate.backend");
    std::unique_ptr<Extrator> extrator;
    std::unique_ptr<Backend> backend;
    if (o.fim >= 1 && o.inicio <= 3) {
      auto ie = Extratores().find(nome_ext);
      if (ie == Extratores().end()) Erro("recipe error: unknown extractor '" + nome_ext + "'");
      extrator = ie->second();
      auto ib = Backends().find(nome_back);
      if (ib == Backends().end()) Erro("recipe error: unknown backend '" + nome_back + "'");
      backend = ib->second();
    }

    const double t_ini = pc::Agora();
    double t0 = t_ini;
    uint64_t disco_max = 0;
    auto feito = [&](const char* nome) {
      disco_max = std::max(disco_max, pc::TamanhoPasta(o.out));
      Log("stage %s: %.0f s (output folder now %s)", nome, pc::Agora() - t0, pc::FormatarBytes(disco_max).c_str());
      t0 = pc::Agora();
    };
    auto roda = [&](int k) { return o.inicio <= k && k <= o.fim; };
    int numero = 0;
    const int total = o.fim - o.inicio + 1;
    auto titulo = [&](int k) { Log("== %d/%d %s", ++numero, total, kEtapas[k]); };

    if (roda(0)) {
      titulo(0);
      std::unique_ptr<FonteDisco> fonte = o.iso.empty() ? AbrirPasta(o.disc) : AbrirIso(o.iso);
      EtapaEntrada(ctx, *fonte);
      feito("entrada");
    }
    if (roda(1)) {
      titulo(1);
      Log("extractor: %s", extrator->Nome());
      extrator->Executar(ctx);
      feito("extrair");
    }
    if (roda(2)) {
      titulo(2);
      Log("backend: %s", backend->Nome());
      backend->Traduzir(ctx);
      feito("traduzir");
    }
    if (roda(3)) {
      titulo(3);
      std::error_code ec;
      fs::remove_all(ctx.saida, ec);
      fs::create_directories(ctx.saida);
      backend->Empacotar(ctx);
      feito("empacotar");
    }
    if (roda(4)) {
      titulo(4);
      const Resultado r = ConferirArquivos(rec, ctx.saida, true);
      Log("verify: %d identical to the tested release, %d without a reference hash in the recipe", r.ok, r.sem_hash);
      feito("conferir");
    }
    if (roda(5)) {
      titulo(5);
      fs::create_directories(ctx.pkg);
      CopiarArvore(ctx.saida, ctx.pkg);
      for (const Valor* e : rec.Tabelas("extra")) {
        const fs::path de = (o.extras.empty() ? raiz : o.extras) / pc::P8(e->Texto("from"));
        const fs::path para = ctx.pkg / pc::P8(e->Texto("to", e->Texto("from")));
        std::error_code ec;
        if (!fs::is_regular_file(de, ec)) {
          Log("warning: %s was not found next to the installer, so it was not copied.", e->Texto("from").c_str());
          continue;
        }
        fs::create_directories(para.parent_path(), ec);
        fs::copy_file(de, para, fs::copy_options::overwrite_existing, ec);
        if (ec) Erro("cannot copy " + U8(de) + ": " + ec.message());
      }
      feito("montar");
    }

    JOBOBJECT_EXTENDED_LIMIT_INFORMATION q{};
    QueryInformationJobObject(pc::g_job, JobObjectExtendedLimitInformation, &q, sizeof(q), nullptr);
    PROCESS_MEMORY_COUNTERS pm{};
    pm.cb = sizeof(pm);
    GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof(pm));
    Log("peak memory: child processes together %.2f GB, portsetup itself %.2f GB; peak output folder %.2f GB", q.PeakJobMemoryUsed / 1073741824.0,
        pm.PeakPagefileUsage / 1073741824.0, double(disco_max) / 1e9);
    if (o.inicio == 0 && o.fim == kNumEtapas - 1 && !o.manter_work) {
      std::error_code ec;
      for (const auto& f : fs::directory_iterator(ctx.work, ec))
        if (f.path().filename() != "logs") fs::remove_all(f.path(), ec);
      Log("work\\ removed (logs kept in work\\logs; use --keep-work to keep everything)");
    }
    const std::string fim = rec.Texto("game.done_message");
    Log("OK (%.0f s). Copy %s to the root of the SD card%s%s", pc::Agora() - t_ini, U8(o.out / "switch").c_str(), fim.empty() ? "" : ". ", fim.c_str());
  } catch (const pc::Falha& f) {
    Log("ERROR: %s", f.msg.c_str());
    rc = 2;
  } catch (const std::exception& e) {
    Log("ERROR: unexpected problem (%s)", e.what());
    rc = 2;
  }
  pc::LogFechar();
  Pausar(o);
  return rc;
}
