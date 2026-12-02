// portsetup - valor dinamico (usado por TOML e JSON) e os dois leitores minimos.
// TOML: so o subconjunto das receitas (tabelas [a.b], arrays de tabelas [[a]], strings, inteiros, booleanos, arrays,
// tabelas em linha). JSON: o suficiente para data\*.json (objetos, listas, strings, numeros, true/false/null).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace valor {

struct Valor;
using Lista = std::vector<Valor>;
using Tabela = std::map<std::string, Valor>;

struct Valor {
  enum Tipo { Nulo, Bool, Int, Real, Str, Vetor, Mapa } tipo = Nulo;
  bool b = false;
  int64_t i = 0;
  double d = 0;
  std::string s;
  std::shared_ptr<Lista> v;
  std::shared_ptr<Tabela> m;

  static Valor NovoMapa() { Valor x; x.tipo = Mapa; x.m = std::make_shared<Tabela>(); return x; }
  static Valor NovoVetor() { Valor x; x.tipo = Vetor; x.v = std::make_shared<Lista>(); return x; }

  bool Tem(const std::string& k) const { return tipo == Mapa && m->count(k) != 0; }
  const Valor* Achar(const std::string& k) const {
    if (tipo != Mapa) return nullptr;
    auto it = m->find(k);
    return it == m->end() ? nullptr : &it->second;
  }
  // Caminho com pontos: "extract.layout". Devolve nullptr se faltar algo.
  const Valor* Caminho(const std::string& c) const {
    const Valor* x = this;
    size_t a = 0;
    while (x && a <= c.size()) {
      size_t p = c.find('.', a);
      if (p == std::string::npos) p = c.size();
      x = x->Achar(c.substr(a, p - a));
      a = p + 1;
    }
    return x;
  }
  std::string Texto(const std::string& c, const std::string& padrao = "") const {
    const Valor* x = Caminho(c);
    return x && x->tipo == Valor::Str ? x->s : padrao;
  }
  int64_t Inteiro(const std::string& c, int64_t padrao = 0) const {
    const Valor* x = Caminho(c);
    return x && x->tipo == Valor::Int ? x->i : padrao;
  }
  bool Booleano(const std::string& c, bool padrao = false) const {
    const Valor* x = Caminho(c);
    return x && x->tipo == Valor::Bool ? x->b : padrao;
  }
  // Lista de textos; um texto sozinho vira lista de um item.
  std::vector<std::string> Textos(const std::string& c) const {
    std::vector<std::string> r;
    const Valor* x = Caminho(c);
    if (!x) return r;
    if (x->tipo == Valor::Str) r.push_back(x->s);
    else if (x->tipo == Valor::Vetor)
      for (const auto& e : *x->v)
        if (e.tipo == Valor::Str) r.push_back(e.s);
    return r;
  }
  // Lista de tabelas ([[nome]] no TOML).
  std::vector<const Valor*> Tabelas(const std::string& c) const {
    std::vector<const Valor*> r;
    const Valor* x = Caminho(c);
    if (x && x->tipo == Valor::Vetor)
      for (const auto& e : *x->v)
        if (e.tipo == Valor::Mapa) r.push_back(&e);
    return r;
  }
};

struct ErroSintaxe : std::runtime_error {
  using std::runtime_error::runtime_error;
};

namespace detalhe {

inline void AppendUtf8(std::string& s, uint32_t c) {
  if (c < 0x80) s += char(c);
  else if (c < 0x800) { s += char(0xC0 | (c >> 6)); s += char(0x80 | (c & 63)); }
  else if (c < 0x10000) { s += char(0xE0 | (c >> 12)); s += char(0x80 | ((c >> 6) & 63)); s += char(0x80 | (c & 63)); }
  else { s += char(0xF0 | (c >> 18)); s += char(0x80 | ((c >> 12) & 63)); s += char(0x80 | ((c >> 6) & 63)); s += char(0x80 | (c & 63)); }
}

struct Leitor {
  const std::string& t;
  size_t p = 0;
  int linha = 1;
  explicit Leitor(const std::string& texto) : t(texto) {}
  [[noreturn]] void Falha(const std::string& m) const { throw ErroSintaxe("line " + std::to_string(linha) + ": " + m); }
  bool Fim() const { return p >= t.size(); }
  char C() const { return p < t.size() ? t[p] : '\0'; }
  void Avancar() { if (p < t.size() && t[p] == '\n') ++linha; ++p; }

  // Texto entre aspas duplas (com escapes) ou simples (literal).
  std::string Texto() {
    const char q = C();
    std::string r;
    if (q == '\'') {
      ++p;
      while (!Fim() && C() != '\'') { if (C() == '\n') Falha("unterminated string"); r += C(); ++p; }
      if (Fim()) Falha("unterminated string");
      ++p;
      return r;
    }
    ++p;
    while (true) {
      if (Fim() || C() == '\n') Falha("unterminated string");
      char c = C();
      ++p;
      if (c == '"') break;
      if (c != '\\') { r += c; continue; }
      c = C();
      ++p;
      switch (c) {
        case 'n': r += '\n'; break;
        case 't': r += '\t'; break;
        case 'r': r += '\r'; break;
        case 'b': r += '\b'; break;
        case 'f': r += '\f'; break;
        case '"': r += '"'; break;
        case '\\': r += '\\'; break;
        case '/': r += '/'; break;
        case 'u': case 'U': {
          const int n = c == 'u' ? 4 : 8;
          uint32_t u = 0;
          for (int k = 0; k < n; ++k) {
            const char h = C();
            ++p;
            u = u * 16 + uint32_t(h >= '0' && h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
          }
          AppendUtf8(r, u);
          break;
        }
        default: Falha("bad escape in string");
      }
    }
    return r;
  }
};

}  // namespace detalhe

// ---- JSON ---------------------------------------------------------------------------------------------------------
inline Valor LerJsonValor(detalhe::Leitor& l);
inline void PularEspJson(detalhe::Leitor& l) {
  while (!l.Fim() && (l.C() == ' ' || l.C() == '\t' || l.C() == '\r' || l.C() == '\n')) l.Avancar();
}
inline Valor LerJsonValor(detalhe::Leitor& l) {
  PularEspJson(l);
  Valor r;
  const char c = l.C();
  if (c == '{') {
    r = Valor::NovoMapa();
    ++l.p;
    PularEspJson(l);
    if (l.C() == '}') { ++l.p; return r; }
    while (true) {
      PularEspJson(l);
      if (l.C() != '"') l.Falha("expected a key");
      std::string k = l.Texto();
      PularEspJson(l);
      if (l.C() != ':') l.Falha("expected ':'");
      ++l.p;
      (*r.m)[k] = LerJsonValor(l);
      PularEspJson(l);
      if (l.C() == ',') { ++l.p; continue; }
      if (l.C() == '}') { ++l.p; return r; }
      l.Falha("expected ',' or '}'");
    }
  }
  if (c == '[') {
    r = Valor::NovoVetor();
    ++l.p;
    PularEspJson(l);
    if (l.C() == ']') { ++l.p; return r; }
    while (true) {
      r.v->push_back(LerJsonValor(l));
      PularEspJson(l);
      if (l.C() == ',') { ++l.p; continue; }
      if (l.C() == ']') { ++l.p; return r; }
      l.Falha("expected ',' or ']'");
    }
  }
  if (c == '"') { r.tipo = Valor::Str; r.s = l.Texto(); return r; }
  if (l.t.compare(l.p, 4, "true") == 0) { l.p += 4; r.tipo = Valor::Bool; r.b = true; return r; }
  if (l.t.compare(l.p, 5, "false") == 0) { l.p += 5; r.tipo = Valor::Bool; return r; }
  if (l.t.compare(l.p, 4, "null") == 0) { l.p += 4; return r; }
  size_t q = l.p;
  bool real = false;
  while (q < l.t.size() && std::string("+-0123456789.eE").find(l.t[q]) != std::string::npos) {
    if (l.t[q] == '.' || l.t[q] == 'e' || l.t[q] == 'E') real = true;
    ++q;
  }
  if (q == l.p) l.Falha("unexpected character");
  const std::string num = l.t.substr(l.p, q - l.p);
  l.p = q;
  if (real) { r.tipo = Valor::Real; r.d = std::stod(num); }
  else { r.tipo = Valor::Int; r.i = std::stoll(num); }
  return r;
}
inline Valor LerJson(const std::string& texto) {
  detalhe::Leitor l(texto);
  Valor r = LerJsonValor(l);
  PularEspJson(l);
  if (!l.Fim()) l.Falha("extra text after the JSON value");
  return r;
}

// ---- TOML ---------------------------------------------------------------------------------------------------------
inline void PularEspToml(detalhe::Leitor& l, bool quebras) {
  while (!l.Fim()) {
    const char c = l.C();
    if (c == ' ' || c == '\t' || c == '\r') { ++l.p; continue; }
    if (quebras && c == '\n') { l.Avancar(); continue; }
    if (quebras && c == '#') { while (!l.Fim() && l.C() != '\n') ++l.p; continue; }
    break;
  }
}
inline std::string ChaveToml(detalhe::Leitor& l) {
  if (l.C() == '"' || l.C() == '\'') return l.Texto();
  const size_t a = l.p;
  while (!l.Fim() && (isalnum((unsigned char)l.C()) || l.C() == '_' || l.C() == '-')) ++l.p;
  if (a == l.p) l.Falha("expected a key");
  return l.t.substr(a, l.p - a);
}
inline std::vector<std::string> ChavesToml(detalhe::Leitor& l) {
  std::vector<std::string> r;
  while (true) {
    PularEspToml(l, false);
    r.push_back(ChaveToml(l));
    PularEspToml(l, false);
    if (l.C() == '.') { ++l.p; continue; }
    return r;
  }
}
inline Valor ValorToml(detalhe::Leitor& l);
inline Valor ValorToml(detalhe::Leitor& l) {
  PularEspToml(l, false);
  Valor r;
  const char c = l.C();
  if (c == '"' || c == '\'') {
    if (l.t.compare(l.p, 3, "\"\"\"") == 0 || l.t.compare(l.p, 3, "'''") == 0) l.Falha("multi-line strings are not supported");
    r.tipo = Valor::Str;
    r.s = l.Texto();
    return r;
  }
  if (c == '[') {
    r = Valor::NovoVetor();
    ++l.p;
    while (true) {
      PularEspToml(l, true);
      if (l.C() == ']') { ++l.p; return r; }
      r.v->push_back(ValorToml(l));
      PularEspToml(l, true);
      if (l.C() == ',') { ++l.p; continue; }
      if (l.C() == ']') { ++l.p; return r; }
      l.Falha("expected ',' or ']' in an array");
    }
  }
  if (c == '{') {
    r = Valor::NovoMapa();
    ++l.p;
    PularEspToml(l, false);
    if (l.C() == '}') { ++l.p; return r; }
    while (true) {
      PularEspToml(l, false);
      const std::string k = ChaveToml(l);
      PularEspToml(l, false);
      if (l.C() != '=') l.Falha("expected '='");
      ++l.p;
      (*r.m)[k] = ValorToml(l);
      PularEspToml(l, false);
      if (l.C() == ',') { ++l.p; continue; }
      if (l.C() == '}') { ++l.p; return r; }
      l.Falha("expected ',' or '}' in an inline table");
    }
  }
  if (l.t.compare(l.p, 4, "true") == 0) { l.p += 4; r.tipo = Valor::Bool; r.b = true; return r; }
  if (l.t.compare(l.p, 5, "false") == 0) { l.p += 5; r.tipo = Valor::Bool; return r; }
  size_t q = l.p;
  while (q < l.t.size() && !strchr(" \t\r\n,]}#", l.t[q])) ++q;
  std::string num = l.t.substr(l.p, q - l.p);
  if (num.empty()) l.Falha("missing value");
  l.p = q;
  num.erase(std::remove(num.begin(), num.end(), '_'), num.end());
  try {
    if (num.find_first_of(".eE") != std::string::npos && num.rfind("0x", 0) != 0) { r.tipo = Valor::Real; r.d = std::stod(num); }
    else { r.tipo = Valor::Int; r.i = std::stoll(num, nullptr, 0); }
  } catch (...) { l.Falha("bad value '" + num + "'"); }
  return r;
}

inline Valor LerToml(const std::string& texto) {
  detalhe::Leitor l(texto);
  Valor raiz = Valor::NovoMapa();
  Valor* atual = &raiz;
  auto descer = [&](Valor* t, const std::string& k) -> Valor* {
    auto it = t->m->find(k);
    if (it == t->m->end()) it = t->m->emplace(k, Valor::NovoMapa()).first;
    Valor* x = &it->second;
    if (x->tipo == Valor::Vetor) {  // [a.b] under [[a]]: the last table of the array
      if (x->v->empty()) l.Falha("empty array of tables");
      x = &x->v->back();
    }
    if (x->tipo != Valor::Mapa) l.Falha("key '" + k + "' is not a table");
    return x;
  };
  while (true) {
    PularEspToml(l, true);
    if (l.Fim()) break;
    if (l.C() == '[') {
      const bool dupla = l.t.compare(l.p, 2, "[[") == 0;
      l.p += dupla ? 2 : 1;
      auto ch = ChavesToml(l);
      PularEspToml(l, false);
      if (l.C() != ']' || (dupla && l.t.compare(l.p, 2, "]]") != 0)) l.Falha("bad table header");
      l.p += dupla ? 2 : 1;
      Valor* t = &raiz;
      for (size_t k = 0; k + 1 < ch.size(); ++k) t = descer(t, ch[k]);
      if (dupla) {
        auto it = t->m->find(ch.back());
        if (it == t->m->end()) it = t->m->emplace(ch.back(), Valor::NovoVetor()).first;
        if (it->second.tipo != Valor::Vetor) l.Falha("'" + ch.back() + "' is not an array of tables");
        it->second.v->push_back(Valor::NovoMapa());
        atual = &it->second.v->back();
      } else {
        atual = descer(t, ch.back());
      }
    } else {
      auto ch = ChavesToml(l);
      PularEspToml(l, false);
      if (l.C() != '=') l.Falha("expected '=' after the key");
      ++l.p;
      Valor v = ValorToml(l);
      Valor* t = atual;
      for (size_t k = 0; k + 1 < ch.size(); ++k) t = descer(t, ch[k]);
      if (t->m->count(ch.back())) l.Falha("duplicate key '" + ch.back() + "'");
      (*t->m)[ch.back()] = std::move(v);
    }
    PularEspToml(l, false);
    if (l.C() == '#') while (!l.Fim() && l.C() != '\n') ++l.p;
    if (!l.Fim() && l.C() != '\n') l.Falha("unexpected text after a value");
  }
  return raiz;
}

}  // namespace valor
