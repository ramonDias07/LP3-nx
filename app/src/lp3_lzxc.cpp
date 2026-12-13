// lp3-nx (2026-12-11, zh T2): LZX compressor for one block of a UE3 fully compressed package (Lost Planet 3
// Startup*.xxx: 128 KB blocks, each its own XMemCompress stream, window 2^17). lp3_zh.cpp uses it to rebuild, on the
// Switch, the blocks chinese.dat changes; the other blocks are copied from the player's disc file.
//
// A line-for-line port of traducao-zh/ferramentas/lp3pkg/lzxc17.py (itself LP2's lzxc.py with the slot count and the
// block trailer changed). It must give the SAME bytes: chinese.dat stores the CRC-32 of the whole rebuilt file, which
// build_dat_lp3.py computed with the Python compressor. Same parse (hash chain on 3 bytes, 48 steps, one-step lazy
// match, no match across a 32 KB frame, offsets < 2^15), same Huffman lengths (ties broken by the smallest symbol, then
// halving all counts when a length passes the limit), same delta coding of the tree lengths against the previous frame.
// One verbatim block per 32 KB frame; first frame starts with the "no Intel E8" bit; 9 zero bytes at the end (end
// marker 00 00 + 7 bytes, as every block of Startup.xxx).

#include <algorithm>
#include <cstdint>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace lp3_lzxc {
namespace {

using Buf = std::vector<uint8_t>;

constexpr int kFrame = 32768;
constexpr int kSlots = 34;
constexpr int kMain = 256 + kSlots * 8;
constexpr int kLen = 249;
constexpr int kMaxMatch = 257;
constexpr int kMaxOffset = (1 << 15) - 3;

struct Slots {
  int extra[52];
  int base[52];
  Slots() {
    int j = 0;
    for (int i = 0; i < 52; i += 2) {
      extra[i] = extra[i + 1] = j;
      if (i && j < 17) j++;
    }
    j = 0;
    for (int i = 0; i < 52; i++) {
      base[i] = j;
      j += 1 << extra[i];
    }
  }
};
const Slots& Tab() {
  static const Slots s;
  return s;
}

// 16-bit little-endian words, bits filled from the top (as lzxd reads them).
struct BitWriter {
  Buf out;
  uint64_t acc = 0;
  int n = 0;
  void put(uint64_t v, int bits) {
    if (!bits) return;
    acc = (acc << bits) | v;
    n += bits;
    while (n >= 16) {
      n -= 16;
      const uint32_t w = uint32_t(acc >> n) & 0xFFFF;
      out.push_back(uint8_t(w));
      out.push_back(uint8_t(w >> 8));
    }
    acc &= (uint64_t(1) << n) - 1;
  }
  void align() {
    if (n) put(0, 16 - n);
  }
};

// Huffman code lengths <= maxlen, at least two symbols (lzxd needs a complete code).
std::vector<int> Lengths(const std::vector<int64_t>& freq, int maxlen) {
  std::vector<int64_t> f = freq;
  const int count = int(f.size());
  std::vector<int> used;
  for (int i = 0; i < count; i++)
    if (f[i]) used.push_back(i);
  for (int i = 0; i < count; i++) {
    if (used.size() >= 2) break;
    if (!f[i]) {
      f[i] = 1;
      used.push_back(i);
    }
  }
  using Node = std::tuple<int64_t, int, int>;  // count, smallest symbol below, node id
  for (;;) {
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> heap;
    for (int i : used) heap.emplace(f[i], i, i);
    std::vector<int> parent(2 * count + 2, -1);
    int nid = count;
    while (heap.size() > 1) {
      const Node a = heap.top();
      heap.pop();
      const Node b = heap.top();
      heap.pop();
      parent[std::get<2>(a)] = nid;
      parent[std::get<2>(b)] = nid;
      heap.emplace(std::get<0>(a) + std::get<0>(b), std::min(std::get<1>(a), std::get<1>(b)), nid);
      nid++;
    }
    std::vector<int> out(count, 0);
    int deepest = 0;
    for (int i : used) {
      int d = 0, k = i;
      while (parent[k] >= 0) {
        k = parent[k];
        d++;
      }
      out[i] = d;
      deepest = std::max(deepest, d);
    }
    if (deepest <= maxlen) return out;
    for (auto& x : f) x = x ? ((x >> 1) | 1) : 0;
  }
}

std::vector<uint32_t> Codes(const std::vector<int>& lens) {
  std::vector<uint32_t> codes(lens.size(), 0);
  std::vector<std::pair<int, int>> order;
  for (int s = 0; s < int(lens.size()); s++)
    if (lens[s]) order.emplace_back(lens[s], s);
  std::sort(order.begin(), order.end());
  uint32_t code = 0;
  int prev = 0;
  for (auto& [l, s] : order) {
    code <<= (l - prev);
    prev = l;
    codes[s] = code;
    code++;
  }
  return codes;
}

void WriteLengths(BitWriter& bw, const std::vector<int>& prev, const std::vector<int>& now, int a, int b) {
  struct Tok {
    int sym, value, bits;
  };
  std::vector<Tok> toks;
  int x = a;
  while (x < b) {
    if (now[x] == 0) {
      int r = 0;
      while (x + r < b && now[x + r] == 0 && r < 51) r++;
      if (r >= 20) {
        toks.push_back({18, r - 20, 5});
        x += r;
        continue;
      }
      if (r >= 4) {
        toks.push_back({17, r - 4, 4});
        x += r;
        continue;
      }
    }
    toks.push_back({((prev[x] - now[x]) % 17 + 17) % 17, 0, 0});
    x++;
  }
  std::vector<int64_t> pf(20, 0);
  for (auto& t : toks) pf[t.sym]++;
  const std::vector<int> pl = Lengths(pf, 15);
  const std::vector<uint32_t> pc = Codes(pl);
  for (int l : pl) bw.put(uint64_t(l), 4);
  for (auto& t : toks) {
    bw.put(pc[t.sym], pl[t.sym]);
    bw.put(uint64_t(t.value), t.bits);
  }
}

// An item: length 0 = literal (value), else a match (length, offset).
struct Item {
  int length;
  int value;
};
struct Frame {
  int size;
  std::vector<Item> items;
};

std::vector<Frame> Parse(const uint8_t* d, int n) {
  std::unordered_map<uint32_t, int> head;
  head.reserve(size_t(n) * 2 + 16);
  std::vector<int> prv(size_t(std::max(n, 1)), -1);
  auto key = [&](int i) { return uint32_t(d[i]) << 16 | uint32_t(d[i + 1]) << 8 | d[i + 2]; };
  std::vector<Frame> frames;
  for (int fs = 0; fs < std::max(n, 1); fs += kFrame) {
    const int fe = std::min(n, fs + kFrame);
    Frame fr;
    fr.size = fe - fs;
    auto find = [&](int i, int& best, int& bo) {
      best = 0;
      bo = 0;
      const int lim = std::min(kMaxMatch, fe - i);
      if (lim < 3) return;
      auto it = head.find(key(i));
      int j = it == head.end() ? -1 : it->second;
      int depth = 48;
      while (j >= 0 && depth) {
        const int off = i - j;
        if (off > kMaxOffset) break;
        if (best < lim && d[j + best] == d[i + best]) {
          int l = 3;
          while (l < lim && d[j + l] == d[i + l]) l++;
          if (l > best) {
            best = l;
            bo = off;
            if (l == lim) break;
          }
        }
        j = prv[j];
        depth--;
      }
    };
    auto ins = [&](int i) {
      if (i + 3 <= n) {
        auto [it, fresh] = head.try_emplace(key(i), -1);
        prv[i] = it->second;
        it->second = i;
      }
    };
    int i = fs;
    int cl = 0, co = 0;
    find(i, cl, co);
    while (i < fe) {
      const int l = cl, o = co;
      ins(i);
      if (l >= 3) {
        int nl = 0, no = 0;
        if (i + 1 < fe) find(i + 1, nl, no);
        if (nl > l) {
          fr.items.push_back({0, d[i]});
          i++;
          cl = nl;
          co = no;
          continue;
        }
        fr.items.push_back({l, o});
        for (int k = i + 1; k < i + l; k++) ins(k);
        i += l;
      } else {
        fr.items.push_back({0, d[i]});
        i++;
      }
      if (i < fe) find(i, cl, co);
      else cl = co = 0;
    }
    frames.push_back(std::move(fr));
  }
  return frames;
}

}  // namespace

// XMemCompress-framed LZX stream (verbatim blocks) of data; false only on an internal limit (a frame over 64 KB).
bool Compress(const uint8_t* data, size_t size, Buf& out) {
  out.clear();
  const Slots& t = Tab();
  std::vector<int> pm(kMain, 0), pln(kLen, 0);
  const std::vector<Frame> frames = Parse(data, int(size));
  for (size_t k = 0; k < frames.size(); k++) {
    struct Sym {
      int ms, ls, ev, eb;
    };
    std::vector<Sym> syms;
    std::vector<int64_t> mf(kMain, 0), lf(kLen, 0);
    for (const Item& it : frames[k].items) {
      if (it.length == 0) {
        syms.push_back({it.value, -1, 0, 0});
        mf[it.value]++;
        continue;
      }
      const int fo = it.value + 2;
      const int s = int(std::upper_bound(t.base, t.base + 52, fo) - t.base) - 1;
      if (s < 3 || s >= kSlots) return false;
      int m = it.length - 2, ls = -1;
      if (m >= 7) {
        ls = m - 7;
        m = 7;
        lf[ls]++;
      }
      const int ms = 256 + (s << 3) + m;
      mf[ms]++;
      syms.push_back({ms, ls, fo - t.base[s], t.extra[s]});
    }
    const std::vector<int> ml = Lengths(mf, 16), ll = Lengths(lf, 16);
    const std::vector<uint32_t> mc = Codes(ml), lc = Codes(ll);
    BitWriter b;
    if (k == 0) b.put(0, 1);  // no Intel E8 translation
    b.put(1, 3);
    b.put(uint64_t(frames[k].size), 24);
    WriteLengths(b, pm, ml, 0, 256);
    WriteLengths(b, pm, ml, 256, kMain);
    WriteLengths(b, pln, ll, 0, kLen);
    pm = ml;
    pln = ll;
    for (const Sym& s : syms) {
      b.put(mc[s.ms], ml[s.ms]);
      if (s.ls >= 0) b.put(lc[s.ls], ll[s.ls]);
      b.put(uint64_t(s.ev), s.eb);
    }
    b.align();
    if (b.out.size() >= 0x10000) return false;
    const uint32_t len = uint32_t(b.out.size());
    if (frames[k].size == kFrame) {
      out.push_back(uint8_t(len >> 8));
      out.push_back(uint8_t(len));
    } else {
      out.push_back(0xFF);
      out.push_back(uint8_t(frames[k].size >> 8));
      out.push_back(uint8_t(frames[k].size));
      out.push_back(uint8_t(len >> 8));
      out.push_back(uint8_t(len));
    }
    out.insert(out.end(), b.out.begin(), b.out.end());
  }
  out.insert(out.end(), 9, 0);
  return true;
}

}  // namespace lp3_lzxc
