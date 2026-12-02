// portsetup - utilidades comuns (ver comum.h).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "comum.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>

#include "cripto.h"

namespace pc {

namespace {
std::mutex g_log_mu;
FILE* g_log = nullptr;
}  // namespace
HANDLE g_job = nullptr;

void Erro(const std::string& m) { throw Falha{m}; }

void LogAbrir(const fs::path& arquivo, bool acrescentar) {
  LogFechar();
  g_log = _wfopen(arquivo.wstring().c_str(), acrescentar ? L"ab" : L"wb");
}
void LogFechar() {
  std::lock_guard<std::mutex> l(g_log_mu);
  if (g_log) std::fclose(g_log);
  g_log = nullptr;
}
void Log(const char* fmt, ...) {
  char buf[8192];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  std::lock_guard<std::mutex> l(g_log_mu);
  std::fputs(buf, stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
  if (g_log) { std::fputs(buf, g_log); std::fputc('\n', g_log); std::fflush(g_log); }
}
void LogDetalhe(const std::string& texto) {
  std::lock_guard<std::mutex> l(g_log_mu);
  if (g_log) { std::fputs(texto.c_str(), g_log); std::fputc('\n', g_log); std::fflush(g_log); }
}

std::string U8(const fs::path& p) {
  const auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
fs::path P8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string Maiusc(std::string s) {
  for (char& c : s) c = char(std::toupper((unsigned char)c));
  return s;
}
std::string Minusc(std::string s) {
  for (char& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string Hex16(uint64_t v) {
  char b[17];
  std::snprintf(b, sizeof(b), "%016llX", (unsigned long long)v);
  return b;
}
std::string HexBytes(const uint8_t* d, size_t n) {
  static const char* x = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) { s += x[d[i] >> 4]; s += x[d[i] & 15]; }
  return s;
}
Bytes DeHex(const std::string& h) {
  if (h.size() % 2) Erro("bad hex string in a data file");
  Bytes b(h.size() / 2);
  for (size_t i = 0; i < b.size(); ++i) b[i] = uint8_t(std::stoul(h.substr(2 * i, 2), nullptr, 16));
  return b;
}

Bytes LerArq(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) Erro("cannot read " + U8(p));
  return Bytes(std::istreambuf_iterator<char>(f), {});
}
std::string LerTexto(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) Erro("cannot read " + U8(p));
  return std::string(std::istreambuf_iterator<char>(f), {});
}
void GravarArq(const fs::path& p, const void* d, size_t n) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(static_cast<const char*>(d), std::streamsize(n));
  f.close();
  if (!f) Erro("cannot write " + U8(p) + " (disk full or folder not writable?)");
}
void GravarTexto(const fs::path& p, const std::string& t) { GravarArq(p, t.data(), t.size()); }
std::string ShaArq(const fs::path& p) {
  FILE* f = _wfopen(p.wstring().c_str(), L"rb");
  if (!f) return "";
  cripto::Sha256 s;
  std::vector<char> b(1u << 20);
  size_t n;
  while ((n = std::fread(b.data(), 1, b.size(), f)) > 0) s.Update(b.data(), n);
  std::fclose(f);
  return cripto::Sha256::Hex(s.Final());
}
uint64_t TamanhoPasta(const fs::path& p) {
  uint64_t t = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(p, ec), fim; !ec && it != fim; it.increment(ec))
    if (it->is_regular_file(ec)) t += it->file_size(ec);
  return t;
}
uint64_t LivreEm(const fs::path& p) {
  std::error_code ec;
  fs::path q = fs::absolute(p, ec);
  while (!q.empty() && !fs::exists(q, ec) && q.has_parent_path() && q.parent_path() != q) q = q.parent_path();
  ULARGE_INTEGER livre{};
  if (!GetDiskFreeSpaceExW(q.wstring().c_str(), &livre, nullptr, nullptr)) return UINT64_MAX;
  return livre.QuadPart;
}
double Agora() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}
std::string FormatarBytes(uint64_t n) {
  char b[64];
  if (n >= (1ull << 30)) std::snprintf(b, sizeof(b), "%.2f GB", double(n) / double(1ull << 30));
  else std::snprintf(b, sizeof(b), "%.1f MB", double(n) / double(1ull << 20));
  return b;
}

// ---- processos ---------------------------------------------------------------------------------------------------
namespace {
std::wstring Aspas(const std::wstring& a) {
  if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
  std::wstring r = L"\"";
  size_t barras = 0;
  for (wchar_t c : a) {
    if (c == L'\\') { ++barras; continue; }
    if (c == L'"') r.append(barras * 2 + 1, L'\\');
    else r.append(barras, L'\\');
    barras = 0;
    r += c;
  }
  r.append(barras * 2, L'\\');
  return r + L"\"";
}
std::wstring MaiuscW(std::wstring s) {
  for (auto& c : s) c = wchar_t(towupper(c));
  return s;
}
// Bloco de ambiente (ordenado, como o Windows quer) com as alteracoes pedidas.
std::vector<wchar_t> BlocoAmbiente(const Ambiente& amb) {
  std::vector<std::pair<std::wstring, std::wstring>> v;
  wchar_t* env = GetEnvironmentStringsW();
  for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
    const std::wstring item = p;
    const size_t eq = item.find(L'=', 1);
    if (eq == std::wstring::npos) continue;
    const std::wstring nome = item.substr(0, eq);
    if (amb.sem_banjo && MaiuscW(nome).rfind(L"BANJO_", 0) == 0) continue;
    v.emplace_back(nome, item.substr(eq + 1));
  }
  FreeEnvironmentStringsW(env);
  for (const auto& d : amb.definir) {
    bool achou = false;
    for (auto& e : v)
      if (MaiuscW(e.first) == MaiuscW(d.first)) { e.second = d.second; achou = true; }
    if (!achou) v.push_back(d);
  }
  std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return MaiuscW(a.first) < MaiuscW(b.first); });
  std::vector<wchar_t> r;
  for (const auto& e : v) {
    const std::wstring s = e.first + L"=" + e.second;
    r.insert(r.end(), s.begin(), s.end());
    r.push_back(0);
  }
  r.push_back(0);
  return r;
}
}  // namespace

int Rodar(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& log, DWORD timeout_ms, const Ambiente* amb) {
  std::wstring cmd = Aspas(exe.wstring());
  for (const auto& a : args) cmd += L" " + Aspas(a);
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  if (!log.empty()) {
    std::error_code ec;
    fs::create_directories(log.parent_path(), ec);
  }
  HANDLE h = CreateFileW(log.empty() ? L"NUL" : log.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return -1;
  SIZE_T tam = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &tam);
  std::vector<uint8_t> lista(tam);
  auto* attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(lista.data());
  InitializeProcThreadAttributeList(attr, 1, 0, &tam);
  UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &h, sizeof(h), nullptr, nullptr);
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = nullptr;
  si.StartupInfo.hStdOutput = h;
  si.StartupInfo.hStdError = h;
  si.lpAttributeList = attr;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> linha(cmd.begin(), cmd.end());
  linha.push_back(0);
  std::vector<wchar_t> bloco;
  if (amb) bloco = BlocoAmbiente(*amb);
  DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED;
  if (amb) flags |= CREATE_UNICODE_ENVIRONMENT;
  // Working directory = the program's own folder, so DLLs next to it (dxcompiler.dll, libc++.dll) are found first.
  const std::wstring cwd = exe.has_parent_path() ? exe.parent_path().wstring() : L"";
  const BOOL ok = CreateProcessW(exe.wstring().c_str(), linha.data(), nullptr, nullptr, TRUE, flags, amb ? bloco.data() : nullptr,
                                 cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
  DeleteProcThreadAttributeList(attr);
  CloseHandle(h);
  if (!ok) return -1;
  if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  int r;
  if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_TIMEOUT) {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, INFINITE);
    r = -2;
  } else {
    DWORD c = 0;
    GetExitCodeProcess(pi.hProcess, &c);
    r = int(c);
  }
  CloseHandle(pi.hProcess);
  return r;
}

int JobsAuto(double gb_por_job) {
  const int hw = int(std::max(1u, std::thread::hardware_concurrency()));
  MEMORYSTATUSEX m{};
  m.dwLength = sizeof(m);
  GlobalMemoryStatusEx(&m);
  const int ram = int(std::max<double>(1.0, double(m.ullAvailPhys) / (gb_por_job * double(1ull << 30))));
  return std::max(1, std::min(hw, ram));
}

// ---- glob ----------------------------------------------------------------------------------------------------------
bool TemCuringa(const std::string& s) { return s.find_first_of("*?") != std::string::npos; }

namespace {
bool Casa(const char* p, const char* t) {
  while (*p) {
    if (p[0] == '*' && p[1] == '*') {
      const char* q = p + 2;
      if (*q == '/') ++q;
      if (!*q) return true;
      for (const char* x = t;; ++x) {
        if (Casa(q, x)) return true;
        if (!*x) return false;
      }
    }
    if (*p == '*') {
      const char* q = p + 1;
      for (const char* x = t;; ++x) {
        if (Casa(q, x)) return true;
        if (!*x || *x == '/') return false;
      }
    }
    if (!*t) return false;
    if (*p == '?') { if (*t == '/') return false; }
    else if (std::tolower((unsigned char)*p) != std::tolower((unsigned char)*t)) return false;
    ++p; ++t;
  }
  return !*t;
}
}  // namespace
bool GlobCasa(const std::string& padrao, const std::string& texto) { return Casa(padrao.c_str(), texto.c_str()); }

}  // namespace pc
