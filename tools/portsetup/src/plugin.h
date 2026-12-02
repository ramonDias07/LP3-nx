// portsetup - interface de plugins: Extrator (de onde vem os containers de shader) e Backend (formato final).
// Cada plugin se registra por nome com PS_REGISTRAR_EXTRATOR / PS_REGISTRAR_BACKEND no seu .cpp.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "comum.h"
#include "valor.h"

namespace ps {

using pc::Bytes;

// Tudo o que um plugin precisa saber da execucao. Os caminhos de pastas ja existem quando a etapa roda.
struct Contexto {
  const valor::Valor* rec = nullptr;  // receita inteira (TOML)
  fs::path exe_dir;                   // pasta do portsetup.exe (receitas\, tools\, data\ ficam ao lado)
  fs::path out;                       // --out
  fs::path work;                      // out\work   (temporarios; apagados no fim sem --keep-work)
  fs::path pkg;                       // out\switch\<pasta>   (o que vai para o cartao)
  fs::path game_root;                 // pkg\game_root
  fs::path saida;                     // work\saida: arquivos finais do backend (montar copia para pkg)
  fs::path containers;                // work\containers: {vs,ps}_<XXH3 MAIUSCULO>.bin do extrator
  fs::path logs;                      // work\logs
  int jobs = 1;                       // processos paralelos (--jobs ou automatico)

  // Caminho citado na receita (relativo ao exe_dir, ou absoluto).
  fs::path Rel(const std::string& s) const {
    const fs::path p = pc::P8(s);
    return p.is_absolute() ? p : exe_dir / p;
  }
  std::string Texto(const std::string& c, const std::string& padrao = "") const { return rec->Texto(c, padrao); }
  // Obrigatorio: erro amigavel (receita incompleta) se faltar.
  std::string Obrig(const std::string& c) const {
    const std::string s = rec->Texto(c);
    if (s.empty()) pc::Erro("recipe error: the key '" + c + "' is missing");
    return s;
  }
  // Ferramenta externa: erro amigavel se nao existir (instalacao danificada).
  fs::path Ferramenta(const std::string& chave) const {
    const fs::path p = Rel(Obrig(chave));
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) pc::Erro("a helper program is missing (" + pc::U8(p) + "). The installer folder is damaged; download it again.");
    return p;
  }
};

struct Extrator {
  virtual ~Extrator() = default;
  virtual const char* Nome() const = 0;
  // Le game_root (e o que a receita disser) e grava os containers em ctx.containers.
  virtual void Executar(Contexto& ctx) = 0;
};

struct Backend {
  virtual ~Backend() = default;
  virtual const char* Nome() const = 0;
  // containers -> formato intermediario (HLSL/SPIR-V/GLSL...) em ctx.work
  virtual void Traduzir(Contexto& ctx) = 0;
  // intermediario -> arquivos finais em ctx.saida
  virtual void Empacotar(Contexto& ctx) = 0;
};

using FabricaExtrator = std::function<std::unique_ptr<Extrator>()>;
using FabricaBackend = std::function<std::unique_ptr<Backend>()>;
std::map<std::string, FabricaExtrator>& Extratores();
std::map<std::string, FabricaBackend>& Backends();

struct RegistroExtrator { RegistroExtrator(const char* n, FabricaExtrator f) { Extratores()[n] = std::move(f); } };
struct RegistroBackend { RegistroBackend(const char* n, FabricaBackend f) { Backends()[n] = std::move(f); } };

#define PS_REGISTRAR_EXTRATOR(NOME, TIPO) static ::ps::RegistroExtrator g_reg_##TIPO(NOME, [] { return std::make_unique<TIPO>(); })
#define PS_REGISTRAR_BACKEND(NOME, TIPO) static ::ps::RegistroBackend g_reg_##TIPO(NOME, [] { return std::make_unique<TIPO>(); })

// Utilidades de shader compartilhadas entre plugins ---------------------------------------------------------------
// Nome de arquivo de container: vs_<HASH>.bin / ps_<HASH>.bin (HASH = XXH3-64 do container inteiro, maiusculo).
std::string NomeContainer(const Bytes& c);
// Carrega um shader_layout.json do B3 (originals, variants, codegen, vertex_probes).
valor::Valor LerJsonArq(const fs::path& p);

}  // namespace ps
