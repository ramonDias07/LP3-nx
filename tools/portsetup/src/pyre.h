// portsetup - a small backtracking regex engine with the semantics of Python's `re` for the patterns the ported GLSL / HLSL
// tools use (greedy and lazy quantifiers, groups, alternation, classes, anchors, \b, lookahead, fixed-width lookbehind,
// back references). Leftmost match, alternatives in order, like Python: a ported pattern gives the same match.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <bitset>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pyre {

struct Match {
  std::vector<int> g;  // start,end pairs; -1 = group did not take part
  int start(int i = 0) const { return g[size_t(2 * i)]; }
  int end(int i = 0) const { return g[size_t(2 * i + 1)]; }
  bool has(int i) const { return size_t(2 * i + 1) < g.size() && g[size_t(2 * i)] >= 0; }
  // The group's text; "" when it did not take part (Python's None is falsy like "": the ported code only tests truth).
  std::string str(const std::string& s, int i = 0) const { return has(i) ? s.substr(size_t(start(i)), size_t(end(i) - start(i))) : std::string(); }
};

struct Inst;
class Regex {
 public:
  struct Prog;
  explicit Regex(const std::string& pattern, bool multiline = false);
  ~Regex();
  Regex(const Regex&) = delete;
  Regex& operator=(const Regex&) = delete;
  bool Search(const std::string& s, size_t pos, Match& m) const;   // pattern.search(s, pos)
  bool MatchAt(const std::string& s, size_t pos, Match& m) const;  // pattern.match(s, pos)
  bool FullMatch(const std::string& s, Match& m) const;            // pattern.fullmatch(s)
  std::vector<Match> FindAll(const std::string& s, size_t pos = 0) const;  // finditer
  // re.sub with a function: count 0 = all. `n` receives the number of substitutions.
  std::string Sub(const std::string& s, const std::function<std::string(const Match&)>& fn, int count = 0, int* n = nullptr) const;
  int groups() const { return ngroups_; }

 private:

  std::shared_ptr<Prog> prog_;
  int ngroups_ = 0;
};

// re.escape for the characters the ported patterns embed (names, dots, brackets...).
std::string Esc(const std::string& s);

}  // namespace pyre
