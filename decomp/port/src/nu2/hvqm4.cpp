// nu2api nufmv/ngc HVQM4 1.5 decoder (port). See hvqm4.hpp.
#include "nu2/hvqm4.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lsw {
namespace {

#include "nu2/hvqm4_tables.inc"

std::uint32_t be32(const std::uint8_t* p) {
  return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
}
long g_outside = 0;  // (the tests' count of reads the port had to redirect)

// 8018432C: the clip table at 8030F168 (512 bytes for -128..383, read from 8030F1E8), then 8030F368 (16 words:
// 0, 0x1000, 0x800, 0x550, 0x400, 0x330, 0x2A0, 0x240, 0x200, (0x1000 / (0x90 + 0x10k)) << 4) and 8030F3A8 (512
// words: 0, 0x1000 / i). The clip lookups can leave the 512 bytes in principle, so the region is kept as the
// original's memory: 0x400 bytes before it (.bss, read as 0) and the two word tables after it, big-endian.
constexpr int kClipBase = 0x480;  // 8030F1E8 - 8030ED68
std::uint8_t g_clipmem[0xE40];
int g_t368[16];
int g_t3a8[512];
bool g_tables = false;

void make_tables() {  // 8018432C (via 80188758)
  if (g_tables) return;
  for (int i = -128; i < 384; ++i) g_clipmem[0x400 + 128 + i] = std::uint8_t(i < 0 ? 0 : i < 256 ? i : 255);
  static const int head[9] = {0, 0x1000, 0x800, 0x550, 0x400, 0x330, 0x2A0, 0x240, 0x200};
  for (int i = 0; i < 9; ++i) g_t368[i] = head[i];
  for (int k = 0; k < 7; ++k) g_t368[9 + k] = (0x1000 / (0x90 + 0x10 * k)) << 4;
  g_t3a8[0] = 0;
  for (int i = 1; i < 512; ++i) g_t3a8[i] = 0x1000 / i;
  auto put = [](int off, int v) {
    g_clipmem[off] = std::uint8_t(std::uint32_t(v) >> 24), g_clipmem[off + 1] = std::uint8_t(std::uint32_t(v) >> 16);
    g_clipmem[off + 2] = std::uint8_t(std::uint32_t(v) >> 8), g_clipmem[off + 3] = std::uint8_t(v);
  };
  for (int i = 0; i < 16; ++i) put(0x600 + i * 4, g_t368[i]);
  for (int i = 0; i < 512; ++i) put(0x640 + i * 4, g_t3a8[i]);
  g_tables = true;
}

std::uint8_t clip(int i) {  // (&DAT_8030F1E8)[i]
  const int k = kClipBase + i;
  if (k < 0 || k >= int(sizeof g_clipmem)) return ++g_outside, std::uint8_t(0);
  return g_clipmem[k];
}

// A bit reader (0x14 bytes: +0 the next word, +4 the stream's size, +8 the word, +0xC the next bit (31..0; -1 =
// load a word), +0x10 its tree). MSB first, big-endian words.
struct Bits {
  const std::uint8_t* p = nullptr;
  std::uint32_t size = 0;
  std::uint32_t word = 0;
  int idx = -1;
  const int* tree = nullptr;
};
// A raw byte stream (0x10 bytes: +0 the next byte, +4 the size).
struct Raw {
  const std::uint8_t* p = nullptr;
  std::uint32_t size = 0;
};

int bit(Bits& r) {  // the inlined bit read (80184ED8)
  if (r.idx < 0) {
    if (!r.p) return ++g_outside, 0;  // (a null stream: the original would read address 0)
    r.word = be32(r.p);
    r.p += 4;
    r.idx = 31;
  }
  return int(r.word >> r.idx--) & 1;
}

int byte8(Bits& r) {  // 80184A74 (8 bits, across a word boundary when fewer are left)
  int v = 0;
  for (int i = 0; i < 8; ++i) v = v << 1 | bit(r);
  return v;
}

// A tree (0x1008 bytes): [0] the next free node (from 0x100), [1] the root, [2 + n] node n's left (bit 0),
// [0x202 + n] its right; nodes 0..0xFF are leaves whose values sit at [2 + leaf].
using Tree = int[0x402];

int lookup(Bits& r, const int* t) {  // 80184F18 (and every inlined copy)
  int n = t[1];
  while (n > 0xFF) n = t[2 + bit(r) * 0x200 + n];
  return t[2 + n];
}

// 801847A8(tree, reader), with DAT_8040ACB0 (signed leaves) and DAT_8040ACB4 (their shift): bit 0 = a leaf (its 8-bit
// index; the value stored at [2 + index]), bit 1 = a node (the next free index, then its left and right subtrees).
int build(int* t, Bits& r, bool sign, int shift) {
  if (!bit(r)) {
    const int b = byte8(r);
    int v = b;
    if (sign && b > 0x7F) v = b - 0x100;
    t[2 + b] = std::int16_t(std::int16_t(v) << shift);
    return b;
  }
  const int n = t[0]++;
  t[2 + n] = std::int16_t(build(t, r, sign, shift));
  t[0x202 + n] = std::int16_t(build(t, r, sign, shift));
  return n;
}

void make_tree(int* t, Bits& r, bool sign, int shift) {  // the I / P frame's tree set-up (80188C74 / 801891A8)
  t[0] = 0x100;
  t[1] = r.size ? std::int16_t(build(t, r, sign, shift)) : 0;
}

// A plane (0x38 bytes, 8018468C).
struct Plane {
  int bm = 0;               // +0x04: entry (0, 0) of the block map ({value, type} bytes), as an offset into bmem
  int base = 0;             // +0x00: the map's first (border) entry
  std::uint16_t bw = 0, bh = 0;    // +0x08 / +0x0A: blocks
  std::uint16_t bws = 0, bhs = 0;  // +0x0C / +0x0E: with the border
  std::uint16_t mbo[4] = {};       // +0x10: a macroblock's blocks in the map {0, bws, bws + 1, 1}
  int px[4] = {};                  // +0x18: and in the plane {0, 4w, 4w + 4, 4}
  std::uint16_t w = 0, h = 0;      // +0x28 / +0x2A: pixels
  std::uint32_t size = 0;          // +0x2C
  std::uint8_t hs = 0, vs = 0;     // +0x30 / +0x31: halved
  std::uint8_t mbw = 0, mbh = 0, mbn = 0;  // +0x32 / +0x33 / +0x34: blocks a macroblock
};

// The per-plane macroblock state of P / B frames (0x34 bytes, 801860F4).
struct Mbs {
  int run = 0;              // +0x00
  int dc = 0x7F;            // +0x04
  std::uint8_t* bm = nullptr;      // +0x08
  std::uint8_t* bmrow = nullptr;   // +0x0C
  std::uint8_t* dstrow = nullptr;  // +0x10
  std::uint8_t* dst = nullptr;     // +0x14
  const std::uint8_t* ref = nullptr;   // +0x18
  const std::uint8_t* ref1 = nullptr;  // +0x1C
  const std::uint8_t* ref2 = nullptr;  // +0x20
  int stepx = 0;            // +0x24 (short)
  int rowstep = 0;          // +0x28
  int bmstepx = 0;          // +0x2C
  int bmrowstep = 0;        // +0x30
};

}  // namespace

struct Hvqm4Video {
  // The decoder context (+4 / +6 / +8 / +9).
  int width = 0, height = 0, hsamp = 1, vsamp = 1;
  Plane pl[3];
  // +0xA8.. the six trees: A (DC deltas), B (runs), C (basis scales), D (block types), E (motion), F (macroblocks).
  Tree tA = {}, tB = {}, tC = {}, tD = {}, tE = {}, tF = {};
  Bits dcA[3];    // +0x60D8 / +0x60EC / +0x6100 (tree A)
  Bits dcRun[3];  // +0x6114 / +0x6128 / +0x613C (tree B)
  Bits vqC[3];    // +0x6150 / +0x6164 / +0x6178 (tree C)
  Bits typeY;     // +0x618C (tree D)
  Bits typeC;     // +0x61A0 (tree D)
  Bits runY;      // +0x61B4 (tree B)
  Bits runC;      // +0x61C8 (tree B)
  Raw raw[3];     // +0x61DC / +0x61EC / +0x61FC
  Bits mvX;       // +0x620C (tree E)
  Bits mvY;       // +0x6220 (tree E)
  Bits skip;      // +0x6234 (tree F)
  Bits kind;      // +0x6248 (tree F)
  std::uint16_t winW = 0, winH = 0;  // +0x625C / +0x625E
  std::uint8_t wide = 0;             // +0x6260 (width >= height)
  std::vector<std::uint8_t> win;     // +0x6261: the DC window (DC >> 4)
  int dcMax = 0, dcMin = 0;          // +0x6CC8 / +0x6CCC
  std::uint8_t s0 = 0, s1 = 0;       // +0x6CD0 (the VQ shift) / +0x6CD1 (the P / B DC shift)
  std::uint8_t mvbits[4] = {};       // +0x6CD2 / +0x6CD3 (x, per reference) / +0x6CD4 / +0x6CD5 (y)
  std::vector<std::uint8_t> bmem;    // +0x6CD8: the three block maps
  Mbs mb[3];
};

namespace {

using V = Hvqm4Video;

void plane_init(V& v, int p, int hsamp, int vsamp) {  // 8018468C(ctx, plane, h, v)
  Plane& P = v.pl[p];
  P.hs = hsamp == 2;
  P.w = std::uint16_t(v.width >> P.hs);
  P.vs = vsamp == 2;
  P.h = std::uint16_t(v.height >> P.vs);
  P.size = std::uint32_t(P.w) * P.h;
  P.mbw = std::uint8_t(2 >> P.hs), P.mbh = std::uint8_t(2 >> P.vs);
  P.mbn = std::uint8_t(P.mbw * P.mbh);
  P.bw = std::uint16_t(unsigned(v.width) / (unsigned(hsamp) << 2));
  P.bh = std::uint16_t(unsigned(v.height) / (unsigned(vsamp) << 2));
  P.bws = std::uint16_t(P.bw + 2), P.bhs = std::uint16_t(P.bh + 2);
  P.mbo[0] = 0, P.mbo[3] = 1, P.mbo[1] = P.bws, P.mbo[2] = std::uint16_t(P.bws + 1);
  P.px[0] = 0, P.px[3] = 4, P.px[1] = P.w * 4, P.px[2] = P.w * 4 + 4;
}

// --- I frames ---

// The escape-coded DC value of 80184D9C / 80187EEC / 80186D18: tree A values summed while one is at or past a bound.
int dc_value(V& v, Bits& r) {
  int sum = 0, x;
  do {
    do {
      x = lookup(r, v.tA);
      sum += x;
    } while (x <= v.dcMin);
  } while (v.dcMax <= x);
  return sum;
}

void i_types(V& v) {  // 80184AD8
  std::uint8_t* e = v.bmem.data() + v.pl[0].bm;
  int cnt = 0;
  for (int y = v.pl[0].bh; y > 0; --y) {
    for (int x = v.pl[0].bw; x; --x) {
      if (cnt == 0) {
        const int t = lookup(v.typeY, v.tD);
        cnt = 0;
        if (std::int16_t(t) == 0) cnt = lookup(v.runY, v.tB);
        e[1] = std::uint8_t(t);
      } else {
        e[1] = 0;
        --cnt;
      }
      e += 2;
    }
    e += 4;
  }
  std::uint8_t* u = v.bmem.data() + v.pl[1].bm;
  std::uint8_t* w = v.bmem.data() + v.pl[2].bm;
  cnt = 0;
  for (int y = v.pl[1].bh; y > 0; --y) {
    for (int x = v.pl[1].bw; x; --x) {
      if (cnt == 0) {
        const int t = lookup(v.typeC, v.tD);
        cnt = 0;
        if (std::int16_t(t) == 0) cnt = lookup(v.runC, v.tB);
        u[1] = std::uint8_t(t & 0xF);
        w[1] = std::uint8_t((unsigned(std::int16_t(t)) >> 4) & 0xF);
      } else {
        u[1] = 0;
        --cnt;
        w[1] = 0;
      }
      u += 2, w += 2;
    }
    u += 4, w += 4;
  }
}

void i_dc(V& v) {  // 80184D9C
  for (int p = 0; p < 3; ++p) {
    const Plane& P = v.pl[p];
    std::uint8_t* e = v.bmem.data() + P.bm;
    int cnt = 0;
    for (int y = P.bh; y > 0; --y) {
      const std::uint8_t* a = e - P.bws * 2;
      unsigned pred = *a;
      for (int x = P.bw; x > 0; --x) {
        int d;
        if (cnt == 0) {
          d = dc_value(v, v.dcA[p]);
          if (d == 0) cnt = lookup(v.dcRun[p], v.dcRun[p].tree);
        } else {
          d = 0;
          --cnt;
        }
        a += 2;
        const unsigned up = *a;
        *e = std::uint8_t(pred + unsigned(d));
        pred = (up + ((pred + unsigned(d)) & 0xFF) + 1) >> 1;
        e += 2;
      }
      e += 4;
    }
  }
}

void i_window(V& v, int x, int y) {  // 80184F88(ctx, x, y): the luma DCs >> 4, mirrored past the edges, then 0
  const Plane& P = v.pl[0];
  const std::uint8_t* src = v.bmem.data() + P.bm + (x + y * int(P.bws)) * 2;
  unsigned cols = P.bw, W = v.winW, mir, zer;
  if (cols < W) {
    mir = W - cols;
    if (int(cols) < int(W - cols)) mir = cols;
    zer = W - (cols + mir);
  } else {
    cols = W, mir = 0, zer = 0;
  }
  unsigned rows = P.bh, H = v.winH, mrows;
  int zrows;
  if (rows < H) {
    mrows = H - rows;
    if (int(rows) < int(H - rows)) mrows = rows;
    zrows = int(H - (rows + mrows));
  } else {
    rows = H, mrows = 0, zrows = 0;
  }
  std::uint8_t* d = v.win.data();
  for (int r = int(rows); r > 0; --r) {
    const std::uint8_t* s = src;
    for (unsigned i = 0; i < cols; ++i, s += 2) *d++ = std::uint8_t(*s >> 4);
    for (unsigned i = 0; i < mir; ++i) s -= 2, *d++ = std::uint8_t(*s >> 4);
    for (unsigned i = 0; i < zer; ++i) *d++ = 0;
    src += P.bws * 2;
  }
  const std::uint8_t* back = d - W;
  for (int r = int(mrows); r > 0; --r) {
    std::memcpy(d, back, W);  // (a row at a time; the source rows were all written before)
    d += W;
    back -= W;
  }
  for (; zrows > 0; --zrows) std::memset(d, 0, W), d += W;
}

// 8018532C(dst, stride, c, up, down, left, right): a smooth 4 x 4 block.
void smooth(std::uint8_t* o, int stride, unsigned c8, unsigned u8, unsigned d8, unsigned l8, unsigned r8) {
  const int c = int(c8 & 0xFF), u = int(u8 & 0xFF), d = int(d8 & 0xFF), l = int(l8 & 0xFF), r = int(r8 & 0xFF);
  const int k = c * 8 + 4;
  const int a4 = (u - d) + (l - r);
  const int a10 = u + l - c * 2;
  int a5 = (u - d) - (l - r);
  const int a2 = k + a4;
  const int a9 = u + r - c * 2;
  const int a8 = d + r - c * 2;
  o[0] = clip((a10 + a2) >> 3);
  const int a3 = k + a5;
  o[1] = clip(((u - l) + a2) >> 3);
  const int a7 = l + d - c * 2;
  o[2] = clip(((u - r) + a3) >> 3);
  a5 = k - a5;
  o[3] = clip((a9 + a3) >> 3);
  o += stride;
  o[0] = clip((a2 - (u - l)) >> 3);
  o[1] = clip((k - a8) >> 3);
  o[2] = clip((k - a7) >> 3);
  const int a4b = k - a4;
  o[3] = clip((a3 - (u - r)) >> 3);
  o += stride;
  o[0] = clip((a5 - (d - l)) >> 3);
  o[1] = clip((k - a9) >> 3);
  o[2] = clip((k - a10) >> 3);
  o[3] = clip((a4b - (d - r)) >> 3);
  o += stride;
  o[0] = clip((a7 + a5) >> 3);
  o[1] = clip(((d - l) + a5) >> 3);
  o[2] = clip(((d - r) + a4b) >> 3);
  o[3] = clip((a8 + a4b) >> 3);
}

void fill(std::uint8_t* o, int stride, std::uint8_t c) {
  for (int y = 0; y < 4; ++y, o += stride) o[0] = o[1] = o[2] = o[3] = c;
}

void raw_block(V& v, int p, std::uint8_t* o, int stride) {  // type 6: 16 bytes, a row at a time
  Raw& r = v.raw[p];
  if (!r.p) {
    ++g_outside;
    return fill(o, stride, 0);
  }
  for (int y = 0; y < 4; ++y, o += stride) std::memcpy(o, r.p + y * 4, 4);
  r.p += 16;
}

// 801859FC(ctx, out, acc, base, stride, plane) / 80187744 (the same over luma pixels >> 4): one basis block. Two
// raw bytes: its place (a 5-bit and a 6-bit coordinate, which is x by +0x6260), steps (x2 in one direction each),
// the scale's sign (0x80) and a 2-bit addend; the scale adds tree C's value into the block's running sum.
int basis(V& v, std::uint8_t out[16], int& acc, const std::uint8_t* base, int stride, int p, bool pixels) {
  Raw& r = v.raw[p];
  if (!r.p) return ++g_outside, std::memset(out, 0, 16), 0;
  const unsigned b1 = r.p[0], b2 = r.p[1];
  r.p += 2;
  const unsigned mid = ((b1 << 8 | b2) >> 6) & 0x1F;
  unsigned ys, xs;
  const std::uint8_t* s;
  if (v.wide == 0) {
    ys = b1 >> 3, xs = b1 >> 4;
    s = base + mid + (b2 & 0x3F) * unsigned(stride);
  } else {
    ys = b1 >> 4, xs = b1 >> 3;
    s = base + (b2 & 0x3F) + mid * unsigned(stride);
  }
  const int rs = stride << (ys & 1), cs = 1 << (xs & 1);
  unsigned mn = 255, mx = 0;
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x) {
      const unsigned q = pixels ? unsigned(s[y * rs + x * cs] >> 4) : s[y * rs + x * cs];
      out[y * 4 + x] = std::uint8_t(q);
      mn = std::min(mn, q), mx = std::max(mx, q);
    }
  acc += lookup(v.vqC[p], v.tC);
  // 8030F368[max - min]: the 16 words, then (past them, as in the DOL's memory) 8030F3A8's.
  const int ti = 0x600 + int(mx - mn) * 4;
  const int t = std::int32_t(std::uint32_t(g_clipmem[ti]) << 24 | std::uint32_t(g_clipmem[ti + 1]) << 16 |
                             std::uint32_t(g_clipmem[ti + 2]) << 8 | g_clipmem[ti + 3]);
  return (acc + int((b1 >> 5) & 3)) * ((b1 & 0x80) ? -t : t);
}

// 801854C4(ctx, dst, stride, dc, type, plane): type 6 = raw, else `type` basis blocks from the DC window around the
// block's DC.
void vq(V& v, std::uint8_t* o, int stride, unsigned c, int type, int p) {
  if (type == 6) return raw_block(v, p, o, stride);
  const int s = v.s0;
  int acc[16] = {}, sacc = 0;
  std::uint8_t smp[16];
  for (int n = type; n > 0; --n) {
    const int k = basis(v, smp, sacc, v.win.data(), v.winW, p, false);
    for (int i = 0; i < 16; ++i) acc[i] += k * int(smp[i]);
  }
  int sum = 0;
  for (int i = 0; i < 16; ++i) sum += acc[i];
  const int dc = int((c & 0xFF) << s) - (sum >> 4);
  for (int y = 0; y < 4; ++y, o += stride)
    for (int x = 0; x < 4; ++x) o[x] = clip((acc[y * 4 + x] + dc) >> s);
}

// 80186004 / 80185F30 / 80185DEC: a plane's blocks from its map. The rows above / below are the map's own first /
// last rows at the edges; a block's left value is the previous block's DC (or, after a VQ block, its right
// neighbour's); a neighbour counts only with type 0 (& 0x77).
struct Walk {
  int p = 0;
  const std::uint8_t* up = nullptr;    // +0x04
  const std::uint8_t* cur = nullptr;   // +0x08
  const std::uint8_t* down = nullptr;  // +0x0C
  std::uint8_t next[2] = {};           // +0x10
  std::uint8_t self[2] = {};           // +0x12
  std::uint8_t left = 0;               // +0x14
};

void i_block(V& v, Walk& w, std::uint8_t* o, int stride) {  // 80185DEC
  const std::uint8_t c = w.self[0];
  if (w.self[1] == 0) {
    const std::uint8_t u = (w.up[1] & 0x77) == 0 ? w.up[0] : c;
    const std::uint8_t d = (w.down[1] & 0x77) == 0 ? w.down[0] : c;
    const std::uint8_t r = (w.next[1] & 0x77) == 0 ? w.next[0] : c;
    smooth(o, stride, c, u, d, w.left, r);
    w.left = c;
  } else if (w.self[1] == 8) {
    fill(o, stride, c);
    w.left = c;
  } else {
    vq(v, o, stride, c, w.self[1], w.p);
    w.left = w.next[0];
  }
  w.up += 2, w.down += 2;
}

void i_row(V& v, Walk& w, std::uint8_t* o, int stride, int n) {  // 80185F30
  w.next[0] = w.cur[0], w.next[1] = w.cur[1];
  w.left = w.cur[0];
  while (--n > 0) {
    w.self[0] = w.next[0], w.self[1] = w.next[1];
    w.cur += 2;
    w.next[0] = w.cur[0], w.next[1] = w.cur[1];
    i_block(v, w, o, stride);
    o += 4;
  }
  w.self[0] = w.next[0], w.self[1] = w.next[1];
  w.cur += 6;
  i_block(v, w, o, stride);
  w.up += 4, w.down += 4;
}

void i_plane(V& v, int p, std::uint8_t* o) {  // 80186004
  const Plane& P = v.pl[p];
  const std::uint8_t* bm = v.bmem.data() + P.bm;
  Walk w;
  w.p = p;
  w.up = bm, w.cur = bm, w.down = bm + P.bws * 2;
  int rows = P.bh;
  if (rows) {
    i_row(v, w, o, P.w, P.bw);
    o += P.w * 4;
    --rows;
  }
  w.up = bm;
  for (; rows > 1; --rows) {
    i_row(v, w, o, P.w, P.bw);
    o += P.w * 4;
  }
  if (rows > 0) {
    w.down = w.cur;
    i_row(v, w, o, P.w, P.bw);
  }
}

// The frame header's streams: word +8 + 4i holds stream i's offset from +0x48 (I) / +0x4C (P / B); there the stream's
// size word, then its data (none when 0).
void open_bits(Bits& r, const std::uint8_t* d, int hdr, int i) {
  const std::uint8_t* at = d + hdr + be32(d + 8 + 4 * i);
  r.size = be32(at);
  r.p = r.size ? at + 4 : nullptr;
  r.idx = -1;
}
void open_raw(Raw& r, const std::uint8_t* d, int hdr, int i) {
  const std::uint8_t* at = d + hdr + be32(d + 8 + 4 * i);
  r.size = be32(at);
  r.p = r.size ? at + 4 : nullptr;
}

void open_common(V& v, const std::uint8_t* d, int hdr) {  // streams 0..12 of both frame kinds
  open_bits(v.typeY, d, hdr, 0);
  open_bits(v.runY, d, hdr, 1);
  open_bits(v.typeC, d, hdr, 2);
  open_bits(v.runC, d, hdr, 3);
  for (int p = 0; p < 3; ++p) {
    open_bits(v.dcA[p], d, hdr, 4 + 3 * p);
    open_bits(v.vqC[p], d, hdr, 5 + 3 * p);
    open_raw(v.raw[p], d, hdr, 6 + 3 * p);
  }
}

void trees_common(V& v, const std::uint8_t* d) {  // D, B, A (signed, << header byte 0), C (<< 2)
  make_tree(v.tD, v.typeY, false, 0);
  make_tree(v.tB, v.runY, false, 0);
  make_tree(v.tA, v.dcA[0], true, d[0]);
  make_tree(v.tC, v.vqC[0], false, 2);
}

// --- P / B frames ---

void mc(std::uint8_t* o, int os, const std::uint8_t* s, int ss, int hx, int hy) {
  // 8018626C copy / 80186308 horizontal / 801864A4 vertical / 80186650 both, with rounding.
  for (int y = 0; y < 4; ++y, o += os, s += ss)
    for (int x = 0; x < 4; ++x) {
      if (!hy) o[x] = hx ? std::uint8_t((s[x] + s[x + 1] + 1) >> 1) : s[x];
      else if (!hx) o[x] = std::uint8_t((s[x] + s[x + ss] + 1) >> 1);
      else o[x] = std::uint8_t((s[x] + s[x + 1] + s[x + ss] + s[x + ss + 1] + 2) >> 2);
    }
}

void assign_types(V& v, int skip, int kindm) {  // 801868FC(ctx, mbs, skip, kind)
  const std::uint8_t f = std::uint8_t(kindm << 5 | skip << 4);
  if (skip == 1) {
    for (int p = 0; p < 3; ++p)
      for (int k = 0; k < v.pl[p].mbn; ++k) v.mb[p].bm[v.pl[p].mbo[k] * 2 + 1] = f;
    return;
  }
  Mbs& m0 = v.mb[0];
  for (int k = 0; k < v.pl[0].mbn; ++k) {
    std::uint8_t* e = m0.bm + v.pl[0].mbo[k] * 2;
    if (m0.run == 0) {
      const int t = lookup(v.typeY, v.tD);
      if (std::int16_t(t) == 0) {
        e[1] = f;
        m0.run = lookup(v.runY, v.tB);
      } else {
        e[1] = std::uint8_t(f | std::uint8_t(t));
      }
    } else {
      e[1] = f;
      --m0.run;
    }
  }
  Mbs& m1 = v.mb[1];
  for (int k = 0; k < v.pl[1].mbn; ++k) {
    const int i = v.pl[1].mbo[k] * 2 + 1;
    if (m1.run == 0) {
      const int t = lookup(v.typeC, v.tD);
      if (std::int16_t(t) == 0) {
        m1.bm[i] = f, v.mb[2].bm[i] = f;
        m1.run = lookup(v.runC, v.tB);
      } else {
        m1.bm[i] = std::uint8_t(f | (t & 0xF));
        v.mb[2].bm[i] = std::uint8_t(f | ((unsigned(std::int16_t(t)) >> 4) & 0xF));
      }
    } else {
      m1.bm[i] = f, v.mb[2].bm[i] = f;
      --m1.run;
    }
  }
}

int run255(V& v, Bits& r) {  // a macroblock run: tree F values summed while 0xFF
  int sum = 0, x;
  do {
    x = lookup(r, v.tF);
    sum += x;
  } while (0xFE < x);
  return sum;
}

void pb_kinds(V& v) {  // 80187EEC: each macroblock's kind (0 intra, 1 / 2 the reference) and the skip flag
  int skip = 0, r17 = 0, kindm = 0, r18 = 0;
  if (v.skip.p) {
    skip = bit(v.skip);
    r17 = run255(v, v.skip);
  }
  if (v.kind.p) {
    const int a = bit(v.kind);
    const int b = bit(v.kind);
    kindm = a << 1 | b;
    r18 = run255(v, v.kind);
  }
  for (int y = 0; y < v.height; y += 8) {
    for (Mbs& m : v.mb) m.dst = m.dstrow;
    for (int x = 0; x < v.width; x += 8) {
      if (r18 == 0) {
        const int b = bit(v.kind);
        kindm = kKindNext[kindm + b * 3];
        r18 = run255(v, v.kind);
      }
      --r18;
      if (kindm == 0) {
        for (int p = 0; p < 3; ++p)
          for (int k = 0; k < v.pl[p].mbn; ++k) {
            v.mb[p].dc += dc_value(v, v.dcA[p]);
            v.mb[p].bm[v.pl[p].mbo[k] * 2] = std::uint8_t(v.mb[p].dc);
          }
        assign_types(v, 0, 0);
      } else {
        for (Mbs& m : v.mb) m.dc = 0x7F;
        if (r17 == 0) {
          skip ^= 1;
          r17 = run255(v, v.skip);
        }
        --r17;
        assign_types(v, skip, kindm);
      }
      for (Mbs& m : v.mb) m.dst += m.stepx, m.bm += m.bmstepx * 2;
    }
    for (Mbs& m : v.mb) {
      m.dstrow += m.rowstep;
      m.bmrow += m.bmrowstep * 2;
      m.bm = m.bmrow;
    }
  }
}

void pb_intra(V& v) {  // 80187D3C: an intra macroblock (the I frame's blocks, neighbours straight from the map)
  for (int p = 0; p < 3; ++p) {
    const Plane& P = v.pl[p];
    const int bws2 = P.bws * 2;
    for (int k = 0; k < P.mbn; ++k) {
      const std::uint8_t* e = v.mb[p].bm + P.mbo[k] * 2;
      const std::uint8_t c = e[0];
      std::uint8_t* o = v.mb[p].dst + P.px[k];
      const int t = e[1] & 0xF;
      if (t == 0) {
        const std::uint8_t u = (e[1 - bws2] & 0x77) == 0 ? e[-bws2] : c;
        const std::uint8_t l = (e[-1] & 0x77) == 0 ? e[-2] : c;
        const std::uint8_t r = (e[3] & 0x77) == 0 ? e[2] : c;
        const std::uint8_t d = (e[1 + bws2] & 0x77) == 0 ? e[bws2] : c;
        smooth(o, P.w, c, u, d, l, r);
      } else if (t == 8) {
        fill(o, P.w, c);
      } else {
        vq(v, o, P.w, c, t, p);
      }
    }
  }
}

// 80186D18(ctx, dst, ref, stride, type, luma base, luma stride, plane, hx, hy): the prediction plus a VQ residual
// (type - 1 basis blocks from the luma reference) and a DC / contrast correction from two tree A values.
void pb_residual(V& v, std::uint8_t* o, const std::uint8_t* src, int stride, int type, const std::uint8_t* lbase,
                 int lstride, int p, int hx, int hy) {
  int acc[16] = {}, sacc = 0;
  std::uint8_t smp[16];
  for (int n = type - 1; n > 0; --n) {
    const int k = basis(v, smp, sacc, lbase, lstride, p, true);
    for (int i = 0; i < 16; ++i) acc[i] += k * int(smp[i]);
  }
  int bsum = 0;
  for (int i = 0; i < 16; ++i) bsum += acc[i];
  std::uint8_t pred[16];
  mc(pred, 4, src, stride, hx, hy);
  int psum = 8;
  for (int i = 0; i < 16; ++i) psum += pred[i];
  const int mean = psum >> 4;
  int d[16], mn = 0, mx = 0;
  for (int i = 0; i < 16; ++i) {
    d[i] = int(pred[i]) - mean;
    if (i == 0 || d[i] < mn) mn = d[i];
    if (i == 0 || d[i] > mx) mx = d[i];
  }
  const int s = v.s0;
  const int a = dc_value(v, v.dcA[p]);
  const int dc = ((a >> v.s1) << s) - (bsum >> 4);
  const int b = dc_value(v, v.dcA[p]);
  const int k = g_t3a8[std::min(mx - mn, 511)] * (b >> v.s1);
  for (int y = 0; y < 4; ++y, o += stride)
    for (int x = 0; x < 4; ++x) {
      const int i = y * 4 + x;
      o[x] = clip(int(pred[i]) + ((dc + k * d[i] + acc[i]) >> s));
    }
}

void pb_inter(V& v, int x, int y, bool mc_only) {  // 80187B74 (with a residual) / 80186180 (motion only)
  const int W0 = v.pl[0].w;
  const std::uint8_t* lbase = v.mb[0].ref + (x >> 1) + ((y >> 1) - 0x10) * W0 - 0x20;
  for (int p = 0; p < 3; ++p) {
    const Plane& P = v.pl[p];
    Mbs& m = v.mb[p];
    const int xs = x >> P.hs, ys = y >> P.vs;
    const int hx = xs & 1, hy = ys & 1;
    const std::uint8_t* ref = m.ref + (xs >> 1) + (ys >> 1) * P.w;
    for (int k = 0; k < P.mbn; ++k) {
      std::uint8_t* o = m.dst + P.px[k];
      if (mc_only) {
        mc(o, P.w, ref + P.px[k], P.w, hx, hy);
        continue;
      }
      const int t = m.bm[P.mbo[k] * 2 + 1] & 0xF;
      if (t == 6) raw_block(v, p, o, P.w);
      else if (t == 0) mc(o, P.w, ref + P.px[k], P.w, hx, hy);
      else pb_residual(v, o, ref + P.px[k], P.w, t, lbase, W0, p, hx, hy);
    }
  }
}

int mv_part(V& v, Bits& r, int bits) {  // tree E's value << bits, then `bits` raw bits
  int x = lookup(r, v.tE) << bits;
  for (int i = bits - 1; i >= 0; --i) x += bit(r) << i;
  return x;
}

void wrap_mv(int& m, int lim) {
  if (m < lim) {
    if (m < -lim) m += lim * 2;
  } else {
    m -= lim * 2;
  }
}

void pb_frame(V& v, std::uint8_t* cur, const std::uint8_t* r1, const std::uint8_t* r2) {  // 8018831C
  std::uint32_t off = 0;
  for (int p = 0; p < 3; ++p) {  // 801860F4
    Mbs& m = v.mb[p];
    const Plane& P = v.pl[p];
    m.run = 0, m.dc = 0x7F;
    m.dstrow = cur + off, m.ref1 = r1 + off, m.ref2 = r2 ? r2 + off : nullptr;
    m.bm = m.bmrow = v.bmem.data() + P.bm;
    m.stepx = 8 >> P.hs;
    m.rowstep = (8 >> P.vs) * P.w;
    m.bmstepx = P.mbw;
    m.bmrowstep = P.bws * P.mbh;
    off += P.size;
  }
  pb_kinds(v);
  off = 0;
  for (int p = 0; p < 3; ++p) {
    v.mb[p].bmrow = v.bmem.data() + v.pl[p].bm;
    v.mb[p].dstrow = cur + off;
    off += v.pl[p].size;
  }
  int ref = -1, mvx = 0, mvy = 0;
  for (int y = 0, iy = 0; y < v.height; y += 8, iy += 0x10) {
    for (Mbs& m : v.mb) m.dst = m.dstrow, m.bm = m.bmrow;
    for (int x = 0, ix = 0; x < v.width; x += 8, ix += 0x10) {
      const std::uint8_t f = v.mb[0].bm[1];
      const int km = (f >> 5) & 3;
      if (km == 0) {
        pb_intra(v);
      } else {
        const int r = km - 1;
        if (r != ref) {
          for (Mbs& m : v.mb) m.ref = r == 0 ? m.ref1 : m.ref2;
          mvx = mvy = 0;
          ref = r;
        }
        const int bx = v.mvbits[ref], by = v.mvbits[2 + ref];
        mvx += mv_part(v, v.mvX, bx);
        wrap_mv(mvx, 1 << (bx + 5));
        mvy += mv_part(v, v.mvY, by);
        wrap_mv(mvy, 1 << (by + 5));
        if (v.mb[0].ref) pb_inter(v, ix + mvx, iy + mvy, (f >> 4) & 1);
        else ++g_outside;
      }
      for (Mbs& m : v.mb) m.dst += m.stepx, m.bm += m.bmstepx * 2;
    }
    for (Mbs& m : v.mb) m.dstrow += m.rowstep, m.bmrow += m.bmrowstep * 2;
  }
}

}  // namespace

int Hvqm4StateSize(int width, int height, int hsamp, int vsamp) {  // 8018879C
  const int a = width >> 2, b = hsamp == 2 ? width >> 3 : a;
  const int c = height >> 2, d = vsamp == 2 ? height >> 3 : c;
  return ((a + 2) * (c + 2) + (b + 2) * (d + 2) * 2) * 2 + 0x6CD8;
}

Hvqm4Video* Hvqm4VideoCreate(int width, int height, int hsamp, int vsamp) {
  make_tables();  // 80188758
  auto* v = new Hvqm4Video;
  v->width = width, v->height = height, v->hsamp = hsamp, v->vsamp = vsamp;  // 80188778
  plane_init(*v, 0, 1, 1);  // 80188810
  plane_init(*v, 1, hsamp, vsamp);
  plane_init(*v, 2, hsamp, vsamp);
  v->wide = width < height ? 0 : 1;
  if (v->wide == 0) v->winW = 0x26, v->winH = 0x46;
  else v->winW = 0x46, v->winH = 0x26;
  v->win.assign(std::size_t(0x26) * 0x46, 0);
  v->dcA[0].tree = v->dcA[1].tree = v->dcA[2].tree = v->tA;
  v->dcRun[0].tree = v->dcRun[1].tree = v->dcRun[2].tree = v->tB;
  v->vqC[0].tree = v->vqC[1].tree = v->vqC[2].tree = v->tC;
  v->typeY.tree = v->typeC.tree = v->tD;
  v->runY.tree = v->runC.tree = v->tB;
  v->mvX.tree = v->mvY.tree = v->tE;
  v->skip.tree = v->kind.tree = v->tF;
  // The maps one after another, each bws x bhs entries, the border {0x7F, 0xFF} (interior cleared). The vector has
  // room past the last map for the DC window's reads (80184F88 reads full rows from the window origin).
  int at = 0;
  for (Plane& P : v->pl) P.base = at, P.bm = at + P.bws * 2 + 2, at += P.bws * P.bhs * 2;
  v->bmem.assign(std::size_t(at) + 0x4000, 0);
  for (Plane& P : v->pl) {
    std::uint8_t* b = v->bmem.data() + P.base;
    const int bws = P.bws, bhs = P.bhs;
    auto set = [&](int x, int y) { b[(y * bws + x) * 2] = 0x7F, b[(y * bws + x) * 2 + 1] = 0xFF; };
    for (int x = 0; x < bws; ++x) set(x, 0), set(x, bhs - 1);
    for (int y = 1; y < bhs - 1; ++y) set(0, y), set(bws - 1, y);
  }
  return v;
}

void Hvqm4VideoDestroy(Hvqm4Video* v) { delete v; }

int Hvqm4FrameSize(const Hvqm4Video* v) { return int(v->pl[0].size + v->pl[1].size + v->pl[2].size); }

void Hvqm4DecodeI(Hvqm4Video* vp, const std::uint8_t* d, std::uint8_t* out) {  // 80188C74
  V& v = *vp;
  v.s0 = d[1];
  open_common(v, d, 0x48);
  for (int p = 0; p < 3; ++p) open_bits(v.dcRun[p], d, 0x48, 13 + p);
  trees_common(v, d);
  v.dcMax = 0x7F << d[0];
  v.dcMin = -0x80 << d[0];
  i_types(v);
  i_dc(v);
  i_window(v, d[4] << 8 | d[5], d[6] << 8 | d[7]);
  for (int p = 0; p < 3; ++p) {
    i_plane(v, p, out);
    out += v.pl[p].size;
  }
}

void Hvqm4DecodePB(Hvqm4Video* vp, const std::uint8_t* d, std::uint8_t* out, const std::uint8_t* r1,
                   const std::uint8_t* r2) {  // 801891A8
  V& v = *vp;
  v.s0 = d[1], v.s1 = d[0];
  v.mvbits[0] = d[2], v.mvbits[2] = d[3], v.mvbits[1] = d[4], v.mvbits[3] = d[5];
  open_common(v, d, 0x4C);
  open_bits(v.mvX, d, 0x4C, 13);
  open_bits(v.mvY, d, 0x4C, 14);
  open_bits(v.kind, d, 0x4C, 15);
  open_bits(v.skip, d, 0x4C, 16);
  trees_common(v, d);
  make_tree(v.tE, v.mvX, true, 0);
  make_tree(v.tF, v.kind, false, 0);
  v.dcMax = 0x7F << d[0];
  v.dcMin = -0x80 << d[0];
  pb_frame(v, out, r1, r2);
}

long Hvqm4OutsideReads() { return g_outside; }

// --- audio ---

namespace {

int g_part_adpcm1 = 0, g_part_adpcm2 = 0, g_part_dpcm = 0;  // DAT_8040ACC0 / DAT_8040ACC4 / DAT_8040ACCC

void put16(std::uint8_t* o, int v) { o[0] = std::uint8_t(std::uint32_t(v) >> 8), o[1] = std::uint8_t(v); }
std::int16_t get16(const std::uint8_t* p) { return std::int16_t(p[0] << 8 | p[1]); }

int adpcm_step(int& pred, int& idx, unsigned nib, bool neg) {  // one nibble: 801FB650 / 801FC170
  const int dif = kAdpcmDiff[idx * 8 + nib];
  if (!neg) pred = std::min(pred + dif, 0x7FFF);
  else pred = std::max(pred - dif, -0x8000);
  idx = kAdpcmNext[idx * 8 + nib];
  return pred;
}

void adpcm_mono(int* st, const std::uint8_t* src, std::uint8_t* o, int sub, unsigned n, int part) {  // 80189934
  unsigned skip = (n & 1) ? (n >> 1) + 1 : n >> 1;
  if (sub == 1) skip += 2, g_part_adpcm1 = part;
  else if (sub == 3) skip += 3, g_part_adpcm1 = part;
  if (skip & 1) ++skip;
  const std::uint8_t* s = src + skip * unsigned(g_part_adpcm1);
  if (sub == 1) {
    --n;
    st[0] = std::int16_t((s[1] & 0x80) | s[0] << 8);
    st[1] = s[1] & 0x7F;
    s += 2;
    put16(o, st[0]), put16(o + 2, st[0]), o += 4;
  } else if (sub == 3) {
    --n;
    st[0] = get16(s);
    st[1] = s[2];
    s += 3;
    put16(o, st[0]), put16(o + 2, st[0]), o += 4;
  }
  int pred = st[0], idx = st[1];
  while (n) {
    const unsigned b = *s;
    adpcm_step(pred, idx, (b >> 4) & 7, b & 0x80);
    put16(o, pred), put16(o + 2, pred);
    if (n == 1) break;
    adpcm_step(pred, idx, b & 7, b & 8);
    ++s;
    put16(o + 4, pred), put16(o + 6, pred);
    n -= 2;
    o += 8;
  }
  st[0] = pred, st[1] = idx;
}

void adpcm_stereo(int* st, const std::uint8_t* src, std::uint8_t* o, int sub, unsigned n, int part) {  // 80189B30
  unsigned skip = n;
  if (sub == 1) skip = n + 4, g_part_adpcm2 = part;
  else if (sub == 3) skip = n + 6, g_part_adpcm2 = part;
  if (skip & 1) ++skip;
  const std::uint8_t* s = src + skip * unsigned(g_part_adpcm2);
  if (sub == 1) {
    --n;
    st[0] = std::int16_t((s[1] & 0x80) | s[0] << 8), st[1] = s[1] & 0x7F;
    st[2] = std::int16_t((s[3] & 0x80) | s[2] << 8), st[3] = s[3] & 0x7F;
    s += 4;
    put16(o + 2, st[0]), put16(o, st[2]), o += 4;
  } else if (sub == 3) {
    --n;
    st[0] = get16(s), st[1] = s[2], st[2] = get16(s + 3), st[3] = s[5];
    s += 6;
    put16(o + 2, st[0]), put16(o, st[2]), o += 4;
  }
  int pa = st[0], ia = st[1], pb = st[2], ib = st[3];
  for (; n; --n, ++s, o += 4) {
    const unsigned b = *s;
    put16(o + 2, adpcm_step(pa, ia, (b >> 4) & 7, b & 0x80));
    put16(o, adpcm_step(pb, ib, b & 7, b & 8));
  }
  st[0] = pa, st[1] = ia, st[2] = pb, st[3] = ib;
}

void dpcm_stereo(int* st, const std::uint8_t* src, std::uint8_t* o, unsigned fmt, int n, int part) {  // 80189FFC
  const bool head = (fmt & 0x80) != 0;
  if ((fmt & 3) == 3) return void(std::fprintf(stderr, "[hvqm4] DPCM table 3 (null in the DOL)\n"));
  const int* t = kDpcm[fmt & 3];
  int skip = n * 2;
  if (head) skip += 4, g_part_dpcm = part;
  const std::uint8_t* s = src + skip * g_part_dpcm;
  if (head) st[0] = get16(s), st[2] = get16(s + 2), s += 4;
  int a = st[0], b = st[2];
  for (; n; --n, s += 2, o += 4) {
    a = std::clamp(a + t[s[0]], -0x8000, 0x7FFF);
    put16(o + 2, a);
    b = std::clamp(b + t[s[1]], -0x8000, 0x7FFF);
    put16(o, b);
  }
  st[0] = a, st[2] = b;
}

}  // namespace

int Hvqm4DecodeAudio(Hvqm4Audio& a, int sub, std::uint32_t samples, const std::uint8_t* d, int part,
                     std::uint8_t* out) {  // 801897DC
  if (!out) return 0;
  const std::uint8_t fmt = a.hdr[2];
  const std::uint32_t n = (fmt & 0x80) ? samples >> 1 : samples;
  if (a.hdr[0] == 1) {
    switch (fmt & 0x7F) {
      case 1: {  // 80189D74: 16-bit mono to both halves
        const std::uint8_t* s = d + n * 2 * unsigned(part);
        for (std::uint32_t i = 0; i < n; ++i, s += 2, out += 4) out[0] = out[2] = s[0], out[1] = out[3] = s[1];
        return int(samples << 2);
      }
      case 0: adpcm_mono(a.st, d, out, sub, n, part); return int(samples << 2);
      default: return 0;
    }
  }
  switch (fmt & 0x7F) {
    case 1: std::memcpy(out, d + n * 4 * unsigned(part), n * 4); return int(samples << 2);  // 80189E94
    case 0: adpcm_stereo(a.st, d, out, sub, n, part); return int(samples << 2);
    case 4: dpcm_stereo(a.st, d, out, fmt, int(n), part); return int(samples << 2);
    default: return 0;
  }
}

}  // namespace lsw
