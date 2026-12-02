// portsetup - port de tools\deko3d_glsl.py::convert (banjo-nx deko3d renderer, secao 5). Ver glslconv.h.
//
// O que muda no texto do SPIRV-Cross:
//  - texturas/samplers em tabelas descritoras viram handles sem-bind (dkh) ou, nos shaders do jogo, texturas ligadas a
//    slots (dk_tex_bN) quando as palavras vem direto do UBO g_UboShared;
//  - UBOs: set k -> binding do mapa; push constants -> UBO std140 no binding 5;
//  - SSBOs na ordem (set, binding); set 15 = janela de enderecos (binding 15);
//  - constantes de especializacao viram #ifndef SPIRV_CROSS_CONSTANT_ID_n; gl_VertexIndex -> gl_VertexID;
//  - entradas de vertice renumeradas (o uam so aceita 0..15).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "glslconv.h"

#include <algorithm>
#include <regex>
#include <set>
#include <tuple>
#include <vector>

namespace ps {
namespace {

constexpr int kPushUboBinding = 5;
constexpr int kRawWindowSet = 15;

[[noreturn]] void Nao(const std::string& m) { throw GlslNaoSuportado{m}; }

std::string Strip(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return s.substr(a, b - a);
}
std::string LStrip(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace((unsigned char)s[a])) ++a;
  return s.substr(a);
}
bool IsWord(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

std::string ReplaceAll(std::string s, const std::string& de, const std::string& para) {
  size_t p = 0;
  while ((p = s.find(de, p)) != std::string::npos) { s.replace(p, de.size(), para); p += para.size(); }
  return s;
}

std::vector<std::string> SplitLines(const std::string& t) {
  std::vector<std::string> r;
  size_t a = 0;
  while (true) {
    const size_t p = t.find('\n', a);
    if (p == std::string::npos) { r.push_back(t.substr(a)); break; }
    r.push_back(t.substr(a, p - a));
    a = p + 1;
  }
  return r;
}
std::string Join(const std::vector<std::string>& v) {
  std::string r;
  for (size_t i = 0; i < v.size(); ++i) { if (i) r += '\n'; r += v[i]; }
  return r;
}

// Indice do fecha-colchete/parentese que fecha o de open_index.
size_t Matching(const std::string& t, size_t open_index, char o, char c) {
  int depth = 0;
  for (size_t i = open_index; i < t.size(); ++i) {
    if (t[i] == o) ++depth;
    else if (t[i] == c && --depth == 0) return i;
  }
  Nao(std::string("unbalanced ") + o + c + " at " + std::to_string(open_index));
}

std::string StripNonuniform(const std::string& text) {
  const std::string key = "nonuniformEXT(";
  std::string out;
  size_t i = 0;
  while (true) {
    const size_t j = text.find(key, i);
    if (j == std::string::npos) { out += text.substr(i); return out; }
    out += text.substr(i, j - i);
    const size_t close = Matching(text, j + key.size() - 1, '(', ')');
    out += "(" + text.substr(j + key.size(), close - (j + key.size())) + ")";
    i = close + 1;
  }
}

// Para `NOME[expr]` com NOME terminando em name_end: (expr, indice depois de ']').
bool ArrayIndex(const std::string& t, size_t name_end, std::string& expr, size_t& after) {
  size_t k = name_end;
  while (k < t.size() && t[k] == ' ') ++k;
  if (k >= t.size() || t[k] != '[') return false;
  const size_t close = Matching(t, k, '[', ']');
  expr = t.substr(k + 1, close - k - 1);
  after = close + 1;
  return true;
}

// A mascara do indice do descritor do Renut (& 0x03FFFFFF) tirada de um indice usado sem sampler.
std::string StripIndexMask(const std::string& expr) {
  std::string e = Strip(expr);
  for (int rep = 0; rep < 4; ++rep) {
    while (!e.empty() && e[0] == '(' && Matching(e, 0, '(', ')') == e.size() - 1) e = Strip(e.substr(1, e.size() - 2));
    static const std::string suf = "67108863u";
    if (e.size() < suf.size() || e.compare(e.size() - suf.size(), suf.size(), suf) != 0) break;
    std::string left = e.substr(0, e.size() - suf.size());
    size_t b = left.size();
    while (b > 0 && std::isspace((unsigned char)left[b - 1])) --b;
    if (b == 0 || left[b - 1] != '&') break;
    left = Strip(left.substr(0, b - 1));
    int depth = 0;
    bool balanced = true;
    for (char c : left) {
      depth += (c == '(' || c == '[');
      depth -= (c == ')' || c == ']');
      if (depth < 0) balanced = false;
    }
    if (!balanced || depth != 0) break;
    e = left;
  }
  return e;
}

// Offset em bytes (em SharedConstants = UBO g_UboShared) de uma palavra de textura/sampler lida como esta, ou -1.
int SharedWordOffset(const std::string& expr, const std::map<std::string, std::string>& temps) {
  static const std::regex re(R"(^g_UboShared\.v\[(\d+)u?\]\.([xyzw])$)");
  std::string e = StripIndexMask(expr);
  for (int k = 0; k < 3; ++k) {
    auto it = temps.find(e);
    if (it == temps.end()) break;
    e = StripIndexMask(it->second);
  }
  std::smatch m;
  if (!std::regex_match(e, m, re)) return -1;
  return std::stoi(m[1]) * 16 + int(std::string("xyzw").find(m[2].str()[0])) * 4;
}

struct Ssbo {
  size_t start, end;
  int set, binding;
  std::string quals, name, body, var, arr;
  int count;
};

// layout(set = S, binding = B, std430) [quals]buffer NAME\n{ body \n} VAR[N];  (todas, sem sobrepor)
std::vector<Ssbo> AcharSsbos(const std::string& text) {
  static const std::regex head(R"(layout\(set = (\d+), binding = (\d+), std430\) ((?:readonly |writeonly |restrict )*)buffer (\w+)\n\{)");
  static const std::regex tail(R"(\n\} (\w+)(\[(\d+)\])?;)");
  std::vector<Ssbo> r;
  size_t pos = 0;
  while (pos < text.size()) {
    std::smatch h;
    if (!std::regex_search(text.cbegin() + long(pos), text.cend(), h, head, pos ? std::regex_constants::match_prev_avail : std::regex_constants::match_default)) break;
    const size_t hs = pos + size_t(h.position(0)), he = hs + size_t(h.length(0));
    std::smatch t;
    if (!std::regex_search(text.cbegin() + long(he), text.cend(), t, tail)) { pos = he; continue; }
    Ssbo s;
    s.start = hs;
    s.end = he + size_t(t.position(0)) + size_t(t.length(0));
    s.set = std::stoi(h[1]);
    s.binding = std::stoi(h[2]);
    // O Python guarda so a ultima repeticao do grupo (readonly |writeonly |restrict )*.
    const std::string all = h[3];
    size_t last = 0;
    for (size_t k = 0; k < all.size(); ++k)
      if (all[k] == ' ' && k + 1 < all.size()) last = k + 1;
    s.quals = all.substr(last);
    s.name = h[4];
    s.body = text.substr(he, size_t(t.position(0)));
    s.var = t[1];
    s.arr = t[2];
    s.count = t[3].matched ? std::stoi(t[3]) : 0;
    r.push_back(s);
    pos = s.end;
  }
  return r;
}

}  // namespace

std::string ConverterGlslDeko(const std::string& vk_glsl, const std::string& stage, const std::map<int, int>& ubo_map, bool bound) {
  static const std::map<std::string, std::string> kSamplerOf = {
      {"texture1D", "sampler1D"}, {"texture2D", "sampler2D"}, {"texture3D", "sampler3D"}, {"textureCube", "samplerCube"},
      {"texture2DArray", "sampler2DArray"}, {"textureCubeArray", "samplerCubeArray"}, {"texture2DMS", "sampler2DMS"},
      {"texture2DMSArray", "sampler2DMSArray"}, {"texture1DArray", "sampler1DArray"}, {"utexture2D", "usampler2D"},
      {"itexture2D", "isampler2D"}, {"utexture3D", "usampler3D"}, {"utexture2DMS", "usampler2DMS"}};
  const std::string src = ReplaceAll(vk_glsl, "\r\n", "\n");
  std::string text = src;
  std::map<std::string, std::string> temps;
  {
    static const std::regex re(R"(^\s*uint (_\d+) = ([^;]+);)");
    for (const auto& l : SplitLines(src)) {
      std::smatch m;
      if (std::regex_search(l, m, re)) temps[m[1]] = Strip(m[2]);
    }
  }

  // Convencao do Python: dict de ligacoes (tipo de sampler, palavra da textura, palavra do sampler ou -1) -> binding.
  std::map<std::tuple<std::string, int, int>, int> bindings;
  auto bind = [&](const std::string& stype, int t_off, int s_off) -> std::string {
    const auto key = std::make_tuple(stype, t_off, s_off);
    auto it = bindings.find(key);
    if (it == bindings.end()) {
      if (bindings.size() >= 32) return "";
      it = bindings.emplace(key, int(bindings.size())).first;
    }
    return "dk_tex_b" + std::to_string(it->second);
  };

  // ---- tabelas de textura e sampler
  std::map<std::string, std::string> textures;  // nome -> tipo de sampler
  std::vector<std::string> texture_order;
  std::set<std::string> samplers;
  {
    static const std::regex re(R"(^layout\(set = (\d+), binding = (\d+)\) uniform (\w+) (\w+)(\[\d*\])?;$)");
    std::vector<std::string> lines = SplitLines(text), kept;
    for (size_t i = 0; i < lines.size(); ++i) {
      std::smatch m;
      if (i + 1 < lines.size() && std::regex_match(lines[i], m, re)) {
        const std::string typ = m[3], name = m[4];
        if (typ == "sampler") { samplers.insert(name); continue; }
        auto it = kSamplerOf.find(typ);
        if (it != kSamplerOf.end()) {
          if (!textures.count(name)) texture_order.push_back(name);
          textures[name] = it->second;
          continue;
        }
        if (typ.rfind("sampler", 0) == 0 || typ.rfind("image", 0) == 0) Nao("combined sampler or image declaration " + typ + " " + name);
        Nao("unknown uniform declaration " + typ + " " + name);
      }
      kept.push_back(lines[i]);
    }
    text = Join(kept);
  }
  text = StripNonuniform(text);

  if (!textures.empty()) {
    // sampler2D(T[t], S[s]) -> sampler2D(dkh(t, s))
    static const std::regex ctor(R"(\b(u|i)?sampler(1D|2D|3D|Cube|2DArray|CubeArray|2DMS|2DMSArray|1DArray)\()");
    size_t pos = 0;
    std::string out;
    while (true) {
      std::smatch m;
      if (!std::regex_search(text.cbegin() + long(pos), text.cend(), m, ctor, pos ? std::regex_constants::match_prev_avail : std::regex_constants::match_default)) {
        out += text.substr(pos);
        break;
      }
      const size_t ms = pos + size_t(m.position(0)), me = ms + size_t(m.length(0));
      const size_t open_i = me - 1;
      const size_t close_i = Matching(text, open_i, '(', ')');
      const std::string inner = text.substr(open_i + 1, close_i - open_i - 1);
      // tm = re.match(r'\s*(\w+)\s*\[', inner)
      size_t a = 0;
      while (a < inner.size() && std::isspace((unsigned char)inner[a])) ++a;
      size_t b = a;
      while (b < inner.size() && IsWord(inner[b])) ++b;
      size_t c = b;
      while (c < inner.size() && std::isspace((unsigned char)inner[c])) ++c;
      const bool tm = b > a && c < inner.size() && inner[c] == '[';
      if (tm && textures.count(inner.substr(a, b - a))) {
        std::string t_expr;
        size_t after;
        if (!ArrayIndex(inner, b, t_expr, after)) Nao("sampler constructor with a malformed texture index: " + inner.substr(0, 80));
        std::string rest = LStrip(inner.substr(after));
        if (rest.empty() || rest[0] != ',') Nao("sampler constructor without a sampler: " + inner.substr(0, 80));
        rest = LStrip(rest.substr(1));
        size_t sa = 0;
        while (sa < rest.size() && IsWord(rest[sa])) ++sa;
        size_t sc = sa;
        while (sc < rest.size() && std::isspace((unsigned char)rest[sc])) ++sc;
        if (sa == 0 || sc >= rest.size() || rest[sc] != '[' || !samplers.count(rest.substr(0, sa)))
          Nao("sampler constructor with a non-table sampler: " + inner.substr(0, 80));
        std::string s_expr;
        size_t s_after;
        if (!ArrayIndex(rest, sa, s_expr, s_after)) Nao("sampler constructor with a malformed sampler index: " + inner.substr(0, 80));
        if (!Strip(rest.substr(s_after)).empty()) Nao("unexpected sampler constructor arguments: " + inner.substr(0, 80));
        out += text.substr(pos, ms - pos);
        std::string var;
        if (bound) {
          const int t_off = SharedWordOffset(t_expr, temps), s_off = SharedWordOffset(s_expr, temps);
          if (t_off >= 0 && s_off >= 0) var = bind(m.str(0).substr(0, m.length(0) - 1), t_off, s_off);
        }
        out += !var.empty() ? var : m.str(0) + "dkh(" + t_expr + ", " + s_expr + "))";
        pos = close_i + 1;
      } else {
        out += text.substr(pos, close_i + 1 - pos);
        pos = close_i + 1;
      }
    }
    text = out;

    // T[t] usada sozinha (texelFetch, textureSize...) -> sampler2D(uvec2(t, 0u))
    pos = 0;
    out.clear();
    while (pos < text.size()) {
      // proximo identificador que seja uma tabela de textura
      size_t i = pos;
      bool achou = false;
      while (i < text.size()) {
        if (IsWord(text[i])) {
          size_t j = i;
          while (j < text.size() && IsWord(text[j])) ++j;
          const std::string w = text.substr(i, j - i);
          if (textures.count(w)) {
            std::string expr;
            size_t after;
            if (!ArrayIndex(text, j, expr, after)) Nao("texture table " + w + " used without an index");
            out += text.substr(pos, i - pos);
            std::string var;
            if (bound) {
              const int t_off = SharedWordOffset(expr, temps);
              if (t_off >= 0) var = bind(textures[w], t_off, -1);
            }
            out += !var.empty() ? var : textures[w] + "(uvec2(uint(" + StripIndexMask(expr) + "), 0u))";
            pos = after;
            achou = true;
            break;
          }
          i = j;
        } else {
          ++i;
        }
      }
      if (!achou) { out += text.substr(pos); pos = text.size(); }
    }
    text = out;
  }
  for (const auto& s : samplers) {
    // \bNOME\b em text
    size_t p = 0;
    while ((p = text.find(s, p)) != std::string::npos) {
      const bool l = p == 0 || !IsWord(text[p - 1]), r = p + s.size() >= text.size() || !IsWord(text[p + s.size()]);
      if (l && r) Nao("sampler table " + s + " used outside a sampler constructor");
      p += s.size();
    }
  }

  // ---- push constants -> UBO std140
  {
    static const std::regex re(R"(^layout\(push_constant, std430\) uniform (\w+))");
    std::vector<std::string> lines = SplitLines(text);
    int n_push = 0;
    for (auto& l : lines) {
      std::smatch m;
      if (std::regex_search(l, m, re)) {
        l = "layout(std140, binding = " + std::to_string(kPushUboBinding) + ") uniform " + m[1].str() + l.substr(size_t(m.length(0)));
        ++n_push;
      }
    }
    text = Join(lines);
    if (n_push) {
      // std430 e std140 diferem para arrays de escalares/2-vetores e structs: recusa isso num bloco push.
      const std::string h = "layout(std140, binding = " + std::to_string(kPushUboBinding) + ") uniform ";
      const size_t a = text.find(h);
      if (a != std::string::npos) {
        static const std::regex hdr(R"(^layout\(std140, binding = 5\) uniform \w+\n\{\n)");
        std::smatch m;
        std::string resto = text.substr(a);
        if (std::regex_search(resto, m, hdr)) {
          const size_t ini = size_t(m.length(0));
          const size_t fim = resto.find("\n}", ini);
          if (fim != std::string::npos) {
            static const std::regex mem(R"(^\s*(?:layout\(offset = \d+\) )?(\w+) \w+(\[\d+\])?;)");
            for (const auto& line : SplitLines(resto.substr(ini, fim - ini))) {
              std::smatch lm;
              if (!std::regex_search(line, lm, mem)) Nao("push constant member not understood: " + Strip(line));
              const std::string ty = lm[1];
              if (lm[2].matched && (ty == "float" || ty == "uint" || ty == "int" || ty == "vec2" || ty == "uvec2" || ty == "ivec2" || ty == "bool"))
                Nao("push constant array with a std430-only stride: " + Strip(line));
            }
          }
        }
      }
    }
  }

  // ---- UBOs
  {
    static const std::regex re(R"(layout\(set = (\d+), binding = (\d+), std140\) uniform)");
    std::string out;
    size_t pos = 0;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) {
      const int s = std::stoi((*it)[1]), b = std::stoi((*it)[2]);
      auto mp = ubo_map.find(s);
      if (b != 0 || mp == ubo_map.end())
        Nao("constant buffer at set " + std::to_string(s) + " binding " + std::to_string(b) + " has no UBO binding (--ubo-map)");
      out += text.substr(pos, size_t(it->position(0)) - pos);
      out += "layout(binding = " + std::to_string(mp->second) + ", std140) uniform";
      pos = size_t(it->position(0)) + size_t(it->length(0));
    }
    out += text.substr(pos);
    text = out;
  }

  // ---- componente de um vetor do UBO escolhido em tempo de execucao: o uam compila NAME.v[a][b] com b nao constante
  // como a carga do componente x do vetor em que o offset cai. O vetor e carregado inteiro e o componente escolhido nele.
  std::set<std::string> picks;
  {
    static const std::regex blk(R"(uniform \w+\n\{\n\s*(u?vec4|ivec4) v\[\d+\];\n\} (\w+);)");
    std::map<std::string, std::string> vec_blocks;
    std::vector<std::string> nomes;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), blk); it != std::sregex_iterator(); ++it) {
      if (!vec_blocks.count((*it)[2])) nomes.push_back((*it)[2]);
      vec_blocks[(*it)[2]] = (*it)[1];
    }
    if (!vec_blocks.empty()) {
      std::string alt;
      for (const auto& n : nomes) alt += (alt.empty() ? "" : "|") + std::regex_replace(n, std::regex(R"([.^$|()\[\]{}*+?\\])"), R"(\$&)");
      const std::regex nm("\\b(" + alt + ")\\.v\\[");
      static const std::regex digitos(R"(\d+u?)");
      size_t pos = 0;
      std::string out;
      while (true) {
        std::smatch m;
        if (!std::regex_search(text.cbegin() + long(pos), text.cend(), m, nm, pos ? std::regex_constants::match_prev_avail : std::regex_constants::match_default)) {
          out += text.substr(pos);
          break;
        }
        const size_t ms = pos + size_t(m.position(0)), me = ms + size_t(m.length(0));
        const size_t first_open = me - 1;
        const size_t first_close = Matching(text, first_open, '[', ']');
        const size_t k = first_close + 1;
        if (k < text.size() && text[k] == '[') {
          const size_t second_close = Matching(text, k, '[', ']');
          const std::string comp = Strip(text.substr(k + 1, second_close - k - 1));
          if (!std::regex_match(comp, digitos)) {
            const std::string vtype = vec_blocks[m[1]];
            picks.insert(vtype);
            out += text.substr(pos, ms - pos);
            out += "dk_pick_" + vtype + "(" + text.substr(ms, first_close + 1 - ms) + ", uint(" + comp + "))";
            pos = second_close + 1;
            continue;
          }
        }
        out += text.substr(pos, first_close + 1 - pos);
        pos = first_close + 1;
      }
      text = out;
    }
  }
  if (!picks.empty()) {
    static const std::map<std::string, std::string> scalar = {{"vec4", "float"}, {"uvec4", "uint"}, {"ivec4", "int"}};
    std::string helpers;
    for (const auto& t : picks) helpers += scalar.at(t) + " dk_pick_" + t + "(" + t + " v, uint i) { return v[i]; }\n";
    const size_t at = text.find("\nvoid main()");
    if (at == std::string::npos) Nao("no main() for the component pick helpers");
    text = text.substr(0, at + 1) + helpers + text.substr(at + 1);
  }

  // ---- storage buffers
  {
    const std::vector<Ssbo> all = AcharSsbos(text);
    std::vector<size_t> ordem(all.size());
    for (size_t i = 0; i < ordem.size(); ++i) ordem[i] = i;
    std::sort(ordem.begin(), ordem.end(), [&](size_t a, size_t b) { return std::make_tuple(all[a].set, all[a].binding, all[a].start) < std::make_tuple(all[b].set, all[b].binding, all[b].start); });
    std::map<std::pair<int, int>, int> slots;
    int next_slot = 0;
    for (size_t k : ordem) {
      const Ssbo& s = all[k];
      if (s.set == kRawWindowSet) { slots[{s.set, s.binding}] = s.binding; continue; }  // 15 e o buffer do memexport (14): fixos
      slots[{s.set, s.binding}] = next_slot;
      // "o primeiro" com esse (set, binding), como o [0] do Python
      const Ssbo* first = nullptr;
      for (const auto& x : all) if (x.set == s.set && x.binding == s.binding) { first = &x; break; }
      next_slot += first->count ? first->count : 1;
    }
    if (next_slot > 15) Nao(std::to_string(next_slot) + " storage buffers");
    std::string out;
    size_t pos = 0;
    for (const auto& s : all) {
      out += text.substr(pos, s.start - pos);
      out += "layout(binding = " + std::to_string(slots[{s.set, s.binding}]) + ", std430) " + s.quals + "buffer " + s.name + "\n{" + s.body +
             "\n} " + s.var + s.arr + ";";
      pos = s.end;
    }
    out += text.substr(pos);
    text = out;
  }

  // ---- constantes de especializacao
  {
    static const std::regex re(R"(^layout\(constant_id = (\d+)\) const (\w+) (\w+) = ([^;]+);)");
    std::vector<std::string> lines = SplitLines(text);
    std::vector<std::string> out;
    for (auto& l : lines) {
      std::smatch m;
      if (std::regex_search(l, m, re)) {
        const std::string n = m[1];
        std::string r = "#ifndef SPIRV_CROSS_CONSTANT_ID_" + n + "\n#define SPIRV_CROSS_CONSTANT_ID_" + n + " " + m[4].str() + "\n#endif\nconst " +
                        m[2].str() + " " + m[3].str() + " = SPIRV_CROSS_CONSTANT_ID_" + n + ";" + l.substr(size_t(m.length(0)));
        out.push_back(r);
      } else {
        out.push_back(l);
      }
    }
    text = Join(out);
  }

  // ---- builtins
  text = std::regex_replace(text, std::regex(R"(\bgl_VertexIndex\b)"), "gl_VertexID");
  text = std::regex_replace(text, std::regex(R"(\bgl_InstanceIndex\b)"), "gl_InstanceID");
  for (const char* bad : {"gl_BaseInstance", "gl_BaseVertex", "subpassInput", "spirv_instruction", "buffer_reference", "push_constant",
                          "layout(set =", "GL_EXT_buffer_reference", "gl_DrawID"})
    if (text.find(bad) != std::string::npos) Nao(std::string(bad) + " remains");

  // ---- entradas de vertice: o frontend do uam so aceita locations 0..15; renumeradas em ordem.
  std::vector<int> vin;
  if (stage == "vert") {
    static const std::regex re(R"(^layout\(location = (\d+)\) in (\w+) (\w+)(\[\d+\])?;)");
    std::vector<std::string> lines = SplitLines(text);
    std::vector<std::smatch> dummy;
    for (const auto& l : lines) {
      std::smatch m;
      if (std::regex_search(l, m, re)) {
        if (m[4].matched) Nao("vertex input array");
        vin.push_back(std::stoi(m[1]));
      }
    }
    std::sort(vin.begin(), vin.end());
    if (vin.size() > 16) Nao(std::to_string(vin.size()) + " vertex inputs");
    std::map<int, int> new_of;
    for (size_t i = 0; i < vin.size(); ++i) new_of[vin[i]] = int(i);  // (duplicados: o ultimo vence, como o dict do Python)
    for (auto& l : lines) {
      std::smatch m;
      if (std::regex_search(l, m, re))
        l = "layout(location = " + std::to_string(new_of[std::stoi(m[1])]) + ") in " + m[2].str() + " " + m[3].str() + ";" + l.substr(size_t(m.length(0)));
    }
    text = Join(lines);
  }

  // ---- o que o back end liga para este shader (a linha banjo-dk)
  uint32_t ubo_mask = 0, ssbo_mask = 0;
  {
    static const std::regex re(R"(layout\((?:std140, )?binding = (\d+)(?:, std140)?\) uniform)");
    for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) ubo_mask |= 1u << std::stoi((*it)[1]);
    static const std::regex head(R"(layout\(binding = (\d+), std430\) (?:\w+ )*buffer \w+\n\{)");
    static const std::regex tail(R"(\n\} \w+(?:\[(\d+)\])?;)");
    size_t pos = 0;
    while (pos < text.size()) {
      std::smatch h;
      if (!std::regex_search(text.cbegin() + long(pos), text.cend(), h, head, pos ? std::regex_constants::match_prev_avail : std::regex_constants::match_default)) break;
      const size_t he = pos + size_t(h.position(0)) + size_t(h.length(0));
      std::smatch t;
      if (!std::regex_search(text.cbegin() + long(he), text.cend(), t, tail)) { pos = he; continue; }
      const int cnt = t[1].matched ? std::stoi(t[1]) : 1;
      for (int k = 0; k < cnt; ++k) ssbo_mask |= 1u << (std::stoi(h[1]) + k);
      pos = he + size_t(t.position(0)) + size_t(t.length(0));
    }
  }
  const bool bindless = !textures.empty() && (text.find("dkh(") != std::string::npos || text.find("uvec2(uint(") != std::string::npos);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "// banjo-dk ubo=0x%x ssbo=0x%x tex=%d", ubo_mask, ssbo_mask, bindless ? 1 : 0);
  std::string meta = buf;
  if (!vin.empty()) {
    meta += " vin=";
    for (size_t i = 0; i < vin.size(); ++i) meta += (i ? "," : "") + std::to_string(vin[i]);
  }
  std::vector<std::pair<int, std::tuple<std::string, int, int>>> por_binding;
  for (const auto& kv : bindings) por_binding.push_back({kv.second, kv.first});
  std::sort(por_binding.begin(), por_binding.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  if (!por_binding.empty()) {
    // texturas ligadas: binding:palavra da textura:palavra do sampler (offsets em bytes em SharedConstants; 65535 = sem sampler)
    meta += " texb=";
    for (size_t i = 0; i < por_binding.size(); ++i) {
      const auto& k = por_binding[i].second;
      meta += (i ? "," : "") + std::to_string(por_binding[i].first) + ":" + std::to_string(std::get<1>(k)) + ":" +
              std::to_string(std::get<2>(k) < 0 ? 65535 : std::get<2>(k));
    }
  }

  // ---- extensoes
  std::vector<std::string> lines = SplitLines(text), kept;
  static const char* dropped[] = {"GL_EXT_nonuniform_qualifier", "GL_EXT_samplerless_texture_functions", "GL_EXT_spirv_intrinsics",
                                  "GL_EXT_scalar_block_layout"};
  for (const auto& l : lines) {
    bool drop = false;
    for (const char* e : dropped)
      if (l.rfind(std::string("#extension ") + e, 0) == 0) drop = true;
    if (!drop) kept.push_back(l);
  }
  if (kept.empty() || kept[0].rfind("#version", 0) != 0) Nao("no #version line");
  std::vector<std::string> extra = {meta};
  if (bindless) {
    extra.push_back("#extension GL_ARB_bindless_texture : require");
    if (bound) {
      // Shaders do jogo: o renderer escreve as palavras de sampler com o id no bit 20 e as de textura com flags acima do
      // bit 20 (escala de resolucao): a forma mascarada, que o tradutor do Ryujinx tambem segue ate o buffer constante.
      extra.push_back("#define dkh(t, s) uvec2((uint(t) & 0xFFFFFu) | (uint(s) & 0xFFF00000u), 0u)");
    } else {
      extra.push_back("#define dkh(t, s) uvec2(uint(t) | (uint(s) << 20u), 0u)");
    }
  }
  for (const auto& p : por_binding) extra.push_back("layout(binding = " + std::to_string(p.first) + ") uniform " + std::get<0>(p.second) + " dk_tex_b" + std::to_string(p.first) + ";");
  kept.insert(kept.begin() + 1, extra.begin(), extra.end());
  return Join(kept);
}

}  // namespace ps
