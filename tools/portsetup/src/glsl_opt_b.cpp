// portsetup - GLSL optimiser port, part B: earlyhoist, ifmerge, dowhile, selsame, txq, plainfetch, fetchconv, onex,
// onexsize, noearly, earlykill, facesign, gpr32, bonesel, deadcomp, samplerk, twinsel.
// Port of lp3-nx tools\deko3d_glsl_opt.py (same order of operations).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "glsl_opt_int.h"

namespace ps {
namespace go {

namespace {
bool WordCh(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// pass: earlyhoist

namespace {

bool NextStatement(const S& body, int at, int& s0, int& s1) {
  int n = int(body.size());
  int i = at;
  while (i < n && (body[size_t(i)] == ' ' || body[size_t(i)] == '\t' || body[size_t(i)] == '\n')) ++i;
  if (i >= n || body[size_t(i)] == '}') return false;
  static const R dore(R"re(do\s*\{)re");
  M m;
  if (dore.MatchAt(Sl(body, i, i + 8), 0, m)) {
    int open_i = Find(body, "{", size_t(i));
    int close_i = Matching(body, open_i, '{', '}');
    if (close_i < 0) return false;
    static const R wre(R"re(\s*while\s*\(\s*false\s*\)\s*;)re");
    S rest = SlFrom(body, close_i + 1);
    if (!wre.MatchAt(rest, 0, m)) return false;
    s0 = i;
    s1 = close_i + 1 + m.end();
    return true;
  }
  static const R kw(R"re((if|for|while|switch|return|discard|break|continue|else)\b)re");
  if (kw.MatchAt(SlFrom(body, i), 0, m) || body[size_t(i)] == '{') return false;
  int depth = 0;
  for (int j = i; j < n; ++j) {
    char c = body[size_t(j)];
    if (c == '(' || c == '{' || c == '[') {
      // (Python: a "{" is counted here, so its later `elif c == "{": return None` is never reached)
      ++depth;
    } else if (c == ')' || c == '}' || c == ']') {
      --depth;
      if (depth < 0) return false;
    } else if (c == ';' && depth == 0) {
      s0 = i;
      s1 = j + 1;
      return true;
    }
  }
  return false;
}

}  // namespace

S pass_earlyhoist(const S& text, const S&) {
  static const R early_if(R"re(\n([ \t]*)if \(DK_ALPHA_FUNC != 7u\)\n[ \t]*\{)re");
  static const R assigned_re(R"re(\b(_\d+)(?:\.[xyzw]+)?\s*(?:[-+*/%&|^]|<<|>>)?=(?!=))re");
  static const R discard_re(R"re(\b(discard|return)\b|\bout_var_|gl_FragDepth|\bdFd[xy]|\bfwidth)re");
  static const R decl_re(S("\\b(?:float|int|uint|bool|[biu]?vec[234]|mat[234])\\s+(_\\d+)\\b"));
  static const R id_re(R"re(\b_\d+\b)re");
  static const R tex_re(R"re(\btexture\w*\((dk_tex_b\d+))re");
  static const R d_re(R"re(((?:float|int|uint|bool|[biu]?vec[234]|mat[234])\s+)(_\d+)\s*(=|;))re");
  static const R d2_re(R"re((const\s+)?(float|int|uint|bool|[biu]?vec[234]|mat[234]|[biu]?vec\d|\w+\s+_\d+\s*\[)\b)re");
  bool changed = false;
  auto body = [&](const S& b) -> S {
    M m;
    if (!early_if.Search(b, 0, m)) return b;
    int open_i = Find(b, "{", size_t(m.end() - 1));
    int close_i = Matching(b, open_i, '{', '}');
    if (close_i < 0) return b;
    S early = Sl(b, m.start() + 1, close_i + 1);
    std::vector<std::pair<int, int>> stmts;
    int at = close_i + 1;
    for (;;) {
      int s0, s1;
      if (!NextStatement(b, at, s0, s1)) return b;
      stmts.push_back({s0, s1});
      at = s1;
      if (Sl(b, s0, s0 + 2) == "do") break;
      if (stmts.size() > 12) return b;
    }
    int start = stmts.front().first, end = stmts.back().second;
    S region = Sl(b, start, end);
    M tmp;
    if (discard_re.Search(region, 0, tmp)) return b;
    std::set<S> declared_in_early;
    for (auto& d : decl_re.FindAll(early)) declared_in_early.insert(d.str(early, 1));
    std::set<S> assigned;
    for (auto& d : assigned_re.FindAll(early)) {
      S v = d.str(early, 1);
      if (!declared_in_early.count(v)) assigned.insert(v);
    }
    std::set<S> region_ids;
    for (auto& d : id_re.FindAll(region)) region_ids.insert(d.str(region, 0));
    for (auto& v : assigned) if (region_ids.count(v)) return b;
    std::set<S> tex_region, tex_early;
    for (auto& d : tex_re.FindAll(region)) tex_region.insert(d.str(region, 1));
    for (auto& d : tex_re.FindAll(early)) tex_early.insert(d.str(early, 1));
    bool inter = false;
    for (auto& t : tex_region) if (tex_early.count(t)) inter = true;
    if (!inter) return b;
    S indent = m.str(b, 1);
    VS decls, inner;
    for (auto& pr : stmts) {
      S st = Sl(b, pr.first, pr.second);
      M d;
      bool hasd = d_re.MatchAt(st, 0, d);
      if (!hasd && d2_re.MatchAt(st, 0, tmp)) return b;
      if (hasd) {
        decls.push_back(d.str(st, 1) + d.str(st, 2) + ";");
        st = d.str(st, 3) == ";" ? S() : SlFrom(st, long(d.str(st, 1).size()));
      }
      if (!st.empty()) inner.push_back(st);
    }
    VS parts;
    for (auto& x : inner) parts.push_back(Replace(x, "\n", "\n    "));
    S inner_text = Join(parts, "\n" + indent + "    ");
    auto place = [&](const S& cond) { return indent + "if (g_banjoEarlyHoist " + cond + " 0u)\n" + indent + "{\n" + indent + "    " + inner_text + "\n" + indent + "}"; };
    changed = true;
    S head;
    for (auto& d : decls) head += indent + d + "\n";
    return Sl(b, 0, m.start() + 1) + head + place("!=") + "\n" + Sl(b, m.start() + 1, close_i + 1) + "\n" + place("==") + SlFrom(b, end);
  };
  S out = MapMain(text, body);
  if (changed)
    out = InsertGlobals(out, "#ifndef SPIRV_CROSS_CONSTANT_ID_907\n#define SPIRV_CROSS_CONSTANT_ID_907 1u\n#endif\nconst uint g_banjoEarlyHoist = SPIRV_CROSS_CONSTANT_ID_907;\n");
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: ifmerge

namespace {

struct IfEnd {
  S then_body, else_body;
  bool has_else;
  int end;
};

bool IfEndOf(const S& b, const M& m, IfEnd& r) {
  int open_i = Find(b, "{", size_t(m.end() - 1));
  int close_i = Matching(b, open_i, '{', '}');
  if (close_i < 0) return false;
  r.then_body = Sl(b, open_i + 1, close_i);
  S indent = m.str(b, 1);
  S expect = "\n" + indent + "else\n" + indent + "{";
  if (!StartsWith(b, expect, size_t(close_i + 1))) {
    r.has_else = false;
    r.end = close_i + 1;
    return true;
  }
  int eo = close_i + 1 + int(expect.size()) - 1;
  int ec = Matching(b, eo, '{', '}');
  if (ec < 0) return false;
  r.has_else = true;
  r.else_body = Sl(b, eo + 1, ec);
  r.end = ec + 1;
  return true;
}

}  // namespace

S pass_ifmerge(const S& text, const S&) {
  static const R if_var(R"re(\n([ \t]*)if \((!?)(_\d+)\)\n\1\{)re");
  static const R decl_only(R"re(\n([ \t]*)(?:float|int|uint|bool|[biu]?vec[234]|mat[234]) _\d+;)re");
  auto body = [&](const S& b0) {
    S b = b0;
    size_t pos = 0;
    for (;;) {
      M m;
      if (!if_var.Search(b, pos, m)) return b;
      IfEnd first;
      if (!IfEndOf(b, m, first)) {
        pos = size_t(m.end());
        continue;
      }
      S indent = m.str(b, 1), neg = m.str(b, 2), var = m.str(b, 3);
      int at = first.end;
      VS decls;
      for (;;) {
        M dm;
        if (!decl_only.MatchAt(b, size_t(at), dm) || dm.str(b, 1) != indent) break;
        decls.push_back(Strip(Sl(b, at + 1, dm.end())));
        at = dm.end();
      }
      M m2;
      bool has2 = if_var.MatchAt(b, size_t(at), m2);
      R assigned("\\b" + pyre::Esc(var) + R"re(\s*(?:[-+*/%&|^]|<<|>>)?=(?!=))re");
      M tmp;
      if (!has2 || m2.str(b, 1) != indent || m2.str(b, 2) != neg || m2.str(b, 3) != var || assigned.Search(first.then_body, 0, tmp) ||
          (first.has_else && assigned.Search(first.else_body, 0, tmp))) {
        pos = size_t(m.end());
        continue;
      }
      IfEnd second;
      if (!IfEndOf(b, m2, second)) {
        pos = size_t(m.end());
        continue;
      }
      S merged;
      for (auto& d : decls) merged += "\n" + indent + d;
      merged += "\n" + indent + "if (" + neg + var + ")\n" + indent + "{" + Rstrip(first.then_body) + Rstrip(second.then_body) + "\n" + indent + "}";
      if (first.has_else || second.has_else) {
        merged += "\n" + indent + "else\n" + indent + "{" + Rstrip(first.has_else ? first.else_body : S()) + Rstrip(second.has_else ? second.else_body : S()) + "\n" + indent + "}";
      }
      b = Sl(b, 0, m.start()) + merged + SlFrom(b, second.end);
      pos = size_t(m.start());
    }
  };
  return MapMain(text, body);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: dowhile (and the _statements / _breaks_outside_loops helpers, also used by skinonce)

bool StatementsOf(const S& body, std::vector<std::pair<int, int>>& out) {
  out.clear();
  int i = 0, n = int(body.size());
  static const R ctl(R"re((if|for|while|switch)\s*\()re");
  static const R elsere(R"re(\s*else\b)re");
  static const R dore(R"re(do\s*\{)re");
  static const R wre(R"re(\s*while\s*\([^;]*\)\s*;)re");
  for (;;) {
    while (i < n && (body[size_t(i)] == ' ' || body[size_t(i)] == '\t' || body[size_t(i)] == '\n')) ++i;
    if (i >= n) return true;
    if (body[size_t(i)] == '{') {
      int j = Matching(body, i, '{', '}');
      if (j < 0) return false;
      out.push_back({i, j + 1});
      i = j + 1;
      continue;
    }
    M m;
    if (ctl.MatchAt(body, size_t(i), m)) {
      int p0 = i + m.end() - m.start() - 1;
      int p1 = Matching(body, p0, '(', ')');
      if (p1 < 0) return false;
      int k = p1 + 1;
      while (k < n && (body[size_t(k)] == ' ' || body[size_t(k)] == '\t' || body[size_t(k)] == '\n')) ++k;
      if (k >= n || body[size_t(k)] != '{') return false;
      int e = Matching(body, k, '{', '}');
      if (e < 0) return false;
      int end = e + 1;
      if (m.str(body, 1) == "if") {
        M em;
        bool has_em = elsere.MatchAt(body, size_t(end), em);
        while (has_em) {
          k = em.end();
          while (k < n && (body[size_t(k)] == ' ' || body[size_t(k)] == '\t' || body[size_t(k)] == '\n')) ++k;
          if (StartsWith(body, "if", size_t(k))) {
            int q0 = Find(body, "(", size_t(k));
            int q1 = Matching(body, q0, '(', ')');
            k = q1 + 1;
            while (k < n && (body[size_t(k)] == ' ' || body[size_t(k)] == '\t' || body[size_t(k)] == '\n')) ++k;
          }
          if (k >= n || body[size_t(k)] != '{') return false;
          e = Matching(body, k, '{', '}');
          if (e < 0) return false;
          end = e + 1;
          has_em = elsere.MatchAt(body, size_t(end), em);
        }
      }
      out.push_back({i, end});
      i = end;
      continue;
    }
    if (StartsWith(body, "do", size_t(i)) && dore.MatchAt(body, size_t(i), m)) {
      int k = Find(body, "{", size_t(i));
      int e = Matching(body, k, '{', '}');
      if (e < 0) return false;
      M m2;
      if (!wre.MatchAt(body, size_t(e + 1), m2)) return false;
      out.push_back({i, m2.end()});
      i = m2.end();
      continue;
    }
    int depth = 0;
    int j = i;
    while (j < n) {
      char c = body[size_t(j)];
      if (c == '(' || c == '[') ++depth;
      else if (c == ')' || c == ']') --depth;
      else if (c == '{') return false;
      else if (c == ';' && depth == 0) break;
      ++j;
    }
    if (j >= n) return false;
    out.push_back({i, j + 1});
    i = j + 1;
  }
}

namespace {

int BreaksOutsideLoops(const S& text) {
  static const R kw(R"re(\b(break|continue|do|for|while|switch)\b)re");
  static const R wre(R"re(\s*while\s*\([^;]*\)\s*;)re");
  int found = 0;
  int i = 0;
  for (;;) {
    S tail = SlFrom(text, i);
    M m;
    if (!kw.Search(tail, 0, m)) return found;
    int k = i + m.start();
    S w = m.str(tail, 1);
    if (w == "break" || w == "continue") {
      ++found;
      i = k + int(w.size());
      continue;
    }
    int b = Find(text, "{", size_t(k));
    if (b < 0) return found + 1;
    int e = Matching(text, b, '{', '}');
    if (e < 0) return found + 1;
    i = e + 1;
    if (w == "do") {
      M wm;
      S rest = SlFrom(text, i);
      if (wre.MatchAt(rest, 0, wm)) i += wm.end();
    }
  }
}

struct Piece {
  int kind;  // 0 end, 1 stmt, 2 exit
  S a, b, c;  // stmt: a; exit: ind=a cond=b head=c
};

bool Convert(const S& body, S& result) {
  std::vector<std::pair<int, int>> stmts;
  if (!StatementsOf(body, stmts)) return false;
  std::vector<Piece> pieces;
  for (size_t idx = 0; idx < stmts.size(); ++idx) {
    int a = stmts[idx].first, b = stmts[idx].second;
    S st = Sl(body, a, b);
    int ls = RFind(body, "\n", size_t(a)) + 1;
    S seg = Sl(body, ls, a);
    S ind = Strip(seg).empty() ? seg : S();
    bool last = idx == stmts.size() - 1;
    if (Strip(st) == "break;") {
      if (!last) return false;
      pieces.push_back({0, S(), S(), S()});
      continue;
    }
    if (StartsWith(st, "if")) {
      int p0 = Find(st, "(");
      int p1 = Matching(st, p0, '(', ')');
      int k = Find(st, "{", size_t(p1));
      int e = Matching(st, k, '{', '}');
      S inner = Sl(st, k + 1, e);
      S rest = Strip(SlFrom(st, e + 1));
      std::vector<std::pair<int, int>> istmts;
      bool ok = StatementsOf(inner, istmts);
      if (ok && !istmts.empty() && Strip(Sl(inner, istmts.back().first, istmts.back().second)) == "break;" && rest.empty()) {
        S head = Sl(inner, 0, istmts.back().first);
        if (BreaksOutsideLoops(head)) return false;
        pieces.push_back({2, ind, Sl(st, 0, p1 + 1), head});
        continue;
      }
    }
    if (BreaksOutsideLoops(st)) return false;
    pieces.push_back({1, ind + st, S(), S()});
  }
  for (size_t i = 0; i + 1 < pieces.size(); ++i) if (pieces[i].kind == 0) return false;
  S out;
  for (size_t i = pieces.size(); i-- > 0;) {
    const Piece& p = pieces[i];
    if (p.kind == 0) continue;
    if (p.kind == 1) out = p.a + "\n" + out;
    else out = p.a + p.b + "\n" + p.a + "{" + Rstrip(p.c) + "\n" + p.a + "}\n" + p.a + "else\n" + p.a + "{\n" + out + p.a + "}\n";
  }
  result = out;
  return true;
}

}  // namespace

S pass_dowhile(const S& text, const S&) {
  static const R do_re(R"re(\n([ \t]*)do\n\1\{)re");
  static const R wre(R"re(\s*while\s*\(\s*false\s*\)\s*;)re");
  static const R contre(R"re(\bcontinue\b)re");
  auto body = [&](const S& b0) {
    S b = b0;
    size_t pos = 0;
    for (;;) {
      M m;
      if (!do_re.Search(b, pos, m)) return b;
      int open_i = Find(b, "{", size_t(m.end() - 1));
      int close_i = Matching(b, open_i, '{', '}');
      if (close_i < 0) return b;
      M wm;
      S rest = SlFrom(b, close_i + 1);
      if (!wre.MatchAt(rest, 0, wm)) {
        pos = size_t(m.end());
        continue;
      }
      S inner = Sl(b, open_i + 1, close_i);
      M tmp;
      if (Has(inner, "continue") && BreaksOutsideLoops(inner) && contre.Search(inner, 0, tmp)) {
        pos = size_t(m.end());
        continue;
      }
      S nw;
      if (!Convert(inner, nw)) {
        pos = size_t(m.end());
        continue;
      }
      S ind = m.str(b, 1);
      b = Sl(b, 0, m.start()) + "\n" + ind + "{\n" + nw + ind + "}" + SlFrom(b, close_i + 1 + wm.end());
      pos = size_t(m.start());
    }
  };
  return MapMain(text, body);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: selsame

S pass_selsame(const S& text, const S&) {
  static const R selre(R"re(\bdk_sel\()re");
  auto body = [&](const S& b0) {
    S b = b0;
    bool changed = true;
    while (changed) {
      changed = false;
      S out;
      long pos = 0;
      for (auto& m : selre.FindAll(b)) {
        if (m.start() < pos) continue;
        int o = m.end() - 1;
        int c = Matching(b, o, '(', ')');
        if (c < 0) continue;
        VS args = SplitArgs(Sl(b, o + 1, c));
        if (args.size() != 3) continue;
        S cond = Strip(args[0]);
        VS nw = args;
        for (int k = 1; k <= 2; ++k) {
          int keep = k;
          S inner = Unparen(args[size_t(k)]);
          if (StartsWith(inner, "dk_sel(") && Matching(inner, 6, '(', ')') == int(inner.size()) - 1) {
            VS ia = SplitArgs(Sl(inner, 7, long(inner.size()) - 1));
            if (ia.size() == 3 && Strip(ia[0]) == cond) nw[size_t(k)] = " (" + Strip(ia[size_t(keep)]) + ")";
          }
        }
        if (nw != args) {
          out += Sl(b, pos, m.start());
          out += "dk_sel(" + Join(nw, ",") + ")";
          pos = c + 1;
          changed = true;
        }
      }
      if (changed) {
        out += SlFrom(b, pos);
        b = out;
      }
    }
    return b;
  };
  return MapMain(text, body);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: txq

S pass_txq(const S& text0, const S&) {
  if (!Has(text0, "textureSize(") || Has(text0, "g_banjoTxq")) return text0;
  static const R types_re(R"re(uniform (\w+) dk_tex_b(\d+);)re");
  static const R txq(R"re(textureSize\((dk_tex_b(\d+)), 0\))re");
  std::map<S, S> types;
  for (auto& m : types_re.FindAll(text0)) types[m.str(text0, 2)] = m.str(text0, 1);
  unsigned long long mask = 0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S src = text0.substr(size_t(a), size_t(b - a));
  S body = txq.Sub(src, [&](const M& m) {
    S bs = m.str(src, 2);
    auto it = types.find(bs);
    S ty = it == types.end() ? S() : it->second;
    S vec, comps;
    if (ty == "sampler2D" || ty == "samplerCube") { vec = "ivec2"; comps = "xy"; }
    else if (ty == "sampler2DArray" || ty == "sampler3D") { vec = "ivec3"; comps = "xyz"; }
    else return m.str(src, 0);
    if (std::stoi(bs) >= 32) return m.str(src, 0);
    mask |= 1ull << std::stoi(bs);
    S c = vec + "(g_UboTexSize.v[" + bs + "u]." + comps + ")";
    S q = m.str(src, 0);
    return "((g_banjoTxq == 1u) ? " + c + " : ((g_banjoTxq == 2u) ? dk_txq_check(" + c + ", " + q + ") : " + q + "))";
  });
  if (!mask) return text0;
  if (Has(text0, "out_var_SV_Target0"))
    body = Rstrip(body) + "\n    if (g_banjoTxq == 2u && g_dkTxqBad)\n    {\n        out_var_SV_Target0 = vec4(1.0, 0.0, 1.0, 1.0);\n    }\n";
  S text = text0.substr(0, size_t(a)) + body + text0.substr(size_t(b));
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_908\n#define SPIRV_CROSS_CONSTANT_ID_908 1u\n#endif\n"
      "const uint g_banjoTxq = SPIRV_CROSS_CONSTANT_ID_908;\n"
      "layout(binding = 3, std140) uniform type_DkTexSize\n{\n    uvec4 v[64];\n} g_UboTexSize;\n"
      "bool g_dkTxqBad = false;\n"
      "ivec2 dk_txq_check(ivec2 c, ivec2 q) { g_dkTxqBad = g_dkTxqBad || any(notEqual(c, q)); return q; }\n"
      "ivec3 dk_txq_check(ivec3 c, ivec3 q) { g_dkTxqBad = g_dkTxqBad || any(notEqual(c, q)); return q; }\n";
  text = InsertBeforeMain(text, decl);
  static const R hdr(R"re(^// banjo-dk [^\n]*)re", true);
  S t2 = text;
  return hdr.Sub(t2, [&](const M& m) {
    S line = m.str(t2, 0);
    static const R ubo_re(R"re(ubo=0x([0-9a-fA-F]+))re");
    M ub;
    if (ubo_re.Search(line, 0, ub)) line = Replace(line, ub.str(line, 0), "ubo=0x" + Hex(std::stoull(ub.str(line, 1), nullptr, 16) | 8));
    return line + " txq=0x" + Hex(mask);
  }, 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: plainfetch (the forms version, ASURA_GLSL_FETCH_FORMS default)

namespace {
int PfByte(const M& m, const S& s) { return std::stoi(m.str(s, 2)) * 16 + int(S("xyzw").find(m.str(s, 3)[0])) * 4; }
}  // namespace

S pass_plainfetch(const S& text0, const S&) {
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_926") || !Has(text0, ">> 16u")) return text0;
  static const S COND = R"re((?:!\(\((_\d+) \| (_\d+)\) != 0u\)|\(\((_\d+) & 15u\) \| \((_\d+) & 7u\)\) == 0u|\((_\d+) \| (_\d+)\) == 0u|(_\d+)))re";
  static const R block(S(R"re(bool (_\d+);\s*if \()re") + COND + R"re(\)\s*\{\s*\1 = (_\d+) != 0;\s*\}\s*else\s*\{\s*\1 = true;\s*\})re");
  static const R p_re(R"re(bool (_\d+) = (?:!\(\((_\d+) \| (_\d+)\) != 0u\)|\(\((_\d+) & 15u\) \| \((_\d+) & 7u\)\) == 0u|\((_\d+) \| (_\d+)\) == 0u);)re");
  static const R a15(R"re(uint (_\d+) = (_\d+) & 15u;)re");
  static const R a7(R"re(uint (_\d+) = (_\d+) & 7u;)re");
  static const R signs1(R"re(uint (_\d+) = \(g_UboShared\.v\[(\d+)u\]\.([xyzw]) >> 16u\) & 15u;)re");
  static const R signs_raw(R"re(uint (_\d+) = g_UboShared\.v\[(\d+)u\]\.([xyzw]) >> 16u;)re");
  static const R gamma1(R"re(uint (_\d+) = \(g_UboShared\.v\[(\d+)u\]\.([xyzw]) >> 13u\) & 7u;)re");
  static const R gamma_raw(R"re(uint (_\d+) = g_UboShared\.v\[(\d+)u\]\.([xyzw]) >> 13u;)re");
  static const R exp_re(R"re(int (_\d+) = int\(g_UboShared\.v\[(\d+)u\]\.([xyzw]) << 6u\) >> 26;)re");
  const S& text = text0;
  M tmp;
  bool is_vertex;
  {
    static const R gp(R"re(\bgl_Position\b)re");
    is_vertex = gp.Search(text, 0, tmp);
  }
  std::map<S, std::pair<S, S>> p_map;
  for (auto& m : p_re.FindAll(text)) {
    S x = !m.str(text, 2).empty() ? m.str(text, 2) : (!m.str(text, 4).empty() ? m.str(text, 4) : m.str(text, 6));
    S y = !m.str(text, 3).empty() ? m.str(text, 3) : (!m.str(text, 5).empty() ? m.str(text, 5) : m.str(text, 7));
    p_map[m.str(text, 1)] = {x, y};
  }
  std::map<S, S> a15_map, a7_map;
  for (auto& m : a15.FindAll(text)) a15_map[m.str(text, 1)] = m.str(text, 2);
  for (auto& m : a7.FindAll(text)) a7_map[m.str(text, 1)] = m.str(text, 2);
  std::map<S, M> signs_map, gamma_map, exp_map;
  for (const R* rx : {&signs1, &signs_raw}) for (auto& m : rx->FindAll(text)) signs_map[m.str(text, 1)] = m;
  for (const R* rx : {&gamma1, &gamma_raw}) for (auto& m : rx->FindAll(text)) gamma_map[m.str(text, 1)] = m;
  for (auto& m : exp_re.FindAll(text)) exp_map[m.str(text, 1)] = m;
  std::vector<std::pair<int, S>> edits;
  auto look = [](std::map<S, M>& mp, const S& k) -> const M* { auto it = mp.find(k); return it == mp.end() ? nullptr : &it->second; };
  for (auto& m : block.FindAll(text)) {
    S b = m.str(text, 1);
    auto pick = [&](int g1, int g2, int g3) { return !m.str(text, g1).empty() ? m.str(text, g1) : (!m.str(text, g2).empty() ? m.str(text, g2) : m.str(text, g3)); };
    S x = pick(2, 4, 6), y = pick(3, 5, 7);
    S p = m.str(text, 8), e = m.str(text, 9);
    if (!p.empty()) {
      auto it = p_map.find(p);
      if (it == p_map.end()) continue;
      x = it->second.first;
      y = it->second.second;
    }
    const M* ms = look(signs_map, x);
    if (!ms) { auto it = a15_map.find(x); ms = look(signs_map, it == a15_map.end() ? S() : it->second); }
    const M* mg = look(gamma_map, y);
    if (!mg) { auto it = a7_map.find(y); mg = look(gamma_map, it == a7_map.end() ? S() : it->second); }
    const M* me = look(exp_map, e);
    if (!(ms && mg && me)) continue;
    int sb = PfByte(*ms, text), gb = PfByte(*mg, text), eb = PfByte(*me, text);
    int r = (sb - 384) / 4;  // Python floor division; sb >= 384 is checked next, a negative sb is skipped there
    if (sb < 384) r = int(std::floor((sb - 384) / 4.0));
    if (sb != gb || !(384 <= sb && sb < 512) || eb >= 384 || eb % 128 != 4 * r) continue;
    S gate = "((g_sasrtPlainFetch >> " + std::to_string(r) + "u) & 1u) == 0u";
    if (EndsWith(Rstrip(Sl(text, 0, ms->start())), SK_MARK) || is_vertex) gate = "(!g_vivaRound || " + gate + ")";
    edits.push_back({m.end(), "\n    " + b + " = " + b + " && " + gate + ";"});
  }
  if (edits.empty()) return text;
  S out = text;
  for (size_t i = edits.size(); i-- > 0;) out = Sl(out, 0, edits[i].first) + edits[i].second + SlFrom(out, edits[i].first);
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_926\n#define SPIRV_CROSS_CONSTANT_ID_926 0u\n#endif\nconst uint g_sasrtPlainFetch = SPIRV_CROSS_CONSTANT_ID_926;\n";
  out = InsertGlobals(out, decl);
  return Has(out, "(!g_vivaRound || ") ? WithVivaRound(out) : out;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: fetchconv

namespace {

bool FcRawUsesOk(const S& text, int decl_end, const S& var, bool is_signs) {
  R pat("\\b" + pyre::Esc(var) + "\\b");
  static const R allow_s(R"re(^(?: & (?:15|1|2|4|8)u\b| >> [123]u\) & 1u))re");
  static const R allow_g(R"re(^(?: & (?:7|1|2|4)u\b| >> [12]u\) & 1u))re");
  const R& allow = is_signs ? allow_s : allow_g;
  for (auto& u : pat.FindAll(text, size_t(decl_end))) {
    M m;
    // pattern.match(text, pos): '^' only matches at the real start of the string, so this fails for pos > 0 (as in Python)
    if (!allow.MatchAt(text, size_t(u.end()), m)) return false;
  }
  return true;
}

int FcId(int r) { return r < 8 ? 950 + r : 978 + (r - 8); }

S FcDecl(int r) {
  S c = std::to_string(FcId(r)), rs = std::to_string(r);
  return "#ifndef SPIRV_CROSS_CONSTANT_ID_" + c + "\n#define SPIRV_CROSS_CONSTANT_ID_" + c + " 0u\n#endif\n" + "const uint g_sasrtConv" + rs + " = SPIRV_CROSS_CONSTANT_ID_" + c + ";\n" +
         "const bool g_sasrtConvKnown" + rs + " = (g_sasrtConv" + rs + " >> 15u) != 0u;\n";
}

}  // namespace

S pass_fetchconv(const S& text0, const S&) {
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_950") || Has(text0, "g_sasrtConvKnown") || !Has(text0, ">> 16u")) return text0;
  static const R signs_re(R"re(^(\s*uint (_\d+) = )(\(g_UboShared\.v\[(2[4-7])u\]\.([xyzw]) >> 16u\) & 15u);$)re", true);
  static const R signs_raw_re(R"re(^(\s*uint (_\d+) = )(g_UboShared\.v\[(2[4-7])u\]\.([xyzw]) >> 16u);$)re", true);
  static const R gamma_re(R"re(^(\s*uint (_\d+) = )(\(g_UboShared\.v\[(2[4-7])u\]\.([xyzw]) >> 13u\) & 7u);$)re", true);
  static const R gamma_raw_re(R"re(^(\s*uint (_\d+) = )(g_UboShared\.v\[(2[4-7])u\]\.([xyzw]) >> 13u);$)re", true);
  static const R exp_re(R"re(^(\s*int (_\d+) = )(int\(g_UboShared\.v\[([0-3])u\]\.([xyzw]) << 6u\) >> 26);$)re", true);
  static const R exp3_re(R"re(^(\s*int (_\d+) = )(int\(g_UboShared\.v\[(8|9|16|17)u\]\.([xyzw]) << 6u\) >> 26);$)re", true);
  std::set<int> used, used3;
  S text = text0;
  auto slot = [](const M& m, const S& s, int base) { return (std::stoi(m.str(s, 4)) - base) * 4 + int(S("xyzw").find(m.str(s, 5)[0])); };
  auto run = [&](const R& re, const std::function<S(const M&, const S&)>& fn) {
    S src = text;
    text = re.Sub(src, [&](const M& m) { return fn(m, src); });
  };
  run(signs_re, [&](const M& m, const S& s) {
    int r = slot(m, s, 24);
    if (r >= 16) return m.str(s, 0);
    used.insert(r);
    return m.str(s, 1) + "g_sasrtConvKnown" + std::to_string(r) + " ? (g_sasrtConv" + std::to_string(r) + " & 15u) : (" + m.str(s, 3) + ");";
  });
  run(signs_raw_re, [&](const M& m, const S& s) {
    int r = slot(m, s, 24);
    if (r >= 8 || !FcRawUsesOk(s, m.end(), m.str(s, 2), true)) return m.str(s, 0);
    used.insert(r);
    return m.str(s, 1) + "g_sasrtConvKnown" + std::to_string(r) + " ? (g_sasrtConv" + std::to_string(r) + " & 15u) : (" + m.str(s, 3) + ");";
  });
  run(gamma_re, [&](const M& m, const S& s) {
    int r = slot(m, s, 24);
    if (r >= 16) return m.str(s, 0);
    used.insert(r);
    return m.str(s, 1) + "g_sasrtConvKnown" + std::to_string(r) + " ? ((g_sasrtConv" + std::to_string(r) + " >> 4u) & 7u) : (" + m.str(s, 3) + ");";
  });
  run(gamma_raw_re, [&](const M& m, const S& s) {
    int r = slot(m, s, 24);
    if (r >= 8 || !FcRawUsesOk(s, m.end(), m.str(s, 2), false)) return m.str(s, 0);
    used.insert(r);
    return m.str(s, 1) + "g_sasrtConvKnown" + std::to_string(r) + " ? ((g_sasrtConv" + std::to_string(r) + " >> 4u) & 7u) : (" + m.str(s, 3) + ");";
  });
  run(exp_re, [&](const M& m, const S& s) {
    int r = slot(m, s, 0);
    if (r >= 16) return m.str(s, 0);
    used.insert(r);
    return m.str(s, 1) + "g_sasrtConvKnown" + std::to_string(r) + " ? (int(g_sasrtConv" + std::to_string(r) + " << 19u) >> 26) : (" + m.str(s, 3) + ");";
  });
  run(exp3_re, [&](const M& m, const S& s) {
    int v = std::stoi(m.str(s, 4));
    bool cube = v >= 16;
    int r = (v - (cube ? 16 : 8)) * 4 + int(S("xyzw").find(m.str(s, 5)[0]));
    if (r >= 8) return m.str(s, 0);
    int cid = (cube ? 966 : 958) + r;
    used3.insert(cid);
    S c = std::to_string(cid);
    return m.str(s, 1) + "((g_sasrtExp" + c + " >> 7u) != 0u) ? (int(g_sasrtExp" + c + " << 26u) >> 26) : (" + m.str(s, 3) + ");";
  });
  if (used.empty() && used3.empty()) return text;
  R sk("(" + pyre::Esc(SK_MARK) + R"re(\n[ \t]*uint _\d+ = )g_sasrtConvKnown(\d+) \?)re");
  int marked = 0;
  {
    S src = text;
    text = sk.Sub(src, [&](const M& m) { return m.str(src, 1) + "(g_vivaRound && g_sasrtConvKnown" + m.str(src, 2) + ") ?"; }, 0, &marked);
  }
  S decl;
  for (int r : used) decl += FcDecl(r);
  for (int c : used3) {
    S cs = std::to_string(c);
    decl += "#ifndef SPIRV_CROSS_CONSTANT_ID_" + cs + "\n#define SPIRV_CROSS_CONSTANT_ID_" + cs + " 0u\n#endif\nconst uint g_sasrtExp" + cs + " = SPIRV_CROSS_CONSTANT_ID_" + cs + ";\n";
  }
  text = InsertGlobals(text, decl);
  return marked ? WithVivaRound(text) : text;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: onex, onexsize

S pass_onex(const S& text0, const S&) {
  static const S SCALE_WORD = "uintBitsToFloat(g_UboShared.v[83u].z)";
  static const R code_re(R"re(^(\s*uint (_\d+) = )(\(g_UboShared\.v\[\d+u\]\.[xyzw] >> 26u\) & 7u);$)re", true);
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_926") && Has(text0, "g_sasrtOneX")) return text0;
  M tmp;
  bool has_code = code_re.Search(text0, 0, tmp);
  int a, b;
  bool span = MainSpan(text0, a, b);
  bool has_scale = span && Has(text0.substr(size_t(a), size_t(b - a)), SCALE_WORD);
  if (!has_code && !has_scale) return text0;
  S text;
  {
    S src = text0;
    text = code_re.Sub(src, [&](const M& m) { return m.str(src, 1) + "g_sasrtOneX ? 0u : (" + m.str(src, 3) + ");"; });
  }
  if (has_scale) {
    MainSpan(text, a, b);
    text = text.substr(0, size_t(a)) + Replace(text.substr(size_t(a), size_t(b - a)), SCALE_WORD, "(g_sasrtOneX ? 1.0 : " + SCALE_WORD + ")") + text.substr(size_t(b));
  }
  S onex = "const bool g_sasrtOneX = (g_sasrtPlainFetch >> 31u) != 0u;\n";
  static const R gp(R"re(\bgl_Position\b)re");
  bool vertex = gp.Search(text, 0, tmp);
  if (vertex) onex = "const bool g_sasrtOneX = ((g_sasrtPlainFetch >> 31u) != 0u) && g_vivaRound;\n";
  static const S anchor = "const uint g_sasrtPlainFetch = SPIRV_CROSS_CONSTANT_ID_926;\n";
  static const S pf_decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_926\n#define SPIRV_CROSS_CONSTANT_ID_926 0u\n#endif\nconst uint g_sasrtPlainFetch = SPIRV_CROSS_CONSTANT_ID_926;\n";
  if (Has(text, anchor)) text = Replace(text, anchor, anchor + onex, 1);
  else text = InsertGlobals(text, pf_decl + onex);
  return vertex ? WithVivaRound(text) : text;
}

namespace {

int ParenEnd(const S& t, int i) {
  int depth = 0;
  for (int k = i; k < int(t.size()); ++k) {
    char c = t[size_t(k)];
    if (c == '(') ++depth;
    else if (c == ')') {
      --depth;
      if (depth == 0) return k + 1;
    }
  }
  return -1;
}

VS TopArgs(const S& t) {
  VS parts;
  int depth = 0;
  size_t start = 0;
  for (size_t k = 0; k < t.size(); ++k) {
    char c = t[k];
    if (c == '(') ++depth;
    else if (c == ')') --depth;
    else if (c == ',' && depth == 0) {
      parts.push_back(Strip(t.substr(start, k - start)));
      start = k + 1;
    }
  }
  parts.push_back(Strip(t.substr(start)));
  return parts;
}

S StripParens(const S& t0) {
  S t = Strip(t0);
  while (!t.empty() && t[0] == '(' && ParenEnd(t, 0) == int(t.size())) t = Strip(t.substr(1, t.size() - 2));
  return t;
}

// returns false for None
bool ScaleChainAtZero(const S& t0, const S& var, S& out) {
  S t = StripParens(t0);
  static const R cmp(R"re(\((_\d+) == (\d+)u\))re");
  while (StartsWith(t, "dk_sel(")) {
    if (ParenEnd(t, 6) != int(t.size())) return false;
    VS args = TopArgs(Sl(t, 7, long(t.size()) - 1));
    if (args.size() != 3) return false;
    M m;
    if (!cmp.FullMatch(args[0], m) || m.str(args[0], 1) != var || std::stoi(m.str(args[0], 2)) == 0) return false;
    t = StripParens(args[2]);
  }
  out = t;
  return true;
}

}  // namespace

S pass_onexsize(const S& text, const S&) {
  static const S HEAD = "vec2(uvec2(roundEven(vec2(uvec2(";
  if (!Has(text, "g_sasrtOneX") || !Has(text, HEAD)) return text;
  S out;
  int i = 0, done = 0;
  for (;;) {
    int j = Find(text, HEAD, size_t(i));
    if (j < 0) {
      out += SlFrom(text, i);
      break;
    }
    int end = ParenEnd(text, j + 4);
    int inner = j + int(S("vec2(uvec2(roundEven(").size());
    int size_end = ParenEnd(text, inner + 4);
    bool ok = end > 0 && size_end > 0;
    S size, rest, chain;
    int div_open = 0, div_end = 0;
    if (ok) {
      size = Sl(text, inner, size_end);
      rest = Sl(text, size_end, end);
      ok = StartsWith(rest, " / vec2(") && EndsWith(rest, ")))");
    }
    if (ok) {
      div_open = size_end + int(S(" / vec2").size());
      div_end = ParenEnd(text, div_open);
      ok = div_end == end - 3;
    }
    if (ok) {
      chain = Sl(text, div_open + 1, div_end - 1);
      static const R mv(R"re(\((_\d+) == \d+u\))re");
      M m;
      ok = mv.Search(chain, 0, m);
      if (ok) {
        S at0;
        ok = ScaleChainAtZero(chain, m.str(chain, 1), at0) && at0 == "1.0";
        if (ok) {
          R dre("\\buint " + pyre::Esc(m.str(chain, 1)) + " = g_sasrtOneX \\? 0u : ");
          M t2;
          ok = dre.Search(text, 0, t2);
        }
      }
    }
    if (!ok) {
      out += Sl(text, i, j + long(HEAD.size()));
      i = j + int(HEAD.size());
      continue;
    }
    out += Sl(text, i, j) + "((g_sasrtOneX && g_vivaRound) ? " + size + " : " + Sl(text, j, end) + ")";
    i = end;
    ++done;
  }
  return done ? WithVivaRound(out) : text;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: noearly

namespace {
const std::set<S>& NoearlyKeep() {
  static const std::set<S> s = {"540A0DF66A97D8E0", "04A47417EF86397F"};
  return s;
}
const R& EarlyIfRe() {
  static const R re(R"re(\n([ \t]*)if \(DK_ALPHA_FUNC != 7u\)\n[ \t]*\{)re");
  return re;
}
}  // namespace

S pass_noearly(const S& text, const S& name) {
  static const S DECL = "#ifndef SPIRV_CROSS_CONSTANT_ID_976\n#define SPIRV_CROSS_CONSTANT_ID_976 1u\n#endif\nconst bool g_vivaEarly = SPIRV_CROSS_CONSTANT_ID_976 != 0u;\n";
  if (Has(text, "SPIRV_CROSS_CONSTANT_ID_976")) return text;
  if (!name.empty() && NoearlyKeep().count(Replace(Replace(Upper(name), "PS_", ""), ".GLSL", ""))) return text;
  auto found = EarlyIfRe().FindAll(text);
  if (found.size() != 1) return text;
  const M& m = found[0];
  int open_i = Find(text, "{", size_t(m.end() - 1));
  int close_i = Matching(text, open_i, '{', '}');
  if (close_i < 0) return text;
  S block = Sl(text, open_i, close_i + 1);
  static const R decl_re(R"re(\b(?:float|int|uint|bool|[iub]?vec[234]|mat[234])\s+(_\d+)\b)re");
  static const R as_re(R"re((?<![\w.])(_\d+)(?:\.[xyzw]+)?\s*(?:[-+*/%&|^]|<<|>>)?=(?!=))re");
  std::set<S> declared;
  for (auto& d : decl_re.FindAll(block)) declared.insert(d.str(block, 1));
  for (auto& d : as_re.FindAll(block)) if (!declared.count(d.str(block, 1))) return text;
  int cond_at = Find(text, "if (DK_ALPHA_FUNC != 7u)", size_t(m.start()));
  S out = Sl(text, 0, cond_at) + "if (DK_ALPHA_FUNC != 7u && g_vivaEarly)" + SlFrom(text, cond_at + long(S("if (DK_ALPHA_FUNC != 7u)").size()));
  return InsertGlobals(out, DECL);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: earlykill

namespace {

std::vector<VS> EkUnits(const S& body) {
  VS lines = Split(body, '\n');
  std::vector<VS> units;
  VS cur;
  int depth = 0;
  size_t i = 0;
  static const R ctl(R"re(^(if|for|while|do|switch)\b)re");
  static const R elsere(R"re(^else\b)re");
  while (i < lines.size()) {
    const S& line = lines[i];
    S s = Strip(line);
    cur.push_back(line);
    for (char c : line) { if (c == '{') ++depth; else if (c == '}') --depth; }
    ++i;
    if (depth > 0) continue;
    M tmp;
    if (s.empty() || StartsWith(s, "//") || StartsWith(s, "SPIRV_CROSS_") || StartsWith(s, "#")) {
      if (StartsWith(s, "#")) {
        units.push_back(cur);
        cur.clear();
      }
      continue;
    }
    if (EndsWith(s, "{") || ctl.MatchAt(s, 0, tmp) || s == "else") {
      if (EndsWith(s, ";")) {
        units.push_back(cur);
        cur.clear();
      }
      continue;
    }
    if (s == "}" || StartsWith(s, "} ")) {
      size_t j = i;
      while (j < lines.size() && Strip(lines[j]).empty()) ++j;
      if (j < lines.size() && elsere.MatchAt(Strip(lines[j]), 0, tmp)) continue;
      units.push_back(cur);
      cur.clear();
      continue;
    }
    if (EndsWith(s, ";")) {
      units.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty()) units.push_back(cur);
  return units;
}

}  // namespace

S pass_earlykill(const S& text, const S&) {
  static const S DECL = "#ifndef SPIRV_CROSS_CONSTANT_ID_977\n#define SPIRV_CROSS_CONSTANT_ID_977 0u\n#endif\nconst bool g_vivaKill = SPIRV_CROSS_CONSTANT_ID_977 != 0u;\n";
  static const R test_re(R"re(\n    float (_\d+) = uintBitsToFloat\(g_UboShared\.v\[34u\]\.z\);\n    if \((!\(\(g_banjoAlphaFunc != 0u\) \? .*? : dk_alpha_pass\(g_UboShared\.v\[34u\]\.w, (_\d+(?:\.[xyzw])?), \1\)\))\)\n    \{\n        discard;\n    \}\n)re");
  static const R name_re(R"re((?<![\w.])(_\d+)\b)re");
  static const R write_re(R"re((?<![\w.])(_\d+)(?:\.[xyzw]+|\[[^\]]*\])?\s*(?:[-+*/%&|^]|<<|>>)?=(?!=))re");
  static const R decl_re(R"re(\b(?:float|int|uint|bool|[iub]?vec[234]|mat[234])\s+(_\d+)\b)re");
  static const R incr_re(R"re((?:\+\+|--)\s*(_\d+)|(_\d+)\s*(?:\+\+|--))re");
  static const R barrier_re(R"re(\b(texture\w*|texelFetch\w*|textureSize|dFd\w+|fwidth\w*|interpolateAt\w+|image\w+|atomic\w+|barrier|discard|return|out_var_\w+|gl_FragDepth|gl_SampleMask)\b)re");
  if (Has(text, "SPIRV_CROSS_CONSTANT_ID_977")) return text;
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  S body = text.substr(size_t(a), size_t(b - a));
  auto found = test_re.FindAll(body);
  if (found.size() != 1) return text;
  const M& m = found[0];
  S before = Sl(body, 0, m.start() + 1), test = Sl(body, m.start() + 1, m.end()), after = SlFrom(body, m.end());
  S before_r = Rstrip(before, "\n");
  auto units = EkUnits(before_r);
  size_t total = 0;
  for (auto& u : units) total += u.size();
  if (total != Split(before_r, '\n').size()) return text;
  struct Info { std::set<S> w, r; bool barrier; };
  std::vector<Info> info;
  for (auto& u : units) {
    S ut = Join(u, "\n");
    Info in;
    for (auto& x : write_re.FindAll(ut)) in.w.insert(x.str(ut, 1));
    for (auto& x : decl_re.FindAll(ut)) in.w.insert(x.str(ut, 1));
    for (auto& x : incr_re.FindAll(ut)) in.w.insert(!x.str(ut, 1).empty() ? x.str(ut, 1) : x.str(ut, 2));
    for (auto& x : name_re.FindAll(ut)) in.r.insert(x.str(ut, 1));
    M tmp;
    in.barrier = barrier_re.Search(ut, 0, tmp) || StartsWith(Lstrip(ut), "#");
    info.push_back(std::move(in));
  }
  int n = int(units.size());
  std::set<S> need;
  S cond = m.str(body, 2);
  for (auto& x : name_re.FindAll(cond)) need.insert(x.str(cond, 1));
  std::vector<bool> stay(static_cast<size_t>(n), false);
  for (int k = 0; k < n; ++k) stay[size_t(k)] = info[size_t(k)].barrier;
  auto inter = [](const std::set<S>& x, const std::set<S>& y) { for (auto& e : x) if (y.count(e)) return true; return false; };
  bool changed = true;
  while (changed) {
    changed = false;
    for (int k = n - 1; k >= 0; --k) {
      if (stay[size_t(k)]) continue;
      const auto& w = info[size_t(k)].w;
      const auto& r = info[size_t(k)].r;
      if (inter(w, need)) {
        stay[size_t(k)] = true;
        changed = true;
        continue;
      }
      for (int j = k + 1; j < n; ++j) {
        if (stay[size_t(j)]) {
          const auto& wj = info[size_t(j)].w;
          const auto& rj = info[size_t(j)].r;
          if (inter(w, rj) || inter(wj, r) || inter(wj, w)) {
            stay[size_t(k)] = true;
            changed = true;
            break;
          }
        }
      }
    }
  }
  std::vector<int> moved;
  for (int k = 0; k < n; ++k) if (!stay[size_t(k)]) moved.push_back(k);
  if (moved.empty()) return text;
  VS test_lines = Split(Rstrip(test, "\n"), '\n');
  VS gated;
  for (size_t i = 1; i < test_lines.size(); ++i) gated.push_back(StartsWith(test_lines[i], "    ") ? "        " + test_lines[i].substr(4) : test_lines[i]);
  VS out;
  for (int k = 0; k < n; ++k) if (stay[size_t(k)]) for (auto& l : units[size_t(k)]) out.push_back(l);
  out.push_back(test_lines[0]);
  out.push_back("    if (g_vivaKill)");
  out.push_back("    {");
  for (auto& l : gated) out.push_back(l);
  out.push_back("    }");
  for (int k : moved) for (auto& l : units[size_t(k)]) out.push_back(l);
  out.push_back("    if (!g_vivaKill)");
  out.push_back("    {");
  for (auto& l : gated) out.push_back(l);
  out.push_back("    }");
  S nt = text.substr(0, size_t(a)) + Join(out, "\n") + "\n" + after + text.substr(size_t(b));
  return InsertGlobals(nt, DECL);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: facesign

S pass_facesign(const S& text, const S&) {
  static const S FLT_MAX_WORD = "uintBitsToFloat(g_UboShared.v[83u].w)";
  static const R tail(R"re(\.x, (_\d+), (_\d+)\) >= 0\.0)re");
  if (!Has(text, "gl_FrontFacing") || !Has(text, "clamp(1.0 / (") || Has(text, "SPIRV_CROSS_CONSTANT_ID_928")) return text;
  R hi_re("float (_\\d+) = " + pyre::Esc(FLT_MAX_WORD) + ";");
  std::set<S> hi_vars;
  for (auto& m : hi_re.FindAll(text)) hi_vars.insert(m.str(text, 1));
  static const R lo_re(R"re(float (_\d+) = -(_\d+);)re");
  std::map<S, S> lo_vars;
  for (auto& m : lo_re.FindAll(text)) if (hi_vars.count(m.str(text, 2))) lo_vars[m.str(text, 1)] = m.str(text, 2);
  S out;
  int i = 0;
  bool changed = false;
  static const S key = "clamp(1.0 / (";
  for (;;) {
    int j = Find(text, key, size_t(i));
    if (j < 0) break;
    int open_idx = j + int(S("clamp(1.0 / ").size());
    int close = Matching(text, open_idx, '(', ')');
    M m;
    bool has = close > 0 && tail.MatchAt(text, size_t(close + 1), m);
    S expr = close > 0 ? Sl(text, open_idx, close + 1) : S();
    bool ok = false;
    if (has && Has(expr, "gl_FrontFacing") && Has(expr, "gl_FragCoord")) {
      auto it = lo_vars.find(m.str(text, 1));
      ok = it != lo_vars.end() && it->second == m.str(text, 2);
    }
    if (ok) {
      S lo = m.str(text, 1), hi = m.str(text, 2);
      out += Sl(text, i, j);
      out += "((g_sasrtFaceSign != 0u) ? ((floatBitsToUint(" + expr + ".x) >> 31u) == 0u) : (clamp(1.0 / " + expr + ".x, " + lo + ", " + hi + ") >= 0.0))";
      i = m.end();
      changed = true;
    } else {
      out += Sl(text, i, j + 1);
      i = j + 1;
    }
  }
  if (!changed) return text;
  out += SlFrom(text, i);
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_928\n#define SPIRV_CROSS_CONSTANT_ID_928 1u\n#endif\nconst uint g_sasrtFaceSign = SPIRV_CROSS_CONSTANT_ID_928;\n";
  return InsertGlobals(out, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: gpr32

S pass_gpr32(const S& text, const S& name) {
  static const std::set<S> list = {"13AD4CE9221F7D2C", "14A0D4C740686E7D", "1754EFF0142AD810", "2B313C7E821425A6", "2EC5B75DBC2E1B21", "2F36770769087F99", "2F3D4D66D642CA0A",
                                   "3F74E3E6E0C5096B", "54A01C80D41DA2BA", "6787A2DD180A8478", "6A048411BD40F88A", "8AB5E47DE71F3C89", "AACAD91A37311B7B", "AD7534D022009447",
                                   "B3C10F3D80EF61E2", "B48A0712BAC5DEB1", "BA23CE1D64163606", "BBE9EABBD7449C2E", "C92BA80672FB9774", "D40EBF0336F89333", "DC0661792CF3EAD2",
                                   "DC9896FB73A32F2A", "EA4C367F67309DCC", "EBDCD4E45414E36C", "F6EBD96A65CC9293"};
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_910\n#define SPIRV_CROSS_CONSTANT_ID_910 0u\n#endif\nconst uint g_banjoGpr32 = SPIRV_CROSS_CONSTANT_ID_910;\n";
  if (name.empty() || !list.count(Upper(name)) || Has(text, "SPIRV_CROSS_CONSTANT_ID_910")) return text;
  return InsertBeforeMain(text, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: bonesel

S pass_bonesel(const S& text, const S&) {
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  S body = text.substr(size_t(a), size_t(b - a));
  int count = 0;
  static const R def_re(R"re(^([ \t]*)vec4 (_\d+) = mix\((.*)\);$)re", true);
  static const R id_re(R"re(_\d+)re");
  struct Def { S group3, load, c; };
  std::map<S, Def> defs;
  for (auto& m : def_re.FindAll(body)) {
    VS args = SplitArgs(m.str(body, 3));
    M t1, t2;
    if (args.size() == 3 && id_re.FullMatch(Strip(args[2]), t1) && id_re.FullMatch(Strip(args[0]), t2)) defs[m.str(body, 2)] = {m.str(body, 3), Strip(args[1]), Strip(args[2])};
  }
  std::vector<std::pair<S, Def>> renamed;
  static const R named_re(R"re(mix\((_\d+), \((_\d+) \* ([\w.]+)\) \+ \1, (_\d+)\))re");
  {
    S src = body;
    body = named_re.Sub(src, [&](const M& mm) {
      S acc = mm.str(src, 1), d = mm.str(src, 2), w = mm.str(src, 3), c = mm.str(src, 4);
      auto it = defs.find(d);
      if (it == defs.end() || it->second.c != c) return mm.str(src, 0);
      bool have = false;
      for (auto& r : renamed) if (r.first == d) have = true;
      if (!have) renamed.push_back({d, it->second});
      ++count;
      return "mix(" + acc + ", (" + d + "_bl * " + w + ") + " + acc + ", " + c + ")";
    });
  }
  for (auto& r : renamed) {
    const S& d = r.first;
    R line_re("^([ \\t]*)vec4 " + d + " = mix\\(", true);
    M line;
    if (!line_re.Search(body, 0, line)) return text;
    body = Sl(body, 0, line.start()) + line.str(body, 1) + "vec4 " + d + "_bl = " + r.second.load + ";\n" + SlFrom(body, line.start());
    body = Replace(body, "vec4 " + d + " = mix(" + r.second.group3 + ");", "vec4 " + d + " = mix(" + Strip(SplitArgs(r.second.group3)[0]) + ", " + d + "_bl, " + r.second.c + ");", 1);
  }
  static const R inl(R"re(mix\((_\d+), \(mix\()re");
  S out;
  long pos = 0;
  for (auto& mm : inl.FindAll(body)) {
    if (mm.start() < pos) continue;
    S acc = mm.str(body, 1);
    int inner_open = mm.end() - 1;
    int inner_close = Matching(body, inner_open, '(', ')');
    if (inner_close < 0) continue;
    VS iargs = SplitArgs(Sl(body, inner_open + 1, inner_close));
    if (iargs.size() != 3) continue;
    S c = Strip(iargs[2]);
    R tail_re(R"re( \* ([\w.]+)\) \+ )re" + pyre::Esc(acc) + ", " + pyre::Esc(c) + "\\)");
    M tail;
    bool has_tail = tail_re.MatchAt(body, size_t(inner_close + 1), tail);
    M t1;
    if (!id_re.FullMatch(c, t1) || !has_tail) continue;
    out += Sl(body, pos, mm.start());
    out += "mix(" + acc + ", (" + Strip(iargs[1]) + " * " + tail.str(body, 1) + ") + " + acc + ", " + c + ")";
    pos = inner_close + 1 + (tail.end() - (inner_close + 1));
    ++count;
  }
  if (pos) {
    out += SlFrom(body, pos);
    body = out;
  }
  if (!count) return text;
  return text.substr(0, size_t(a)) + body + text.substr(size_t(b));
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: deadcomp

S pass_deadcomp(const S& text, const S&) {
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  VS lines = Split(text.substr(size_t(a), size_t(b - a)), '\n');
  int count = 0;
  static const R ctor(R"re(^([ \t]*)vec([234]) (_\d+) = vec\2\((.*)\);$)re");
  for (size_t i = 0; i < lines.size(); ++i) {
    M m;
    if (!ctor.MatchAt(lines[i], 0, m)) continue;
    S ind = m.str(lines[i], 1);
    int n = std::stoi(m.str(lines[i], 2));
    S x = m.str(lines[i], 3);
    VS args = SplitArgs(m.str(lines[i], 4));
    if (int(args.size()) != n) continue;
    R name_re("(?<![\\w.])" + pyre::Esc(x) + "\\b");
    R w_re("^[ \\t]*" + pyre::Esc(x) + "\\.([xyzw]) = (.*);$");
    std::set<int> dead;
    for (size_t j = i + 1; j < lines.size(); ++j) {
      const S& lj = lines[j];
      if (Strip(lj).empty()) continue;
      if (!StartsWith(lj, ind) || (lj.size() > ind.size() && (lj[ind.size()] == ' ' || lj[ind.size()] == '\t')) || Strip(lj) == "{" || Strip(lj) == "}") break;
      M w, t;
      if (w_re.MatchAt(lj, 0, w) && !name_re.Search(w.str(lj, 2), 0, t)) {
        int c = int(S("xyzw").find(w.str(lj, 1)[0]));
        if (c < n) dead.insert(c);
        continue;
      }
      if (name_re.Search(lj, 0, t)) break;
    }
    std::set<int> keep;
    for (int c : dead) if (Strip(args[size_t(c)]) != "0.0") keep.insert(c);
    dead = keep;
    if (dead.empty()) continue;
    for (int c : dead) args[size_t(c)] = c ? " 0.0" : "0.0";
    lines[i] = ind + "vec" + std::to_string(n) + " " + x + " = vec" + std::to_string(n) + "(" + Join(args, ",") + ");";
    count += int(dead.size());
  }
  if (!count) return text;
  return text.substr(0, size_t(a)) + Join(lines, "\n") + text.substr(size_t(b));
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: samplerk

S pass_samplerk(const S& text0, const S&) {
  static const R def(R"re(^\s*uint (_\d+) = (g_UboShared\.v\[(2[4-9]|3[01])u\]\.[xyzw]) \+ (\d+)u;$)re", true);
  M tmp;
  if (!def.Search(text0, 0, tmp)) return text0;
  S text = text0;
  for (auto& m : def.FindAll(text0)) {
    S name = m.str(text0, 1), word = m.str(text0, 2);
    int k = std::stoi(m.str(text0, 4));
    if (!(0 < k && k < (1 << 13))) continue;
    for (auto& sm : {std::make_pair(S("16u"), S("15u")), std::make_pair(S("13u"), S("7u"))}) {
      const S& shift = sm.first;
      const S& mask = sm.second;
      {
        R re("^([ \\t]*)(uint _\\d+ = )\\(" + pyre::Esc(name) + " >> " + shift + "\\) & " + mask + ";$", true);
        S src = text;
        text = re.Sub(src, [&](const M& mm) { return mm.str(src, 1) + SK_MARK + "\n" + mm.str(src, 1) + mm.str(src, 2) + "(" + word + " >> " + shift + ") & " + mask + ";"; });
      }
      {
        R re("^([ \\t]*)(uint _\\d+ = )" + pyre::Esc(name) + " >> " + shift + ";$", true);
        S src = text;
        text = re.Sub(src, [&](const M& mm) { return mm.str(src, 1) + SK_MARK + "\n" + mm.str(src, 1) + mm.str(src, 2) + word + " >> " + shift + ";"; });
      }
    }
  }
  return text;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: twinsel

S pass_twinsel(const S& text, const S& name) {
  static const std::map<S, std::vector<int>> twin = {{"9ED9E1A8E6A44361", {222}}, {"3277104CE11D8635", {222}}};
  if (name.empty()) return text;
  auto it = twin.find(Upper(name));
  if (it == twin.end() || Has(text, "dk_twin_lower")) return text;
  const std::vector<int>& regs = it->second;
  static const R ubo_idx(R"re(g_UboPixel\.v\[(?!\d+u\]))re");
  M tmp;
  if (ubo_idx.Search(text, 0, tmp) || Has(text, "gl_FragCoord")) return text;
  static const R hdr_re(R"re(^// banjo-dk ([^\n]*)$)re", true);
  M header;
  if (!hdr_re.Search(text, 0, header) || Has(header.str(text, 0), " twin=")) return text;
  int start, end;
  if (!MainSpan(text, start, end)) return text;
  for (int r : regs) {
    S token = "g_UboPixel.v[" + std::to_string(r) + "u]";
    if (Has(text.substr(0, size_t(start)), token) || Has(text.substr(size_t(end)), token)) return text;
  }
  S body = text.substr(size_t(start), size_t(end - start));
  S decl = "\n    float dk_twin_split = uintBitsToFloat(g_UboShared.v[94u].z);\n    bool dk_twin_lower = (dk_twin_split != 0.0) && (gl_FragCoord.y >= dk_twin_split);";
  for (size_t k = 0; k < regs.size(); ++k) {
    S token = "g_UboPixel.v[" + std::to_string(regs[k]) + "u]";
    if (!Has(body, token)) continue;
    body = Replace(body, token, "dk_twin_c" + std::to_string(k));
    decl += "\n    vec4 dk_twin_c" + std::to_string(k) + " = dk_twin_lower ? uintBitsToFloat(g_UboShared.v[" + std::to_string(95 + int(k)) + "u]) : " + token + ";";
  }
  if (!Has(body, "dk_twin_c")) return text;
  if (Has(body, "g_UboShared.v[33u]")) {
    body = Replace(body, "g_UboShared.v[33u]", "dk_twin_b");
    decl += "\n    uvec4 dk_twin_b = dk_twin_lower ? g_UboShared.v[96u] : g_UboShared.v[33u];";
  }
  VS used;
  for (size_t k = 0; k < regs.size(); ++k) if (Has(body, "dk_twin_c" + std::to_string(k))) used.push_back(std::to_string(regs[k]));
  S nt = text.substr(0, size_t(start)) + decl + body + text.substr(size_t(end));
  S line = header.str(text, 0);
  static const R ubo_re(R"re(ubo=(0x[0-9a-fA-F]+))re");
  M ubo;
  S new_line = line;
  if (ubo_re.Search(line, 0, ubo)) new_line = Replace(new_line, ubo.str(line, 0), "ubo=0x" + Hex(std::stoull(ubo.str(line, 1), nullptr, 16) | 0x4), 1);
  new_line += " twin=" + Join(used, ",");
  return Replace(nt, line, new_line, 1);
}

}  // namespace go
}  // namespace ps
