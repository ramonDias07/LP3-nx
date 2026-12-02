// portsetup - early-alpha pass for the renut pixel shaders: port of lp3-nx tools\renut_early_alpha.py (the renut wrapper)
// on top of tools\early_alpha.py (banjo-nx banjo_gpu_early_alpha). Function by function, same order of passes, so the
// shaders get the same copy as the Python gives them.
//
// What the pass does (from early_alpha.py): an alpha-tested pixel shader computes its whole colour before its alpha test
// throws the pixel away. When the alpha needs only a few early texture fetches, a pixel that fails can stop there. For
// every ps_*.hlsl XenosRecomp wrote, the pass parses main() (the translator's regular statement forms), slices it
// backwards from the alpha clips, takes the earliest top-level point after which the slice has no texture fetch it cannot
// repeat, and emits `bool banjoEarlyAlphaFails(<registers live there>)` (the slice) plus a call site under
// `g_AlphaTestFunc != 7u`. Every copy is executed against main() on random inputs (an interpreter in float32); a shader
// whose copy differs once keeps no copy.
//
// Differences from the Python tool, all on purpose: runs in memory instead of through the file; the strip of a file an
// earlier version processed is not ported (a fresh XenosRecomp dump never has a copy in it).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "early_alpha.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <tuple>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "comum.h"
#include "pyre.h"

namespace ps {
namespace {

using S = std::string;
using VS = std::vector<S>;
using R = pyre::Regex;
using M = pyre::Match;

struct Unsup {
  S why;
};

// ---- Python-ish string helpers ---------------------------------------------------------------------------------------
bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
S Strip(const S& s) {
  size_t a = 0, b = s.size();
  while (a < b && IsWs(s[a])) ++a;
  while (b > a && IsWs(s[b - 1])) --b;
  return s.substr(a, b - a);
}
S Lstrip(const S& s) {
  size_t a = 0;
  while (a < s.size() && IsWs(s[a])) ++a;
  return s.substr(a);
}
bool StartsWith(const S& s, const S& p) { return s.compare(0, p.size(), p) == 0 && s.size() >= p.size(); }
bool EndsWith(const S& s, const S& p) { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; }
VS Split(const S& s, char sep) {
  VS out;
  size_t st = 0;
  for (;;) {
    size_t k = s.find(sep, st);
    if (k == S::npos) { out.push_back(s.substr(st)); break; }
    out.push_back(s.substr(st, k - st));
    st = k + 1;
  }
  return out;
}
S Join(const VS& v, const S& sep) {
  S o;
  for (size_t i = 0; i < v.size(); ++i) { if (i) o += sep; o += v[i]; }
  return o;
}
S Replace(const S& s, const S& a, const S& b) {
  S out;
  size_t pos = 0;
  for (;;) {
    size_t k = s.find(a, pos);
    if (k == S::npos) { out.append(s, pos, S::npos); break; }
    out.append(s, pos, k - pos);
    out += b;
    pos = k + a.size();
  }
  return out;
}
int CountCh(const S& s, char c) { return int(std::count(s.begin(), s.end(), c)); }
bool Has(const S& s, const S& sub) { return s.find(sub) != S::npos; }

// ---- constants of the module ----------------------------------------------------------------------------------------
const char* MARK = "banjo_gpu_early_alpha";
const double BIG = 1099511627776.0;                 // 2 ** 40
const double FINITE = 1.2676506002282294e30;        // 2 ** 100
const int MAX_COPY = 160;
const int MIN_FETCHES_SKIPPED = 2;
const int MIN_STATEMENTS_SKIPPED = 24;
const double FLT_MAXD = 3.4028234663852886e38;

const std::set<S> FETCHES = {"tfetch1D", "tfetch2D", "tfetch3D", "tfetchCube", "tfetch2DBicubic", "getWeights2D"};
const std::set<S> HOISTABLE = {"tfetch1D", "tfetch2D", "tfetch3D"};
const std::set<S> COMPONENTWISE = {"saturate", "abs", "rsqrt", "rcp", "sqrt", "exp2", "log2", "frac", "floor", "ceil", "trunc", "round", "sign", "sin", "cos", "clamp", "min", "max", "select", "isnan"};
// renut: CONSTRUCTORS gets bool = 1
const std::map<S, int> CONSTRUCTORS = {{"float", 1}, {"float2", 2}, {"float3", 3}, {"float4", 4}, {"bool", 1}};
const std::map<S, double> SCALAR_NAMES = {{"FLT_MIN", -FLT_MAXD}, {"FLT_MAX", FLT_MAXD}, {"BANJO_FLT_LO", -FLT_MAXD}, {"BANJO_FLT_HI", FLT_MAXD}};
// UNIFORM_VECTORS of early_alpha plus the renut update
const std::set<S> UNIFORM_VECTORS = {"ColorFactor", "SolidColor", "g_ResolutionScale", "g_ViewportSize", "g_ScreenOffset", "g_ScreenScale", "g_PixelOrigin"};
const std::map<S, int> UNIFORM_WIDTHS = {{"g_ResolutionScale", 1}, {"g_ViewportSize", 2}, {"g_ScreenOffset", 2}, {"g_ScreenScale", 2}, {"g_PixelOrigin", 2}};

bool IsDigitCh(char c) { return c >= '0' && c <= '9'; }
bool WordCh(char c) { return IsDigitCh(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// ---- expression tree -----------------------------------------------------------------------------------------------
struct N;
using NP = std::shared_ptr<const N>;
struct N {
  S t;               // tag
  S a, b;            // strings (num text, var name, op, call name, swizzle, component)
  int i = 0;         // const index / bool index / component
  std::vector<NP> k, k2;
  NP call;           // opq: the call node
};
NP Mk(const S& t, const S& a = S(), const S& b = S(), int i = 0, std::vector<NP> k = {}, std::vector<NP> k2 = {}, NP call = nullptr) {
  auto n = std::make_shared<N>();
  n->t = t; n->a = a; n->b = b; n->i = i; n->k = std::move(k); n->k2 = std::move(k2); n->call = std::move(call);
  return n;
}

bool IsUniformName(const S& name) {
  // re.match(r's\d+_', name): 's' digits+ '_'
  if (name.size() >= 3 && name[0] == 's' && IsDigitCh(name[1])) {
    size_t k = 1;
    while (k < name.size() && IsDigitCh(name[k])) ++k;
    if (k < name.size() && name[k] == '_') return true;
  }
  return name == "cubeMapData" || UNIFORM_VECTORS.count(name);
}

bool FullMatchRx(const R& re, const S& s) { M m; return re.FullMatch(s, m); }

int VarWidth(const S& name) {
  // renut_early_alpha.var_width
  auto uw = UNIFORM_WIDTHS.find(name);
  if (uw != UNIFORM_WIDTHS.end()) return uw->second;
  static const R pb(R"re(pb\d+)re");
  static const R inorm(R"re(i(?:Normal|Tangent|Binormal)\d)re");
  if (name == "lod" || FullMatchRx(pb, name)) return 1;
  if (FullMatchRx(inorm, name)) return 4;
  if (name == "iPointCoord") return 2;
  // early_alpha.var_width
  if (EndsWith(name, "_InvSize") && IsUniformName(name)) return 2;
  if (UNIFORM_VECTORS.count(name)) return 4;
  if (name == "ps" || name == "p0" || name == "iFace" || SCALAR_NAMES.count(name) || StartsWith(name, "banjoTmp") || StartsWith(name, "me_alu_") || IsUniformName(name)) return 1;
  static const R reg(R"re((r\d+|c\d+|oC\d|iTexCoord\d+|iColor\d+|iPos))re");
  if (FullMatchRx(reg, name)) return 4;
  throw Unsup{"variable " + name};
}

// ---- tokens and parser ---------------------------------------------------------------------------------------------
struct Tok {
  S kind, text;
};

std::vector<Tok> Tokenize(const S& s0) {
  S s = s0;
  while (!s.empty() && IsWs(s.back())) s.pop_back();
  std::vector<Tok> out;
  size_t pos = 0;
  while (pos < s.size()) {
    size_t p = pos;
    while (p < s.size() && IsWs(s[p])) ++p;
    if (p >= s.size()) throw Unsup{"token: " + s.substr(pos, 24)};  // (cannot happen: s is rstripped)
    // hex
    if (s[p] == '0' && p + 1 < s.size() && s[p + 1] == 'x') {
      size_t q = p + 2;
      while (q < s.size() && std::isxdigit((unsigned char)s[q])) ++q;
      if (q > p + 2) {
        if (q < s.size() && s[q] == 'u') ++q;
        out.push_back({"hex", s.substr(p, q - p)});
        pos = q;
        continue;
      }
    }
    // num: (\d+\.\d*|\.\d+|\d+)([eE][-+]?\d+)?
    {
      size_t q = p;
      bool ok = false;
      if (IsDigitCh(s[q])) {
        size_t r = q;
        while (r < s.size() && IsDigitCh(s[r])) ++r;
        if (r < s.size() && s[r] == '.') {
          ++r;
          while (r < s.size() && IsDigitCh(s[r])) ++r;
        }
        q = r;
        ok = true;
      } else if (s[q] == '.' && q + 1 < s.size() && IsDigitCh(s[q + 1])) {
        size_t r = q + 1;
        while (r < s.size() && IsDigitCh(s[r])) ++r;
        q = r;
        ok = true;
      }
      if (ok) {
        if (q < s.size() && (s[q] == 'e' || s[q] == 'E')) {
          size_t r = q + 1;
          if (r < s.size() && (s[r] == '-' || s[r] == '+')) ++r;
          if (r < s.size() && IsDigitCh(s[r])) {
            while (r < s.size() && IsDigitCh(s[r])) ++r;
            q = r;
          }
        }
        out.push_back({"num", s.substr(p, q - p)});
        pos = q;
        continue;
      }
    }
    // id
    if ((s[p] >= 'A' && s[p] <= 'Z') || (s[p] >= 'a' && s[p] <= 'z') || s[p] == '_') {
      size_t q = p + 1;
      while (q < s.size() && WordCh(s[q])) ++q;
      out.push_back({"id", s.substr(p, q - p)});
      pos = q;
      continue;
    }
    // op
    {
      static const char* two[] = {"&&", "||", "==", "!=", "<=", ">="};
      bool done = false;
      for (const char* t : two) if (s.compare(p, 2, t) == 0) { out.push_back({"op", t}); pos = p + 2; done = true; break; }
      if (done) continue;
      if (std::strchr("-+*/?:<>!(),.", s[p])) {
        out.push_back({"op", S(1, s[p])});
        pos = p + 1;
        continue;
      }
    }
    throw Unsup{"token: " + s.substr(pos, 24)};
  }
  return out;
}

const std::vector<VS> LEVELS = {{"||"}, {"&&"}, {"==", "!="}, {"<", "<=", ">", ">="}, {"+", "-"}, {"*", "/"}};
const std::set<S> COMPARISONS = {"==", "!=", "<", "<=", ">", ">="};

struct Parser {
  std::vector<Tok> t;
  size_t i = 0;
  explicit Parser(const S& text) : t(Tokenize(text)) {}
  bool End() const { return i >= t.size(); }
  bool At(const S& v) const { return !End() && t[i].kind == "op" && t[i].text == v; }
  Tok Take(const char* v = nullptr) {
    if (End() || (v && t[i].text != v)) throw Unsup{S("expected ") + (v ? v : "") + ", found " + (End() ? "None" : t[i].text)};
    return t[i++];
  }
  NP Whole() {
    NP n = Expr();
    if (i != t.size()) throw Unsup{"trailing " + t[i].text};
    return n;
  }
  NP Expr() {
    NP c = Binary(0);
    if (At("?")) {
      Take("?");
      NP a = Expr();
      Take(":");
      NP b = Expr();
      return Mk("tern", "", "", 0, {c, a, b});
    }
    return c;
  }
  NP Binary(size_t level) {
    if (level == LEVELS.size()) return Unary();
    NP a = Binary(level + 1);
    while (!End() && t[i].kind == "op" && std::find(LEVELS[level].begin(), LEVELS[level].end(), t[i].text) != LEVELS[level].end()) {
      S op = Take().text;
      NP b = Binary(level + 1);
      a = Mk("bin", op, "", 0, {a, b});
    }
    return a;
  }
  NP Unary() {
    if (At("-") || At("!")) {
      S op = Take().text;
      NP x = Unary();
      return Mk("un", op, "", 0, {x});
    }
    NP n = Primary();
    while (At(".")) {
      Take(".");
      Tok tk = Take();
      static const R sw(R"re([xyzw]{1,4})re");
      if (tk.kind != "id" || !FullMatchRx(sw, tk.text)) throw Unsup{"member " + tk.text};
      n = Mk("swz", tk.text, "", 0, {n});
    }
    return n;
  }
  NP Primary() {
    if (End()) throw Unsup{"primary None None"};
    const Tok k = t[i];
    // renut: asfloat(0x...)
    if (k.kind == "id" && k.text == "asfloat" && i + 3 < t.size() && t[i + 1].kind == "op" && t[i + 1].text == "(" && t[i + 2].kind == "hex" && t[i + 3].kind == "op" && t[i + 3].text == ")") {
      S word = t[i + 2].text;
      i += 4;
      return Mk("num", "asfloat(" + (EndsWith(word, "u") ? word : word + "u") + ")");
    }
    if (k.kind == "op" && k.text == "(") {
      Take();
      NP n = Expr();
      Take(")");
      return n;
    }
    if (k.kind == "num" || k.kind == "hex") {
      Take();
      return Mk("num", k.text);
    }
    if (k.kind == "id") {
      Take();
      const S v = k.text;
      if (At("(")) {
        Take("(");
        std::vector<NP> args;
        if (!At(")")) {
          args.push_back(Expr());
          while (At(",")) {
            Take(",");
            args.push_back(Expr());
          }
        }
        Take(")");
        if ((v == "and" || v == "or" || v == "banjoAnd" || v == "banjoOr") && args.size() == 2) return Mk("bin", (v == "and" || v == "banjoAnd") ? "&&" : "||", "", 0, {args[0], args[1]});
        if (v == "banjoSel" && args.size() == 3) return Mk("tern", "", "", 0, {args[0], args[1], args[2]});
        if (v == "banjoSel0" && args.size() == 2) return Mk("tern", "", "", 0, {args[0], Mk("num", "0.0"), args[1]});
        return Mk("call", v, "", 0, args);
      }
      static const R cre(R"re(__C(\d+))re");
      M m;
      if (cre.FullMatch(v, m)) return Mk("const", "", "", std::stoi(m.str(v, 1)));
      if (v == "true" || v == "false") return Mk("num", v == "true" ? "1.0" : "0.0");
      return Mk("var", v);
    }
    throw Unsup{"primary " + k.kind + " " + k.text};
  }
};

// ---- widths and components -----------------------------------------------------------------------------------------
int Width(const NP& n) {
  const S& t = n->t;
  if (t == "num") return 1;
  if (t == "var") return VarWidth(n->a);
  if (t == "const") return 4;
  if (t == "swz") { Width(n->k[0]); return int(n->a.size()); }
  if (t == "un") return Width(n->k[0]);
  if (t == "bin") {
    if (n->a == "&&" || n->a == "||") {
      if (Width(n->k[0]) != 1 || Width(n->k[1]) != 1) throw Unsup{"vector logic"};
      return 1;
    }
    return std::max(Width(n->k[0]), Width(n->k[1]));
  }
  if (t == "tern") {
    if (Width(n->k[0]) != 1) throw Unsup{"vector condition"};
    return std::max(Width(n->k[1]), Width(n->k[2]));
  }
  if (t == "call") {
    const S& f = n->a;
    const auto& args = n->k;
    if (FETCHES.count(f)) return f != "getWeights2D" ? 4 : 2;
    if (f == "dot" || f == "max4" || f == "BANJO_BOOL") return 1;
    auto c = CONSTRUCTORS.find(f);
    if (c != CONSTRUCTORS.end()) {
      int sum = 0;
      for (auto& a : args) sum += Width(a);
      if (sum != c->second && !(args.size() == 1 && Width(args[0]) == 1)) throw Unsup{"constructor"};
      return c->second;
    }
    if (COMPONENTWISE.count(f)) {
      if (args.empty()) throw Unsup{"ValueError"};
      int w = 0;
      for (auto& a : args) w = std::max(w, Width(a));
      return w;
    }
    return 4;
  }
  throw Unsup{"node " + t};
}

NP Comp(const NP& n, int i);
NP Bc(const NP& n, int i) { return Width(n) == 1 ? Comp(n, 0) : Comp(n, i); }

NP Comp(const NP& n, int i) {
  const S& t = n->t;
  if (t == "num") return n;
  if (t == "var") return VarWidth(n->a) == 1 ? Mk("sv", n->a) : Mk("vc", n->a, S(1, "xyzw"[i]));
  if (t == "const") return Mk("cc", "", S(1, "xyzw"[i]), n->i);
  if (t == "swz") {
    const NP& inner = n->k[0];
    size_t pos = S("xyzw").find(n->a.at(size_t(i)));
    return Comp(inner, int(pos));
  }
  if (t == "un") return Mk("un", n->a, "", 0, {Bc(n->k[0], i)});
  if (t == "bin") return Mk("bin", n->a, "", 0, {Bc(n->k[0], i), Bc(n->k[1], i)});
  if (t == "tern") return Mk("tern", "", "", 0, {Comp(n->k[0], 0), Bc(n->k[1], i), Bc(n->k[2], i)});
  if (t == "call") {
    const S& f = n->a;
    const auto& args = n->k;
    if (f == "BANJO_BOOL") {
      if (args.size() != 1 || args[0]->t != "num") throw Unsup{"BANJO_BOOL"};
      return Mk("bb", "", "", std::stoi(args[0]->a));
    }
    if (f == "dot") {
      if (args.size() != 2) throw Unsup{"ValueError"};
      int w = Width(args[0]);
      if (Width(args[1]) != w) throw Unsup{"dot widths"};
      std::vector<NP> xs, ys;
      for (int j = 0; j < w; ++j) xs.push_back(Comp(args[0], j));
      for (int j = 0; j < w; ++j) ys.push_back(Comp(args[1], j));
      return Mk("dot", "", "", 0, xs, ys);
    }
    if (f == "max4") {
      std::vector<NP> xs;
      for (int j = 0; j < 4; ++j) xs.push_back(Bc(args.at(0), j));
      return Mk("max4", "", "", 0, xs);
    }
    if (CONSTRUCTORS.count(f)) {
      if (args.size() == 1 && Width(args[0]) == 1) return Comp(args[0], 0);
      std::vector<NP> flat;
      for (auto& a : args) { int w = Width(a); for (int j = 0; j < w; ++j) flat.push_back(Comp(a, j)); }
      if (i >= int(flat.size())) throw Unsup{"IndexError"};
      return flat[size_t(i)];
    }
    if (COMPONENTWISE.count(f)) {
      std::vector<NP> xs;
      for (auto& a : args) xs.push_back(Bc(a, i));
      return Mk("call", f, "", 0, xs);
    }
    return Mk("opq", "", "", i, {}, {}, n);
  }
  throw Unsup{"node " + t};
}

using VarSet = std::set<S>;
VarSet Reads(const NP& s);
VarSet FullReads(const NP& n) {
  VarSet out;
  int w = Width(n);
  for (int i = 0; i < w; ++i) { auto r = Reads(Comp(n, i)); out.insert(r.begin(), r.end()); }
  return out;
}
VarSet Reads(const NP& s) {
  const S& t = s->t;
  VarSet out;
  if (t == "vc") { if (!IsUniformName(s->a)) out.insert(s->a + "." + s->b); return out; }
  if (t == "sv") { if (!(SCALAR_NAMES.count(s->a) || IsUniformName(s->a))) out.insert(s->a); return out; }
  if (t == "cc" || t == "num" || t == "bb") return out;
  if (t == "opq") {
    for (auto& a : s->call->k) { auto r = FullReads(a); out.insert(r.begin(), r.end()); }
    return out;
  }
  if (t == "un") return Reads(s->k[0]);
  if (t == "bin") { out = Reads(s->k[0]); auto r = Reads(s->k[1]); out.insert(r.begin(), r.end()); return out; }
  if (t == "tern") { for (auto& x : s->k) { auto r = Reads(x); out.insert(r.begin(), r.end()); } return out; }
  if (t == "call" || t == "max4") { for (auto& x : s->k) { auto r = Reads(x); out.insert(r.begin(), r.end()); } return out; }
  if (t == "dot") { for (auto& x : s->k) { auto r = Reads(x); out.insert(r.begin(), r.end()); } for (auto& x : s->k2) { auto r = Reads(x); out.insert(r.begin(), r.end()); } return out; }
  throw Unsup{"reads " + t};
}

bool Copyable(const NP& s, bool fetch_ok) {
  const S& t = s->t;
  if (t == "opq") {
    if (!(fetch_ok && HOISTABLE.count(s->call->a))) return false;
    for (auto& a : s->call->k) { int w = Width(a); for (int j = 0; j < w; ++j) if (!Copyable(Comp(a, j), fetch_ok)) return false; }
    return true;
  }
  if (t == "vc" || t == "sv" || t == "cc" || t == "num" || t == "bb") return true;
  if (t == "un") return Copyable(s->k[0], fetch_ok);
  if (t == "bin") return Copyable(s->k[0], fetch_ok) && Copyable(s->k[1], fetch_ok);
  if (t == "tern" || t == "call" || t == "max4") { for (auto& x : s->k) if (!Copyable(x, fetch_ok)) return false; return true; }
  if (t == "dot") { for (auto& x : s->k) if (!Copyable(x, fetch_ok)) return false; for (auto& x : s->k2) if (!Copyable(x, fetch_ok)) return false; return true; }
  return false;
}

// iter_nodes: pre-order over scalar nodes (descending into opaque calls' arguments)
void IterNodes(const NP& n, std::vector<NP>& out) {
  out.push_back(n);
  const S& t = n->t;
  if (t == "un") IterNodes(n->k[0], out);
  else if (t == "bin") { IterNodes(n->k[0], out); IterNodes(n->k[1], out); }
  else if (t == "tern" || t == "call" || t == "max4") { for (auto& x : n->k) IterNodes(x, out); }
  else if (t == "dot") { for (auto& x : n->k) IterNodes(x, out); for (auto& x : n->k2) IterNodes(x, out); }
  else if (t == "opq") {
    for (auto& a : n->call->k) { int w = Width(a); for (int j = 0; j < w; ++j) IterNodes(Comp(a, j), out); }
  }
}

// ---- emission of scalar nodes ----------------------------------------------------------------------------------------
S Emit(const NP& s);
S EmitVector(const NP& n) {
  if (n->t == "var" && IsUniformName(n->a)) return n->a;
  int w = Width(n);
  if (w == 1) return Emit(Comp(n, 0));
  VS parts;
  for (int j = 0; j < w; ++j) parts.push_back(Emit(Comp(n, j)));
  return "float" + std::to_string(w) + "(" + Join(parts, ", ") + ")";
}
S Emit(const NP& s) {
  const S& t = s->t;
  if (t == "num") return s->a;
  if (t == "vc") return s->a + "." + s->b;
  if (t == "sv") return s->a;
  if (t == "cc") return "__C" + std::to_string(s->i) + "." + s->b;
  if (t == "bb") return "BANJO_BOOL(" + std::to_string(s->i) + ")";
  if (t == "un") return "(" + s->a + Emit(s->k[0]) + ")";
  if (t == "bin") {
    if (s->a == "&&" || s->a == "||") return S(s->a == "&&" ? "banjoAnd" : "banjoOr") + "(" + Emit(s->k[0]) + ", " + Emit(s->k[1]) + ")";
    return "(" + Emit(s->k[0]) + " " + s->a + " " + Emit(s->k[1]) + ")";
  }
  if (t == "tern") return "banjoSel(" + Emit(s->k[0]) + ", " + Emit(s->k[1]) + ", " + Emit(s->k[2]) + ")";
  if (t == "call") {
    VS a;
    for (auto& x : s->k) a.push_back(Emit(x));
    return s->a + "(" + Join(a, ", ") + ")";
  }
  if (t == "dot") {
    size_t w = s->k.size();
    if (w == 1) return "(" + Emit(s->k[0]) + " * " + Emit(s->k2[0]) + ")";
    VS xs, ys;
    for (auto& x : s->k) xs.push_back(Emit(x));
    for (auto& x : s->k2) ys.push_back(Emit(x));
    return "dot(float" + std::to_string(w) + "(" + Join(xs, ", ") + "), float" + std::to_string(w) + "(" + Join(ys, ", ") + "))";
  }
  if (t == "max4") {
    VS xs;
    for (auto& x : s->k) xs.push_back(Emit(x));
    return "max4(float4(" + Join(xs, ", ") + "))";
  }
  if (t == "opq" && HOISTABLE.count(s->call->a)) {
    VS a;
    for (auto& x : s->call->k) a.push_back(EmitVector(x));
    return s->call->a + "(" + Join(a, ", ") + ")." + S(1, "xyzw"[s->i]);
  }
  throw Unsup{"emit " + t};
}

// ---- statements ------------------------------------------------------------------------------------------------------
struct Guard {
  int kind;  // 0 abs, 1 zero, 2 literal
  int n;
  char c;
  bool operator<(const Guard& o) const { return std::tie(kind, n, c) < std::tie(o.kind, o.n, o.c); }
  bool operator==(const Guard& o) const { return kind == o.kind && n == o.n && c == o.c; }
};
using GuardSet = std::set<Guard>;

struct Fact {
  bool has_uniform = false;
  int un = 0;
  char uc = 0;
  std::optional<double> bound;
  GuardSet guards;
  bool fetchy = false;
  std::optional<double> value;
};
using FactP = std::shared_ptr<const Fact>;
using FState = std::map<S, FactP>;
using FStateP = std::shared_ptr<const FState>;

struct Stmt;
using SP = std::shared_ptr<Stmt>;
struct Stmt {
  S kind;
  S dest;
  std::vector<std::pair<S, NP>> comps;
  NP cond;
  std::vector<SP> body;
  int line = 0, end = 0;
  FStateP pre;
  bool has_literal = false;
  double literal[4] = {0, 0, 0, 0};
  bool decl = false, fetch_ok = false;
};
SP MkStmt(const S& kind, int line) {
  auto s = std::make_shared<Stmt>();
  s->kind = kind;
  s->line = line;
  s->end = line;
  return s;
}

SP MakeAssign(const S& dest, const std::optional<S>& mask0, const S& text, int line) {
  NP node = Parser(text).Whole();
  int w = Width(node);
  S mask;
  if (!mask0) mask = VarWidth(dest) == 1 ? S() : S("xyzw");
  else mask = *mask0;
  SP st = MkStmt("assign", line);
  st->dest = dest;
  if (mask.empty()) {
    if (w != 1) throw Unsup{"scalar from vector"};
    st->comps.push_back({S(), Comp(node, 0)});
    return st;
  }
  if (w != 1 && w < int(mask.size())) throw Unsup{"width " + std::to_string(w) + " into ." + mask};
  for (size_t j = 0; j < mask.size(); ++j) st->comps.push_back({S(1, mask[j]), Bc(node, int(j))});
  return st;
}

float BitsToFloat(uint32_t w) { float f; std::memcpy(&f, &w, 4); return f; }

// regexes of parse_body (renut forms)
const R& ConstRe() { static const R re(R"re(g_C\((\d+)\))re"); return re; }
const R& AlphaClipRe() { static const R re(R"re(^\[branch\] if \(g_SpecConstants\(\) & SPEC_CONSTANT_ALPHA_TEST\)\s*\{\s*clip\(alphaTestValue\(oC0\.w\)\);$)re"); return re; }
const R& BlendSkipRe() { static const R re(R"re(^if \(\(g_SpecConstants\(\) & SPEC_CONSTANT_BLEND_SKIP_(ALPHA|ZERO)\) != 0 && .*\) discard;$)re"); return re; }
const R& KillRe() { static const R re(R"re(^clip\((?:banjoSel\((.*), -1, 1\)|(.*) \? -1 : 1)\);$)re"); return re; }
const R& DeclRe() { static const R re(R"re(^(float4|float|bool|int|uint|CubeMapData)\s+(\w+)\s*=\s*(.*);$)re"); return re; }
const R& AssignRe() { static const R re(R"re(^(r\d+|oC\d|ps|p0|banjoTmp\d+|pb\d+)(?:\.([xyzw]{1,4}))?\s*=\s*(.*);$)re"); return re; }
const R& LiteralRe() { static const R re(R"re(^(?:asfloat\(uint4\(|BANJO_LITERAL_(?:PS|VS)\(\d+, )(0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+)(?:\)\)|, \d+\))$)re"); return re; }

const S& LineAt(const VS& lines, int i) {
  if (i < 0 || i >= int(lines.size())) throw Unsup{"IndexError"};
  return lines[size_t(i)];
}

std::vector<SP> ParseBody(const VS& lines, int first, int last) {
  std::vector<SP> root;
  struct Frame {
    std::vector<SP>* list;
    SP owner;
  };
  std::vector<Frame> stack;
  SP pending_if;
  std::vector<SP>* current = &root;
  int i = first;
  while (i < last) {
    const S raw = Strip(LineAt(lines, i));
    S s = ConstRe().Sub(raw, [&](const M& m) { return "__C" + m.str(raw, 1); });
    if (s.empty() || StartsWith(s, "//")) { ++i; continue; }
    M tm;
    if (pending_if) {
      if (s != "{") throw Unsup{"if without brace"};
      stack.push_back({current, pending_if});
      current = &pending_if->body;
      pending_if = nullptr;
    } else if (s == "{" && i + 1 < last && StartsWith(Strip(LineAt(lines, i + 1)), "// banjo_gpu_pred_select")) {
      static const R pmre(R"re(^const bool banjoPred = (!?)p0;$)re");
      M pm;
      const S l2 = Strip(LineAt(lines, i + 2));
      bool okpm = pmre.MatchAt(l2, 0, pm);
      if (!okpm || !StartsWith(Strip(LineAt(lines, i + 3)), "[branch] if (or(banjoPred, (g_SpecConstants() & SPEC_CONSTANT_PRED_BRANCHES") || Strip(LineAt(lines, i + 4)) != "{")
        throw Unsup{"pred_select block"};
      int first_body = i + 5;
      while (first_body < last && StartsWith(Strip(LineAt(lines, first_body)), "const ") && Has(LineAt(lines, first_body), "banjoKeep_")) ++first_body;
      int k = first_body;
      static const R selre(R"re(^\w+ = select\((?:bool4\()?banjoPred\b)re");
      while (k < last && !selre.MatchAt(Strip(LineAt(lines, k)), 0, tm) && Strip(LineAt(lines, k)) != "}") ++k;
      int depth = 0, end = -1;
      for (int e = i; e < last; ++e) {
        S t = Strip(LineAt(lines, e));
        depth += CountCh(t, '{') - CountCh(t, '}');
        if (depth == 0) { end = e; break; }
      }
      if (end < 0) throw Unsup{"pred_select block not closed"};
      NP cond = Parser(pm.str(l2, 1) + "p0").Whole();
      SP st = MkStmt("if", i);
      st->cond = Comp(cond, 0);
      st->body = ParseBody(lines, first_body, k);
      st->end = end;
      current->push_back(st);
      i = end;
    } else if (s == "{") {
      stack.push_back({current, nullptr});
    } else if (s == "}") {
      if (stack.empty()) throw Unsup{"unbalanced"};
      Frame f = stack.back();
      stack.pop_back();
      current = f.list;
      if (f.owner) f.owner->end = i;
    } else if (AlphaClipRe().MatchAt(s, 0, tm)) {
      int j = i + 1;
      while (Strip(LineAt(lines, j)).empty()) ++j;
      if (Strip(LineAt(lines, j)) != "}") throw Unsup{"alpha clip block"};
      SP st = MkStmt("aclip", i);
      st->end = j;
      current->push_back(st);
      i = j;
    } else if (BlendSkipRe().MatchAt(s, 0, tm)) {
      current->push_back(MkStmt("kill", i));
    } else if (KillRe().MatchAt(s, 0, tm)) {
      S c = !tm.str(s, 1).empty() ? tm.str(s, 1) : tm.str(s, 2);
      SP st = MkStmt("kill", i);
      st->cond = Comp(Parser(c).Whole(), 0);
      current->push_back(st);
    } else if (s == "return;" || s == "return false;") {
      current->push_back(MkStmt("ret", i));
    } else if (s == "return banjoAlphaFailsEarly(oC0.w);") {
      current->push_back(MkStmt("aclip", i));
    } else if (StartsWith(s, "if (") && EndsWith(s, ")")) {
      NP cond = Parser(s.substr(3)).Whole();
      if (Width(cond) != 1) throw Unsup{"vector if"};
      pending_if = MkStmt("if", i);
      pending_if->cond = Comp(cond, 0);
      current->push_back(pending_if);
    } else if (DeclRe().MatchAt(s, 0, tm)) {
      const S ty = tm.str(s, 1), name = tm.str(s, 2), text = tm.str(s, 3);
      M lm;
      if (ty == "int" || ty == "uint" || ty == "CubeMapData") {
        if (name != "a0" && name != "banjoNextA0" && name != "aL" && name != "cubeMapData") throw Unsup{"declaration " + name};
      } else if (ty == "float4" && LiteralRe().MatchAt(text, 0, lm)) {
        SP st = MkStmt("assign", i);
        st->dest = name;
        for (int c = 0; c < 4; ++c) {
          uint32_t w = uint32_t(std::stoull(lm.str(text, c + 1), nullptr, 16));
          char buf[40];
          std::snprintf(buf, sizeof buf, "asfloat(0x%xu)", w);
          st->comps.push_back({S(1, "xyzw"[c]), Mk("num", buf)});
          st->literal[c] = double(BitsToFloat(w));
        }
        st->has_literal = true;
        st->decl = stack.empty();
        current->push_back(st);
      } else {
        SP st = MakeAssign(name, std::nullopt, text, i);
        st->decl = stack.empty() && !StartsWith(name, "me_alu_");
        current->push_back(st);
      }
    } else if (AssignRe().MatchAt(s, 0, tm)) {
      std::optional<S> mask;
      if (tm.has(2)) mask = tm.str(s, 2);
      current->push_back(MakeAssign(tm.str(s, 1), mask, tm.str(s, 3), i));
    } else {
      throw Unsup{"statement: " + s.substr(0, 60)};
    }
    ++i;
  }
  if (!stack.empty() || pending_if) throw Unsup{"unclosed block"};
  return root;
}

struct Main3 {
  int start, open_, close;
};
Main3 FindMain(const VS& lines) {
  int start = -1;
  for (size_t i = 0; i < lines.size(); ++i) if (StartsWith(lines[i], "void main(")) { start = int(i); break; }
  if (start < 0) throw Unsup{"no main"};
  int open_ = -1;
  for (int i = start; i < int(lines.size()); ++i) if (Strip(lines[size_t(i)]) == "{") { open_ = i; break; }
  if (open_ < 0) throw Unsup{"StopIteration"};
  int depth = 0;
  for (int i = open_; i < int(lines.size()); ++i) {
    S s = Strip(lines[size_t(i)]);
    depth += CountCh(s, '{') - CountCh(s, '}');
    if (depth == 0) return {start, open_, i};
  }
  throw Unsup{"main not closed"};
}

void WalkInto(const std::vector<SP>& stmts, std::vector<SP>& out) {
  for (auto& s : stmts) {
    out.push_back(s);
    if (s->kind == "if") WalkInto(s->body, out);
  }
}
std::vector<SP> Walk(const std::vector<SP>& stmts) { std::vector<SP> o; WalkInto(stmts, o); return o; }

// ---- forward facts ---------------------------------------------------------------------------------------------------
double ParseNum(const S& text, bool& ok) {
  ok = true;
  if (StartsWith(text, "asfloat")) return double(BitsToFloat(uint32_t(std::stoull(text.substr(8, text.size() - 10), nullptr, 16))));
  if (StartsWith(text, "0x") || StartsWith(text, "0X")) { ok = false; return 0; }
  char* end = nullptr;
  double v = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0') { ok = false; return 0; }
  return v;
}

std::optional<double> LiteralOf(const NP& s, const FState& st) {
  if (s->t == "num") {
    bool ok;
    double v = ParseNum(s->a, ok);
    return ok ? std::optional<double>(v) : std::nullopt;
  }
  if (s->t == "vc" || s->t == "sv") {
    auto r = Reads(s);
    if (r.empty()) return std::nullopt;
    auto it = st.find(*r.begin());
    return it != st.end() ? it->second->value : std::nullopt;
  }
  return std::nullopt;
}

bool Fetchy(const NP& s, const FState& st) {
  std::vector<NP> nodes;
  IterNodes(s, nodes);
  for (auto& x : nodes) if (x->t == "opq") return true;
  for (auto& r : Reads(s)) {
    auto it = st.find(r);
    if (it != st.end() && it->second->fetchy) return true;
  }
  return false;
}

using BoundR = std::pair<std::optional<double>, GuardSet>;
BoundR Bound(const NP& s, const FState& st) {
  const S& t = s->t;
  if (t == "num") {
    bool ok;
    double v = ParseNum(s->a, ok);
    if (!ok) return {std::nullopt, {}};
    v = std::fabs(v);
    if (std::isfinite(v)) return {v, {}};
    return {std::nullopt, {}};
  }
  if (t == "bb") return {1.0, {}};
  if (t == "cc") return {BIG, GuardSet{Guard{0, s->i, s->b[0]}}};
  if (t == "vc" || t == "sv") {
    if (t == "sv" && SCALAR_NAMES.count(s->a)) return {std::fabs(SCALAR_NAMES.at(s->a)), {}};
    auto r = Reads(s);
    auto it = r.empty() ? st.end() : st.find(*r.begin());
    if (it != st.end()) return {it->second->bound, it->second->guards};
    return {std::nullopt, {}};
  }
  if (t == "un") return s->a == "!" ? BoundR{1.0, {}} : Bound(s->k[0], st);
  if (t == "bin") {
    if (COMPARISONS.count(s->a) || s->a == "&&" || s->a == "||") return {1.0, {}};
    BoundR a = Bound(s->k[0], st), b = Bound(s->k[1], st);
    if (!a.first || !b.first || s->a == "/") return {std::nullopt, {}};
    GuardSet g = a.second;
    g.insert(b.second.begin(), b.second.end());
    return {(s->a == "+" || s->a == "-") ? *a.first + *b.first : *a.first * *b.first, g};
  }
  if (t == "tern") {
    BoundR a = Bound(s->k[1], st), b = Bound(s->k[2], st);
    if (!a.first || !b.first) return {std::nullopt, {}};
    GuardSet g = a.second;
    g.insert(b.second.begin(), b.second.end());
    return {std::max(*a.first, *b.first), g};
  }
  if (t == "dot") {
    double total = 0.0;
    GuardSet g;
    for (size_t i = 0; i < s->k.size(); ++i) {
      BoundR a = Bound(s->k[i], st), b = Bound(s->k2[i], st);
      if (!a.first || !b.first) return {std::nullopt, {}};
      total = total + *a.first * *b.first;
      g.insert(a.second.begin(), a.second.end());
      g.insert(b.second.begin(), b.second.end());
    }
    return {total, g};
  }
  if (t == "call") {
    const S& f = s->a;
    std::vector<BoundR> parts;
    for (auto& a : s->k) parts.push_back(Bound(a, st));
    for (auto& p : parts) if (!p.first) return {std::nullopt, {}};
    GuardSet g;
    for (auto& p : parts) g.insert(p.second.begin(), p.second.end());
    if (f == "saturate" || f == "frac") return {1.0, g};
    if (f == "abs" || f == "min" || f == "max" || f == "clamp" || f == "select") {
      double m = *parts.at(0).first;
      for (auto& p : parts) m = std::max(m, *p.first);
      return {m, g};
    }
    if (f == "floor" || f == "ceil" || f == "trunc" || f == "round") return {*parts.at(0).first + 1.0, g};
    if (f == "sign" || f == "isnan") return {1.0, g};
    return {std::nullopt, {}};
  }
  if (t == "max4") {
    std::vector<BoundR> parts;
    for (auto& a : s->k) parts.push_back(Bound(a, st));
    for (auto& p : parts) if (!p.first) return {std::nullopt, {}};
    double m = *parts[0].first;
    GuardSet g;
    for (auto& p : parts) { m = std::max(m, *p.first); g.insert(p.second.begin(), p.second.end()); }
    return {m, g};
  }
  return {std::nullopt, {}};
}

struct Uni {
  bool has = false;
  int n = 0;
  char c = 0;
  bool operator==(const Uni& o) const { return has == o.has && (!has || (n == o.n && c == o.c)); }
};
Uni UniformOf(const NP& s, const FState& st) {
  if (s->t == "cc") return {true, s->i, s->b[0]};
  if (s->t == "vc" || s->t == "sv") {
    auto r = Reads(s);
    if (r.empty()) return {};
    auto it = st.find(*r.begin());
    if (it != st.end() && it->second->has_uniform) return {true, it->second->un, it->second->uc};
  }
  return {};
}

FStateP Forward(const std::vector<SP>& stmts, FStateP st) {
  for (auto& s : stmts) {
    if (s->kind == "assign") {
      s->pre = st;
      auto nw = std::make_shared<FState>(*st);
      for (auto& cn : s->comps) {
        const S& c = cn.first;
        const NP& node = cn.second;
        S name = s->dest + (c.empty() ? S() : "." + c);
        auto f = std::make_shared<Fact>();
        if (s->has_literal) {
          double v = s->literal[S("xyzw").find(c[0])];
          if (std::isfinite(v)) f->bound = std::fabs(v);
          f->value = v;
          (*nw)[name] = f;
          continue;
        }
        BoundR b = Bound(node, *st);
        Uni u = UniformOf(node, *st);
        f->has_uniform = u.has;
        f->un = u.n;
        f->uc = u.c;
        f->bound = b.first;
        f->guards = b.second;
        f->fetchy = Fetchy(node, *st);
        f->value = LiteralOf(node, *st);
        (*nw)[name] = f;
      }
      st = nw;
    } else if (s->kind == "if") {
      FStateP inner = Forward(s->body, st);
      auto merged = std::make_shared<FState>();
      bool cond_fetchy = Fetchy(s->cond, *st);
      std::set<S> keys;
      for (auto& kv : *st) keys.insert(kv.first);
      for (auto& kv : *inner) keys.insert(kv.first);
      for (auto& k : keys) {
        auto ia = st->find(k);
        auto ib = inner->find(k);
        if (ia == st->end() || ib == inner->end()) {
          auto f = std::make_shared<Fact>();
          f->fetchy = true;
          (*merged)[k] = f;
          continue;
        }
        const FactP& a = ia->second;
        const FactP& b = ib->second;
        if (a.get() == b.get()) { (*merged)[k] = a; continue; }
        auto f = std::make_shared<Fact>();
        Uni ua{a->has_uniform, a->un, a->uc}, ub{b->has_uniform, b->un, b->uc};
        if (ua == ub) { f->has_uniform = a->has_uniform; f->un = a->un; f->uc = a->uc; }
        if (a->bound && b->bound) {
          f->bound = std::max(*a->bound, *b->bound);
          f->guards = a->guards;
          f->guards.insert(b->guards.begin(), b->guards.end());
        }
        if (a->value && b->value && *a->value == *b->value && std::signbit(*a->value) == std::signbit(*b->value)) f->value = a->value;
        f->fetchy = a->fetchy || b->fetchy || cond_fetchy;
        (*merged)[k] = f;
      }
      st = merged;
    }
  }
  return st;
}

FStateP InitialState() {
  auto st = std::make_shared<FState>();
  for (int r = 0; r < 32; ++r)
    for (char c : S("xyzw")) (*st)["r" + std::to_string(r) + "." + S(1, c)] = std::make_shared<Fact>();
  auto ps = std::make_shared<Fact>();
  ps->bound = 0.0;
  (*st)["ps"] = ps;
  auto p0 = std::make_shared<Fact>();
  p0->bound = 1.0;
  (*st)["p0"] = p0;
  return st;
}

void MarkFetchOk(const std::vector<SP>& stmts, bool enclosing_uniform, bool& blocked) {
  for (auto& s : stmts) {
    s->fetch_ok = enclosing_uniform && !blocked;
    if (s->kind == "kill" || s->kind == "aclip") blocked = true;
    else if (s->kind == "if") {
      bool uniform = Reads(s->cond).empty();
      MarkFetchOk(s->body, enclosing_uniform && uniform, blocked);
      if (!uniform) {
        for (auto& x : Walk(s->body)) if (x->kind == "ret" || x->kind == "aclip" || x->kind == "kill") { blocked = true; break; }
      }
    }
  }
}

// ---- backward slice ------------------------------------------------------------------------------------------------
using ZKey = std::pair<int, S>;
struct Ctx {
  bool all = false;               // allowed is None
  std::set<ZKey> allowed;
  GuardSet guards;
  std::set<ZKey> zeroed;
};

struct Item {
  SP s;
  bool has_extra = false;
  std::vector<std::pair<S, NP>> comps;
  std::vector<Item> sub;
};

std::optional<GuardSet> ZeroRule(const SP& s, const S& name, const NP& node, const Ctx& ctx) {
  if (node->t != "bin" || node->a != "*" || !s->pre) return std::nullopt;
  if (!ctx.all && !ctx.allowed.count({s->line, name})) return std::nullopt;
  for (int pass = 0; pass < 2; ++pass) {
    const NP& k = pass == 0 ? node->k[0] : node->k[1];
    const NP& y = pass == 0 ? node->k[1] : node->k[0];
    if (!Fetchy(y, *s->pre)) continue;
    BoundR b = Bound(y, *s->pre);
    if (!b.first || *b.first > FINITE) continue;
    auto lit = LiteralOf(k, *s->pre);
    if (lit && *lit == 0.0) {
      GuardSet g = b.second;
      g.insert(Guard{2, 0, 0});
      return g;
    }
    Uni u = UniformOf(k, *s->pre);
    if (u.has) {
      GuardSet g = b.second;
      g.insert(Guard{1, u.n, u.c});
      return g;
    }
  }
  return std::nullopt;
}

S CompName(const S& dest, const S& c) { return dest + (c.empty() ? S() : "." + c); }

std::pair<VarSet, std::vector<Item>> SliceBlock(const std::vector<SP>& stmts, const VarSet& live_out, Ctx& ctx) {
  VarSet live = live_out;
  std::vector<Item> out;
  for (size_t idx = stmts.size(); idx-- > 0;) {
    const SP& s = stmts[idx];
    if (s->kind == "ret") {
      live.clear();
      out.push_back({s, false, {}, {}});
    } else if (s->kind == "aclip") {
      live.insert("oC0.w");
      out.push_back({s, false, {}, {}});
    } else if (s->kind == "kill") {
      continue;
    } else if (s->kind == "assign") {
      std::vector<std::pair<S, NP>> needed;
      for (auto& cn : s->comps) if (live.count(CompName(s->dest, cn.first))) needed.push_back(cn);
      if (needed.empty()) continue;
      for (auto& cn : needed) live.erase(CompName(s->dest, cn.first));
      Item it{s, true, {}, {}};
      for (auto& cn : needed) {
        S name = CompName(s->dest, cn.first);
        auto z = ZeroRule(s, name, cn.second, ctx);
        if (z) {
          it.comps.push_back({cn.first, Mk("zero", "", "", 0, {cn.second})});
          for (auto& g : *z) if (g.kind != 2) ctx.guards.insert(g);
          ctx.zeroed.insert({s->line, name});
        } else {
          it.comps.push_back(cn);
          auto r = Reads(cn.second);
          live.insert(r.begin(), r.end());
        }
      }
      out.push_back(std::move(it));
    } else if (s->kind == "if") {
      auto inner = SliceBlock(s->body, live, ctx);
      if (!inner.second.empty()) {
        live.insert(inner.first.begin(), inner.first.end());
        auto r = Reads(s->cond);
        live.insert(r.begin(), r.end());
        Item it{s, true, {}, std::move(inner.second)};
        out.push_back(std::move(it));
      }
    }
  }
  std::reverse(out.begin(), out.end());
  return {live, out};
}

bool ItemCopyable(const Item& it) {
  const SP& s = it.s;
  if (s->kind == "assign") {
    for (auto& cn : it.comps) if (cn.second->t != "zero" && !Copyable(cn.second, s->fetch_ok)) return false;
    return true;
  }
  if (s->kind == "if") {
    if (!Copyable(s->cond, s->fetch_ok)) return false;
    for (auto& sub : it.sub) if (!ItemCopyable(sub)) return false;
    return true;
  }
  return true;
}

void WalkItems(const std::vector<Item>& items, std::vector<const Item*>& out) {
  for (auto& it : items) {
    out.push_back(&it);
    if (it.s->kind == "if") WalkItems(it.sub, out);
  }
}

int CopyFetches(const std::vector<Item>& items) {
  int n = 0;
  std::vector<const Item*> all;
  WalkItems(items, all);
  for (auto* it : all) {
    std::vector<NP> nodes;
    if (it->s->kind == "assign") { for (auto& cn : it->comps) if (cn.second->t != "zero") nodes.push_back(cn.second); }
    else if (it->s->kind == "if") nodes.push_back(it->s->cond);
    std::set<const N*> seen;
    for (auto& node : nodes) {
      std::vector<NP> xs;
      IterNodes(node, xs);
      for (auto& x : xs) if (x->t == "opq" && seen.insert(x->call.get()).second) ++n;
    }
  }
  return n;
}

int CountCopy(const std::vector<Item>& items) {
  int n = 0;
  for (auto& it : items) n += it.s->kind != "if" ? 1 : 1 + CountCopy(it.sub);
  return n;
}

bool SignSafe(const NP& s, const VarSet& tainted) {
  auto r = Reads(s);
  bool any = false;
  for (auto& x : r) if (tainted.count(x)) any = true;
  if (!any) return true;
  const S& t = s->t;
  if (t == "vc" || t == "sv") return true;
  if (t == "un") return (s->a == "-" && SignSafe(s->k[0], tainted)) || (s->a == "!" && SignSafe(s->k[0], tainted));
  if (t == "bin") {
    if (s->a == "+" || s->a == "-" || s->a == "*" || COMPARISONS.count(s->a) || s->a == "&&" || s->a == "||") return SignSafe(s->k[0], tainted) && SignSafe(s->k[1], tainted);
    return false;
  }
  if (t == "tern") { for (auto& x : s->k) if (!SignSafe(x, tainted)) return false; return true; }
  if (t == "call") {
    static const std::set<S> safe = {"saturate", "abs", "min", "max", "clamp", "select"};
    if (!safe.count(s->a)) return false;
    for (auto& x : s->k) if (!SignSafe(x, tainted)) return false;
    return true;
  }
  if (t == "dot") { for (auto& x : s->k) if (!SignSafe(x, tainted)) return false; for (auto& x : s->k2) if (!SignSafe(x, tainted)) return false; return true; }
  if (t == "max4") { for (auto& x : s->k) if (!SignSafe(x, tainted)) return false; return true; }
  return false;
}

bool CheckTaint(const std::vector<Item>& items, VarSet& tainted) {
  for (auto& it : items) {
    const SP& s = it.s;
    if (s->kind == "assign") {
      for (auto& cn : it.comps) {
        S name = CompName(s->dest, cn.first);
        if (cn.second->t == "zero") tainted.insert(name);
        else {
          auto r = Reads(cn.second);
          bool hit = false;
          for (auto& x : r) if (tainted.count(x)) hit = true;
          if (hit) {
            if (!SignSafe(cn.second, tainted)) return false;
            tainted.insert(name);
          } else {
            tainted.erase(name);
          }
        }
      }
    } else if (s->kind == "if") {
      if (!SignSafe(s->cond, tainted)) return false;
      VarSet inner = tainted;
      if (!CheckTaint(it.sub, inner)) return false;
      tainted.insert(inner.begin(), inner.end());
    }
  }
  return true;
}

S EmitValue(const NP& n) { return n->t == "zero" ? S("0.0") : Emit(n); }

void EmitItems(const std::vector<Item>& items, VS& out, int indent) {
  S pad(size_t(indent), '\t');
  for (auto& it : items) {
    const SP& s = it.s;
    if (s->kind == "ret") { out.push_back(pad + "return false;"); return; }
    if (s->kind == "aclip") { out.push_back(pad + "return banjoAlphaFailsEarly(oC0.w);"); return; }
    if (s->kind == "if") {
      out.push_back(pad + "if (" + Emit(s->cond) + ")");
      out.push_back(pad + "{");
      EmitItems(it.sub, out, indent + 1);
      out.push_back(pad + "}");
    } else if (s->kind == "assign") {
      VarSet written;
      bool conflict = false;
      for (auto& cn : it.comps) {
        S name = CompName(s->dest, cn.first);
        if (cn.second->t != "zero") {
          auto r = Reads(cn.second);
          for (auto& x : r) if (written.count(x)) conflict = true;
        }
        written.insert(name);
      }
      if (!conflict) {
        for (auto& cn : it.comps) out.push_back(pad + CompName(s->dest, cn.first) + " = " + EmitValue(cn.second) + ";");
      } else {
        std::vector<std::pair<S, S>> temps;
        for (auto& cn : it.comps) {
          S t = "banjoTmp" + std::to_string(s->line) + "_" + std::to_string(temps.size());
          temps.push_back({CompName(s->dest, cn.first), t});
          out.push_back(pad + "float " + t + " = " + EmitValue(cn.second) + ";");
        }
        for (auto& tp : temps) out.push_back(pad + tp.first + " = " + tp.second + ";");
      }
    }
  }
}

S ParamDecl(const S& name) {
  if (name == "p0" || name == "iFace") return "bool " + name;
  if (VarWidth(name) == 1) return "float " + name;
  return "float4 " + name;
}

// ---- plan ------------------------------------------------------------------------------------------------------------
int FirstReal(const std::vector<SP>& body) {
  size_t i = 0;
  while (i < body.size() && body[i]->decl) ++i;
  return int(i);
}

struct Plan {
  int point;
  VarSet live_at;
  std::vector<Item> copy_items;
  Ctx ctx;
};

Plan MakePlan(const std::vector<SP>& body, bool all, const std::set<ZKey>& allowed) {
  Ctx ctx;
  ctx.all = all;
  ctx.allowed = allowed;
  auto sl = SliceBlock(body, VarSet(), ctx);
  std::map<const Stmt*, const Item*> by_stmt;
  for (auto& it : sl.second) by_stmt[it.s.get()] = &it;
  int last_blocked = -1;
  for (size_t idx = 0; idx < body.size(); ++idx) {
    auto f = by_stmt.find(body[idx].get());
    if (f != by_stmt.end() && !ItemCopyable(*f->second)) last_blocked = int(idx);
  }
  int point = std::max(last_blocked + 1, FirstReal(body));
  Plan p;
  p.point = point;
  p.ctx.all = all;
  p.ctx.allowed = allowed;
  std::vector<SP> rest(body.begin() + point, body.end());
  auto s2 = SliceBlock(rest, VarSet(), p.ctx);
  p.live_at = s2.first;
  p.copy_items = std::move(s2.second);
  return p;
}

Plan BestPlan(const std::vector<SP>& body) {
  Plan none = MakePlan(body, false, {});
  Plan full = MakePlan(body, true, {});
  VarSet t1;
  if (full.point >= none.point || !CheckTaint(full.copy_items, t1)) return none;
  std::set<ZKey> zeros = full.ctx.zeroed;
  std::vector<ZKey> sorted(zeros.begin(), zeros.end());
  for (auto& z : sorted) {
    std::set<ZKey> without = zeros;
    without.erase(z);
    Plan trial = MakePlan(body, false, without);
    VarSet t2;
    if (trial.point <= full.point && CheckTaint(trial.copy_items, t2)) zeros.erase(z);
  }
  Plan best = MakePlan(body, false, zeros);
  VarSet t3;
  return CheckTaint(best.copy_items, t3) ? best : none;
}

S GuardText(const GuardSet& guards) {
  std::vector<Guard> gs(guards.begin(), guards.end());
  std::sort(gs.begin(), gs.end(), [](const Guard& a, const Guard& b) {
    return std::make_tuple(a.kind != 1, a.n, a.c) < std::make_tuple(b.kind != 1, b.n, b.c);
  });
  VS parts;
  for (auto& g : gs) {
    S c = "g_C(" + std::to_string(g.n) + ")." + S(1, g.c);
    parts.push_back(g.kind == 1 ? c + " == 0.0" : "abs(" + c + ") <= 1099511627776.0");
  }
  S text = parts[0];
  for (size_t i = 1; i < parts.size(); ++i) text = "banjoAnd(" + text + ", " + parts[i] + ")";
  return text;
}

// ---- Python-compatible random numbers (CPython's Mersenne Twister), crc32 and float repr ------------------------------
struct PyRandom {
  uint32_t mt[624];
  int idx = 624;
  void InitGenrand(uint32_t s) {
    mt[0] = s;
    for (int i = 1; i < 624; ++i) mt[i] = 1812433253u * (mt[i - 1] ^ (mt[i - 1] >> 30)) + uint32_t(i);
    idx = 624;
  }
  explicit PyRandom(uint64_t seed) {
    std::vector<uint32_t> key;
    if (seed == 0) key.push_back(0);
    while (seed) { key.push_back(uint32_t(seed & 0xFFFFFFFFu)); seed >>= 32; }
    InitGenrand(19650218u);
    int i = 1, j = 0, klen = int(key.size());
    for (int k = std::max(624, klen); k; --k) {
      mt[i] = (mt[i] ^ ((mt[i - 1] ^ (mt[i - 1] >> 30)) * 1664525u)) + key[size_t(j)] + uint32_t(j);
      ++i; ++j;
      if (i >= 624) { mt[0] = mt[623]; i = 1; }
      if (j >= klen) j = 0;
    }
    for (int k = 623; k; --k) {
      mt[i] = (mt[i] ^ ((mt[i - 1] ^ (mt[i - 1] >> 30)) * 1566083941u)) - uint32_t(i);
      ++i;
      if (i >= 624) { mt[0] = mt[623]; i = 1; }
    }
    mt[0] = 0x80000000u;
    idx = 624;
  }
  uint32_t U32() {
    if (idx >= 624) {
      for (int kk = 0; kk < 624; ++kk) {
        uint32_t y = (mt[kk] & 0x80000000u) | (mt[(kk + 1) % 624] & 0x7fffffffu);
        mt[kk] = mt[(kk + 397) % 624] ^ (y >> 1) ^ ((y & 1u) ? 0x9908b0dfu : 0u);
      }
      idx = 0;
    }
    uint32_t y = mt[idx++];
    y ^= y >> 11;
    y ^= (y << 7) & 0x9d2c5680u;
    y ^= (y << 15) & 0xefc60000u;
    y ^= y >> 18;
    return y;
  }
  double Random() {
    uint32_t a = U32() >> 5, b = U32() >> 6;
    return (a * 67108864.0 + b) * (1.0 / 9007199254740992.0);
  }
  double Uniform(double a, double b) { return a + (b - a) * Random(); }
  uint32_t GetRandBits(int k) { return U32() >> (32 - k); }
  size_t RandBelow(size_t n) {
    int k = 0;
    for (size_t t = n; t; t >>= 1) ++k;
    uint32_t r = GetRandBits(k);
    while (r >= n) r = GetRandBits(k);
    return r;
  }
};
// NOTE: the MT19937 generator above regenerates the block in place; the in-place update used by the reference
// implementation is the same sequence (each mt[kk] uses the old mt[kk+1] and the already updated mt[kk+397] for kk >= 227).

uint32_t Crc32(const S& s) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (unsigned char ch : s) c = table[(c ^ ch) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

S PyFloatRepr(double v) {
  if (std::isnan(v)) return "nan";
  if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
  if (v == 0) return std::signbit(v) ? "-0.0" : "0.0";
  char buf[64];
  int prec = 0;
  for (; prec <= 17; ++prec) {
    std::snprintf(buf, sizeof buf, "%.*e", prec, v);
    if (std::strtod(buf, nullptr) == v) break;
  }
  S sv = buf;  // [-]d.ddde[+-]XX
  bool neg = sv[0] == '-';
  if (neg) sv.erase(0, 1);
  size_t e = sv.find('e');
  int exp10 = std::stoi(sv.substr(e + 1));
  S digits;
  for (size_t i = 0; i < e; ++i) if (sv[i] != '.') digits.push_back(sv[i]);
  while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
  int decpt = exp10 + 1;
  S out;
  if (decpt <= -4 || decpt > 16) {
    out = digits.substr(0, 1);
    if (digits.size() > 1) out += "." + digits.substr(1);
    int ex = decpt - 1;
    char eb[16];
    std::snprintf(eb, sizeof eb, "e%c%02d", ex < 0 ? '-' : '+', std::abs(ex));
    out += eb;
  } else if (decpt <= 0) {
    out = "0." + S(size_t(-decpt), '0') + digits;
  } else if (decpt >= int(digits.size())) {
    out = digits + S(size_t(decpt) - digits.size(), '0') + ".0";
  } else {
    out = digits.substr(0, size_t(decpt)) + "." + digits.substr(size_t(decpt));
  }
  return neg ? "-" + out : out;
}

// CPython's set of small non-negative ints: iteration order (3.13 setobject.c)
struct PyIntSet {
  struct E { int64_t key = 0; bool used = false; };
  std::vector<E> table = std::vector<E>(8);
  size_t mask = 7, fill = 0, used = 0;
  void InsertClean(std::vector<E>& tb, size_t m, int64_t key) {
    size_t i = size_t(key) & m, perturb = size_t(key);
    for (;;) {
      if (!tb[i].used) { tb[i] = {key, true}; return; }
      if (i + 9 <= m) {
        for (int j = 1; j <= 9; ++j) if (!tb[i + size_t(j)].used) { tb[i + size_t(j)] = {key, true}; return; }
      }
      perturb >>= 5;
      i = (i * 5 + 1 + perturb) & m;
    }
  }
  void Add(int64_t key) {
    size_t i = size_t(key) & mask, perturb = size_t(key);
    for (;;) {
      size_t probes = (i + 9 <= mask) ? 9 : 0;
      size_t j = i;
      for (;;) {
        if (!table[j].used) {  // found unused
          table[j] = {key, true};
          ++fill; ++used;
          if (fill * 5 < mask * 3) return;
          size_t minused = used > 50000 ? used * 2 : used * 4;
          size_t newsize = 8;
          while (newsize <= minused) newsize <<= 1;
          std::vector<E> nt(newsize);
          for (auto& e : table) if (e.used) InsertClean(nt, newsize - 1, e.key);
          table = std::move(nt);
          mask = newsize - 1;
          fill = used;
          return;
        }
        if (table[j].key == key) return;
        if (probes-- == 0) break;
        ++j;
      }
      perturb >>= 5;
      i = (i * 5 + 1 + perturb) & mask;
    }
  }
  std::vector<int64_t> Order() const {
    std::vector<int64_t> o;
    for (auto& e : table) if (e.used) o.push_back(e.key);
    return o;
  }
};

// ---- the self-check interpreter (float32) ----------------------------------------------------------------------------
using F4 = std::array<float, 4>;

struct Res {
  int kind = 0;  // 0 none, 1 clip, 2 kill, 3 ret
  float alpha = 0;
};

struct Run {
  uint32_t seed;
  const std::map<int, F4>* consts;
  const std::map<int, bool>* bools;
  std::map<S, float> v;

  float Get(const S& name) {
    auto sn = SCALAR_NAMES.find(name);
    if (sn != SCALAR_NAMES.end()) return float(sn->second);
    S head = name.substr(0, name.find('.'));
    if (UNIFORM_VECTORS.count(head)) return float(PyRandom(uint64_t(Crc32(name) ^ seed)).Uniform(-2, 2));
    auto it = v.find(name);
    if (it == v.end()) return std::nanf("");
    return it->second;
  }

  float Opaque(const NP& node, int i) {
    VS vals;
    for (auto& a : node->k) {
      int w = Width(a);
      for (int j = 0; j < w; ++j) vals.push_back(PyFloatRepr(double(Ev(Comp(a, j)))));
    }
    S slot = (!node->k.empty() && node->k[0]->t == "var") ? "'" + node->k[0]->a + "'" : "None";
    S rep = "('" + node->a + "', " + slot + ", [" + Join(vals, ", ") + "])";
    PyRandom rnd(uint64_t(Crc32(rep) ^ seed));
    double k = rnd.Random();
    double out[4];
    for (int q = 0; q < 4; ++q) {
      double c[5] = {0.0, 1.0, rnd.Random(), rnd.Random(), rnd.Uniform(-2, 2)};
      out[q] = c[rnd.RandBelow(5)];
    }
    return k > 0.02 ? float(out[i]) : 0.0f;
  }

  float Ev(const NP& s) {
    const S& t = s->t;
    if (t == "num") {
      const S& x = s->a;
      if (StartsWith(x, "asfloat(")) return BitsToFloat(uint32_t(std::stoull(x.substr(8, x.size() - 10), nullptr, 16)));
      if (StartsWith(x, "0x")) { S y = x; while (!y.empty() && y.back() == 'u') y.pop_back(); return float(double(std::stoull(y, nullptr, 16))); }
      return float(std::strtod(x.c_str(), nullptr));
    }
    if (t == "vc") return Get(s->a + "." + s->b);
    if (t == "sv") return Get(s->a);
    if (t == "cc") return consts->at(s->i)[S("xyzw").find(s->b[0])];
    if (t == "bb") return bools->at(s->i) ? 1.0f : 0.0f;
    if (t == "opq") return Opaque(s->call, s->i);
    if (t == "un") {
      float x = Ev(s->k[0]);
      return s->a == "-" ? -x : (x == 0 ? 1.0f : 0.0f);
    }
    if (t == "bin") {
      const S& op = s->a;
      if (op == "&&") return (Ev(s->k[0]) != 0 && Ev(s->k[1]) != 0) ? 1.0f : 0.0f;
      if (op == "||") return (Ev(s->k[0]) != 0 || Ev(s->k[1]) != 0) ? 1.0f : 0.0f;
      float a = Ev(s->k[0]), b = Ev(s->k[1]);
      if (op == "+") return a + b;
      if (op == "-") return a - b;
      if (op == "*") return a * b;
      if (op == "/") return a / b;
      bool r = op == "==" ? a == b : op == "!=" ? a != b : op == "<" ? a < b : op == "<=" ? a <= b : op == ">" ? a > b : a >= b;
      return r ? 1.0f : 0.0f;
    }
    if (t == "tern") return Ev(s->k[0]) != 0 ? Ev(s->k[1]) : Ev(s->k[2]);
    if (t == "dot") {
      float acc = 0.0f;
      for (size_t j = 0; j < s->k.size(); ++j) {
        float p = Ev(s->k[j]) * Ev(s->k2[j]);
        acc = j == 0 ? p : acc + p;
      }
      return acc;
    }
    if (t == "max4") {
      float a = Ev(s->k[0]), b = Ev(s->k[1]), c = Ev(s->k[2]), d = Ev(s->k[3]);
      return std::fmax(std::fmax(a, b), std::fmax(c, d));
    }
    if (t == "call") {
      const S& f = s->a;
      std::vector<float> a;
      for (auto& x : s->k) a.push_back(Ev(x));
      if (a.empty()) throw Unsup{"IndexError"};
      float x = a[0];
      if (f == "saturate") {
        if (std::isnan(x)) return 0.0f;
        double m = (0.0 > double(x)) ? 0.0 : double(x);
        double r = (1.0 < m) ? 1.0 : m;
        return float(r);
      }
      if (f == "abs") return std::fabs(x);
      if (f == "rsqrt") return 1.0f / std::sqrt(x);
      if (f == "rcp") return 1.0f / x;
      if (f == "sqrt") return std::sqrt(x);
      if (f == "exp2") return std::exp2(x);
      if (f == "log2") return std::log2(x);
      if (f == "frac") return x - std::floor(x);
      if (f == "floor") return std::floor(x);
      if (f == "ceil") return std::ceil(x);
      if (f == "trunc") return std::trunc(x);
      if (f == "round") return std::nearbyint(x);
      if (f == "sign") return x > 0 ? 1.0f : (x < 0 ? -1.0f : (x == 0 ? 0.0f : x));
      if (f == "sin") return std::sin(x);
      if (f == "cos") return std::cos(x);
      if (f == "isnan") return std::isnan(x) ? 1.0f : 0.0f;
      if (f == "clamp") return a.size() == 3 ? std::fmin(std::fmax(x, a[1]), a[2]) : std::nanf("");
      if (f == "min") return a.size() == 2 ? std::fmin(x, a[1]) : std::nanf("");
      if (f == "max") return a.size() == 2 ? std::fmax(x, a[1]) : std::nanf("");
      if (f == "select") return x != 0 ? a.at(1) : a.at(2);
      throw Unsup{"KeyError"};
    }
    throw Unsup{"ev " + t};
  }

  Res Block(const std::vector<SP>& stmts, int snap_at, std::vector<std::map<S, float>>* snaps) {
    for (size_t idx = 0; idx < stmts.size(); ++idx) {
      const SP& s = stmts[idx];
      if (snap_at >= 0 && int(idx) == snap_at) snaps->push_back(v);
      if (s->kind == "assign") {
        std::vector<float> vals;
        for (auto& cn : s->comps) vals.push_back(Ev(cn.second));
        for (size_t q = 0; q < s->comps.size(); ++q) v[CompName(s->dest, s->comps[q].first)] = vals[q];
      } else if (s->kind == "if") {
        if (Ev(s->cond) != 0) {
          Res r = Block(s->body, -1, nullptr);
          if (r.kind) return r;
        }
      } else if (s->kind == "aclip") {
        return {1, Get("oC0.w")};
      } else if (s->kind == "kill") {
        if (s->cond && Ev(s->cond) != 0) return {2, 0};
      } else if (s->kind == "ret") {
        return {3, 0};
      }
    }
    if (snap_at >= 0 && snap_at == int(stmts.size())) snaps->push_back(v);
    return {};
  }
};

bool Same(float a, float b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  if (a == 0 && b == 0) return true;
  return std::memcmp(&a, &b, 4) == 0;
}

// returns "" when the copy agrees with main() on every trial where its guards hold
S SelfCheck(const std::vector<SP>& body, int point, const std::vector<SP>& copy_stmts, const VS& params, const GuardSet& guards, int trials, const S& name, int& checked) {
  PyIntSet consts_used, bools_used;
  for (auto& s : Walk(body)) {
    std::vector<NP> nodes;
    if (s->kind == "assign") { for (auto& cn : s->comps) nodes.push_back(cn.second); }
    else if (s->cond) nodes.push_back(s->cond);
    for (auto& n : nodes) {
      std::vector<NP> xs;
      IterNodes(n, xs);
      for (auto& x : xs) if (x->t == "cc") consts_used.Add(x->i);
    }
  }
  for (auto& s : Walk(body)) {
    std::vector<NP> nodes;
    if (s->kind == "assign") { for (auto& cn : s->comps) nodes.push_back(cn.second); }
    else if (s->cond) nodes.push_back(s->cond);
    for (auto& n : nodes) {
      std::vector<NP> xs;
      IterNodes(n, xs);
      for (auto& x : xs) if (x->t == "bb") bools_used.Add(x->i);
    }
  }
  std::set<std::pair<int, char>> zero_consts;
  for (auto& g : guards) if (g.kind == 1) zero_consts.insert({g.n, g.c});
  checked = 0;
  const uint32_t crc = Crc32(name);
  for (int trial = 0; trial < trials; ++trial) {
    PyRandom rnd(uint64_t(crc) * 1000ull + uint64_t(trial));
    std::map<int, F4> consts;
    for (int64_t n : consts_used.Order()) {
      F4 c;
      for (int q = 0; q < 4; ++q) {
        double list[7] = {0.0, 1.0, -1.0, 0.5, rnd.Uniform(-2, 2), rnd.Uniform(-2, 2), rnd.Uniform(0, 1)};
        c[size_t(q)] = float(list[rnd.RandBelow(7)]);
      }
      consts[int(n)] = c;
    }
    bool force = trial % 4 != 3;
    for (auto& zc : zero_consts) {
      if (force) {
        if (!consts.count(zc.first)) consts[zc.first] = F4{0, 0, 0, 0};
        consts[zc.first][S("xyzw").find(zc.second)] = 0.0f;
      }
    }
    std::map<int, bool> bools;
    for (int64_t b : bools_used.Order()) bools[int(b)] = rnd.Random() < 0.5;
    Run run{uint32_t(rnd.GetRandBits(31)), &consts, &bools, {}};
    for (int r = 0; r < 16; ++r) {
      double vals[4];
      for (int q = 0; q < 4; ++q) {
        double list[5] = {0.0, 1.0, rnd.Uniform(-2, 2), rnd.Uniform(-2, 2), rnd.Uniform(0, 1)};
        vals[q] = list[rnd.RandBelow(5)];
      }
      for (int q = 0; q < 4; ++q) run.v["iTexCoord" + std::to_string(r) + "." + S(1, "xyzw"[q])] = float(vals[q]);
    }
    for (char c : S("xyzw")) {
      run.v[S("iPos.") + c] = float(rnd.Uniform(0, 1280));
      for (int k = 0; k < 6; ++k) run.v["iColor" + std::to_string(k) + "." + S(1, c)] = float(rnd.Uniform(0, 1));
    }
    run.v["iFace"] = rnd.Random() < 0.5 ? 1.0f : 0.0f;
    std::vector<std::map<S, float>> snaps;
    Res result = run.Block(body, point, &snaps);
    if (snaps.empty()) continue;
    bool holds = true;
    for (auto& g : guards) {
      if (g.kind == 2) continue;
      float val = consts.at(g.n)[S("xyzw").find(g.c)];
      if (g.kind == 1) { if (!(val == 0)) holds = false; }
      else if (!(std::fabs(double(val)) <= BIG)) holds = false;
    }
    if (!holds) continue;
    Run early{run.seed, &consts, &bools, {}};
    for (auto& kv : snaps[0]) {
      for (auto& p : params) {
        if (kv.first == p || StartsWith(kv.first, p + ".")) { early.v[kv.first] = kv.second; break; }
      }
    }
    Res cr = early.Block(copy_stmts, -1, nullptr);
    ++checked;
    if (result.kind == 0 || result.kind == 3) {
      if (cr.kind == 1) return "trial " + std::to_string(trial) + ": the copy clips where main() does not";
    } else if (result.kind == 1) {
      if (cr.kind != 1) return "trial " + std::to_string(trial) + ": main() clips, the copy does not";
      if (!Same(result.alpha, cr.alpha)) return "trial " + std::to_string(trial) + ": alpha differs";
    }
  }
  return S();
}

// ---- process (early_alpha.process, in memory) --------------------------------------------------------------------------
struct Outcome {
  S kind;      // copied / little / differs / unsupported
  S info;
  S text;      // the rewritten tool-form text when copied
};

Outcome ProcessText(const S& text, const S& name, int trials) {
  VS lines = Split(text, '\n');
  Main3 mn = FindMain(lines);
  std::vector<SP> body = ParseBody(lines, mn.open_ + 1, mn.close);
  Forward(body, InitialState());
  bool blocked = false;
  MarkFetchOk(body, true, blocked);
  bool any_clip = false;
  for (auto& s : Walk(body)) if (s->kind == "aclip") any_clip = true;
  if (!any_clip) throw Unsup{"no alpha clip"};
  Plan pl = BestPlan(body);
  {
    std::vector<const Item*> all;
    WalkItems(pl.copy_items, all);
    bool c = false;
    for (auto* it : all) if (it->s->kind == "aclip") c = true;
    if (!c) throw Unsup{"no clip in the copy"};
  }
  const int point = pl.point;
  std::vector<SP> after(body.begin() + point, body.end());
  int statements_after = int(Walk(after).size());
  int hoisted = CopyFetches(pl.copy_items);
  int fetches_after = 0;
  for (auto& s : Walk(after)) {
    std::vector<NP> nodes;
    if (s->kind == "assign") { for (auto& cn : s->comps) nodes.push_back(cn.second); }
    else if (s->cond) nodes.push_back(s->cond);
    std::set<const N*> seen;
    for (auto& node : nodes) {
      std::vector<NP> xs;
      IterNodes(node, xs);
      for (auto& x : xs) if (x->t == "opq" && FETCHES.count(x->call->a) && seen.insert(x->call.get()).second) ++fetches_after;
    }
  }
  fetches_after -= hoisted;
  int size = CountCopy(pl.copy_items);
  if (size > MAX_COPY) throw Unsup{"copy of " + std::to_string(size) + " statements"};
  if (fetches_after < MIN_FETCHES_SKIPPED && statements_after < MIN_STATEMENTS_SKIPPED) {
    return {"little", "{'point': " + std::to_string(point) + ", 'fetches': " + std::to_string(fetches_after) + ", 'statements': " + std::to_string(statements_after) + "}", S()};
  }
  bool oc_written = false;
  {
    std::vector<SP> before(body.begin(), body.begin() + point);
    for (auto& s : Walk(before)) if (s->kind == "assign" && StartsWith(s->dest, "oC")) oc_written = true;
  }
  std::set<S> pset;
  for (auto& n : pl.live_at) if (oc_written || !StartsWith(n, "oC")) pset.insert(n.substr(0, n.find('.')));
  VS params(pset.begin(), pset.end());
  auto key = [](const S& v) {
    S letters, digits;
    for (char c : v) (IsDigitCh(c) ? digits : letters).push_back(c);
    return std::make_pair(letters, digits.empty() ? 0LL : std::stoll(digits));
  };
  std::stable_sort(params.begin(), params.end(), [&](const S& a, const S& b) { return key(a) < key(b); });
  std::set<S> written;
  {
    std::vector<const Item*> all;
    WalkItems(pl.copy_items, all);
    for (auto* it : all) if (it->s->kind == "assign") written.insert(it->s->dest);
  }
  std::set<S> locals_set = written;
  for (auto& n : pl.live_at) locals_set.insert(n.substr(0, n.find('.')));
  for (auto& p : params) locals_set.erase(p);
  VS body_out;
  EmitItems(pl.copy_items, body_out, 1);
  const int line_after = point ? body[size_t(point) - 1]->end + 1 : mn.open_ + 1;
  VS func = {"", S("// ") + MARK + " (tools/early_alpha.py): the alpha main() clips with, from its registers after line " + std::to_string(line_after),
             "// (a slice of the statements after it; see banjoAlphaFailsEarly / banjoEarlyAlphaQuad).", ""};
  {
    VS pd;
    for (auto& p : params) pd.push_back(ParamDecl(p));
    func[3] = "bool banjoEarlyAlphaFails(" + Join(pd, ", ") + ")";
  }
  func.push_back("{");
  static const R regre(R"re(r\d+)re");
  static const R pbre(R"re(pb\d+)re");
  for (auto& l : locals_set) {
    if (l == "oC0" || FullMatchRx(regre, l)) func.push_back("\tfloat4 " + l + " = 0.0;");
    else if (l == "ps") func.push_back("\tfloat ps = 0.0;");
    else if (l == "p0") func.push_back("\tbool p0 = false;");
    else if (StartsWith(l, "banjoTmp")) {}
    else if (StartsWith(l, "me_alu_")) func.push_back("\tfloat " + l + " = 0.0;");
    else if (FullMatchRx(pbre, l)) func.push_back("\tbool " + l + " = false;");
    else throw Unsup{"local " + l};
  }
  for (auto& l : body_out) func.push_back(l);
  func.push_back("\treturn false;");
  func.push_back("}");
  S func_text = Join(func, "\n");
  func_text = [&] {
    static const R cc(R"re(__C(\d+))re");
    return cc.Sub(func_text, [&](const M& m) { return "g_C(" + m.str(func_text, 1) + ")"; });
  }();
  // self-check the emitted copy
  VS func_lines = Split(func_text, '\n');
  int open_idx = 0;
  for (size_t i = 0; i < func.size(); ++i) if (func[i] == "{") { open_idx = int(i); break; }
  std::vector<SP> copy_body = ParseBody(func_lines, open_idx + 1, int(func.size()) - 1);
  int checked = 0;
  S problem = SelfCheck(body, point, copy_body, params, pl.ctx.guards, trials, name, checked);
  if (!problem.empty()) return {"differs", "{'problem': '" + problem + "'}", S()};
  S call = "banjoEarlyAlphaFails(" + Join(params, ", ") + ")";
  const int insert_at = point ? body[size_t(point) - 1]->end + 1 : mn.open_ + 1;
  VS site = {S("\t// ") + MARK + ": a 2x2 quad whose pixels all fail the alpha test stops here.", "\t[branch] if (g_SpecConstants() & SPEC_CONSTANT_EARLY_ALPHA)", "\t{"};
  if (!pl.ctx.guards.empty()) {
    site.push_back("\t\tconst bool banjoEarlyFails = " + call + ";");
    site.push_back("\t\t[branch] if (" + GuardText(pl.ctx.guards) + ")");
    site.push_back("\t\t\tbanjoEarlyAlphaQuad(banjoEarlyFails);");
  } else {
    site.push_back("\t\tbanjoEarlyAlphaQuad(" + call + ");");
  }
  site.push_back("\t}");
  VS out(lines.begin(), lines.begin() + mn.start);
  for (size_t i = 1; i < func_lines.size(); ++i) out.push_back(func_lines[i]);
  out.push_back("");
  out.insert(out.end(), lines.begin() + mn.start, lines.begin() + insert_at);
  out.insert(out.end(), site.begin(), site.end());
  out.insert(out.end(), lines.begin() + insert_at, lines.end());
  std::string info = "{'point': " + std::to_string(point) + ", 'fetches': " + std::to_string(fetches_after) + ", 'hoisted': " + std::to_string(hoisted) + ", 'statements': " + std::to_string(statements_after) +
                     ", 'size': " + std::to_string(size) + ", 'guards': " + std::to_string(pl.ctx.guards.size()) + ", 'zeroed': " + std::to_string(pl.ctx.zeroed.size()) + ", 'checked': " + std::to_string(checked) + "}";
  return {"copied", info, Join(out, "\n")};
}

// ---- renut_early_alpha.py ------------------------------------------------------------------------------------------------
void ToTool(const VS& lines, VS& out, std::vector<int>& origin) {
  static const R trim(R"re(oC([0-3]) = banjoTrim\(oC\1, \1u\);)re");
  static const R pbre(R"re(^const bool (pb\d+) = )re");
  static const R killre(R"re(clip\(select\((.*), -1\.0, 1\.0\)\);)re");
  static const R castre(R"re(\((float[234]?|bool)\)\()re");
  static const R boolre(R"re(\bBANJO_BOOL_(\d+)\b)re");
  const S ALPHA_TEST = "alphaTest(oC0.w, g_AlphaTestFunc, g_AlphaThreshold);";
  const S BLEND_SKIP = "banjoBlendSkip(oC0);";
  for (size_t i = 0; i < lines.size(); ++i) {
    const S& l = lines[i];
    S s = Strip(l);
    S indent = l.substr(0, l.size() - Lstrip(l).size());
    if (s == ALPHA_TEST) {
      out.push_back(indent + "[branch] if (g_SpecConstants() & SPEC_CONSTANT_ALPHA_TEST) { clip(alphaTestValue(oC0.w));");
      out.push_back(indent + "}");
      origin.push_back(int(i));
      origin.push_back(int(i));
      continue;
    }
    if (s == BLEND_SKIP) {
      out.push_back(indent + "if ((g_SpecConstants() & SPEC_CONSTANT_BLEND_SKIP_ALPHA) != 0 && true) discard;");
      origin.push_back(int(i));
      continue;
    }
    M tm;
    if (trim.FullMatch(s, tm)) {
      out.push_back(indent + "// " + s);
      origin.push_back(int(i));
      continue;
    }
    S t = pbre.Sub(s, [&](const M& m) { return "bool " + m.str(s, 1) + " = "; });
    M km;
    if (killre.FullMatch(t, km)) t = "clip(banjoSel(" + km.str(t, 1) + ", -1, 1));";
    {
      S src = t;
      t = castre.Sub(src, [&](const M& m) { return m.str(src, 1) + "("; });
    }
    {
      S src = t;
      t = boolre.Sub(src, [&](const M& m) { return "BANJO_BOOL(" + m.str(src, 1) + ")"; });
    }
    out.push_back(t != s ? indent + t : l);
    origin.push_back(int(i));
  }
}

S ToRenut(S text) {
  text = Replace(text, "return banjoAlphaFailsEarly(oC0.w);", "return banjoAlphaFailsEarlyRt(oC0.w, g_AlphaTestFunc, g_AlphaThreshold);");
  text = Replace(text, "[branch] if (g_SpecConstants() & SPEC_CONSTANT_EARLY_ALPHA)", "if (g_AlphaTestFunc != 7u)");
  static const R re(R"re(\b(float[234])\(([^(),]+)\))re");
  S src = text;
  text = re.Sub(src, [&](const M& m) { return "((" + m.str(src, 1) + ")(" + m.str(src, 2) + "))"; });
  if (Has(text, "g_SpecConstants") || Has(text, "SPEC_CONSTANT")) throw Unsup{"banjo-nx form left in the copy"};
  return text;
}

Outcome RenutProcess(const S& own, const S& name, int trials) {
  VS lines = Split(own, '\n');
  VS tool_lines;
  std::vector<int> origin;
  ToTool(lines, tool_lines, origin);
  Outcome o = ProcessText(Join(tool_lines, "\n"), name, trials);
  if (o.kind != "copied") return o;
  VS done = Split(o.text, '\n');
  const S fmark = S("// ") + MARK + " (tools/early_alpha.py)";
  int f0 = -1, f1 = -1, s0 = -1, s1 = -1;
  for (size_t i = 0; i < done.size(); ++i) if (StartsWith(done[i], fmark)) { f0 = int(i); break; }
  if (f0 < 0) throw Unsup{"StopIteration"};
  for (size_t i = size_t(f0); i < done.size(); ++i) if (done[i] == "}") { f1 = int(i); break; }
  const S smark = S("\t// ") + MARK + ": a 2x2 quad whose pixels all fail the alpha test stops here.";
  for (size_t i = 0; i < done.size(); ++i) if (done[i] == smark) { s0 = int(i); break; }
  if (f1 < 0 || s0 < 0) throw Unsup{"StopIteration"};
  for (size_t i = size_t(s0); i < done.size(); ++i) if (done[i] == "\t}") { s1 = int(i); break; }
  if (s1 < 0) throw Unsup{"StopIteration"};
  S func = ToRenut(Join(VS(done.begin() + f0, done.begin() + f1 + 1), "\n"));
  S site = ToRenut(Join(VS(done.begin() + s0, done.begin() + s1 + 1), "\n"));
  int tool_insert = s0 - (f1 + 1 - f0) - 1;
  int start = -1;
  for (size_t i = 0; i < lines.size(); ++i) if (StartsWith(lines[i], "void main(")) { start = int(i); break; }
  if (start < 0) throw Unsup{"StopIteration"};
  if (tool_insert < 0) throw Unsup{"IndexError"};
  int own_insert = tool_insert < int(origin.size()) ? origin[size_t(tool_insert)] : int(lines.size());
  if (tool_insert > 0 && origin.at(size_t(tool_insert) - 1) == own_insert) ++own_insert;
  VS out(lines.begin(), lines.begin() + start);
  for (auto& l : Split(func, '\n')) out.push_back(l);
  out.push_back("");
  out.insert(out.end(), lines.begin() + start, lines.begin() + own_insert);
  for (auto& l : Split(site, '\n')) out.push_back(l);
  out.insert(out.end(), lines.begin() + own_insert, lines.end());
  o.text = Join(out, "\n");
  return o;
}

S ReadUniversal(const fs::path& p) {
  S t = pc::LerTexto(p), o;
  o.reserve(t.size());
  for (size_t i = 0; i < t.size(); ++i) {
    if (t[i] == '\r') {
      o.push_back('\n');
      if (i + 1 < t.size() && t[i + 1] == '\n') ++i;
    } else {
      o.push_back(t[i]);
    }
  }
  return o;
}

}  // namespace

std::string EarlyAlphaFolder(const std::filesystem::path& folder, int trials, int jobs) {
  std::vector<fs::path> paths;
  for (const auto& f : fs::directory_iterator(folder)) {
    S n = pc::U8(f.path().filename());
    if (StartsWith(n, "ps_") && EndsWith(n, ".hlsl")) paths.push_back(f.path());
  }
  std::sort(paths.begin(), paths.end(), [](const fs::path& a, const fs::path& b) { return pc::U8(a.filename()) < pc::U8(b.filename()); });
  std::vector<S> report(paths.size()), kinds(paths.size());
  pc::EmParalelo(paths.size(), std::max(1, jobs), [&](size_t i) {
    const S fname = pc::U8(paths[i].filename());
    const S name = fname.substr(0, fname.size() - 5);
    S kind, info;
    try {
      const S own = ReadUniversal(paths[i]);
      Outcome o = RenutProcess(own, fname, trials);
      kind = o.kind;
      info = o.info;
      if (o.kind == "copied") pc::GravarTexto(paths[i], o.text);
      else pc::GravarTexto(paths[i], own);  // no copy: the shader's own text back (normalised newlines, as the Python)
    } catch (const Unsup& u) {
      kind = "unsupported";
      info = "{'reason': '" + u.why + "'}";
      try { pc::GravarTexto(paths[i], ReadUniversal(paths[i])); } catch (...) {}
    } catch (const std::exception& e) {
      kind = "unsupported";
      info = S("{'reason': '") + e.what() + "'}";
    }
    kinds[i] = kind;
    report[i] = name + " " + kind + " " + info;
  });
  std::map<S, int> counts;
  for (auto& k : kinds) ++counts[k];
  S rep = Join(report, "\n") + "\n";
  pc::GravarTexto(folder / ".." / "renut_early_alpha.txt", rep);
  S sum = "early alpha: ";
  bool first = true;
  for (auto& kv : counts) {
    if (!first) sum += ", ";
    first = false;
    sum += kv.first + " " + std::to_string(kv.second);
  }
  return sum;
}

}  // namespace ps
