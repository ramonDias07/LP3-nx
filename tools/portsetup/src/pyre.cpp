// portsetup - small backtracking regex engine, Python `re` semantics (see pyre.h).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "pyre.h"

#include <cstring>
#include <stdexcept>

namespace pyre {
namespace {

enum Op : uint8_t { CHAR, ANYC, SETC, SPLIT, JMP, SAVE, BOL, EOL, WORDB, NWORDB, LOOK, BACKREF, MARK, PROGRESS, REPG, REPL, MATCHI };

}  // namespace

struct Inst {
  Op op = MATCHI;
  unsigned char c = 0;
  int x = 0, y = 0, z = 0, w = 0;
};

struct Regex::Prog {
  std::vector<Inst> code;
  std::vector<std::vector<Inst>> subs;
  std::vector<std::bitset<256>> sets;
  int nregs = 0;
  bool multiline = false;
  std::bitset<256> first;  // bytes a match can start with (all set when it can start empty)
  bool nullable = true;

  struct Frame {
    int kind, pc, pos, a, b;
  };
  enum { BR, CAPF, REGF, REPGF, REPLF };

  bool Run(const std::vector<Inst>& cd, const std::string& s, int pc, int pos, std::vector<int>& caps, std::vector<int>& regs, bool must_end, int* endpos) const;
};

namespace {

enum NT { N_CHAR, N_ANY, N_SET, N_SEQ, N_ALT, N_REP, N_GROUP, N_BOL, N_EOL, N_WORDB, N_NWORDB, N_LOOK, N_BACKREF, N_EMPTY };

struct Node {
  NT t = N_EMPTY;
  unsigned char c = 0;
  int set = -1;
  std::vector<std::unique_ptr<Node>> kids;
  int mn = 0, mx = 0;
  bool greedy = true;
  int idx = -1;  // capture group index (-1: non-capturing) / backref number
  bool ahead = true, neg = false;
};
using NodeP = std::unique_ptr<Node>;

bool IsWord(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

void ClassEscape(char e, std::bitset<256>& b) {
  switch (e) {
    case 'd': for (int c = '0'; c <= '9'; ++c) b.set(size_t(c)); break;
    case 'w': for (int c = 0; c < 256; ++c) if (IsWord((unsigned char)c)) b.set(size_t(c)); break;
    case 's': for (char c : {' ', '\t', '\n', '\r', '\f', '\v'}) b.set((unsigned char)c); break;
    case 'D': { std::bitset<256> t; ClassEscape('d', t); b |= ~t; break; }
    case 'W': { std::bitset<256> t; ClassEscape('w', t); b |= ~t; break; }
    case 'S': { std::bitset<256> t; ClassEscape('s', t); b |= ~t; break; }
  }
}

unsigned char LiteralEscape(char e) {
  switch (e) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case 'f': return '\f';
    case 'v': return '\v';
    case '0': return 0;
    default: return (unsigned char)e;
  }
}

struct Parser {
  const std::string& p;
  size_t i = 0;
  int ngroups = 0;
  std::vector<std::bitset<256>>& sets;
  Parser(const std::string& pat, std::vector<std::bitset<256>>& s) : p(pat), sets(s) {}

  [[noreturn]] void Fail(const char* m) { throw std::runtime_error(std::string("regex: ") + m + " in " + p); }
  bool More() const { return i < p.size(); }

  NodeP ParseAlt() {
    std::vector<NodeP> alts;
    alts.push_back(ParseSeq());
    while (More() && p[i] == '|') {
      ++i;
      alts.push_back(ParseSeq());
    }
    if (alts.size() == 1) return std::move(alts[0]);
    auto n = std::make_unique<Node>();
    n->t = N_ALT;
    n->kids = std::move(alts);
    return n;
  }

  NodeP ParseSeq() {
    auto n = std::make_unique<Node>();
    n->t = N_SEQ;
    while (More() && p[i] != '|' && p[i] != ')') n->kids.push_back(ParseQuant());
    return n;
  }

  bool TryBrace(int& mn, int& mx) {
    size_t j = i + 1;
    auto num = [&](int& v) {
      size_t k = j;
      v = 0;
      while (j < p.size() && p[j] >= '0' && p[j] <= '9') v = v * 10 + (p[j++] - '0');
      return j > k;
    };
    if (!num(mn)) return false;
    mx = mn;
    if (j < p.size() && p[j] == ',') {
      ++j;
      if (!num(mx)) mx = -1;
    }
    if (j >= p.size() || p[j] != '}') return false;
    i = j + 1;
    return true;
  }

  NodeP ParseQuant() {
    NodeP a = ParseAtom();
    for (;;) {
      if (!More()) return a;
      int mn, mx;
      char c = p[i];
      if (c == '*') { mn = 0; mx = -1; ++i; }
      else if (c == '+') { mn = 1; mx = -1; ++i; }
      else if (c == '?') { mn = 0; mx = 1; ++i; }
      else if (c == '{') { if (!TryBrace(mn, mx)) return a; }
      else return a;
      auto r = std::make_unique<Node>();
      r->t = N_REP;
      r->mn = mn;
      r->mx = mx;
      if (More() && p[i] == '?') { r->greedy = false; ++i; }
      r->kids.push_back(std::move(a));
      a = std::move(r);
    }
  }

  NodeP MakeSet(const std::bitset<256>& b) {
    auto n = std::make_unique<Node>();
    n->t = N_SET;
    sets.push_back(b);
    n->set = int(sets.size()) - 1;
    return n;
  }

  NodeP ParseClass() {  // after '['
    std::bitset<256> b;
    bool neg = false;
    if (More() && p[i] == '^') { neg = true; ++i; }
    bool first = true;
    while (More() && (p[i] != ']' || first)) {
      first = false;
      int lo;
      if (p[i] == '\\') {
        ++i;
        if (!More()) Fail("bad escape");
        char e = p[i++];
        if (std::strchr("dwsDWS", e)) { ClassEscape(e, b); continue; }
        lo = LiteralEscape(e);
      } else {
        lo = (unsigned char)p[i++];
      }
      if (More() && p[i] == '-' && i + 1 < p.size() && p[i + 1] != ']') {
        ++i;
        int hi;
        if (p[i] == '\\') {
          ++i;
          hi = LiteralEscape(p[i++]);
        } else {
          hi = (unsigned char)p[i++];
        }
        for (int c = lo; c <= hi; ++c) b.set(size_t(c));
      } else {
        b.set(size_t(lo));
      }
    }
    if (!More()) Fail("unterminated class");
    ++i;  // ]
    if (neg) b = ~b;
    return MakeSet(b);
  }

  NodeP ParseAtom() {
    char c = p[i++];
    auto n = std::make_unique<Node>();
    switch (c) {
      case '(': {
        if (i < p.size() && p[i] == '?') {
          if (p.compare(i, 2, "?:") == 0) {
            i += 2;
            n->t = N_GROUP;
            n->idx = -1;
          } else if (p.compare(i, 2, "?=") == 0 || p.compare(i, 2, "?!") == 0) {
            n->t = N_LOOK;
            n->ahead = true;
            n->neg = p[i + 1] == '!';
            i += 2;
          } else if (p.compare(i, 3, "?<=") == 0 || p.compare(i, 3, "?<!") == 0) {
            n->t = N_LOOK;
            n->ahead = false;
            n->neg = p[i + 2] == '!';
            i += 3;
          } else {
            Fail("unsupported group");
          }
        } else {
          n->t = N_GROUP;
          n->idx = ++ngroups;
        }
        n->kids.push_back(ParseAlt());
        if (!More() || p[i] != ')') Fail("missing )");
        ++i;
        return n;
      }
      case '[': return ParseClass();
      case '.': n->t = N_ANY; return n;
      case '^': n->t = N_BOL; return n;
      case '$': n->t = N_EOL; return n;
      case '\\': {
        if (!More()) Fail("bad escape");
        char e = p[i++];
        if (std::strchr("dwsDWS", e)) {
          std::bitset<256> b;
          ClassEscape(e, b);
          return MakeSet(b);
        }
        if (e == 'b') { n->t = N_WORDB; return n; }
        if (e == 'B') { n->t = N_NWORDB; return n; }
        if (e >= '1' && e <= '9') { n->t = N_BACKREF; n->idx = e - '0'; return n; }
        n->t = N_CHAR;
        n->c = LiteralEscape(e);
        return n;
      }
      default:
        n->t = N_CHAR;
        n->c = (unsigned char)c;
        return n;
    }
  }
};

// width of a fixed-width node, -1 if variable
int Width(const Node& n) {
  switch (n.t) {
    case N_CHAR: case N_ANY: case N_SET: return 1;
    case N_SEQ: { int w = 0; for (auto& k : n.kids) { int x = Width(*k); if (x < 0) return -1; w += x; } return w; }
    case N_ALT: { int w = -2; for (auto& k : n.kids) { int x = Width(*k); if (x < 0) return -1; if (w == -2) w = x; else if (w != x) return -1; } return w < 0 ? 0 : w; }
    case N_GROUP: return Width(*n.kids[0]);
    case N_REP: { if (n.mn != n.mx) return -1; int x = Width(*n.kids[0]); return x < 0 ? -1 : x * n.mn; }
    default: return 0;  // assertions, empty
  }
}

struct Emitter {
  Regex::Prog& pr;
  std::vector<std::bitset<256>>& sets;

  static bool IsSingle(const Node& n) { return n.t == N_CHAR || n.t == N_ANY || n.t == N_SET; }

  int SetOf(const Node& n) {
    std::bitset<256> b;
    if (n.t == N_CHAR) b.set(n.c);
    else if (n.t == N_ANY) { b.set(); b.reset('\n'); }
    else b = sets[size_t(n.set)];
    sets.push_back(b);
    return int(sets.size()) - 1;
  }

  void Emit(const Node& n, std::vector<Inst>& code) {
    auto add = [&](Op op, int x = 0, int y = 0, unsigned char c = 0) { Inst i; i.op = op; i.x = x; i.y = y; i.c = c; code.push_back(i); return int(code.size()) - 1; };
    switch (n.t) {
      case N_EMPTY: return;
      case N_CHAR: add(CHAR, 0, 0, n.c); return;
      case N_ANY: add(ANYC); return;
      case N_SET: add(SETC, n.set); return;
      case N_SEQ: for (auto& k : n.kids) Emit(*k, code); return;
      case N_ALT: {
        std::vector<int> jumps;
        for (size_t k = 0; k < n.kids.size(); ++k) {
          if (k + 1 < n.kids.size()) {
            int sp = add(SPLIT);
            code[size_t(sp)].x = sp + 1;
            Emit(*n.kids[k], code);
            jumps.push_back(add(JMP));
            code[size_t(sp)].y = int(code.size());
          } else {
            Emit(*n.kids[k], code);
          }
        }
        for (int j : jumps) code[size_t(j)].x = int(code.size());
        return;
      }
      case N_GROUP:
        if (n.idx >= 0) add(SAVE, 2 * n.idx);
        Emit(*n.kids[0], code);
        if (n.idx >= 0) add(SAVE, 2 * n.idx + 1);
        return;
      case N_BOL: add(BOL); return;
      case N_EOL: add(EOL); return;
      case N_WORDB: add(WORDB); return;
      case N_NWORDB: add(NWORDB); return;
      case N_BACKREF: add(BACKREF, n.idx); return;
      case N_LOOK: {
        pr.subs.emplace_back();
        size_t k = pr.subs.size() - 1;
        std::vector<Inst> sub;
        Emit(*n.kids[0], sub);
        Inst m;
        m.op = MATCHI;
        sub.push_back(m);
        pr.subs[k] = std::move(sub);
        int w = n.ahead ? 0 : Width(*n.kids[0]);
        if (w < 0) throw std::runtime_error("regex: lookbehind needs a fixed width");
        Inst i;
        i.op = LOOK;
        i.x = int(k);
        i.y = (n.ahead ? 1 : 0) | (n.neg ? 2 : 0);
        i.z = w;
        code.push_back(i);
        return;
      }
      case N_REP: {
        const Node& body = *n.kids[0];
        if (IsSingle(body)) {
          Inst i;
          i.op = n.greedy ? REPG : REPL;
          i.x = SetOf(body);
          i.y = n.mn;
          i.z = n.mx;
          code.push_back(i);
          return;
        }
        for (int k = 0; k < n.mn; ++k) Emit(body, code);
        if (n.mx < 0) {
          int reg = pr.nregs++;
          int sp = add(SPLIT);
          int body_start = int(code.size());
          add(MARK, reg);
          Emit(body, code);
          int pg = add(PROGRESS, reg);
          add(JMP, sp);
          int end = int(code.size());
          code[size_t(pg)].y = end;
          if (n.greedy) { code[size_t(sp)].x = body_start; code[size_t(sp)].y = end; }
          else { code[size_t(sp)].x = end; code[size_t(sp)].y = body_start; }
        } else {
          std::vector<int> splits;
          for (int k = n.mn; k < n.mx; ++k) {
            int sp = add(SPLIT);
            splits.push_back(sp);
            if (n.greedy) code[size_t(sp)].x = sp + 1;
            else code[size_t(sp)].y = sp + 1;
            Emit(body, code);
          }
          for (int sp : splits) {
            if (n.greedy) code[size_t(sp)].y = int(code.size());
            else code[size_t(sp)].x = int(code.size());
          }
        }
        return;
      }
    }
  }
};

// first-byte analysis: returns nullable; accumulates into `f`
bool First(const Node& n, const std::vector<std::bitset<256>>& sets, std::bitset<256>& f) {
  switch (n.t) {
    case N_CHAR: f.set(n.c); return false;
    case N_ANY: { std::bitset<256> b; b.set(); b.reset('\n'); f |= b; return false; }
    case N_SET: f |= sets[size_t(n.set)]; return false;
    case N_SEQ: for (auto& k : n.kids) if (!First(*k, sets, f)) return false; return true;
    case N_ALT: { bool nl = false; for (auto& k : n.kids) nl |= First(*k, sets, f); return nl; }
    case N_GROUP: return First(*n.kids[0], sets, f);
    case N_REP: { bool nl = First(*n.kids[0], sets, f); return nl || n.mn == 0; }
    case N_BACKREF: f.set(); return true;
    default: return true;  // assertions and empty are transparent
  }
}

}  // namespace

// ------------------------------------------------------------------------------------------------------------------
Regex::Regex(const std::string& pattern, bool multiline) {
  prog_ = std::make_shared<Prog>();
  prog_->multiline = multiline;
  Parser ps(pattern, prog_->sets);
  NodeP root = ps.ParseAlt();
  if (ps.More()) throw std::runtime_error("regex: unbalanced ) in " + pattern);
  ngroups_ = ps.ngroups;
  Emitter em{*prog_, prog_->sets};
  em.Emit(*root, prog_->code);
  Inst m;
  m.op = MATCHI;
  prog_->code.push_back(m);
  prog_->nullable = First(*root, prog_->sets, prog_->first);
}
Regex::~Regex() = default;

bool Regex::Prog::Run(const std::vector<Inst>& cd, const std::string& s, int pc, int pos, std::vector<int>& caps, std::vector<int>& regs, bool must_end, int* endpos) const {
  thread_local std::vector<Frame> st;
  const size_t base = st.size();
  const int n = int(s.size());
  struct Guard {
    std::vector<Frame>& v;
    size_t b;
    ~Guard() { v.resize(b); }
  } guard{st, base};
  for (;;) {
    bool ok = true;
    const Inst& in = cd[size_t(pc)];
    switch (in.op) {
      case CHAR: if (pos < n && (unsigned char)s[size_t(pos)] == in.c) { ++pos; ++pc; } else ok = false; break;
      case ANYC: if (pos < n && s[size_t(pos)] != '\n') { ++pos; ++pc; } else ok = false; break;
      case SETC: if (pos < n && sets[size_t(in.x)][(unsigned char)s[size_t(pos)]]) { ++pos; ++pc; } else ok = false; break;
      case SPLIT: st.push_back({BR, in.y, pos, 0, 0}); pc = in.x; break;
      case JMP: pc = in.x; break;
      case SAVE: st.push_back({CAPF, 0, 0, in.x, caps[size_t(in.x)]}); caps[size_t(in.x)] = pos; ++pc; break;
      case BOL: if (pos == 0 || (multiline && s[size_t(pos - 1)] == '\n')) ++pc; else ok = false; break;
      case EOL:
        if (pos == n || (multiline ? s[size_t(pos)] == '\n' : (pos == n - 1 && s[size_t(pos)] == '\n'))) ++pc; else ok = false;
        break;
      case WORDB: case NWORDB: {
        bool a = pos > 0 && IsWord((unsigned char)s[size_t(pos - 1)]);
        bool b = pos < n && IsWord((unsigned char)s[size_t(pos)]);
        if ((a != b) == (in.op == WORDB)) ++pc; else ok = false;
        break;
      }
      case BACKREF: {
        int a = caps[size_t(2 * in.x)], b = caps[size_t(2 * in.x + 1)];
        if (a < 0 || b < 0) { ok = false; break; }
        int len = b - a;
        if (pos + len <= n && s.compare(size_t(pos), size_t(len), s, size_t(a), size_t(len)) == 0) { pos += len; ++pc; } else ok = false;
        break;
      }
      case MARK: st.push_back({REGF, 0, 0, in.x, regs[size_t(in.x)]}); regs[size_t(in.x)] = pos; ++pc; break;
      case PROGRESS: if (regs[size_t(in.x)] == pos) pc = in.y; else ++pc; break;
      case LOOK: {
        bool ahead = in.y & 1, neg = in.y & 2;
        bool res;
        if (ahead) {
          std::vector<int> c2 = caps, r2 = regs;
          int e;
          res = Run(subs[size_t(in.x)], s, 0, pos, c2, r2, false, &e);
        } else {
          int start = pos - in.z;
          if (start < 0) res = false;
          else {
            std::vector<int> c2 = caps, r2 = regs;
            int e;
            res = Run(subs[size_t(in.x)], s, 0, start, c2, r2, false, &e) && e == pos;
            // a fixed-width body ends at start + width; alternatives of equal width cannot differ
          }
        }
        if (res != neg) ++pc; else ok = false;
        break;
      }
      case REPG: {
        const auto& set = sets[size_t(in.x)];
        int cnt = 0;
        while ((in.z < 0 || cnt < in.z) && pos + cnt < n && set[(unsigned char)s[size_t(pos + cnt)]]) ++cnt;
        if (cnt < in.y) { ok = false; break; }
        if (cnt > in.y) st.push_back({REPGF, pc + 1, pos + cnt - 1, pos + in.y, 0});
        pos += cnt;
        ++pc;
        break;
      }
      case REPL: {
        const auto& set = sets[size_t(in.x)];
        int p = pos;
        for (int k = 0; k < in.y; ++k) {
          if (p < n && set[(unsigned char)s[size_t(p)]]) ++p; else { ok = false; break; }
        }
        if (!ok) break;
        int rem = in.z < 0 ? -1 : in.z - in.y;
        if (rem != 0) st.push_back({REPLF, pc + 1, p, rem, in.x});
        pos = p;
        ++pc;
        break;
      }
      case MATCHI:
        if (must_end && pos != n) { ok = false; break; }
        *endpos = pos;
        return true;
    }
    if (ok) continue;
    // backtrack
    bool resumed = false;
    while (st.size() > base) {
      Frame f = st.back();
      st.pop_back();
      if (f.kind == CAPF) { caps[size_t(f.a)] = f.b; continue; }
      if (f.kind == REGF) { regs[size_t(f.a)] = f.b; continue; }
      if (f.kind == BR) { pc = f.pc; pos = f.pos; resumed = true; break; }
      if (f.kind == REPGF) {
        if (f.pos > f.a) st.push_back({REPGF, f.pc, f.pos - 1, f.a, 0});
        pc = f.pc;
        pos = f.pos;
        resumed = true;
        break;
      }
      if (f.kind == REPLF) {
        int p = f.pos;
        if (p < n && sets[size_t(f.b)][(unsigned char)s[size_t(p)]]) {
          int rem = f.a < 0 ? -1 : f.a - 1;
          if (rem != 0) st.push_back({REPLF, f.pc, p + 1, rem, f.b});
          pc = f.pc;
          pos = p + 1;
          resumed = true;
          break;
        }
        continue;
      }
    }
    if (!resumed) return false;
  }
}

bool Regex::MatchAt(const std::string& s, size_t pos, Match& m) const {
  if (pos > s.size()) return false;
  std::vector<int> caps(size_t(2 * (ngroups_ + 1)), -1), regs(size_t(prog_->nregs), -1);
  int e;
  if (!prog_->Run(prog_->code, s, 0, int(pos), caps, regs, false, &e)) return false;
  caps[0] = int(pos);
  caps[1] = e;
  m.g = std::move(caps);
  return true;
}

bool Regex::FullMatch(const std::string& s, Match& m) const {
  std::vector<int> caps(size_t(2 * (ngroups_ + 1)), -1), regs(size_t(prog_->nregs), -1);
  int e;
  if (!prog_->Run(prog_->code, s, 0, 0, caps, regs, true, &e)) return false;
  caps[0] = 0;
  caps[1] = e;
  m.g = std::move(caps);
  return true;
}

bool Regex::Search(const std::string& s, size_t pos, Match& m) const {
  const int n = int(s.size());
  std::vector<int> caps(size_t(2 * (ngroups_ + 1)), -1), regs(size_t(prog_->nregs), -1);
  for (int p = int(pos); p <= n; ++p) {
    if (!prog_->nullable) {
      // skip to a byte that can start a match
      while (p < n && !prog_->first[(unsigned char)s[size_t(p)]]) ++p;
      if (p >= n) return false;
    }
    std::fill(caps.begin(), caps.end(), -1);
    std::fill(regs.begin(), regs.end(), -1);
    int e;
    if (prog_->Run(prog_->code, s, 0, p, caps, regs, false, &e)) {
      caps[0] = p;
      caps[1] = e;
      m.g = std::move(caps);
      return true;
    }
  }
  return false;
}

std::vector<Match> Regex::FindAll(const std::string& s, size_t pos) const {
  std::vector<Match> out;
  Match m;
  while (pos <= s.size() && Search(s, pos, m)) {
    out.push_back(m);
    pos = size_t(m.end() > m.start() ? m.end() : m.end() + 1);
  }
  return out;
}

std::string Regex::Sub(const std::string& s, const std::function<std::string(const Match&)>& fn, int count, int* nsub) const {
  std::string out;
  size_t pos = 0, last = 0;
  int n = 0;
  Match m;
  while (pos <= s.size() && (count == 0 || n < count) && Search(s, pos, m)) {
    out.append(s, last, size_t(m.start()) - last);
    out += fn(m);
    last = size_t(m.end());
    pos = m.end() > m.start() ? size_t(m.end()) : size_t(m.end()) + 1;
    if (m.end() == m.start() && size_t(m.end()) < s.size()) { out.push_back(s[size_t(m.end())]); last = size_t(m.end()) + 1; }
    ++n;
  }
  if (last < s.size()) out.append(s, last, std::string::npos);
  if (nsub) *nsub = n;
  return out;
}

std::string Esc(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    if (!IsWord(c)) o.push_back('\\');
    o.push_back(char(c));
  }
  return o;
}

}  // namespace pyre
