// portsetup - GLSL optimiser port, part A: helpers and the simple passes (sel, alpha, scale codes, alphamask, pred, tess,
// vsout, vszero, pszero, bonerow, predmul, sext, bool01, earlyz, fetchspec, expwin, expparts, vskill, vsepi, stack3d,
// fetchendian, expfmt, nofxaa, clipspec, invariant, clamp7e3). Port of lp3-nx tools\deko3d_glsl_opt.py; every pass keeps
// the Python's order of operations so the output is byte for byte the same.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include <cstdio>
#include <cstring>

#include "glsl_opt_int.h"

namespace ps {
namespace go {

static bool WordCh(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// ---------------------------------------------------------------------------------------------------------------------
// helpers

int Matching(const S& t, long open_index, char o, char c) {
  int depth = 0;
  for (long i = open_index; i < long(t.size()); ++i) {
    char ch = t[size_t(i)];
    if (ch == o) ++depth;
    else if (ch == c) {
      --depth;
      if (depth == 0) return int(i);
    }
  }
  return -1;
}

bool MainSpan(const S& text, int& a, int& b) {
  static const S key = "\nvoid main()\n{";
  size_t k = text.find(key);
  if (k == S::npos) return false;
  int open_i = int(k + key.size()) - 1;
  int close_i = Matching(text, open_i, '{', '}');
  if (close_i < 0) return false;
  a = open_i + 1;
  b = close_i;
  return true;
}

S InsertBeforeMain(const S& text, const S& code) {
  size_t at = text.find("\nvoid main()");
  if (at == S::npos) return text;
  return text.substr(0, at + 1) + code + text.substr(at + 1);
}

S InsertGlobals(const S& text, const S& code) {
  VS lines = Split(text, '\n');
  size_t k = 1;
  while (k < lines.size() && (StartsWith(lines[k], "//") || StartsWith(lines[k], "#extension") || StartsWith(lines[k], "#define dkh"))) ++k;
  VS ins = Split(Rstrip(code, "\n"), '\n');
  lines.insert(lines.begin() + long(std::min(k, lines.size())), ins.begin(), ins.end());
  return Join(lines, "\n");
}

S MapMain(const S& text, const std::function<S(const S&)>& fn) {
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  return text.substr(0, size_t(a)) + fn(text.substr(size_t(a), size_t(b - a))) + text.substr(size_t(b));
}

VS SplitArgs(const S& text) {
  VS out;
  int depth = 0;
  size_t start = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (c == '(' || c == '[') ++depth;
    else if (c == ')' || c == ']') --depth;
    else if (c == ',' && depth == 0) {
      out.push_back(text.substr(start, i - start));
      start = i + 1;
    }
  }
  out.push_back(text.substr(start));
  return out;
}

S Unparen(const S& e0) {
  S e = Strip(e0);
  while (!e.empty() && e[0] == '(' && Matching(e, 0, '(', ')') == int(e.size()) - 1) e = Strip(e.substr(1, e.size() - 2));
  return e;
}

const S SK_MARK = "// dk-samplerk";

S WithVivaRound(const S& text) {
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_975\n#define SPIRV_CROSS_CONSTANT_ID_975 1u\n#endif\nconst bool g_vivaRound = SPIRV_CROSS_CONSTANT_ID_975 != 0u;\n";
  return Has(text, "SPIRV_CROSS_CONSTANT_ID_975") ? text : InsertGlobals(text, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: sel

namespace {

struct Tern {
  int start, colon, end;
};

bool IsAssignment(const S& s, int i) {
  if (i + 1 < int(s.size()) && s[size_t(i + 1)] == '=') return false;
  char prev = i > 0 ? s[size_t(i - 1)] : '\0';
  if (prev == '=' || prev == '!') return false;
  if (prev == '<' || prev == '>') return i > 1 && s[size_t(i - 2)] == prev;
  return true;
}

bool TernaryAt(const S& s, int q, Tern& out) {
  int depth = 0;
  int i = q - 1;
  while (i >= 0) {
    char c = s[size_t(i)];
    if (c == ')' || c == ']') ++depth;
    else if (c == '(' || c == '[') {
      if (depth == 0) break;
      --depth;
    } else if (depth == 0) {
      if (AnyOf(c, ",;{}?:")) break;
      if (c == '=' && IsAssignment(s, i)) break;
    }
    --i;
  }
  int start = i + 1;
  {
    S sub = Sl(s, start, q);
    size_t k = 0;
    while (k < sub.size() && IsWs(sub[k])) ++k;
    if (sub.compare(k, 6, "return") == 0 && (k + 6 >= sub.size() || !WordCh(sub[k + 6]))) start = start + int(sub.find("return")) + 6;
  }
  depth = 0;
  int pending = 0;
  int j = q + 1;
  int colon = -1;
  while (j < int(s.size())) {
    char c = s[size_t(j)];
    if (c == '(' || c == '[') ++depth;
    else if (c == ')' || c == ']') {
      --depth;
      if (depth < 0) return false;
    } else if (depth == 0) {
      if (c == '?') ++pending;
      else if (c == ':') {
        if (pending == 0) { colon = j; break; }
        --pending;
      } else if (c == ',' || c == ';') return false;
    }
    ++j;
  }
  if (colon < 0) return false;
  depth = 0;
  pending = 0;
  int k = colon + 1;
  while (k < int(s.size())) {
    char c = s[size_t(k)];
    if (c == '(' || c == '[') ++depth;
    else if (c == ')' || c == ']') {
      if (depth == 0) break;
      --depth;
    } else if (depth == 0) {
      if (c == ',' || c == ';') break;
      if (c == '?') ++pending;
      else if (c == ':') {
        if (pending == 0) break;
        --pending;
      }
    }
    ++k;
  }
  out = {start, colon, k};
  return true;
}

S SelHelpers() {
  static const std::pair<const char*, const char*> types[] = {
      {"float", "mix(b, a, c)"}, {"vec2", "mix(b, a, bvec2(c))"}, {"vec3", "mix(b, a, bvec3(c))"}, {"vec4", "mix(b, a, bvec4(c))"},
      {"int", "mix(b, a, c)"}, {"ivec2", "mix(b, a, bvec2(c))"}, {"ivec3", "mix(b, a, bvec3(c))"}, {"ivec4", "mix(b, a, bvec4(c))"},
      {"uint", "mix(b, a, c)"}, {"uvec2", "mix(b, a, bvec2(c))"}, {"uvec3", "mix(b, a, bvec3(c))"}, {"uvec4", "mix(b, a, bvec4(c))"},
      {"bool", "mix(b, a, c)"}, {"bvec2", "mix(b, a, bvec2(c))"}, {"bvec3", "mix(b, a, bvec3(c))"}, {"bvec4", "mix(b, a, bvec4(c))"}};
  S o;
  for (auto& t : types) o += S(t.first) + " dk_sel(bool c, " + t.first + " a, " + t.first + " b) { return " + t.second + "; }\n";
  return o;
}

std::vector<int> QPositions(const S& line) {
  std::vector<int> v;
  for (size_t i = 0; i < line.size(); ++i) if (line[i] == '?') v.push_back(int(i));
  return v;
}

}  // namespace

S pass_sel(const S& text, const S&) {
  int count = 0;
  auto body = [&](const S& s) {
    VS lines = Split(s, '\n');
    for (size_t n = 0; n < lines.size(); ++n) {
      S line = lines[n];
      if (line.find('?') == S::npos || StartsWith(Lstrip(line), "#") || StartsWith(Lstrip(line), "//")) continue;
      int guard = 0;
      while (line.find('?') != S::npos && guard < 400) {
        ++guard;
        bool done = false;
        for (int q : QPositions(line)) {
          Tern t;
          if (!TernaryAt(line, q, t)) continue;
          S cond = Sl(line, t.start, q), a = Sl(line, q + 1, t.colon), b = Sl(line, t.colon + 1, t.end);
          if (Has(cond, "?") || Has(a, "?") || Has(b, "?")) continue;
          S lead = cond.substr(0, cond.size() - Lstrip(cond).size());
          S trail = b.substr(Rstrip(b).size());
          line = Sl(line, 0, t.start) + lead + "dk_sel(" + Strip(cond) + ", " + Strip(a) + ", " + Strip(b) + ")" + trail + SlFrom(line, t.end);
          ++count;
          done = true;
          break;
        }
        if (!done) break;
      }
      lines[n] = line;
    }
    return Join(lines, "\n");
  };
  S out = MapMain(text, body);
  if (count) out = InsertBeforeMain(out, SelHelpers());
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: alpha

S pass_alpha(const S& text0, const S&) {
  static const S word = "g_UboShared.v[34u].w";
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_903\n#define SPIRV_CROSS_CONSTANT_ID_903 0u\n#endif\n"
      "const uint g_banjoAlphaFunc = SPIRV_CROSS_CONSTANT_ID_903;\n"
      "#define DK_ALPHA_FUNC ((g_banjoAlphaFunc != 0u) ? (g_banjoAlphaFunc - 1u) : g_UboShared.v[34u].w)\n";
  if (!Has(text0, word)) return text0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S body = Replace(text0.substr(size_t(a), size_t(b - a)), word, "DK_ALPHA_FUNC");
  S text = text0.substr(0, size_t(a)) + body + text0.substr(size_t(b));
  return InsertBeforeMain(text, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: scalecodes (scale1 and fragscale are not in the default list)

static const R& ScaleChainRe() {
  static const R re(R"re(\((\w+) == 1u\) \? 0\.666666686534881591796875 : \(\(\1 == 2u\) \? 1\.5 : \(\(\1 == 3u\) \? 2\.0 : \(\(\1 == 4u\) \? 3\.0 : \(\(\1 == 5u\) \? 4\.0 : \(\(\1 == 6u\) \? 6\.0 : \(\(\1 == 7u\) \? 1\.33333337306976318359375 : 1\.0\)\)\)\)\)\))re");
  return re;
}

S pass_scalecodes(const S& text, const S&) {
  static const S f4 = "(float(g_UboShared.v[84u].w & 65535u) / 720.0)";
  static const S f6 = "(float(g_UboShared.v[84u].w >> 16u) / 720.0)";
  return ScaleChainRe().Sub(text, [&](const M& m) {
    S s = m.str(text);
    S v = m.str(text, 1);
    s = Replace(s, "((" + v + " == 4u) ? 3.0 :", "((" + v + " == 4u) ? " + f4 + " :");
    s = Replace(s, "((" + v + " == 6u) ? 6.0 :", "((" + v + " == 6u) ? " + f6 + " :");
    return s;
  });
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: alphamask

S pass_alphamask(const S& text, const S&) {
  static const S head = "!(dk_sel((DK_ALPHA_FUNC == 0u), false, (dk_sel((DK_ALPHA_FUNC == 1u), (";
  static const R cmp(R"re(^\(dk_sel\(\(DK_ALPHA_FUNC == 0u\), false, \(dk_sel\(\(DK_ALPHA_FUNC == 1u\), \((\S+) < (\S+)\), \(dk_sel\(\(DK_ALPHA_FUNC == 2u\), \(\1 == \2\), \(dk_sel\(\(DK_ALPHA_FUNC == 3u\), \(\1 <= \2\), \(dk_sel\(\(DK_ALPHA_FUNC == 4u\), \(\1 > \2\), \(dk_sel\(\(DK_ALPHA_FUNC == 5u\), \(\1 != \2\), \(dk_sel\(\(DK_ALPHA_FUNC == 6u\), \(\1 >= \2\), true\)\)[)]*$)re");
  static const S helper =
      "bool dk_alpha_pass(uint f, float a, float r)\n{\n"
      "    // D3D compare functions are a mask: 1 less, 2 equal, 4 greater (0 never, 7 always); with a NaN only\n"
      "    // not-equal (5) and always (7) pass.\n"
      "    uint m = mix(mix(mix(5u, 2u, a == r), 4u, a > r), 1u, a < r);\n"
      "    return mix((f & m) != 0u, (f & 5u) == 5u, m == 5u);\n}\n";
  S out;
  size_t pos = 0;
  int n = 0;
  for (;;) {
    int at = Find(text, head, pos);
    if (at < 0) {
      out += text.substr(pos);
      break;
    }
    int close = Matching(text, at + 1, '(', ')');
    S inner = Sl(text, at + 1, close + 1);
    M m;
    if (close < 0 || !cmp.MatchAt(inner, 0, m)) {
      out += Sl(text, long(pos), at + 1);
      pos = size_t(at + 1);
      continue;
    }
    out += Sl(text, long(pos), at);
    out += "!((g_banjoAlphaFunc != 0u) ? " + inner + " : dk_alpha_pass(g_UboShared.v[34u].w, " + m.str(inner, 1) + ", " + m.str(inner, 2) + "))";
    pos = size_t(close + 1);
    ++n;
  }
  if (!n) return text;
  return InsertBeforeMain(out, helper);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: pred

S pass_pred(const S& text, const S&) {
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  S bodytext = text.substr(size_t(a), size_t(b - a));
  VS lines = Split(bodytext, '\n');
  static const R boolre(R"re(^\s*bool (_\d+)\b)re", true);
  std::set<S> bools;
  for (auto& m : boolre.FindAll(bodytext)) bools.insert(m.str(bodytext, 1));
  if (bools.empty()) return text;
  std::map<int, int> close_of;
  std::vector<int> opened;
  for (size_t n = 0; n < lines.size(); ++n) {
    S st = Strip(lines[n]);
    if (st == "{") opened.push_back(int(n));
    else if ((st == "}" || StartsWith(st, "} while")) && !opened.empty()) {
      close_of[opened.back()] = int(n);
      opened.pop_back();
    }
  }
  static const R assignre(R"re((?<![\w.])(_\d+)\s*=[^=])re");
  std::map<S, std::vector<int>> assign_at;
  for (size_t n = 0; n < lines.size(); ++n)
    for (auto& m : assignre.FindAll(lines[n]))
      if (bools.count(m.str(lines[n], 1))) assign_at[m.str(lines[n], 1)].push_back(int(n));
  auto stable = [&](const S& var, int open_line) {
    auto it = close_of.find(open_line);
    int close = it == close_of.end() ? int(lines.size()) : it->second;
    auto at = assign_at.find(var);
    if (at == assign_at.end()) return true;
    for (int k : at->second) if (open_line < k && k < close) return false;
    return true;
  };
  struct Ent {
    int indent;
    bool has;  // var is not None
    S var;
    bool val;
  };
  std::vector<Ent> stack;
  bool has_pending = false;
  Ent pending{};
  std::map<int, std::pair<S, bool>> last_if;
  int changed = 0;
  static const R ifre(R"re(^(\s*)(?:else )?if \((!?)(_\d+)\)$)re");
  static const R usere(R"re((?<![\w.])(_\d+)(?![\w\[])(?!\s*=[^=]))re");
  for (size_t n = 0; n < lines.size(); ++n) {
    const S line = lines[n];
    S stripped = Strip(line);
    int indent = int(line.size() - Lstrip(line).size());
    std::map<S, bool> known;
    for (auto& e : stack) if (e.has) known[e.var] = e.val;
    M m;
    bool mm = ifre.MatchAt(line, 0, m);
    if (mm && known.count(m.str(line, 3))) {
      bool val = known[m.str(line, 3)] != (m.str(line, 2) == "!");
      lines[n] = m.str(line, 1) + (StartsWith(stripped, "else") ? "else " : "") + "if (" + (val ? "true" : "false") + ")";
      ++changed;
    }
    if (mm && bools.count(m.str(line, 3))) {
      pending = {indent, true, m.str(line, 3), m.str(line, 2) != "!"};
      has_pending = true;
      continue;
    }
    if (stripped == "else" && last_if.count(indent)) {
      auto lv = last_if[indent];
      last_if.erase(indent);
      pending = {indent, true, lv.first, !lv.second};
      has_pending = true;
      continue;
    }
    if (stripped == "{") {
      if (has_pending && pending.indent == indent && stable(pending.var, int(n))) stack.push_back(pending);
      else stack.push_back({indent, false, S(), false});
      has_pending = false;
      continue;
    }
    has_pending = false;
    if (stripped == "}" || StartsWith(stripped, "} while")) {
      if (!stack.empty()) {
        Ent e = stack.back();
        stack.pop_back();
        if (e.has && stripped == "}") last_if[e.indent] = {e.var, e.val};
      }
      continue;
    }
    for (auto it = last_if.begin(); it != last_if.end();) {
      if (!(it->first < indent)) it = last_if.erase(it);
      else ++it;
    }
    if (!known.empty()) {
      S nw = usere.Sub(line, [&](const M& mm2) {
        S v = mm2.str(line, 1);
        auto k = known.find(v);
        if (k != known.end()) return S(k->second ? "true" : "false");
        return mm2.str(line, 0);
      });
      if (nw != line) {
        lines[n] = nw;
        ++changed;
      }
    }
  }
  if (!changed) return text;
  return text.substr(0, size_t(a)) + Join(lines, "\n") + text.substr(size_t(b));
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: tess

S pass_tess(const S& text0, const S&) {
  static const S word = "g_UboShared.v[65u].x";
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_904\n#define SPIRV_CROSS_CONSTANT_ID_904 0u\n#endif\n"
      "const uint g_banjoTessKind = SPIRV_CROSS_CONSTANT_ID_904;\n"
      "#define DK_TESS_KIND ((g_banjoTessKind != 0u) ? (g_banjoTessKind - 1u) : g_UboShared.v[65u].x)\n";
  if (!Has(text0, word)) return text0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S text = text0.substr(0, size_t(a)) + Replace(text0.substr(size_t(a), size_t(b - a)), word, "DK_TESS_KIND") + text0.substr(size_t(b));
  return InsertBeforeMain(text, decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: vsout, vszero, pszero

static const R& VsoutRe() {
  static const R re(R"re(^layout\(location = (\d+)\) out (\w+) (\w+);$)re", true);
  return re;
}

S pass_vsout(const S& text0, const S&) {
  std::vector<std::pair<int, S>> outs;
  for (auto& m : VsoutRe().FindAll(text0)) {
    int loc = std::stoi(m.str(text0, 1));
    if (loc < 32) outs.push_back({loc, m.str(text0, 3)});
  }
  if (outs.empty()) return text0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S body = text0.substr(size_t(a), size_t(b - a));
  int wrapped = 0;
  for (auto& lo : outs) {
    int loc = lo.first;
    const S& name = lo.second;
    R uses_re("(?<![\\w.])" + pyre::Esc(name) + "\\b");
    R writes_re("^\\s*" + pyre::Esc(name) + R"re((?:\.[xyzw]+)?\s*=[^=][^;]*;$)re", true);
    size_t uses = uses_re.FindAll(body).size();
    size_t writes = writes_re.FindAll(body).size();
    if (!writes || writes != uses) continue;
    R sub_re("^(\\s*)(" + pyre::Esc(name) + R"re((?:\.[xyzw]+)?\s*=[^=][^;]*;))re" + "$", true);
    S src = body;
    body = sub_re.Sub(src, [&](const M& m) {
      return m.str(src, 1) + "if ((g_banjoVsOutputs & " + std::to_string(1ull << loc) + "u) != 0u) { " + m.str(src, 2) + " }";
    });
    ++wrapped;
  }
  if (!wrapped) return text0;
  S text = text0.substr(0, size_t(a)) + body + text0.substr(size_t(b));
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_905\n#define SPIRV_CROSS_CONSTANT_ID_905 4294967295u\n#endif\nconst uint g_banjoVsOutputs = SPIRV_CROSS_CONSTANT_ID_905;\n";
  return InsertBeforeMain(text, decl);
}

S pass_vszero(const S& text, const S&) {
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  S body = text.substr(size_t(a), size_t(b - a));
  unsigned long long mask = 0;
  static const R zero(R"re(^(?:(?:vec[234])\()?0\.0\)?$)re");
  for (auto& m : VsoutRe().FindAll(text)) {
    int loc = std::stoi(m.str(text, 1));
    S name = m.str(text, 3);
    if (loc >= 32) continue;
    R uses_re("(?<![\\w.])" + pyre::Esc(name) + "\\b");
    R writes_re("^\\s*" + pyre::Esc(name) + " = ([^;]*);$", true);
    auto uses = uses_re.FindAll(body);
    auto writes = writes_re.FindAll(body);
    M zm;
    if (uses.size() == 1 && writes.size() == 1 && zero.MatchAt(Strip(writes[0].str(body, 1)), 0, zm)) mask |= 1ull << loc;
  }
  if (!mask) return text;
  VS lines = Split(text, '\n');
  lines.insert(lines.begin() + 1, "// banjo-vszero=0x" + Hex(mask));
  return Join(lines, "\n");
}

S pass_pszero(const S& text0, const S&) {
  static const R psin(R"re(^layout\(location = (\d+)\) (?:(?:centroid|sample|noperspective|flat) )?in (\w+) (\w+);$)re", true);
  struct In { int loc; S typ, name; };
  std::vector<In> ins;
  for (auto& m : psin.FindAll(text0)) {
    int loc = std::stoi(m.str(text0, 1));
    if (loc < 32) ins.push_back({loc, m.str(text0, 2), m.str(text0, 3)});
  }
  if (ins.empty()) return text0;
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  S body = text0.substr(size_t(a), size_t(b - a));
  S macros;
  for (auto& in : ins) {
    R re("(?<![\\w.])" + pyre::Esc(in.name) + "\\b");
    M m;
    if (!re.Search(body, 0, m)) continue;
    body = re.Sub(body, [&](const M&) { return "DK_IN_" + in.name; });
    macros += "#define DK_IN_" + in.name + " (((g_banjoPsZeroIn & " + std::to_string(1ull << in.loc) + "u) != 0u) ? " + in.typ + "(0.0) : " + in.name + ")\n";
  }
  if (macros.empty()) return text0;
  S text = text0.substr(0, size_t(a)) + body + text0.substr(size_t(b));
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_906\n#define SPIRV_CROSS_CONSTANT_ID_906 0u\n#endif\nconst uint g_banjoPsZeroIn = SPIRV_CROSS_CONSTANT_ID_906;\n";
  return InsertBeforeMain(text, decl + macros);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: bonerow

S pass_bonerow(const S& text, const S&) {
  static const R re(R"re(mix\(vec4\(0\.0\), (g_Ubo(?:Vertex|Pixel))\.v\[min\((_\d+), 255u\)\], bvec4\(\2 < 256u\)\))re");
  int n = 0;
  S out = re.Sub(text, [&](const M& m) { return m.str(text, 1) + ".v[min(" + m.str(text, 2) + ", 256u)]"; }, 0, &n);
  if (!n) return text;
  std::set<S> blocks;
  for (auto& m : re.FindAll(text)) blocks.insert(m.str(text, 1));
  for (auto& block : blocks) {
    R r2("(uniform type_ConstantBuffer_RenutUboFloat\\n\\{\\n\\s*vec4 v\\[)256(\\];\\n\\} " + block + ";)");
    S src = out;
    out = r2.Sub(src, [&](const M& m) { return m.str(src, 1) + "257" + m.str(src, 2); });
  }
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: predmul, sext, bool01

S pass_predmul(const S& text, const S&) {
  static const R re(R"re(mix\((_\d+(?:\.[xyzw]+)?), \1 \* (_\d+\.([xyzw])\3{1,3}|vec[234]\([0-9.e+-]+\)), bvec([234])\((_\d+)\)\))re");
  return MapMain(text, [&](const S& body) {
    return re.Sub(body, [&](const M& m) {
      S n = m.str(body, 4);
      return "(" + m.str(body, 1) + " * mix(vec" + n + "(1.0), " + m.str(body, 2) + ", bvec" + n + "(" + m.str(body, 5) + ")))";
    });
  });
}

S pass_sext(const S& text, const S&) {
  static const R re(R"re(int\(\(\((_\d+) >> (\d+)u\) & (\d+)u\) << (\d+)u\) >> (\d+))re");
  return MapMain(text, [&](const S& body) {
    return re.Sub(body, [&](const M& m) {
      S x = m.str(body, 1);
      long long sh = std::stoll(m.str(body, 2)), mask = std::stoll(m.str(body, 3)), k1 = std::stoll(m.str(body, 4)), k2 = std::stoll(m.str(body, 5));
      int n = 0;
      for (long long t = mask; t > 0; t >>= 1) ++n;  // bit_length
      if (mask != (1ll << n) - 1 || k1 != k2 || k1 != 32 - n || sh + n > 32 || n == 0) return m.str(body, 0);
      return "bitfieldExtract(int(" + x + "), " + std::to_string(sh) + ", " + std::to_string(n) + ")";
    });
  });
}

S pass_bool01(const S& text, const S&) {
  static const std::map<std::pair<S, S>, S> table = {
      {{"1.0", "0.0"}, "float({c})"}, {{"0.0", "1.0"}, "float(!({c}))"}, {{"1u", "0u"}, "uint({c})"}, {{"0u", "1u"}, "uint(!({c}))"},
      {{"1", "0"}, "int({c})"}, {{"0", "1"}, "int(!({c}))"}, {{"true", "false"}, "({c})"}, {{"false", "true"}, "(!({c}))"}};
  return MapMain(text, [&](const S& s) {
    VS lines = Split(s, '\n');
    for (size_t n = 0; n < lines.size(); ++n) {
      S line = lines[n];
      if (line.find('?') == S::npos) continue;
      int guard = 0;
      while (guard < 200) {
        ++guard;
        bool done = false;
        for (int q : QPositions(line)) {
          Tern t;
          if (!TernaryAt(line, q, t)) continue;
          S cond = Sl(line, t.start, q), x = Strip(Sl(line, q + 1, t.colon)), y = Strip(Sl(line, t.colon + 1, t.end));
          auto it = table.find({x, y});
          if (it == table.end() || Has(cond, "?")) continue;
          S lead = cond.substr(0, cond.size() - Lstrip(cond).size());
          S seg = Sl(line, t.colon + 1, t.end);
          S trail = seg.substr(Rstrip(seg).size());
          S form = Replace(it->second, "{c}", Strip(cond));
          line = Sl(line, 0, t.start) + lead + form + trail + SlFrom(line, t.end);
          done = true;
          break;
        }
        if (!done) break;
      }
      lines[n] = line;
    }
    return Join(lines, "\n");
  });
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: earlyz, clipspec, invariant, clamp7e3

S pass_earlyz(const S& text, const S&) {
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_909\n#define SPIRV_CROSS_CONSTANT_ID_909 0u\n#define DK_EARLY_Z 0\n"
      "#else\n#define DK_EARLY_Z 1\n#endif\n#if DK_EARLY_Z\nlayout(early_fragment_tests) in;\n#endif\n";
  if (!Has(text, "discard") || Has(text, "gl_FragDepth") || Has(text, "SPIRV_CROSS_CONSTANT_ID_909")) return text;
  return InsertGlobals(text, decl);
}

static int CountWord(const S& text, const S& w) {  // len(re.findall(r'\bw\b', text))
  R re("\\b" + pyre::Esc(w) + "\\b");
  return int(re.FindAll(text).size());
}

S pass_clipspec(const S& text, const S&) {
  static const R re(R"re(^(\s*)(gl_ClipDistance\[0u?\]\s*=[^;]*;)$)re", true);
  if (CountWord(text, "gl_ClipDistance") != 2 || re.FindAll(text).size() != 1) return text;
  S out = re.Sub(text, [&](const M& m) { return m.str(text, 1) + "if (g_sasrtUserClip != 0u) { " + m.str(text, 2) + " }"; });
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_929\n#define SPIRV_CROSS_CONSTANT_ID_929 1u\n#endif\nconst uint g_sasrtUserClip = SPIRV_CROSS_CONSTANT_ID_929;\n";
  return InsertBeforeMain(out, decl);
}

S pass_invariant(const S& text, const S&) {
  static const R re(R"re(\bgl_Position\b)re");
  M m;
  if (Has(text, "invariant gl_Position") || !re.Search(text, 0, m)) return text;
  return InsertGlobals(text, "invariant gl_Position;");
}

S pass_clamp7e3(const S& text0, const S&) {
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_990")) return text0;
  static const R re(R"re(layout\(location = (\d)\) out vec4 (out_var_SV_Target\d+)\s*;)re");
  std::vector<std::pair<int, S>> outs;
  for (auto& m : re.FindAll(text0)) {
    int i = std::stoi(m.str(text0, 1));
    if (i < 4) outs.push_back({i, m.str(text0, 2)});
  }
  int a, b;
  if (outs.empty() || !MainSpan(text0, a, b)) return text0;
  S body = text0.substr(size_t(a), size_t(b - a));
  S code;
  for (auto& o : outs) code += "if (((g_ult7e3 >> " + std::to_string(o.first) + "u) & 1u) != 0u) { " + o.second + " = dk_clamp7e3(" + o.second + "); } ";
  static const R ret(R"re((?<![\w.])return;)re");
  S src = body;
  body = ret.Sub(src, [&](const M&) { return "{ " + code + "return; }"; });
  body = Rstrip(body) + "\n    " + Rstrip(code) + "\n";
  S text = text0.substr(0, size_t(a)) + body + text0.substr(size_t(b));
  static const S fn = "vec4 dk_clamp7e3(vec4 c)\n{\n    c = mix(c, vec4(0.0), isnan(c));\n    return vec4(clamp(c.xyz, vec3(0.0), vec3(31.875)), clamp(c.w, 0.0, 1.0));\n}\n\n";
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_990\n#define SPIRV_CROSS_CONSTANT_ID_990 0u\n#endif\nconst uint g_ult7e3 = SPIRV_CROSS_CONSTANT_ID_990;\n";
  return InsertGlobals(InsertBeforeMain(text, fn), decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: fetchspec

S pass_fetchspec(const S& text, const S&) {
  S words[4];
  for (int k = 0; k < 4; ++k) words[k] = "g_UboShared.v[" + std::to_string(66 + k) + "u].w";
  if (!Has(text, words[0]) || !Has(text, "g_DkAddressWindow")) return text;
  int a, b;
  if (!MainSpan(text, a, b)) return text;
  S body = text.substr(size_t(a), size_t(b - a));
  S decl;
  for (int k = 0; k < 4; ++k) {
    if (!Has(body, words[k])) continue;
    body = Replace(body, words[k], "DK_FETCH_TYPE" + std::to_string(k));
    int c = 920 + k;
    S ks = std::to_string(k), cs = std::to_string(c);
    decl += "#ifndef SPIRV_CROSS_CONSTANT_ID_" + cs + "\n#define SPIRV_CROSS_CONSTANT_ID_" + cs + " 0u\n#endif\n" +
            "const uint g_banjoFetchType" + ks + " = SPIRV_CROSS_CONSTANT_ID_" + cs + ";\n" +
            "#define DK_FETCH_TYPE" + ks + " ((g_banjoFetchType" + ks + " != 0u) ? (g_banjoFetchType" + ks + " - 1u) : " + words[k] + ")\n";
  }
  return InsertBeforeMain(text.substr(0, size_t(a)) + body + text.substr(size_t(b)), decl);
}

// ---------------------------------------------------------------------------------------------------------------------
// pass: vsepi, stack3d, fetchendian, expfmt, expwin, expparts, vskill, nofxaa

S pass_vsepi(const S& text0, const S&) {
  static const S screen = "if (g_UboShared.v[60u].z != 0u)";
  static const R remap(R"re(float (_\d+) = uintBitsToFloat\(g_UboShared\.v\[94u\]\.x\);)re");
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_932") || Count(text0, screen) != 1) return text0;
  S text = Replace(text0, screen, "if (((g_sasrtVsEpi & 1u) != 0u) ? ((g_sasrtVsEpi & 2u) != 0u) : (g_UboShared.v[60u].z != 0u))");
  M m;
  if (remap.Search(text, 0, m)) {
    S test = "if (" + m.str(text, 1) + " != 0.0)";
    if (Count(text, test) == 1)
      text = Replace(text, test, "if (((g_sasrtVsEpi & 4u) != 0u) ? ((g_sasrtVsEpi & 8u) != 0u) : (" + m.str(text, 1) + " != 0.0))");
  }
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_932\n#define SPIRV_CROSS_CONSTANT_ID_932 0u\n#endif\nconst uint g_sasrtVsEpi = SPIRV_CROSS_CONSTANT_ID_932;\n";
  return InsertGlobals(text, decl);
}

S pass_stack3d(const S& text, const S&) {
  if (Has(text, "SPIRV_CROSS_CONSTANT_ID_934")) return text;
  static const R test(R"re(\(g_UboShared\.v\[(\d+)u\]\.([xyzw]) & (2147483648u|1073741824u|536870912u)\) != 0u)re");
  S nw = test.Sub(text, [&](const M& m) {
    int byte = std::stoi(m.str(text, 1)) * 16 + int(S("xyzw").find(m.str(text, 2)[0])) * 4;
    if (!(128 <= byte && byte < 256)) return m.str(text, 0);
    int r = (byte - 128) / 4;
    S k = m.str(text, 3);
    S c = k == "2147483648u" ? "g_sasrtStack3d" : k == "1073741824u" ? "g_sasrtStackLinear" : "g_sasrtStackWrap";
    return "(((" + c + " >> 31u) != 0u) ? (((" + c + " >> " + std::to_string(r) + "u) & 1u) != 0u) : (" + m.str(text, 0) + "))";
  });
  if (nw == text) return text;
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_934\n#define SPIRV_CROSS_CONSTANT_ID_934 0u\n#endif\n"
      "const uint g_sasrtStack3d = SPIRV_CROSS_CONSTANT_ID_934;\n"
      "#ifndef SPIRV_CROSS_CONSTANT_ID_935\n#define SPIRV_CROSS_CONSTANT_ID_935 0u\n#endif\n"
      "const uint g_sasrtStackLinear = SPIRV_CROSS_CONSTANT_ID_935;\n"
      "#ifndef SPIRV_CROSS_CONSTANT_ID_936\n#define SPIRV_CROSS_CONSTANT_ID_936 0u\n#endif\n"
      "const uint g_sasrtStackWrap = SPIRV_CROSS_CONSTANT_ID_936;\n";
  return InsertGlobals(nw, decl);
}

S pass_fetchendian(const S& text, const S&) {
  if (Has(text, "SPIRV_CROSS_CONSTANT_ID_937") || !Has(text, "g_DkAddressWindow")) return text;
  static const R re(R"re(\b(uint _\d+ = )(g_UboShared\.v\[(\d+)u\]\.([xyzw]) & 3u);)re");
  S nw = re.Sub(text, [&](const M& m) {
    int byte = std::stoi(m.str(text, 3)) * 16 + int(S("xyzw").find(m.str(text, 4)[0])) * 4;
    if (!(832 <= byte && byte < 960)) return m.str(text, 0);
    int i = (byte - 832) / 4;
    S word = i < 16 ? "g_sasrtEndianLo" : "g_sasrtEndianHi";
    return m.str(text, 1) + "(((g_sasrtEndianSet >> " + std::to_string(i) + "u) & 1u) != 0u) ? ((" + word + " >> " + std::to_string(2 * (i % 16)) + "u) & 3u) : (" + m.str(text, 2) + ");";
  });
  if (nw == text) return text;
  static const S decl =
      "#ifndef SPIRV_CROSS_CONSTANT_ID_937\n#define SPIRV_CROSS_CONSTANT_ID_937 0u\n#endif\n"
      "const uint g_sasrtEndianSet = SPIRV_CROSS_CONSTANT_ID_937;\n"
      "#ifndef SPIRV_CROSS_CONSTANT_ID_938\n#define SPIRV_CROSS_CONSTANT_ID_938 0u\n#endif\n"
      "const uint g_sasrtEndianLo = SPIRV_CROSS_CONSTANT_ID_938;\n"
      "#ifndef SPIRV_CROSS_CONSTANT_ID_939\n#define SPIRV_CROSS_CONSTANT_ID_939 0u\n#endif\n"
      "const uint g_sasrtEndianHi = SPIRV_CROSS_CONSTANT_ID_939;\n";
  return InsertGlobals(nw, decl);
}

S pass_expfmt(const S& text, const S&) {
  if (Has(text, "SPIRV_CROSS_CONSTANT_ID_940") || !Has(text, "vec4(0.0, 1.0, 0.0, 0.0)) + g_UboVertex.v[")) return text;
  static const R rx(R"re(vec4 (_\d+) = \(_\d+(?:\.[xyzw]+)? \* vec4\(0\.0, 1\.0, 0\.0, 0\.0\)\) \+ g_UboVertex\.v\[(\d+)u\]\.xyzw;)re");
  std::map<S, int> regs;
  for (auto& m : rx.FindAll(text)) {
    int n = std::stoi(m.str(text, 2));
    if (n < 31) regs[m.str(text, 1)] = n;
  }
  if (regs.empty()) return text;
  static const R fb(R"re(floatBitsToUint\((_\d+)\.z\))re");
  S nw = fb.Sub(text, [&](const M& m) {
    auto it = regs.find(m.str(text, 1));
    if (it == regs.end()) return m.str(text, 0);
    int n = it->second;
    S rank = "bitCount(g_sasrtExpSet & " + std::to_string((1ull << n) - 1) + "u)";
    S pick = "((" + rank + " == 0) ? g_sasrtExpZ0 : ((" + rank + " == 1) ? g_sasrtExpZ1 : g_sasrtExpZ2))";
    return "((((g_sasrtExpSet >> " + std::to_string(n) + "u) & 1u) != 0u) ? " + pick + " : " + m.str(text, 0) + ")";
  });
  if (nw == text) return text;
  S decl;
  const std::pair<int, const char*> items[] = {{940, "g_sasrtExpSet"}, {941, "g_sasrtExpZ0"}, {942, "g_sasrtExpZ1"}, {943, "g_sasrtExpZ2"}};
  for (auto& it : items) {
    S c = std::to_string(it.first);
    decl += "#ifndef SPIRV_CROSS_CONSTANT_ID_" + c + "\n#define SPIRV_CROSS_CONSTANT_ID_" + c + " 0u\n#endif\nconst uint " + it.second + " = SPIRV_CROSS_CONSTANT_ID_" + c + ";\n";
  }
  return InsertGlobals(nw, decl);
}

S pass_expwin(const S& text0, const S&) {
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_944") || !Has(text0, "uvec4[](g_UboShared.v[")) return text0;
  static const R re(R"re(^([ \t]*)uvec4 (_\d+)\[4\] = uvec4\[\]\(g_UboShared\.v\[(\d+)u\], g_UboShared\.v\[(\d+)u\], g_UboShared\.v\[(\d+)u\], g_UboShared\.v\[(\d+)u\]\);$)re", true);
  S text = text0;
  int done = 0;
  for (auto& m : re.FindAll(text0)) {
    S name = m.str(text0, 2);
    int regs[4];
    for (int k = 0; k < 4; ++k) regs[k] = std::stoi(m.str(text0, 3 + k));
    bool seq = true;
    for (int k = 0; k < 4; ++k) if (regs[k] != regs[0] + k) seq = false;
    if (!seq) continue;
    R usere("(?<![\\w.])" + pyre::Esc(name) + "\\b");
    R idxre("(?<![\\w.])" + pyre::Esc(name) + "\\[_\\d+\\]");
    size_t uses = usere.FindAll(text).size(), indexed = idxre.FindAll(text).size();
    if (uses != indexed + 1) continue;
    S decl = m.str(text0, 0);
    if (Count(text, decl) != 1) continue;
    text = Replace(text, decl, "#if SPIRV_CROSS_CONSTANT_ID_944 != 0u\n#define DKW" + name + "(i) g_UboShared.v[" + std::to_string(regs[0]) + "u + min((i), 3u)]\n#else\n" + decl + "\n#define DKW" + name + "(i) " + name + "[i]\n#endif");
    R sub("(?<![\\w.])" + pyre::Esc(name) + "\\[(_\\d+)\\]");
    S src = text;
    text = sub.Sub(src, [&](const M& mm) { return "DKW" + name + "(" + mm.str(src, 1) + ")"; });
    ++done;
  }
  static const S d = "#ifndef SPIRV_CROSS_CONSTANT_ID_944\n#define SPIRV_CROSS_CONSTANT_ID_944 0u\n#endif\n";
  return done ? InsertGlobals(text, d) : text;
}

S pass_expparts(const S& text0, const S&) {
  if (Has(text0, "SPIRV_CROSS_CONSTANT_ID_945") || !Has(text0, "g_DkMemExport._m0[")) return text0;
  static const R store(R"re(^(\s*)(g_DkMemExport\._m0\[.+\]) = (_\d+);$)re", true);
  S text = store.Sub(text0, [&](const M& m) {
    return m.str(text0, 1) + "if ((g_sasrtExpParts & 8u) == 0u && ((g_sasrtExpParts & 1u) == 0u || " + m.str(text0, 3) + " == 2654435769u)) { " + m.str(text0, 2) + " = " + m.str(text0, 3) + "; }";
  });
  static const S key = "g_DkAddressWindow4._m0[";
  S out;
  size_t at = 0;
  for (;;) {
    size_t k = text.find(key, at);
    if (k == S::npos) {
      out += text.substr(at);
      break;
    }
    int depth = 1;
    size_t j = k + key.size();
    while (depth) {
      char c = text[j];
      if (c == '[') ++depth;
      else if (c == ']') --depth;
      ++j;
    }
    out += text.substr(at, k - at);
    out += "(((g_sasrtExpParts & 2u) != 0u) ? g_UboShared.v[1u] : " + text.substr(k, j - k) + ")";
    at = j;
  }
  text = out;
  static const R gp(R"re(^(\s*)gl_Position = (_\d+);$)re", true);
  S src = text;
  text = gp.Sub(src, [&](const M& m) { return m.str(src, 1) + "gl_Position = ((g_sasrtExpParts & 16u) != 0u) ? vec4(2.0, 2.0, 2.0, 1.0) : " + m.str(src, 2) + ";"; });
  static const R inre(R"re(^layout\(location = \d+\) in (\w+) (in_var_\w+);$)re", true);
  std::vector<std::pair<S, S>> ins;
  for (auto& m : inre.FindAll(text)) ins.push_back({m.str(text, 1), m.str(text, 2)});
  int a, b;
  if (!ins.empty() && MainSpan(text, a, b)) {
    S body = text.substr(size_t(a), size_t(b - a));
    for (auto& in : ins) {
      R re("(?<![\\w.])" + in.second + "\\b");
      S s2 = body;
      body = re.Sub(s2, [&](const M&) { return "dkx_" + in.second; });
    }
    S decl;
    for (auto& in : ins) decl += "\n    " + in.first + " dkx_" + in.second + " = ((g_sasrtExpParts & 4u) != 0u) ? " + in.first + "(0.0) : " + in.second + ";";
    body = decl + body;
    text = text.substr(0, size_t(a)) + body + text.substr(size_t(b));
  }
  static const S d = "#ifndef SPIRV_CROSS_CONSTANT_ID_945\n#define SPIRV_CROSS_CONSTANT_ID_945 0u\n#endif\nconst uint g_sasrtExpParts = SPIRV_CROSS_CONSTANT_ID_945;\n";
  return InsertGlobals(text, d);
}

S pass_vskill(const S& text0, const S&) {
  int a, b;
  if (!MainSpan(text0, a, b)) return text0;
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_914\n#define SPIRV_CROSS_CONSTANT_ID_914 0u\n#endif\nconst uint g_banjoVsKillAnd = SPIRV_CROSS_CONSTANT_ID_914;\n";
  S text = text0;
  if (Has(text, "gl_Position")) {
    static const R nan(R"re(^(\s*)gl_Position = (mix\((\w+), vec4\(uintBitsToFloat\(0x7fc00000u /\* nan \*/\)\), bvec4\((\w+)\)\));$)re", true);
    M m0;
    if (!nan.Search(text, 0, m0)) return text;
    S src = text;
    text = nan.Sub(src, [&](const M& m) {
      S i = m.str(src, 1);
      return i + "if (g_banjoVsKillAnd != 0u)\n" + i + "{\n" + i + "    gl_Position = " + m.str(src, 3) + ";\n" + i + "    dk_kill_v = " + m.str(src, 4) + " ? 1.0 : 0.0;\n" + i + "}\n" + i + "else\n" + i + "{\n" +
             i + "    gl_Position = " + m.str(src, 2) + ";\n" + i + "}";
    });
    return InsertBeforeMain(text, decl + " layout(location = 30) out float dk_kill_v;\n");
  }
  static const S key = "\nvoid main()\n{\n";
  size_t k = text.find(key);
  if (k == S::npos) return text;
  size_t end = k + key.size();
  text = text.substr(0, end) + "    if (g_banjoVsKillAnd != 0u)\n    {\n        if (dk_kill_v >= 0.9999)\n        {\n            discard;\n        }\n    }\n" + text.substr(end);
  return InsertBeforeMain(text, decl + " layout(location = 30) in float dk_kill_v;\n");
}

S pass_nofxaa(const S& text, const S& name) {
  static const S out_line = "    vec4 _1234 = mix(_1230, _1231, bvec4(!_509));";
  if (name.empty() || Upper(name) != "6C215354C35798B8" || Count(text, out_line) != 1 || !Has(text, "vec4 _277;")) return text;
  S nw = Replace(text, out_line, "    vec4 _1234 = (g_sasrtNoFxaa != 0u) ? _277 : mix(_1230, _1231, bvec4(!_509));");
  static const S decl = "#ifndef SPIRV_CROSS_CONSTANT_ID_930\n#define SPIRV_CROSS_CONSTANT_ID_930 0u\n#endif\nconst uint g_sasrtNoFxaa = SPIRV_CROSS_CONSTANT_ID_930;\n";
  return InsertBeforeMain(nw, decl);
}

}  // namespace go
}  // namespace ps
