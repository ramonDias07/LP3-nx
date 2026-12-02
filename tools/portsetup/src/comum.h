// portsetup - utilidades comuns: log, erros, arquivos, processos, paralelismo, hashes, glob.
// Baseado no esqueleto do xmow_setup (X-Men): Rodar/EmParalelo/JobsAuto/Log.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace pc {

using Bytes = std::vector<uint8_t>;

// Erro "amigavel": a mensagem vai ao usuario como esta (em ingles).
struct Falha {
  std::string msg;
};
[[noreturn]] void Erro(const std::string& m);

void LogAbrir(const fs::path& arquivo, bool acrescentar);
void LogFechar();
void Log(const char* fmt, ...);
// Linha so no arquivo de log (detalhes de ferramentas externas).
void LogDetalhe(const std::string& texto);

std::string U8(const fs::path& p);
fs::path P8(const std::string& s);
std::string Maiusc(std::string s);
std::string Minusc(std::string s);
std::string Hex16(uint64_t v);                   // 16 digitos maiusculos
std::string HexBytes(const uint8_t* d, size_t n);  // minusculos
Bytes DeHex(const std::string& h);

Bytes LerArq(const fs::path& p);
std::string LerTexto(const fs::path& p);
void GravarArq(const fs::path& p, const void* d, size_t n);
void GravarTexto(const fs::path& p, const std::string& t);
std::string ShaArq(const fs::path& p);  // SHA-256 em hex minusculo, "" se nao abrir
uint64_t TamanhoPasta(const fs::path& p);
uint64_t LivreEm(const fs::path& p);  // bytes livres no volume do caminho (sobe ate um pai existente)
double Agora();
std::string FormatarBytes(uint64_t n);

// ---- processos ---------------------------------------------------------------------------------------------------
struct Ambiente {
  std::vector<std::pair<std::wstring, std::wstring>> definir;  // NOME=valor adicionados
  bool sem_banjo = true;  // remove BANJO_* herdados (uma variavel esquecida mudaria a saida)
};
extern HANDLE g_job;  // job object "kill on close" criado em main
// Roda exe com args; stdout+stderr vao para `log` (ou NUL). Devolve o codigo de saida, -1 se nao iniciou, -2 no timeout.
int Rodar(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& log, DWORD timeout_ms = INFINITE,
          const Ambiente* amb = nullptr);

template <class F>
void EmParalelo(size_t n, int jobs, F f) {
  std::atomic<size_t> prox{0};
  std::vector<std::thread> t;
  for (int k = 0; k < jobs; ++k)
    t.emplace_back([&] {
      for (size_t i; (i = prox++) < n;) f(i);
    });
  for (auto& x : t) x.join();
}
// Processos paralelos: threads de hardware limitadas pela RAM livre / gb_por_job.
int JobsAuto(double gb_por_job);

// ---- glob (sem diferenca de maiusculas; '/' separa pastas; * e ? nao cruzam '/', ** cruza) ---------------------------
bool GlobCasa(const std::string& padrao, const std::string& texto);
bool TemCuringa(const std::string& s);

}  // namespace pc
