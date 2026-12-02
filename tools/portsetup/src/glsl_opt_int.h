// portsetup - internal helpers of the GLSL optimiser port (Python string methods and the module's small helpers).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "pyre.h"

namespace ps {
namespace go {

using S = std::string;
using R = pyre::Regex;
using M = pyre::Match;
using VS = std::vector<S>;

// ---- Python str helpers
inline bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
inline S Lstrip(const S& s, const char* chars = nullptr) {
  size_t i = 0;
  while (i < s.size() && (chars ? std::strchr(chars, s[i]) != nullptr : IsWs(s[i]))) ++i;
  return s.substr(i);
}
inline S Rstrip(const S& s, const char* chars = nullptr) {
  size_t n = s.size();
  while (n > 0 && (chars ? std::strchr(chars, s[n - 1]) != nullptr : IsWs(s[n - 1]))) --n;
  return s.substr(0, n);
}
inline S Strip(const S& s, const char* chars = nullptr) { return Lstrip(Rstrip(s, chars), chars); }
inline bool StartsWith(const S& s, const S& p, size_t at = 0) { return s.size() >= at + p.size() && s.compare(at, p.size(), p) == 0; }
inline bool EndsWith(const S& s, const S& p) { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; }
inline bool Has(const S& s, const S& sub) { return s.find(sub) != S::npos; }
inline int Find(const S& s, const S& sub, size_t from = 0) { size_t k = s.find(sub, from); return k == S::npos ? -1 : int(k); }
inline int RFind(const S& s, const S& sub, size_t end) {  // s.rfind(sub, 0, end)
  if (end < sub.size()) return -1;
  size_t k = s.rfind(sub, end - sub.size());
  return k == S::npos ? -1 : int(k);
}
// Python slice s[a:b] with clamping (non-negative a, b assumed or -1 meaning "to the end" is not used)
inline S Sl(const S& s, long a, long b) {
  long n = long(s.size());
  if (a < 0) a = std::max(0L, n + a);
  if (b < 0) b = std::max(0L, n + b);
  if (b > n) b = n;
  if (a > n) a = n;
  if (b <= a) return S();
  return s.substr(size_t(a), size_t(b - a));
}
inline S SlFrom(const S& s, long a) { return Sl(s, a, long(s.size())); }
inline VS Split(const S& s, char sep) {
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
inline S Join(const VS& v, const S& sep) {
  S o;
  for (size_t i = 0; i < v.size(); ++i) { if (i) o += sep; o += v[i]; }
  return o;
}
inline S Replace(S s, const S& a, const S& b, int count = -1) {
  if (a.empty()) return s;
  S out;
  size_t pos = 0;
  int n = 0;
  for (;;) {
    size_t k = s.find(a, pos);
    if (k == S::npos || (count >= 0 && n >= count)) { out.append(s, pos, S::npos); break; }
    out.append(s, pos, k - pos);
    out += b;
    pos = k + a.size();
    ++n;
  }
  return out;
}
inline int Count(const S& s, const S& sub) {
  int n = 0;
  size_t pos = 0;
  while ((pos = s.find(sub, pos)) != S::npos) { ++n; pos += sub.size(); }
  return n;
}
inline S Upper(S s) { for (auto& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); return s; }

inline S Hex(unsigned long long v) { char b[32]; std::snprintf(b, sizeof b, "%llx", v); return b; }
inline bool AnyOf(char c, const char* set) { return c && std::strchr(set, c) != nullptr; }

// ---- module helpers
int Matching(const S& text, long open_index, char open_ch, char close_ch);
bool MainSpan(const S& text, int& a, int& b);
S InsertBeforeMain(const S& text, const S& code);
S InsertGlobals(const S& text, const S& code);
S MapMain(const S& text, const std::function<S(const S&)>& fn);
VS SplitArgs(const S& text);
S Unparen(const S& e);
bool IsUniformIdx(const S& s);  // unused placeholder
extern const S SK_MARK;
S WithVivaRound(const S& text);
bool StatementsOf(const S& body, std::vector<std::pair<int, int>>& out);  // _statements; false = None
std::vector<std::pair<int, int>> MakeNoStmts();

// ---- passes (default list), grouped by file
using PassFn = S (*)(const S& text, const S& name);
#define DECL_PASS(n) S n(const S& text, const S& name);
DECL_PASS(pass_scalecodes) DECL_PASS(pass_alpha) DECL_PASS(pass_tess) DECL_PASS(pass_fetchspec) DECL_PASS(pass_bonerow)
DECL_PASS(pass_vszero) DECL_PASS(pass_vsout) DECL_PASS(pass_pszero) DECL_PASS(pass_pred) DECL_PASS(pass_predmul)
DECL_PASS(pass_sext) DECL_PASS(pass_bool01) DECL_PASS(pass_sel) DECL_PASS(pass_alphamask) DECL_PASS(pass_earlyhoist)
DECL_PASS(pass_ifmerge) DECL_PASS(pass_dowhile) DECL_PASS(pass_selsame) DECL_PASS(pass_deadcomp) DECL_PASS(pass_guardsel)
DECL_PASS(pass_lightbranch) DECL_PASS(pass_nullps) DECL_PASS(pass_txq) DECL_PASS(pass_earlyz) DECL_PASS(pass_gpr32)
DECL_PASS(pass_bonesel) DECL_PASS(pass_aw4) DECL_PASS(pass_skinonce) DECL_PASS(pass_samplerk) DECL_PASS(pass_plainfetch)
DECL_PASS(pass_fetchconv) DECL_PASS(pass_onex) DECL_PASS(pass_onexsize) DECL_PASS(pass_noearly) DECL_PASS(pass_earlykill)
DECL_PASS(pass_facesign) DECL_PASS(pass_clipspec) DECL_PASS(pass_nofxaa) DECL_PASS(pass_vsepi) DECL_PASS(pass_stack3d)
DECL_PASS(pass_fetchendian) DECL_PASS(pass_expfmt) DECL_PASS(pass_vskill) DECL_PASS(pass_expwin) DECL_PASS(pass_expparts)
DECL_PASS(pass_twinsel) DECL_PASS(pass_clamp7e3) DECL_PASS(pass_invariant)
#undef DECL_PASS

}  // namespace go
}  // namespace ps
