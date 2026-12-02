// portsetup - GLSL optimiser port, part C: guardsel (with its analysis), lightbranch, nullps, aw4, skinonce and the pass
// table. Port of lp3-nx tools\deko3d_glsl_opt.py (same order of operations).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <cstdio>
#include <cstring>
#include <optional>

#include "glsl_opt.h"
#include "glsl_opt_int.h"

namespace ps {
namespace go {

namespace {

using G = std::pair<S, bool>;
using GSet = std::set<G>;

const char* kGsTypes = "(?:[biu]?vec[234]|float|int|uint|bool)";

const R& GsVar() { static const R re(R"re((?<![\w.])(_\d+)\b)re"); return re; }
const R& GsAssign() { static const R re(R"re(^([ \t]*)(?:(?:[biu]?vec[234]|float|int|uint|bool) )?(_\d+)((?:\.[xyzw]+)?) = (.*);$)re"); return re; }
const R& GsDecl() { static const R re(R"re(^\s*(?:[biu]?vec[234]|float|int|uint|bool) _\d+;$)re"); return re; }

struct Sel {
  S cond;
  std::pair<int, int> ts, fs, call;
};

std::vector<Sel> GsSelects(const S& expr, const std::set<S>& booleans) {
  static const R re(R"re((?<![\w.])(dk_sel|mix)\()re");
  static const R bv(R"re(bvec[234]\((_\d+|true|false)\))re");
  std::vector<Sel> out;
  for (auto& m : re.FindAll(expr)) {
    int op = m.end() - 1;
    int cl = Matching(expr, op, '(', ')');
    if (cl < 0) continue;
    VS args = SplitArgs(Sl(expr, op + 1, cl));
    if (args.size() != 3) continue;
    std::pair<int, int> spans[3];
    int pos = op + 1;
    for (int k = 0; k < 3; ++k) {
      spans[k] = {pos, pos + int(args[size_t(k)].size())};
      pos += int(args[size_t(k)].size()) + 1;
    }
    std::pair<int, int> call = {m.start(), cl + 1};
    if (m.str(expr, 1) == "dk_sel") {
      out.push_back({args[0], spans[1], spans[2], call});
      continue;
    }
    S sel = Strip(args[2]);
    M mm;
    if (bv.FullMatch(sel, mm) && (booleans.count(mm.str(sel, 1)) || mm.str(sel, 1) == "true" || mm.str(sel, 1) == "false")) out.push_back({mm.str(sel, 1), spans[1], spans[0], call});
    else if (booleans.count(sel)) out.push_back({sel, spans[1], spans[0], call});
  }
  return out;
}

struct GsAn {
  int a = 0, b = 0;
  VS lines;
  std::set<S> booleans;
  std::map<S, std::vector<int>> assigns;
  std::map<S, S> alias;
  struct Parsed { bool has = false; S target; int start = 0; };
  std::vector<Parsed> parsed;
  std::vector<GSet> block_guards;
  std::map<G, GSet> imp;
  std::map<GSet, GSet> closure_cache;
  std::map<S, std::optional<GSet>> guard;
  std::map<S, bool> single_cache;

  S Norm(const S& c0) const {
    S c = Unparen(c0);
    while (alias.count(c)) c = alias.at(c);
    return c;
  }
  int BlockClose(int k) const {
    int d = 0;
    for (int e = k; e < int(lines.size()); ++e) {
      S s2 = Strip(lines[size_t(e)]);
      if (s2 == "{") ++d;
      else if (s2 == "}") {
        --d;
        if (d == 0) return e;
      }
    }
    return -1;
  }
  bool BlockOf(int i, int& open, int& close) const {
    int depth = 0;
    for (int k = i - 1; k >= 0; --k) {
      S s2 = Strip(lines[size_t(k)]);
      if (s2 == "}") ++depth;
      else if (s2 == "{") {
        if (depth == 0) {
          open = k;
          close = BlockClose(k);
          return true;
        }
        --depth;
      }
    }
    return false;
  }
  bool Exclusive(int i, int j) const {
    int o, c;
    if (!BlockOf(i, o, c) || o < 1 || !StartsWith(Strip(lines[size_t(o - 1)]), "if (")) return false;
    int k = c + 1;
    if (k + 1 >= int(lines.size()) || Strip(lines[size_t(k)]) != "else" || Strip(lines[size_t(k + 1)]) != "{") return false;
    return k + 1 < j && j < BlockClose(k + 1);
  }
  bool Single(const S& c) {
    static const R id(R"re(_\d+)re");
    M m;
    if (!id.FullMatch(c, m)) return false;
    auto it = single_cache.find(c);
    if (it == single_cache.end()) {
      auto as = assigns.find(c);
      size_t n = as == assigns.end() ? 0 : as->second.size();
      bool v = n == 1 || (n == 2 && Exclusive(as->second[0], as->second[1]));
      it = single_cache.emplace(c, v).first;
    }
    return it->second;
  }
  void AddImp(const G& k, const G& g) { imp[k].insert(g); }
  GSet ClosureNow(const GSet& gs) const {
    GSet out = gs;
    std::vector<G> todo(gs.begin(), gs.end());
    while (!todo.empty()) {
      G g = todo.back();
      todo.pop_back();
      auto it = imp.find(g);
      if (it == imp.end()) continue;
      for (auto& h : it->second) if (!out.count(h)) { out.insert(h); todo.push_back(h); }
    }
    return out;
  }
  const GSet& Closure(const GSet& gs) {
    auto it = closure_cache.find(gs);
    if (it != closure_cache.end()) return it->second;
    return closure_cache.emplace(gs, ClosureNow(gs)).first->second;
  }
};

VS SplitStr(const S& s, const S& sep) {
  VS out;
  size_t st = 0;
  for (;;) {
    size_t k = s.find(sep, st);
    if (k == S::npos) { out.push_back(s.substr(st)); break; }
    out.push_back(s.substr(st, k - st));
    st = k + sep.size();
  }
  return out;
}

bool IsId(const S& s) { static const R id(R"re(_\d+)re"); M m; return id.FullMatch(s, m); }

bool GsAnalyse(const S& text, GsAn& A) {
  if (!MainSpan(text, A.a, A.b)) return false;
  S body = text.substr(size_t(A.a), size_t(A.b - A.a));
  {
    static const R loop(R"re(\b(for|while|do)\b)re");
    M t;
    if (loop.Search(body, 0, t)) return false;
  }
  A.lines = Split(body, '\n');
  VS& lines = A.lines;
  {
    static const R br(R"re(\b(?:bool|bvec[234]) (_\d+)\b)re");
    for (auto& m : br.FindAll(text)) A.booleans.insert(m.str(text, 1));
  }
  for (size_t i = 0; i < lines.size(); ++i) {
    M m;
    if (GsAssign().MatchAt(lines[i], 0, m)) A.assigns[m.str(lines[i], 2)].push_back(int(i));
  }
  for (auto& kv : A.assigns) {
    if (kv.second.size() != 1) continue;
    const S& v = kv.first;
    const S& ln = lines[size_t(kv.second[0])];
    R r1("^\\s*bvec[234] " + v + R"re( = bvec[234]\((_\d+|true|false)\);$)re");
    R r2("^\\s*bool " + v + R"re( = (_\d+)(?: && \1)?;$)re");
    M m;
    if (r1.MatchAt(ln, 0, m) || r2.MatchAt(ln, 0, m)) A.alias[v] = m.str(ln, 1);
  }
  // as_float
  std::map<S, std::pair<S, bool>> as_float;
  for (auto& kv : A.assigns) {
    if (kv.second.size() != 1) continue;
    R r("^\\s*float " + kv.first + R"re( = float\((!?)\(?(_\d+)\)?\);$)re");
    M m;
    const S& ln = lines[size_t(kv.second[0])];
    if (r.MatchAt(ln, 0, m)) as_float[kv.first] = {m.str(ln, 2), m.str(ln, 1).empty()};
  }
  auto if_guard = [&](const S& cond_line, G& out) -> bool {
    static const R r1(R"re(\s*if \((!?)\(?(_\d+)\)?\))re");
    static const R r2(R"re(\s*if \((_\d+) == ([01])\.0\))re");
    M m;
    if (r1.FullMatch(cond_line, m)) {
      S c = A.Norm(m.str(cond_line, 2));
      if (!A.Single(c)) return false;
      out = {c, m.str(cond_line, 1).empty()};
      return true;
    }
    if (r2.FullMatch(cond_line, m) && as_float.count(m.str(cond_line, 1))) {
      auto af = as_float[m.str(cond_line, 1)];
      S c = A.Norm(af.first);
      if (!A.Single(c)) return false;
      out = {c, af.second == (m.str(cond_line, 2) == "1")};
      return true;
    }
    return false;
  };
  // block guards
  {
    std::vector<std::optional<G>> stack;
    std::optional<G> last_closed;
    for (size_t i = 0; i < lines.size(); ++i) {
      S s = Strip(lines[i]);
      if (s == "{") {
        S prev = i ? Strip(lines[i - 1]) : S();
        if (StartsWith(prev, "if (")) {
          G g;
          if (if_guard(lines[i - 1], g)) stack.push_back(g);
          else stack.push_back(std::nullopt);
        } else if (prev == "else" && last_closed) {
          stack.push_back(G{last_closed->first, !last_closed->second});
        } else {
          stack.push_back(std::nullopt);
        }
        last_closed.reset();
      } else if (s == "}") {
        if (!stack.empty()) { last_closed = stack.back(); stack.pop_back(); }
        else last_closed.reset();
      } else if (s != "else") {
        last_closed.reset();
      }
      GSet gs;
      for (auto& e : stack) if (e) gs.insert(*e);
      A.block_guards.push_back(gs);
    }
  }
  // implications
  struct Arm { bool has; S e; int i; };
  std::map<S, std::vector<Arm>> two_arm;
  for (auto& kv : A.assigns) {
    const S& v = kv.first;
    const auto& idx = kv.second;
    if (!A.Single(v)) continue;
    if (idx.size() == 1) {
      R rb("^\\s*bool " + v + R"re( = (.+);$)re");
      M m;
      if (!rb.MatchAt(lines[size_t(idx[0])], 0, m)) continue;
      S e = Unparen(m.str(lines[size_t(idx[0])], 1));
      if (Has(e, " && ") && !Has(e, " || ")) {
        VS parts;
        for (auto& x : SplitStr(e, " && ")) parts.push_back(Unparen(x));
        bool all = true;
        for (auto& x : parts) if (!IsId(x)) all = false;
        if (all) {
          for (auto& x0 : parts) {
            S x = A.Norm(x0);
            if (A.Single(x)) A.AddImp({v, true}, {x, true});
          }
          continue;
        }
      }
      if (Has(e, " || ") && !Has(e, " && ")) {
        VS parts;
        for (auto& x : SplitStr(e, " || ")) parts.push_back(Unparen(x));
        bool all = true;
        for (auto& x : parts) if (!IsId(x)) all = false;
        if (all) {
          for (auto& x0 : parts) {
            S x = A.Norm(x0);
            if (A.Single(x)) A.AddImp({v, false}, {x, false});
          }
          continue;
        }
      }
      static const R neg(R"re(!\(?(_\d+)\)?)re");
      M m2;
      if (neg.FullMatch(e, m2) && A.Single(A.Norm(m2.str(e, 1)))) {
        S x = A.Norm(m2.str(e, 1));
        A.AddImp({v, true}, {x, false});
        A.AddImp({v, false}, {x, true});
      }
    } else {
      std::vector<Arm> arms;
      bool all = true;
      for (int i : idx) {
        R ra("^\\s*" + v + R"re( = (.+);$)re");
        M m;
        if (ra.MatchAt(lines[size_t(i)], 0, m)) arms.push_back({true, Unparen(m.str(lines[size_t(i)], 1)), i});
        else { arms.push_back({false, S(), i}); all = false; }
      }
      if (all) two_arm[v] = arms;
    }
  }
  bool grown = true;
  while (grown) {
    grown = false;
    for (auto& kv : two_arm) {
      const S& v = kv.first;
      for (int polI = 1; polI >= 0; --polI) {
        bool pol = polI == 1;
        std::vector<std::pair<bool, GSet>> sets;  // (every, set)
        for (auto& arm : kv.second) {
          if (arm.e == (pol ? "false" : "true")) {
            sets.push_back({true, GSet()});
            continue;
          }
          GSet s;
          if (IsId(arm.e) && A.Single(A.Norm(arm.e))) {
            GSet seed = {G{A.Norm(arm.e), pol}};
            GSet c = A.ClosureNow(seed);
            s.insert(c.begin(), c.end());
          }
          int o, c;
          if (A.BlockOf(arm.i, o, c) && o >= 1) {
            GSet diff;
            const GSet& g1 = A.block_guards[size_t(o)];
            const GSet& g0 = A.block_guards[size_t(o - 1)];
            for (auto& g : g1) if (!g0.count(g)) diff.insert(g);
            GSet cc = A.ClosureNow(diff);
            s.insert(cc.begin(), cc.end());
          }
          sets.push_back({false, s});
        }
        GSet common;
        bool first = true;
        for (auto& sp : sets) {
          if (sp.first) continue;
          if (first) { common = sp.second; first = false; }
          else {
            GSet nc;
            for (auto& g : common) if (sp.second.count(g)) nc.insert(g);
            common = nc;
          }
        }
        if (first) common.clear();  // no real sets
        for (auto& g : common) {
          auto it = A.imp.find({v, pol});
          if (it == A.imp.end() || !it->second.count(g)) {
            A.AddImp({v, pol}, g);
            grown = true;
          }
        }
      }
    }
  }
  // uses
  std::map<S, std::vector<std::pair<GSet, std::optional<S>>>> uses;
  for (size_t i = 0; i < lines.size(); ++i) {
    const S& ln = lines[i];
    M tmp;
    if (GsDecl().MatchAt(ln, 0, tmp)) {
      A.parsed.push_back({});
      continue;
    }
    M m;
    bool is_assign = GsAssign().MatchAt(ln, 0, m);
    S target;
    int start = 0;
    if (is_assign) {
      target = m.str(ln, 2);
      start = int(ln.size()) - int(m.str(ln, 4).size()) - 1;
    }
    S expr = is_assign ? Sl(ln, start, long(ln.size()) - 1) : ln;
    auto sels = GsSelects(expr, A.booleans);
    A.parsed.push_back(is_assign ? GsAn::Parsed{true, target, start} : GsAn::Parsed{});
    for (auto& vm : GsVar().FindAll(expr)) {
      int p = vm.start();
      GSet g = A.block_guards[i];
      bool dead = false;
      for (auto& s : sels) {
        S c = A.Norm(s.cond);
        if (c == "true" || c == "false") {
          const auto& sp = c == "true" ? s.fs : s.ts;
          dead = dead || (sp.first <= p && p < sp.second);
          continue;
        }
        if (!A.Single(c)) continue;
        if (s.ts.first <= p && p < s.ts.second) g.insert({c, true});
        else if (s.fs.first <= p && p < s.fs.second) g.insert({c, false});
      }
      if (!dead) uses[vm.str(expr, 1)].push_back({g, is_assign ? std::optional<S>(target) : std::nullopt});
    }
  }
  for (auto& kv : A.assigns) A.guard[kv.first] = std::nullopt;
  bool changed = true;
  while (changed) {
    changed = false;
    for (auto& kv : A.assigns) {
      const S& v = kv.first;
      std::optional<GSet> acc;
      auto ut = uses.find(v);
      if (ut != uses.end()) {
        for (auto& us : ut->second) {
          std::optional<GSet> s;
          if (us.second && A.assigns.count(*us.second)) {
            auto& tg = A.guard[*us.second];
            if (!tg) s = std::nullopt;
            else {
              GSet u = us.first;
              u.insert(tg->begin(), tg->end());
              s = A.Closure(u);
            }
          } else {
            s = A.Closure(us.first);
          }
          if (!s) continue;
          bool contra = false;
          for (auto& g : *s) if (s->count({g.first, !g.second})) { contra = true; break; }
          if (contra) continue;
          if (!acc) acc = *s;
          else {
            GSet nc;
            for (auto& g : *acc) if (s->count(g)) nc.insert(g);
            acc = nc;
          }
        }
      }
      if (acc != A.guard[v]) {
        A.guard[v] = acc;
        changed = true;
      }
    }
  }
  return true;
}

}  // namespace

S pass_guardsel(const S& text, const S&) {
  GsAn an;
  if (!GsAnalyse(text, an)) return text;
  VS& lines = an.lines;
  int count = 0;
  for (size_t i = 0; i < an.parsed.size(); ++i) {
    if (!an.parsed[i].has) continue;
    const S& target = an.parsed[i].target;
    int start = an.parsed[i].start;
    auto it = an.guard.find(target);
    if (it == an.guard.end() || !it->second || it->second->empty()) continue;
    const GSet& g = *it->second;
    S expr = Sl(lines[i], start, long(lines[i].size()) - 1);
    for (;;) {
      bool did = false;
      for (auto& s : GsSelects(expr, an.booleans)) {
        S c = an.Norm(s.cond);
        S keep;
        if (g.count({c, true})) keep = Sl(expr, s.ts.first, s.ts.second);
        else if (g.count({c, false})) keep = Sl(expr, s.fs.first, s.fs.second);
        else continue;
        expr = Sl(expr, 0, s.call.first) + "(" + Strip(keep) + ")" + SlFrom(expr, s.call.second);
        ++count;
        did = true;
        break;
      }
      if (!did) break;
    }
    lines[i] = Sl(lines[i], 0, start) + expr + ";";
  }
  if (!count) return text;
  return text.substr(0, size_t(an.a)) + Join(lines, "\n") + text.substr(size_t(an.b));
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: lightbranch

S pass_lightbranch(const S& text, const S& name) {
  static const std::set<S> list = {"2F36770769087F99", "C92BA80672FB9774", "3A25F8AD05B34870", "0BBB240556B23871", "B3C10F3D80EF61E2", "D40EBF0336F89333", "2D82E54E1503E320",
                                   "49A95BF514F078D7", "1AB64870FE9A936B", "8CF67428987A2B97", "7E44F0457E751733", "DA69E5DB63C2D8AE", "0D5E65E9AC242DFD", "20CDBEA4D31295BF",
                                   "2FA0FFBB905BFC82", "C139857BC4CA265A", "C362EE367F976239", "4D24D0D6E9DCA61D", "21248A0A222A3F2C", "789F86C6FDE84D09", "EE3AD4AF556CB750",
                                   "B7C65A3F4CE44355", "35A731C81CD3743D", "6B0476050749ABE4"};
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_911\n#define SPIRV_CROSS_CONSTANT_ID_911 0u\n#endif\nconst uint g_banjoLightBranch = SPIRV_CROSS_CONSTANT_ID_911;\n";
  static const R forbidden(R"re(\b(texture\w*|texelFetch\w*|dFd\w+|fwidth\w*|discard|out_var_\w+|gl_FragDepth|return|imageStore|atomic\w*)\b)re");
  if (name.empty() || !list.count(Upper(name)) || Has(text, "SPIRV_CROSS_CONSTANT_ID_911")) return text;
  GsAn an;
  if (!GsAnalyse(text, an)) return text;
  VS& lines = an.lines;
  std::vector<int> ind_of;
  for (auto& ln : lines) ind_of.push_back(int(ln.size() - Lstrip(ln, " \t").size()));
  std::map<S, std::vector<int>> reads;
  for (size_t i = 0; i < lines.size(); ++i) {
    const S& ln = lines[i];
    M m;
    bool is_assign = GsAssign().MatchAt(ln, 0, m);
    S expr = is_assign ? Sl(ln, long(ln.size()) - long(m.str(ln, 4).size()) - 1, long(ln.size()) - 1) : ln;
    M tmp;
    if (GsDecl().MatchAt(ln, 0, tmp)) continue;
    for (auto& vm : GsVar().FindAll(expr)) reads[vm.str(expr, 1)].push_back(int(i));
  }
  struct Edit { int start, end; S c; std::vector<std::pair<S, S>> hoist; std::vector<std::pair<S, S>> elses; S ind; };
  std::vector<Edit> edits;
  int taken_until = -1;
  static const R boolre(R"re(^([ \t]*)bool (_\d+) = (.+);$)re");
  std::string types = kGsTypes;
  for (int i = 0; i < int(lines.size()); ++i) {
    M m;
    if (!boolre.MatchAt(lines[size_t(i)], 0, m) || i <= taken_until || !an.Single(m.str(lines[size_t(i)], 2))) continue;
    S ind = m.str(lines[size_t(i)], 1), c = m.str(lines[size_t(i)], 2);
    std::vector<int> ends;
    int j = i + 1;
    while (j < int(lines.size())) {
      S s = Strip(lines[size_t(j)]);
      if (s.empty()) { ++j; continue; }
      if (ind_of[size_t(j)] < int(ind.size()) || (s == "}" && ind_of[size_t(j)] == int(ind.size()))) break;
      if (ind_of[size_t(j)] > int(ind.size())) break;
      int k = j;
      if (StartsWith(s, "if (") || s == "else") {
        k = j + 1;
        while (k < int(lines.size())) {
          if (Strip(lines[size_t(k)]) == "{" && ind_of[size_t(k)] == int(ind.size())) {
            int d = 0;
            for (int e = k; e < int(lines.size()); ++e) {
              if (Strip(lines[size_t(e)]) == "{") ++d;
              else if (Strip(lines[size_t(e)]) == "}") {
                --d;
                if (d == 0) { k = e; break; }
              }
            }
            if (k + 1 < int(lines.size()) && Strip(lines[size_t(k + 1)]) == "else") { k += 2; continue; }
            break;
          }
          ++k;
        }
      }
      ends.push_back(k);
      j = k + 1;
    }
    bool have_best = false;
    Edit best;
    for (int e : ends) {
      bool bad = false;
      M tmp;
      for (int r = i + 1; r <= e; ++r) if (forbidden.Search(lines[size_t(r)], 0, tmp)) { bad = true; break; }
      if (bad) break;
      bool ok = true;
      std::vector<std::pair<S, std::optional<S>>> hoist_t;  // (type or none, var)
      std::vector<std::pair<S, S>> elses;
      std::vector<std::pair<S, int>> assigned;  // ordered
      auto find_assigned = [&](const S& v) { for (auto& a : assigned) if (a.first == v) return true; return false; };
      R dre("^\\s*(" + types + R"re() (_\d+);$)re");
      for (int r = i + 1; r <= e; ++r) {
        M mm, dm;
        if (GsAssign().MatchAt(lines[size_t(r)], 0, mm)) { if (!find_assigned(mm.str(lines[size_t(r)], 2))) assigned.push_back({mm.str(lines[size_t(r)], 2), r}); }
        else if (dre.MatchAt(lines[size_t(r)], 0, dm)) { if (!find_assigned(dm.str(lines[size_t(r)], 2))) assigned.push_back({dm.str(lines[size_t(r)], 2), r}); }
      }
      for (auto& av : assigned) {
        const S& v = av.first;
        int first = av.second;
        bool has_later = false;
        auto rd = reads.find(v);
        if (rd != reads.end()) for (int r : rd->second) if (r > e) has_later = true;
        if (!has_later) continue;
        auto gi = an.guard.find(v);
        if (gi != an.guard.end() && gi->second && an.Closure(*gi->second).count({c, true})) {
          R tmre("^\\s*(" + types + ") " + v + "\\b");
          M tm;
          hoist_t.push_back({tmre.MatchAt(lines[size_t(first)], 0, tm) ? tm.str(lines[size_t(first)], 1) : S(), v});
          if (!tmre.MatchAt(lines[size_t(first)], 0, tm)) hoist_t.back().first = "\x01NONE";
          continue;
        }
        std::vector<int> defs;
        for (int r = i + 1; r <= e; ++r) {
          M mm;
          if (GsAssign().MatchAt(lines[size_t(r)], 0, mm) && mm.str(lines[size_t(r)], 2) == v) defs.push_back(r);
        }
        R smre("^[ \\t]*(vec[234]|float) " + v + R"re( = mix\((.*)\);$)re");
        M sm;
        bool has_sm = defs.size() == 1 && ind_of[size_t(defs[0])] == int(ind.size()) && smre.MatchAt(lines[size_t(defs[0])], 0, sm);
        if (has_sm) {
          const S& sl = lines[size_t(defs[0])];
          VS args = SplitArgs(sm.str(sl, 2));
          S sel = args.size() == 3 ? Strip(args[2]) : S();
          static const R fmre(R"re(bvec[234]\((_\d+)\))re");
          M fm;
          bool hasfm = fmre.FullMatch(sel, fm);
          S f = an.Norm(hasfm ? fm.str(sel, 1) : sel);
          S prev = Strip(args[0]);
          M pm;
          if (IsId(prev) && find_assigned(prev)) {
            std::vector<int> pdefs;
            for (int r = i + 1; r <= e; ++r) {
              M mm;
              if (GsAssign().MatchAt(lines[size_t(r)], 0, mm) && mm.str(lines[size_t(r)], 2) == prev) pdefs.push_back(r);
            }
            M pd;
            if (pdefs.size() == 1 && GsAssign().MatchAt(lines[size_t(pdefs[0])], 0, pd) && pd.str(lines[size_t(pdefs[0])], 3).empty())
              prev = "(" + Strip(pd.str(lines[size_t(pdefs[0])], 4)) + ")";
          }
          bool pv_ok = true;
          for (auto& pv : GsVar().FindAll(prev)) if (find_assigned(pv.str(prev, 1))) pv_ok = false;
          if (IsId(f) && an.Single(f) && an.Closure(GSet{G{f, true}}).count({c, true}) && pv_ok) {
            hoist_t.push_back({sm.str(sl, 1), v});
            elses.push_back({v, prev});
            continue;
          }
        }
        ok = false;
        break;
      }
      if (!ok) continue;
      bool anynone = false;
      for (auto& h : hoist_t) if (h.first == "\x01NONE") anynone = true;
      if (anynone) continue;
      int n_stmt = 0;
      for (int r = i + 1; r <= e; ++r) { M mm; if (GsAssign().MatchAt(lines[size_t(r)], 0, mm)) ++n_stmt; }
      if (n_stmt >= 8) {
        best.start = i + 1;
        best.end = e;
        best.c = c;
        best.hoist.clear();
        for (auto& h : hoist_t) best.hoist.push_back({h.first, h.second.value_or("")});
        best.elses = elses;
        best.ind = ind;
        have_best = true;
      }
    }
    if (have_best) {
      edits.push_back(best);
      taken_until = best.end;
    }
  }
  if (edits.empty()) return text;
  VS out = lines;
  for (size_t ei = edits.size(); ei-- > 0;) {
    const Edit& ed = edits[ei];
    std::set<S> names;
    for (auto& h : ed.hoist) names.insert(h.second);
    VS body;
    R rr("^([ \\t]*)(" + types + R"re() (_\d+)( = .*;|;)$)re");
    for (int r = ed.start; r <= ed.end; ++r) {
      S ln = out[size_t(r)];
      M mm;
      if (rr.MatchAt(ln, 0, mm) && names.count(mm.str(ln, 3))) {
        if (mm.str(ln, 4) == ";") continue;
        ln = mm.str(ln, 1) + mm.str(ln, 3) + mm.str(ln, 4);
      }
      body.push_back(!Strip(ln).empty() ? "    " + ln : ln);
    }
    VS block;
    for (auto& h : ed.hoist) block.push_back(ed.ind + h.first + " " + h.second + ";");
    block.push_back(ed.ind + "if (g_banjoLightBranch == 0u || " + ed.c + ")");
    block.push_back(ed.ind + "{");
    for (auto& l : body) block.push_back(l);
    block.push_back(ed.ind + "}");
    if (!ed.elses.empty()) {
      block.push_back(ed.ind + "else");
      block.push_back(ed.ind + "{");
      for (auto& e : ed.elses) block.push_back(ed.ind + "    " + e.first + " = " + e.second + ";");
      block.push_back(ed.ind + "}");
    }
    out.erase(out.begin() + ed.start, out.begin() + ed.end + 1);
    out.insert(out.begin() + ed.start, block.begin(), block.end());
  }
  S nt = text.substr(0, size_t(an.a)) + Join(out, "\n") + text.substr(size_t(an.b));
  return InsertBeforeMain(nt, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: nullps

S pass_nullps(const S& text0, const S& name) {
  static const std::set<S> list = {"2F36770769087F99", "C92BA80672FB9774", "B3C10F3D80EF61E2", "D40EBF0336F89333"};
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_912\n#define SPIRV_CROSS_CONSTANT_ID_912 0u\n#endif\nconst uint g_banjoNullPs = SPIRV_CROSS_CONSTANT_ID_912;\n";
  if (name.empty() || !list.count(Upper(name)) || Has(text0, "SPIRV_CROSS_CONSTANT_ID_912") || !Has(text0, "discard")) return text0;
  static const S key = "\nvoid main()\n{\n";
  size_t k = text0.find(key);
  if (k == S::npos) return text0;
  size_t end = k + key.size();
  S text = text0.substr(0, end) + "    if (g_banjoNullPs != 0u)\n    {\n        discard;\n    }\n" + text0.substr(end);
  return InsertBeforeMain(text, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: aw4

S pass_aw4(const S& text0, const S&) {
  int a, b;
  if (!MainSpan(text0, a, b) || !Has(text0, "g_DkAddressWindow._m0[") || Has(text0, "g_DkAddressWindow4")) return text0;
  S body = text0.substr(size_t(a), size_t(b - a));
  VS lines = Split(body, '\n');
  struct Def { int line; S indent, expr; };
  std::vector<S> order;
  std::map<S, Def> defs;
  static const R defre(R"re(^([ \t]*)(?:uint|int) (_\d+) = (.+);$)re");
  for (size_t i = 0; i < lines.size(); ++i) {
    M m;
    if (defre.MatchAt(lines[i], 0, m)) {
      S n = m.str(lines[i], 2);
      if (!defs.count(n)) order.push_back(n);
      defs[n] = {int(i), m.str(lines[i], 1), m.str(lines[i], 3)};
    }
  }
  auto mult16_int = [&](const S& name) {
    auto it = defs.find(name);
    if (it == defs.end()) return false;
    static const R re(R"re(int\(floor\([^;]*\)\) \* (\d+))re");
    M m;
    return re.FullMatch(it->second.expr, m) && std::stoi(m.str(it->second.expr, 1)) % 4 == 0;
  };
  auto slot_base = [&](const S& name) {
    auto it = defs.find(name);
    static const R re(R"re(g_UboShared\.v\[\d+u\]\.[xyzw] & 4294967292u)re");
    M m;
    return it != defs.end() && re.FullMatch(it->second.expr, m);
  };
  auto clamp_bound = [&](const S& name) {
    auto it = defs.find(name);
    return it != defs.end() && it->second.expr == "max(g_UboShared.v[60u].w, 16u) - 16u";
  };
  static const R loadre(R"re(g_DkAddressWindow\._m0\[(_\d+)\])re");
  std::map<S, std::vector<int>> load_lines;
  for (size_t i = 0; i < lines.size(); ++i)
    for (auto& m : loadre.FindAll(lines[i])) load_lines[m.str(lines[i], 1)].push_back(int(i));
  static const R idx_re(R"re(\(g_UboShared\.v\[35u\]\.x \+ (?:min\(\((_\d+) \+ \(uint\((_\d+)(?: \+ (\d+))?\) \* 4u\)\), (_\d+)\)|\((_\d+) \+ \(uint\((_\d+)(?: \+ (\d+))?\) \* 4u\)\))\) >> 2u)re");
  std::map<int, VS> inserts;
  std::map<S, S> replace;
  int rows = 0;
  for (auto& w : order) {
    const Def& wd = defs[w];
    M m;
    if (!idx_re.FullMatch(wd.expr, m) || !load_lines.count(w)) continue;
    S base, i_var, k, bound;
    bool hasg1 = !m.str(wd.expr, 1).empty();
    if (hasg1) {
      base = m.str(wd.expr, 1); i_var = m.str(wd.expr, 2); k = m.str(wd.expr, 3); bound = m.str(wd.expr, 4);
      if (!clamp_bound(bound)) continue;
    } else {
      base = m.str(wd.expr, 5); i_var = m.str(wd.expr, 6); k = m.str(wd.expr, 7);
    }
    if (!slot_base(base) || !mult16_int(i_var) || (!k.empty() && std::stoi(k) % 4)) continue;
    std::map<int, std::pair<S, int>> sibs;
    for (auto& s : order) {
      const Def& sd = defs[s];
      R sre(pyre::Esc(w) + R"re( \+ ([123])u)re");
      M mm;
      if (sre.FullMatch(sd.expr, mm) && sd.indent == wd.indent && load_lines.count(s)) sibs[std::stoi(mm.str(sd.expr, 1))] = {s, sd.line};
    }
    if (sibs.size() != 3) continue;
    std::vector<std::pair<S, int>> group = {{w, wd.line}, sibs[1], sibs[2], sibs[3]};
    int last = 0, first_load = 1 << 30, end = 0;
    for (auto& g : group) {
      last = std::max(last, g.second);
      first_load = std::min(first_load, *std::min_element(load_lines[g.first].begin(), load_lines[g.first].end()));
      end = std::max(end, *std::max_element(load_lines[g.first].begin(), load_lines[g.first].end()));
    }
    if (first_load <= last) continue;
    bool ok = true;
    for (int j = wd.line; j <= end; ++j) {
      const S& lj = lines[size_t(j)];
      if (Strip(lj).empty()) continue;
      int lind = int(lj.size() - Lstrip(lj, " \t").size());
      bool is_load = false;
      for (auto& g : group) for (int x : load_lines[g.first]) if (x == j) is_load = true;
      if (lind < int(wd.indent.size()) || (lind > int(wd.indent.size()) && is_load)) { ok = false; break; }
    }
    if (!ok) continue;
    S q = w + "_q";
    inserts[last].push_back(wd.indent + "uvec4 " + q + " = g_DkAddressWindow4._m0[" + wd.expr.substr(0, wd.expr.size() - S(" >> 2u").size()) + " >> 4u];");
    for (int n = 0; n < 4; ++n) replace[group[size_t(n)].first] = q + "." + S(1, "xyzw"[n]);
    ++rows;
  }
  if (!rows) return text0;
  VS out;
  for (size_t i = 0; i < lines.size(); ++i) {
    S ln = lines[i];
    bool any = false;
    for (auto& m : loadre.FindAll(ln)) if (replace.count(m.str(ln, 1))) any = true;
    if (any) {
      S src = ln;
      ln = loadre.Sub(src, [&](const M& mm) { auto it = replace.find(mm.str(src, 1)); return it != replace.end() ? it->second : mm.str(src, 0); });
    }
    out.push_back(ln);
    auto it = inserts.find(int(i));
    if (it != inserts.end()) for (auto& x : it->second) out.push_back(x);
  }
  S text = text0.substr(0, size_t(a)) + Join(out, "\n") + text0.substr(size_t(b));
  static const R declre(R"re(\} g_DkAddressWindow;\n)re");
  M d;
  if (!declre.Search(text, 0, d)) return text;
  static const S AW4_DECL = "layout(binding = 15, std430) readonly buffer type_ByteAddressBuffer4\n{\n    uvec4 _m0[];\n} g_DkAddressWindow4;\n";
  return text.substr(0, size_t(d.end())) + "\n" + AW4_DECL + text.substr(size_t(d.end()));
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: skinonce

S pass_skinonce(const S& text0, const S& name) {
  static const std::set<S> list = {"12399EE21A0440AE", "146DA1F10B7D746E", "7F73E48B8EA43715", "B814D7237E615990"};
  static const S SKIN_DECL =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_913\n#define SPIRV_CROSS_CONSTANT_ID_913 0u\n#define DK_SKIN_ONCE 0\n"
      "#else\n#define DK_SKIN_ONCE 1\n#endif\n"
      "#if DK_SKIN_ONCE\nconst uint g_banjoSkinOnce = SPIRV_CROSS_CONSTANT_ID_913;\n"
      "layout(binding = 13, std430) buffer type_DkSkinCache\n{\n    vec4 _m0[];\n} g_DkSkinCache;\n#endif\n";
  static const R row_re(R"re(^    vec4 (_\d+) = mix\((_\d+), \((uintBitsToFloat\(.*\)) \* (in_var_\w+)\.wwww\) \+ \2, (_\d+)\);$)re", true);
  static const R ident(R"re(\b(_\d+\w*)\b)re");
  if (name.empty() || !list.count(Upper(name)) || Has(text0, "SPIRV_CROSS_CONSTANT_ID_913")) return text0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S body = text0.substr(size_t(a), size_t(b - a));
  auto rows_all = row_re.FindAll(body);
  if (rows_all.size() < 3) return text0;
  std::vector<M> rows(rows_all.end() - 3, rows_all.end());
  if (rows[0].str(body, 5) != rows[1].str(body, 5) || rows[1].str(body, 5) != rows[2].str(body, 5)) return text0;
  if (!Strip(Sl(body, rows[0].end(), rows[1].start())).empty() || !Strip(Sl(body, rows[1].end(), rows[2].start())).empty()) return text0;
  S row_vars[3] = {rows[0].str(body, 1), rows[1].str(body, 1), rows[2].str(body, 1)};
  std::vector<std::pair<int, int>> stmts;
  if (!StatementsOf(body, stmts)) return text0;
  int first_row = -1;
  for (size_t k = 0; k < stmts.size(); ++k) if (stmts[k].first == rows[0].start() + 4) { first_row = int(k); break; }
  if (first_row < 0) return text0;
  std::vector<std::pair<int, int>> before(stmts.begin(), stmts.begin() + first_row), after(stmts.begin() + first_row + 3, stmts.end());
  auto idents = [&](const S& t) { std::set<S> s; for (auto& m : ident.FindAll(t)) s.insert(m.str(t, 1)); return s; };
  static const R m_re(R"re((?:\w+ )?(_\d+\w*)(?:\.[xyzw]+)?\s*=[^=])re");
  static const R m_decl1(R"re(\w+ _\d+\w*\s*=)re");
  static const R m_decl2(R"re(_\d+\w*\s*=)re");
  static const R m2_re(R"re(\w+ (_\d+\w*);$)re");
  auto defs_uses = [&](const std::pair<int, int>& s) {
    S t = Sl(body, s.first, s.second);
    M m;
    std::set<S> uses = idents(t);
    bool mm = m_re.MatchAt(t, 0, m);
    if (mm && !(StartsWith(t, "if") || StartsWith(t, "for") || StartsWith(t, "while") || StartsWith(t, "do") || StartsWith(t, "{"))) {
      std::set<S> d = {m.str(t, 1)};
      M t1;
      if (m_decl1.MatchAt(t, 0, t1) || m_decl2.MatchAt(t, 0, t1)) return std::make_pair(d, idents(SlFrom(t, Find(t, "=") + 1)));
      return std::make_pair(d, uses);
    }
    M m2;
    if (m2_re.MatchAt(t, 0, m2)) return std::make_pair(std::set<S>{m2.str(t, 1)}, std::set<S>());
    return std::make_pair(uses, uses);
  };
  std::vector<std::pair<std::set<S>, std::set<S>>> info;
  for (auto& s : before) info.push_back(defs_uses(s));
  VS row_text;
  for (int k = 0; k < 3; ++k) row_text.push_back(Sl(body, stmts[size_t(first_row + k)].first, stmts[size_t(first_row + k)].second));
  std::set<S> need;
  for (auto& t : row_text) { auto s = idents(SlFrom(t, Find(t, "="))); need.insert(s.begin(), s.end()); }
  // Python: need |= set(_IDENT_RE.findall(t[t.index('=') + 1:]))
  need.clear();
  for (auto& t : row_text) { auto s = idents(SlFrom(t, Find(t, "=") + 1)); need.insert(s.begin(), s.end()); }
  std::vector<bool> in_slice(before.size(), false);
  auto inter = [](const std::set<S>& x, const std::set<S>& y) { for (auto& e : x) if (y.count(e)) return true; return false; };
  for (int k = int(before.size()) - 1; k >= 0; --k) {
    if (inter(info[size_t(k)].first, need)) {
      in_slice[size_t(k)] = true;
      need.insert(info[size_t(k)].second.begin(), info[size_t(k)].second.end());
    }
  }
  std::set<S> outside;
  for (auto& s : after) { auto x = idents(Sl(body, s.first, s.second)); outside.insert(x.begin(), x.end()); }
  for (size_t k = 0; k < before.size(); ++k) if (!in_slice[k]) outside.insert(info[k].second.begin(), info[k].second.end());
  std::vector<bool> movable = in_slice;
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t k = 0; k < before.size(); ++k) {
      if (movable[k] && inter(info[k].first, outside)) {
        movable[k] = false;
        outside.insert(info[k].second.begin(), info[k].second.end());
        changed = true;
      }
    }
  }
  bool any_movable = false;
  for (bool x : movable) if (x) any_movable = true;
  bool rewritten = false;
  for (auto& v : row_vars) {
    R rw("^" + pyre::Esc(v) + R"re((?:\.[xyzw]+)?\s*=[^=])re");
    for (auto& s : after) { M t; if (rw.MatchAt(Sl(body, s.first, s.second), 0, t)) rewritten = true; }
  }
  if (!any_movable || rewritten) return text0;
  VS kept, moved;
  for (size_t k = 0; k < before.size(); ++k) (movable[k] ? moved : kept).push_back(Sl(body, before[k].first, before[k].second));
  VS slice_parts;
  for (size_t k = 0; k < before.size(); ++k) if (in_slice[k]) slice_parts.push_back(Sl(body, before[k].first, before[k].second));
  S slice_text = Join(slice_parts, "\n") + Join(row_text, "\n");
  static const R forb(R"re(g_UboVertex|texture|texelFetch|gl_InstanceID)re");
  M tmp;
  if (forb.Search(slice_text, 0, tmp)) return text0;
  static const R ubo_re(R"re(g_UboShared\.v\[(\d+)u?\]\.([xyzw]))re");
  for (auto& m : ubo_re.FindAll(slice_text)) {
    int v = std::stoi(m.str(slice_text, 1));
    S c = m.str(slice_text, 2);
    if (!((32 <= v && v <= 33) || (35 <= v && v <= 60) || (65 <= v && v <= 81) || (v == 83 && c == "w"))) return text0;
  }
  static const R idxd(R"re(g_UboShared\.v\[[^\]]*[^\du\]][^\]]*\])re");
  if (idxd.Search(slice_text, 0, tmp)) return text0;
  S ind = "        ";
  VS out;
  for (auto& t : kept) out.push_back("    " + t);
  out.push_back("    vec4 " + row_vars[0] + ";");
  out.push_back("    vec4 " + row_vars[1] + ";");
  out.push_back("    vec4 " + row_vars[2] + ";");
  out.push_back("    if (g_banjoSkinOnce != 0u && g_UboShared.v[84u].z == 2u)");
  out.push_back("    {");
  out.push_back(ind + "uint dk_skin = uint(gl_VertexID) * 3u;");
  for (int i = 0; i < 3; ++i) out.push_back(ind + row_vars[i] + " = g_DkSkinCache._m0[dk_skin + " + std::to_string(i) + "u];");
  out.push_back("    }");
  out.push_back("    else");
  out.push_back("    {");
  for (auto& t : moved) {
    VS tl = Split(t, '\n');
    for (size_t j = 0; j < tl.size(); ++j) out.push_back(j == 0 ? ind + Lstrip(tl[j], " ") : "    " + tl[j]);
  }
  for (auto& t : row_text) out.push_back(ind + t.substr(S("vec4 ").size()));
  out.push_back(ind + "if (g_banjoSkinOnce != 0u && g_UboShared.v[84u].z == 1u)");
  out.push_back(ind + "{");
  out.push_back(ind + "    uint dk_skin = uint(gl_VertexID) * 3u;");
  for (int i = 0; i < 3; ++i) out.push_back(ind + "    g_DkSkinCache._m0[dk_skin + " + std::to_string(i) + "u] = " + row_vars[i] + ";");
  out.push_back(ind + "}");
  out.push_back("    }");
  for (auto& s : after) out.push_back("    " + Sl(body, s.first, s.second));
  S new_body = "\n#if DK_SKIN_ONCE\n" + Join(out, "\n") + "\n#else" + Rstrip(body, " ") + "#endif\n";
  S text = text0.substr(0, size_t(a)) + new_body + text0.substr(size_t(b));
  static const R ssbo(R"re((// banjo-dk ubo=0x[0-9a-f]+ ssbo=0x)([0-9a-f]+))re");
  S src = text;
  text = ssbo.Sub(src, [&](const M& m) { return m.str(src, 1) + Hex(std::stoull(m.str(src, 2), nullptr, 16) | (1ull << 13)); }, 1);
  return InsertBeforeMain(text, SKIN_DECL);
}

}  // namespace go

// ---------------------------------------------------------------------------------------------------------------------
// the default pass list (deko3d_glsl_opt.py PASSES minus scale1 / fragscale and the passes that are off unless an
// environment variable asks for them: logrsqabs, fixed16bias, rcpzero, dmc_pwl_fast), in the same order.

std::string GlslOptimise(const std::string& text0, bool frag, const std::string& hash) {
  using namespace go;
  enum St { BOTH, VERT, FRAG };
  struct P { PassFn fn; St stage; };
  static const P passes[] = {
      {pass_scalecodes, BOTH}, {pass_alpha, FRAG},    {pass_tess, VERT},      {pass_fetchspec, BOTH},  {pass_bonerow, BOTH},   {pass_vszero, VERT},
      {pass_vsout, VERT},      {pass_pszero, FRAG},   {pass_pred, BOTH},      {pass_predmul, BOTH},    {pass_sext, BOTH},      {pass_bool01, BOTH},
      {pass_sel, BOTH},        {pass_alphamask, FRAG}, {pass_earlyhoist, FRAG}, {pass_ifmerge, BOTH},   {pass_dowhile, BOTH},   {pass_selsame, BOTH},
      {pass_deadcomp, BOTH},   {pass_guardsel, BOTH}, {pass_lightbranch, FRAG}, {pass_nullps, FRAG},  {pass_txq, FRAG},       {pass_earlyz, FRAG},
      {pass_gpr32, FRAG},      {pass_bonesel, VERT},  {pass_aw4, VERT},       {pass_skinonce, VERT},   {pass_samplerk, BOTH},  {pass_plainfetch, BOTH},
      {pass_fetchconv, BOTH},  {pass_onex, BOTH},     {pass_onexsize, BOTH},  {pass_noearly, FRAG},    {pass_earlykill, FRAG}, {pass_facesign, FRAG},
      {pass_clipspec, VERT},   {pass_nofxaa, FRAG},   {pass_vsepi, VERT},     {pass_stack3d, FRAG},    {pass_fetchendian, VERT}, {pass_expfmt, VERT},
      {pass_vskill, BOTH},     {pass_expwin, VERT},   {pass_expparts, VERT},  {pass_twinsel, FRAG},    {pass_clamp7e3, FRAG},  {pass_invariant, VERT}};
  S text = text0;
  for (const P& p : passes) {
    if (p.stage != BOTH && (p.stage == FRAG) != frag) continue;
    text = p.fn(text, hash);
  }
  return text;
}

}  // namespace ps
