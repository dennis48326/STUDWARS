// The AI's movement over the level's paths (gameapi ai/aisys/aisys.c). Part 38.
//
// Record offsets (the creature's +0x2A0 record): +0x80 anchor (creature +0x320), +0x8C its radius, +0x90 the point
// walked to (+0x330), +0x9C the step (+0x33C), +0x100 the floor centre (+0x3A0), +0x10C path, +0x110 link, +0x114
// direction, +0x118 flags, +0x11C / +0x120 along / across, +0x124 nearest path point, +0x130 the next node, +0x170
// destination ... (creature.hpp names them by creature offset).
//
// Links: a = first node, b = second; direction 0 = toward b. flags[dir] (+0x4 / +0x8): 0x40000000 no way on,
// 0x98000000 blocked / special (sets), 0xD8000000 special (8012AD98), others must meet the creature's +0x44C.
#include "game/aimove.hpp"

#include "game/aiscript.hpp"
#include "game/aisys.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/gamepad.hpp"
#include "game/level.hpp"
#include "game/obstacles.hpp"
#include "game/terrain.hpp"
#include "nu2/nugscn.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

int CurrentLevelId();  // main.cpp: DAT_804093AC

namespace {

constexpr float kMax = 3.4028235e38f;  // DAT_8019C8FC / 8019C8B0 / 8019C850

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_MOVE") != nullptr;  // (not in the original)
  return t;
}

// 8000C8BC(out, in, angle): x' = x cos + z sin, z' = z cos - x sin.
void rot(float* o, const float* v, std::int32_t ang) {
  const float s = NuSin(std::uint32_t(ang)), c = NuCos(std::uint32_t(ang));
  const float x = v[0], z = v[2];
  o[0] = x * c + z * s;
  o[1] = v[1];
  o[2] = z * c - x * s;
}

// 8000AEC4: asin as a 16-bit angle (1 and over: 0x4000).
std::int32_t asin16(float v) {
  const bool neg = v < 0.0f;  // DAT_8018E654
  if (neg) v = -v;
  if (!(v < 1.0f)) return neg ? -0x4000 : 0x4000;  // DAT_8018E658
  const float r = std::sqrt(1.0f - v);
  const float poly = v * -0.018729299f * v * v + (v * 0.074261002f * v + (v * -0.21211439f + 1.5707288f));
  std::int16_t a = std::int16_t(int((1.5707964f - r * poly) * 10430.378f));
  if (neg) a = std::int16_t(-a);
  return a;
}

float xz2(const float* a, const float* b) {  // 8000CDFC
  const float x = a[0] - b[0], z = a[2] - b[2];
  return x * x + z * z;
}
float d3sq(const float* a, const float* b) {  // 8000CD08
  const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return x * x + y * y + z * z;
}

bool bit(const std::uint8_t* bits, int n) { return n >= 0 && n < 256 && ((bits[n >> 3] >> (n & 7)) & 1); }
void set_bit(std::uint8_t* bits, int n) {
  if (n >= 0 && n < 256) bits[n >> 3] |= std::uint8_t(1u << (n & 7));
}

AiPath* path_of(AiSys& s, const Creature& c) {
  return c.x3ac >= 0 && std::size_t(c.x3ac) < s.paths.size() ? &s.paths[std::size_t(c.x3ac)] : nullptr;
}
std::uint32_t lflags(const AiLink& l, unsigned dir) { return std::uint32_t(dir ? l.f8 : l.f4); }
int lnode(const AiLink& l, unsigned k) { return k ? l.b : l.a; }

// The callers' test before 8008A914: the node's special was found at load (+0x2A) and isn't done this frame.
void node_special(AiPath& p, int n) {
  if (n < 0 || std::size_t(n) >= p.nodes.size() || !p.nodes[std::size_t(n)].has_special || bit(p.x18, n)) return;
  AINodeSpecial(p, n);
}

}  // namespace

namespace {
// 8012A3F4 (DAT_80408D4C, set by 8012A6D0 through 8008F28C): a special that is no longer drawn. It must exist
// (800130F4). The level's equivalentobject groups (world +0x2D0 / +0x2D4): the first group holding it (80013890)
// gives its first drawn member (800131B8), copied into the handle; a group holding it with none drawn: false. No
// group: another drawn instance at its exact place (NuSpecialDrawnAtSamePlace).
bool equivalent_special(NuSpecial& sp) {
  if (!NuSpecialExists(&sp)) return false;
  const LevelWorld* w = CurrentWorld();
  if (!w) return false;
  for (const std::vector<NuSpecial>& g : w->equivalents)
    for (const NuSpecial& m : g)
      if (NuSpecialSame(sp, m)) {
        for (const NuSpecial& e : g)
          if (NuSpecialVisible(e)) {
            sp = e;
            return true;
          }
        return false;
      }
  return NuSpecialDrawnAtSamePlace(w->scene.get(), sp);  // (aisys +0x1388: the level scene)
}
}  // namespace

bool AISpecialEquivalent(NuSpecial& sp) { return equivalent_special(sp); }  // 8012A3F4 (DAT_80408D4C)

void AINodeSpecial(AiPath& p, int n) {  // 8008A914
  if (n < 0 || std::size_t(n) >= p.nodes.size()) return;
  AiNode& N = p.nodes[std::size_t(n)];
  if (!N.has_special || bit(p.x18, n)) return;
  p.x18[n >> 3] |= std::uint8_t(1u << (n & 7));
  if (!(N.x2b & 4u)) {
    // On: not drawn and no equivalent -> off, every link blocked both ways.
    if (!NuSpecialVisible(N.sp) && !equivalent_special(N.sp)) {
      N.x2b |= 4u;
      for (int li : N.links) {
        AiLink& L = p.links[std::size_t(li)];
        L.f4 = std::int32_t(std::uint32_t(L.f4) | 0x10000000u);
        L.f8 = std::int32_t(std::uint32_t(L.f8) | 0x10000000u);
      }
      return;
    }
  } else {
    // Off: drawn again -> on; links unblocked where the other node isn't off too.
    if (!NuSpecialVisible(N.sp)) return;
    N.x2b &= std::uint8_t(~4u);
    for (int li : N.links) {
      AiLink& L = p.links[std::size_t(li)];
      const AiNode& O = p.nodes[L.a == n ? L.b : L.a];
      if (!(O.x2b & 4u)) {
        L.f4 = std::int32_t(std::uint32_t(L.f4) & ~0x10000000u);
        L.f8 = std::int32_t(std::uint32_t(L.f8) & ~0x10000000u);
      }
    }
  }
  // The node at its offset (+0x48) through the special's matrix (800133FC, 8000ED80); +0x18 / +0x20 follow.
  const float old[3] = {N.pos[0], N.pos[1], N.pos[2]};
  float m[4][4];
  NuSpecialMatrix(N.sp, m);
  const float* v = N.special_v;
  for (int k = 0; k < 3; ++k) N.pos[k] = v[0] * m[0][k] + v[1] * m[1][k] + v[2] * m[2][k] + m[3][k];
  N.ylo = N.pos[1] + N.x1c;
  N.yhi = N.pos[1] + N.x24;
  // Each link: the x / z length (+0x1C, 8000CD68 from A to B), the angle (+0x14, 8000AFBC x 10430.378), and with a
  // maximum length (+0x24 != 0) flag 0x8000000 both ways when longer than it plus both radii.
  for (int li : N.links) {
    AiLink& L = p.links[std::size_t(li)];
    const AiNode& A = p.nodes[L.a];
    const AiNode& B = p.nodes[L.b];
    const float dx = B.pos[0] - A.pos[0], dz = B.pos[2] - A.pos[2];
    L.x1c = std::sqrt(dx * dx + 0.0f * 0.0f + dz * dz);  // (y = DAT_8018EF54, 0)
    const float ang = float(std::int32_t(NuAtan2D(dx, dz))) * 0x1.921fb6p-14f;  // DAT_8018E710 (2 pi / 65536)
    L.x14 = std::int16_t(std::int32_t(ang * 0x1.45f306p+13f));                     // DAT_8019C8B4
    if (L.x24 != 0.0f) {                                                       // DAT_8019C8B8
      const AiNode& O = L.a == n ? B : A;
      const std::uint32_t bit27 = 0x8000000u;
      if (L.x1c <= L.x24 + N.r + O.r) {
        L.f4 = std::int32_t(std::uint32_t(L.f4) & ~bit27), L.f8 = std::int32_t(std::uint32_t(L.f8) & ~bit27);
      } else {
        L.f4 = std::int32_t(std::uint32_t(L.f4) | bit27), L.f8 = std::int32_t(std::uint32_t(L.f8) | bit27);
      }
    }
  }
  // Moving (+0x2B 2): it moved, or its animation (8001384C) plays (+0x50 bit 31) at a rate (+0x40) other than 0.
  bool moves = N.pos[0] != old[0] || N.pos[1] != old[1] || N.pos[2] != old[2];
  if (!moves) {
    const NuInstAnim* a = NuSpecialAnim(N.sp);
    moves = a && (a->flags & 0x80000000u) && a->rate != 0.0f;
  }
  N.x2b = moves ? std::uint8_t(N.x2b | 2u) : std::uint8_t(N.x2b & ~2u);
}

namespace {

// 8015B004(0, mask, k) & 1: bit k of a 16-bit set mask (a 64-bit shift: none from 16 on).
bool set_bit(std::uint32_t mask, unsigned k) { return k < 16 && ((mask >> k) & 1u); }

// The node two links share, as 80089440 / 8008ACD8 look for it: the link's first node when the other's first is
// it, its second when the other's first is that, else the other's second when it is either of the link's; -1 none.
int shared_node(const AiLink& L, const AiLink& P) {
  if (P.a == L.a) return L.a;
  if (P.a == L.b) return L.b;
  if (P.b == L.a || P.b == L.b) return P.b;
  return -1;
}

// The set choice (8008F660, and the same loop inline in 8008B204 / 8008CF0C): from +0x40B (0 past the count) round
// the path's sets (+0x14) for the first whose bit is in mask: +0x40A = it, +0x40B = it + 1. None: unchanged.
// LSW_TRACE_PATH_SETS (not in the original): set changes, routes with every set tried, closed-route changes.
bool trace_sets() {
  static const bool t = std::getenv("LSW_TRACE_PATH_SETS") != nullptr;
  return t;
}
bool pick_set(Creature& c, const AiPath& p, std::uint32_t mask) {
  const unsigned n = unsigned(p.sets.size());
  if (n == 0 || (mask & 0xFFFFu) == 0) return false;
  unsigned k = c.x40b;
  if (n <= k) k = 0;
  const unsigned start = k;
  do {
    if (set_bit(mask, k)) {
      if (trace_sets() && c.x40a != k)
        std::fprintf(stderr, "[pathset] creature %d type %d: set %u (%s) at link %d\n", c.index, c.type, k,
                     p.sets[k].name.c_str(), c.x3b0);
      c.x40a = std::uint8_t(k);
      c.x40b = std::uint8_t(k + 1);
      return true;
    }
    if (n <= ++k) k = 0;
  } while (k != start);
  return false;
}

// 8008ACD8(radius, aisys, point, path, link, .., the creature's link, set, ..): the point inside the link's corridor
// (the two node circles less the creature's radius, joined by their tangents) and its height range. With a set and
// a current link (prev), a link outside the set (+0x16) counts only through the node the two share when that node
// lets the set through (+0x56).
bool on_link(float rad, AiPath& p, const float* pt, int li, float* loc_out = nullptr, int set = 0xFF, int prev = -1) {
  if (li < 0 || std::size_t(li) >= p.links.size()) return false;
  const AiLink& L = p.links[std::size_t(li)];
  if (set != 0xFF && prev >= 0 && std::size_t(prev) < p.links.size() && !set_bit(std::uint16_t(L.x16), unsigned(set))) {
    const int n = shared_node(L, p.links[std::size_t(prev)]);
    if (n < 0 || !set_bit(std::uint16_t(p.nodes[std::size_t(n)].x56), unsigned(set))) return false;
  }
  AiNode& A = p.nodes[L.a];
  AiNode& B = p.nodes[L.b];
  float ra = A.r, rb = B.r;
  if (!(ra <= rad + 0.05f)) ra -= rad;  // DAT_80408D5C
  if (!(rb <= rad + 0.05f)) rb -= rad;
  node_special(p, L.a);
  node_special(p, L.b);
  const float d[3] = {pt[0] - A.pos[0], 0.0f, pt[2] - A.pos[2]};
  float loc[3];
  rot(loc, d, -L.x14);
  if (loc_out) loc_out[0] = loc[0], loc_out[1] = loc[2];
  const float len = L.x1c;
  if (std::fabs(rb - ra) <= len) {
    const float ax = std::fabs(loc[0]);
    if ((ax <= ra || ax <= rb) && -ra <= loc[2] && loc[2] <= len + rb) {
      const std::int32_t ang = asin16((rb - ra) / len);
      float q[3] = {ax, loc[1], loc[2]};
      rot(q, q, -ang);
      if (0.0f <= q[2]) {
        if (q[2] <= len * NuCos(std::uint32_t(ang))) {
          float lo, hi;
          const float z = loc[2];
          if (ra <= z) {
            if (z <= len - rb) {
              const float f = (z - ra) / (len - (ra + rb));
              hi = B.yhi * f + A.yhi * (1.0f - f);
              lo = B.ylo * f + A.ylo * (1.0f - f);
            } else {
              hi = B.yhi, lo = B.ylo;
            }
          } else {
            hi = A.yhi, lo = A.ylo;
          }
          if (lo <= pt[1] && pt[1] <= hi && q[0] < ra) return true;
        } else if (B.ylo <= pt[1] && pt[1] <= B.yhi && xz2(pt, B.pos) <= rb * rb) {
          return true;
        }
      } else if (A.ylo <= pt[1] && pt[1] <= A.yhi && xz2(pt, A.pos) <= ra * ra) {
        return true;
      }
    }
  } else {
    const AiNode& N = ra < rb ? B : A;
    const float r = ra < rb ? rb : ra;
    const float x = pt[0] - N.pos[0], z = pt[2] - N.pos[2];
    if (N.ylo <= pt[1] && pt[1] <= N.yhi && x * x + z * z <= r * r) return true;
  }
  return false;
}

// 8008B79C(rec, &dir): the next link toward the route's node (+0x130) from the node ahead, by the path's table
// (+0x80: the first link's slot from node i to node j); dir = 0 when that link starts at the node. With a set
// (+0x40A): none unless the node is in it (+0x54); a node that lets it through (+0x56) keeps the table's link when
// that link isn't the set's (+0x16); else the set's own table (+0x14 rows by its +0x04 node indices) toward the
// route's node, or, when that node is outside the set, toward the exit node (+0x0C, +0x11 of them) with the least
// AIPathNodeDistance in the set + from it outside the set (mask = the set's bit); none: no link.
int next_link(AiPath& p, const Creature& c, unsigned& dir) {
  if (c.x3d0 < 0 || c.x3b0 < 0) return -1;
  const AiLink& cur = p.links[std::size_t(c.x3b0)];
  const int n = lnode(cur, c.x3b4 == 0);
  if (std::size_t(n) >= p.table.size() || std::size_t(c.x3d0) >= p.table[std::size_t(n)].size()) return -1;
  const unsigned hop = p.table[std::size_t(n)][std::size_t(c.x3d0)];
  const AiNode& N = p.nodes[std::size_t(n)];
  int link = -1;
  if (hop < N.nlinks && hop < N.links.size()) {
    link = N.links[hop];
    dir = p.links[std::size_t(link)].a == n ? 0u : 1u;
  }
  const unsigned k = c.x40a;
  if (k == 0xFF) return link;
  if (!set_bit(std::uint16_t(N.x54), k)) return -1;
  if (set_bit(std::uint16_t(N.x56), k)) {
    if (link < 0) return -1;
    if (!set_bit(std::uint16_t(p.links[std::size_t(link)].x16), k)) return link;
  }
  if (p.sets.size() <= k) return -1;  // (not in the original: the set is always there)
  const AiPathSet& S = p.sets[k];
  int to = c.x3d0;
  if (!set_bit(std::uint16_t(p.nodes[std::size_t(c.x3d0)].x54), k)) {
    float best = kMax;  // DAT_8019C8C8
    int pick = 0;
    for (int i = 0; i < S.n11 && std::size_t(i) < S.bc.size(); ++i) {
      const int e = S.bc[std::size_t(i)];
      const float d = float(double(AIPathNodeDistance(p, n, e, int(k), 0)) +
                            double(AIPathNodeDistance(p, e, c.x3d0, 0xFF, k < 32 ? 1u << k : 0u)));
      if (d < best) pick = e, best = d;
    }
    if (best == kMax) return -1;
    to = pick;
  }
  if (std::size_t(n) >= S.b4.size() || std::size_t(to) >= S.b4.size()) return -1;  // (not in the original)
  const unsigned la = S.b4[std::size_t(n)], lb = S.b4[std::size_t(to)];
  if (la >= S.rows.size() || lb >= S.rows[la].size()) return -1;  // (not in the original)
  const unsigned h = S.rows[la][lb];
  if (h < N.nlinks && h < N.links.size()) {
    const int l = N.links[h];
    dir = p.links[std::size_t(l)].a != n ? 1u : 0u;
    return l;
  }
  return -1;
}

}  // namespace

float AIPathNodeDistance(AiPath& p, int a, int b, int set, unsigned mask) {  // 8008A370
  if (p.table.empty()) return kMax;
  if (a == b) return 0.0f;
  float* cache = nullptr;
  AiNode& na = p.nodes[std::size_t(a)];
  if (mask == 0 && set == 0xFF) {
    if (na.x2e == b) return na.x34;
    if (na.x2f == b) return na.x38;
    na.x2f = na.x2e;
    na.x38 = na.x34;
    na.x2e = std::uint8_t(b);
    na.x34 = 0.0f;
    cache = &na.x34;
  }
  // With a set (+0x84 + set x 0x28): none unless node a is in it (+0x54); toward a node in it, the set's own table;
  // toward one outside it, the least (a -> exit node in the set) + (exit node -> b outside the set: the set's links
  // masked out by its bit), each exit node (+0x0C, +0x11 of them) in turn.
  const AiPathSet* S = nullptr;
  const unsigned sk = unsigned(set);
  if (set != 0xFF) {
    if (p.sets.size() <= sk) return kMax;  // (not in the original: the set is always there)
    S = &p.sets[sk];
    if (!set_bit(std::uint16_t(na.x54), sk)) return kMax;
  }
  float d = 0.0f;
  int cur = a, prev = -1;
  for (int guard = 0; cur != b && guard < 256; ++guard) {
    unsigned hop;
    if (S) {
      if (!set_bit(std::uint16_t(p.nodes[std::size_t(b)].x54), sk)) {
        double best = kMax;
        for (int i = 0; i < S->n11 && std::size_t(i) < S->bc.size(); ++i) {
          const int e = S->bc[std::size_t(i)];
          const double d1 = e == a ? 0.0 : AIPathNodeDistance(p, a, e, set, 0);
          const double d2 = e == b ? 0.0 : AIPathNodeDistance(p, e, b, 0xFF, sk < 32 ? 1u << sk : 0u);
          if (double(float(d1 + d2)) < best) best = float(d1 + d2);
        }
        if (best == kMax) return kMax;
        return float(d + best);
      }
      const unsigned la = std::size_t(cur) < S->b4.size() ? S->b4[std::size_t(cur)] : 0xFFu;
      const unsigned lb = std::size_t(b) < S->b4.size() ? S->b4[std::size_t(b)] : 0xFFu;
      if (la < S->n10 && lb < S->n10 && la < S->rows.size() && lb < S->rows[la].size()) {
        hop = S->rows[la][lb];
      } else {
        std::fprintf(stderr, "AIPathNodeDistanceToPathNode: Problem with set %s (%d -> %d)\n",
                     S->name.c_str(), cur, b);
        hop = 0xFF;
      }
    } else {
      hop = std::size_t(cur) < p.table.size() && std::size_t(b) < p.table[std::size_t(cur)].size()
                ? p.table[std::size_t(cur)][std::size_t(b)] : 0xFFu;
    }
    const AiNode& n = p.nodes[std::size_t(cur)];
    if (hop == 0xFF) {
      if (cache) *cache = kMax;
      return kMax;
    }
    if (hop >= n.links.size()) return kMax;  // (a null slot: FLT_MAX, the cache left)
    const int li = n.links[hop];
    const AiLink& l = p.links[std::size_t(li)];
    if (std::uint16_t(l.x16) & mask) {
      if (cache) *cache = kMax;
      return kMax;
    }
    if (li == prev) break;  // (the same link twice: stop with the sum so far)
    cur = l.a == cur ? l.b : l.a;
    d += l.x18;
    prev = li;
  }
  if (cache) *cache = d;
  return d;
}

void AIPathsReset(AiSys& s) {
  for (AiPath& p : s.paths) {
    std::memset(p.x18, 0, sizeof p.x18);
    std::memset(p.x38, 0, sizeof p.x38);
    std::memset(p.x58, 0, sizeof p.x58);
    for (AiNode& n : p.nodes) n.x2e = n.x2f = 0xFF, n.x34 = n.x38 = 0.0f;
  }
}

void AIRecSetPath(Creature& c, int path) {  // 8008F57C
  if (c.x3ac == path) return;
  c.x3b0 = -1;  // (+0x10C..+0x123 zeroed)
  c.x3b4 = 0;
  c.x3b8 = 0;
  c.x3bc = c.x3c0 = 0.0f;
  c.x340 = -1;
  c.x40a = 0xFF;
  c.x40b = 0;
  c.x3ac = path;
  c.x408 = 0;
  // The set mask (+0x408): sets whose +0x18 / +0x1C hit the creature's +0x348 / +0x34C (800A3650, CreatureAIReset:
  // the character's bit through 8012CD50 outside free play, all ones in free play); bit i = set i (8015AA00's low
  // word, kept as 16 bits).
  AiSys* s = AISys();
  if (!s || path < 0 || std::size_t(path) >= s->paths.size()) return;
  const AiPath& p = s->paths[std::size_t(path)];
  for (std::size_t i = 0; i < p.sets.size(); ++i) {
    const std::uint64_t m = (std::uint64_t(p.sets[i].mask[0]) << 32) | p.sets[i].mask[1];
    if ((m & c.x348) && i < 32) c.x408 = std::uint16_t(c.x408 | (1u << i));
  }
}

void AIRecSetLink(Creature& c, const float* pos, int link, unsigned dir) {  // 8008B204
  AiSys* s = AISys();
  AiPath* p = s ? path_of(*s, c) : nullptr;
  if (link < 0 || !p) {
    c.x40b = 0;
    c.x3b0 = -1;
    c.x40a = 0xFF;
    return;
  }
  const int cur = c.x3b0;
  if (cur == link && c.x3b4 == dir && (c.x3b8 & 0xA000) != 0x8000) return;
  const AiLink& L = p->links[std::size_t(link)];
  const std::uint32_t v = lflags(L, dir);
  if (v != 0) {
    if (v & 0x98000000u) {
      // Closed: a set the creature (+0x408) and its current link (+0x16) share is chosen (+0x40A / +0x40B).
      if (cur >= 0) pick_set(c, *p, c.x408 & std::uint16_t(p->links[std::size_t(cur)].x16));
      return;
    }
    if (!(v & c.x44c)) return;
  }
  if (cur != link || c.x3b4 != dir) {
    c.x3b4 = std::uint8_t(dir);
    c.x347 = 0;
    c.x3b0 = link;
    const AiNode& A = p->nodes[L.a];
    const float d[3] = {pos[0] - A.pos[0], 0.0f, pos[2] - A.pos[2]};
    float loc[3];
    rot(loc, d, -L.x14);
    c.x3c0 = loc[0];
    c.x3b8 &= ~0x2000u;
    c.x3bc = loc[2] / L.x1c;
  }
  if ((c.x3b8 & 0xA000) != 0x8000) return;
  // Newly on the link: a set it doesn't carry (+0x16) is dropped, then (none) one the creature and the link share.
  if (c.x40a != 0xFF && !set_bit(std::uint16_t(L.x16), c.x40a)) c.x40a = 0xFF;
  if (c.x40a == 0xFF) pick_set(c, *p, c.x408 & std::uint16_t(L.x16));
  c.x3b8 |= 0x2000u;
}

namespace {

// The formation move (8008F45C's group branch). Rows (group +0x54) walk the AI path as cursors: a row is a point
// (+0x18) with a heading (+0x24) on a link (+0x04, direction +0x08); its members stand across it (8008BF14). The
// leader advances every row (8008CDE8) with the follow (8008C768, mode 1) or the wander (8008C13C, mode 4) rule.

std::int32_t ang_add(std::int32_t a, std::int32_t b) { return std::int16_t(a + b); }  // 8000B00C
std::int32_t ang_sub(std::int32_t a, std::int32_t b) { return std::int16_t(a - b); }  // 8000B024
void rot_y(float out[3], const float v[3], std::uint32_t a) {  // 8000C8BC
  const float sn = NuSin(a), cs = NuCos(a), x = v[0];
  out[0] = x * cs + v[2] * sn;
  out[1] = v[1];
  out[2] = v[2] * cs - x * sn;
}
// 8000BDD0(a, b, p): the squared distance from p to the line through a and b (not clamped to the segment).
float line_d2(const float a[3], const float b[3], const float p[3]) {
  float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float inv = 1.0f / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);  // DAT_8018E998 / 8000CB50
  for (float& v : d) v *= inv;
  const float t = d[0] * (p[0] - a[0]) + d[1] * (p[1] - a[1]) + d[2] * (p[2] - a[2]);  // 8000CA78
  const float q[3] = {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t};
  return d3sq(q, p);
}
// A link's end flag word at node n (+0x04 when its first node is n, else +0x08): nonzero = closed that way.
std::int32_t link_end(const AiLink& L, unsigned n) { return L.a != n ? L.f8 : L.f4; }
// The heading along a link: +0x14, or + 0x8000 the other way.
std::int32_t link_heading(const AiLink& L, bool back) { return back ? ang_add(0x8000, L.x14) : L.x14; }

// 8012D13C (DAT_80408D38): the leader's step this frame by its speed mode (record +0xB0 = +0x350): 0 run (info
// +0x18), 1 walk (+0x14), 2 info +0x10, x the frame time (DAT_80408E9C); else 0 (DAT_801ACFA8).
float leader_step(const Creature* c) {
  if (!c || !c->chr || !c->chr->info()) return 0.0f;
  const std::uint8_t* raw = c->chr->info()->raw;
  if (c->x350 == 1) return bef32(raw + 0x14) * g_frame_dt;
  if (c->x350 == 0) return bef32(raw + 0x18) * g_frame_dt;
  if (c->x350 == 2) return bef32(raw + 0x10) * g_frame_dt;
  return 0.0f;
}

// The turn sign when a next link is taken (bit 31 of +0x30: the change of heading from this link's to the next's
// is negative); +0x2C = whether the next link is walked backward (its first node is not the one reached).
void row_take_next(const AiPath& p, AiGroup::Row& r, unsigned at) {
  const AiLink& L = p.links[std::size_t(r.link)];
  const AiLink& N = p.links[std::size_t(r.next)];
  if (link_end(N, at) != 0) return;
  const std::int32_t a0 = link_heading(L, r.dir != 0);
  const unsigned reach = r.dir == 0 ? L.b : L.a;
  r.next_dir = std::uint8_t(reach == N.a ? 0 : 1);
  const std::int32_t a1 = link_heading(N, r.next_dir != 0);
  if (ang_sub(a1, a0) < 0) r.x30 |= 0x80000000u;
  else r.x30 &= 0x7FFFFFFFu;
}

// The end of the path reached with nowhere to turn: every row turns about (+0x28 none, +0x24 + 0x8000, +0x08
// flipped), the group's reverse flag toggles and the leader is the first live member (+0x20C 0x80080000, +0x28F
// 0) from the new front: the back when now reversed.
void group_reverse(AiGroup& g) {
  for (int i = 0; i < g.rows; ++i) {
    AiGroup::Row& r = g.row[i];
    r.next = -1;
    r.angle = std::uint32_t(ang_add(std::int32_t(r.angle), 0x8000));
    r.dir = r.dir == 0;
  }
  g.leader = nullptr;
  const bool rev = !(g.flags & 0x20000000u);
  g.flags = (rev ? 0x20000000u : 0u) | (g.flags & ~0x20000000u);
  auto live = [](const Creature* m) { return m && (m->f20c & 0x80080000u) == 0x80080000u && m->dead == 0; };
  if (rev) {
    for (int i = g.count - 1; i >= 0; --i)
      if (live(g.members[i])) { g.leader = g.members[i]; break; }
  } else {
    for (int i = 0; i < g.count; ++i)
      if (live(g.members[i])) { g.leader = g.members[i]; break; }
  }
}

// The shared part (8008C768 / 8008C13C from LAB_8008C95C, and their straight step): with a next link, the pivot
// (the row's inner side: +-width (+0x124) across, by the turn sign) is tested: on the same link, the node reached
// within its radius (+0x14 squared) turns the whole formation about (group_reverse, 1); else the pivot within the
// width of the next link's line starts the turn (+0x30 0x40000000). Not turning: wait while another row turns
// (group 0x08000000), else head toward the link's heading by at most the group's rate (+0x04) and step forward by
// the leader's step, y = the leader's (+0x70). Turning: the heading toward the next link's by at most the rate
// (within it: done, the row is on the next link), the row swung about the pivot.
int row_corner(AiGroup& g, const AiPath& p, AiGroup::Row& r, const Creature* leader, bool has_next) {
  float side[3] = {(std::int32_t(r.x30) < 0) ? -g.width : g.width, 0.0f, 0.0f};  // DAT_8019C8EC / 8019C8F4
  if (has_next) {
    float off[3], pivot[3];
    rot_y(off, side, r.angle);
    for (int k = 0; k < 3; ++k) pivot[k] = r.pos[k] + off[k];  // 8000EDD4
    if (!(r.x30 & 0x40000000u)) {
      const AiLink& N = p.links[std::size_t(r.next)];
      if (r.link == r.next) {
        const AiNode& n = p.nodes[r.dir == 0 ? N.b : N.a];
        if (xz2(r.pos, n.pos) < n.r2) {  // 8000CDFC
          group_reverse(g);
          return 1;
        }
      } else if (line_d2(p.nodes[N.a].pos, p.nodes[N.b].pos, pivot) <= g.width * g.width) {
        r.x30 |= 0x40000000u;
      }
    }
    if (r.x30 & 0x40000000u) {
      const AiLink& N = p.links[std::size_t(r.next)];
      const std::int32_t d = ang_sub(link_heading(N, r.next_dir != 0), std::int32_t(r.angle));
      std::int32_t step = g.turn;
      if (d <= g.turn && -g.turn <= d) {
        r.x30 &= ~0x40000000u;
        r.link = r.next;
        r.dir = r.next_dir;
        r.next = -1;
        step = d;
      } else if (d < -g.turn) {
        step = -g.turn;
      }
      r.angle = std::uint32_t(ang_add(step, std::int32_t(r.angle)));
      rot_y(off, side, r.angle);
      for (int k = 0; k < 3; ++k) r.pos[k] = pivot[k] - off[k];  // 8000EDF8
      return 0;
    }
    if (g.flags & 0x08000000u) return 0;
  }
  const AiLink& L = p.links[std::size_t(r.link)];
  std::int32_t d = ang_sub(link_heading(L, r.dir != 0), std::int32_t(r.angle));
  if (g.turn < d) d = g.turn;
  else if (d < -g.turn) d = -g.turn;
  r.angle = std::uint32_t(ang_add(d, std::int32_t(r.angle)));
  float v[3] = {0.0f, 0.0f, leader_step(leader)}, w[3];
  rot_y(w, v, r.angle);
  for (int k = 0; k < 3; ++k) r.pos[k] += w[k];
  if (leader) r.pos[1] = leader->pos[1];  // (+0x70)
  return 0;
}

// 8008C768 (mode 1): the row follows. Its next link: the row before's (its link when this row is on another,
// else its next); the first row: toward where the leader is going, when the leader's goal path (record +0xCC: set by
// GoToNode / GoToNodeRandom / GoToOriginalPath, not ported: none) is this row's path. No next link at the path's end
// (t past 1 forward / below 0 back): 1, the walk stops.
int form_follow(AiGroup& g, AiGroup::Row& r, const AiGroup::Row* prev, const Creature* leader, const AiPath& p) {
  if (r.link < 0) return 0;
  const AiLink& L = p.links[std::size_t(r.link)];
  const unsigned at = r.dir == 0 ? L.b : L.a;
  if (r.next < 0) {
    if (prev) r.next = r.link != prev->link ? prev->link : prev->next;
    // (else the leader's goal ref: not in the port, so no next link.)
    if (r.next >= 0) row_take_next(p, r, at);
    if (r.next < 0) {
      if (r.dir == 0) {
        if (1.0f < r.t) return 1;  // DAT_8019C8F8
      } else if (r.t < 0.0f) {
        return 1;  // DAT_8019C8F4
      }
      return row_corner(g, p, r, leader, false);
    }
  }
  return row_corner(g, p, r, leader, true);
}

// 8008C13C (mode 4): the row wanders. The first row picks at random (8000C0C0) among the node's links other than
// its own: in the leader's path set (record +0x16A = +0x40A: 0xFF any; else the link's +0x16 or the node's +0x56
// bit), its far node wider (+0x10) than the formation (+0x124), open from here; none: the same link (turns about at
// its end). The others take the row before's.
int form_wander(AiGroup& g, AiGroup::Row& r, const AiGroup::Row* prev, const Creature* leader, const AiPath& p) {
  if (r.link < 0) return 0;
  const AiLink& L = p.links[std::size_t(r.link)];
  const unsigned at = r.dir == 0 ? L.b : L.a;
  if (r.next < 0) {
    if (!prev) {
      const AiNode& n = p.nodes[at];
      const std::uint32_t rnd = AIRandomStep();
      const unsigned cnt = n.nlinks;
      const int set = leader ? int(std::int8_t(leader->x40a)) : -1;
      for (unsigned k = 0; k < cnt && k < n.links.size(); ++k) {
        const int li = n.links[(k + rnd % cnt) % cnt];
        r.next = li;
        const AiLink& N = p.links[std::size_t(li)];
        if (li != r.link &&
            (set == -1 || ((std::uint16_t(N.x16) >> set) & 1u) || ((std::uint16_t(n.x56) >> set) & 1u))) {
          const AiNode& far = p.nodes[N.a != at ? N.a : N.b];
          if (g.width < far.r && link_end(N, at) == 0) break;
        }
        r.next = -1;
      }
      if (r.next < 0) r.next = r.link;
    } else {
      r.next = r.link != prev->link ? prev->link : prev->next;
      if (r.next < 0) return 0;
    }
    row_take_next(p, r, at);
  }
  return row_corner(g, p, r, leader, true);
}

// 8008CDE8(group, cb): each placed row (+0x2D) in order (last to first when reversed, group 0x20000000) with the
// row walked before it and the leader; a nonzero answer stops the walk. Group 0x08000000 = a row still turning.
int g_form_mode = 0;  // (LSW_TRACE_FORMATION: the last walk's mode; not in the original)
void formation_walk(AiSys& s, AiGroup& g, int mode) {
  g_form_mode = mode;
  if (!(g.flags & 0x10000000u)) {
    g.flags &= ~0x08000000u;
    return;
  }
  bool turning = false;
  const AiGroup::Row* prev = nullptr;
  const int rows = g.rows < 4 ? g.rows : 4;
  for (int k = 0; k < rows; ++k) {
    const int i = (g.flags & 0x20000000u) ? rows - 1 - k : k;
    AiGroup::Row& r = g.row[i];
    if (!r.placed) continue;
    int stop = 0;
    if (r.path >= 0 && std::size_t(r.path) < s.paths.size() && r.link < int(s.paths[std::size_t(r.path)].links.size())) {
      const AiPath& p = s.paths[std::size_t(r.path)];
      stop = mode == 1 ? form_follow(g, r, prev, g.leader, p) : form_wander(g, r, prev, g.leader, p);
    }
    if (stop) break;
    if (r.x30 & 0x40000000u) turning = true;
    prev = &r;
  }
  g.flags = (turning ? 0x08000000u : 0u) | (g.flags & ~0x08000000u);
}

// 8008BF14(rec): a member's place in its row: across by dx (+0x128) x ((col + 1) >> 1), odd columns to the other
// side; the commander (+0x440 0x40, part 273) in front: 0 with an odd number of columns, else -dx / 2; mirrored when
// reversed; turned by the row's heading and added to its point. The destination (+0x410) is that place with the
// row's path ref (+0x424..), dist / radius 0, mode 1 (5 when the group isn't moving as one), +0x440 0x10000000, and
// the point to face (+0x43C) +0x360 = 100 ahead along the heading (DAT_8019C8E8).
void formation_place(Creature& c) {
  AiGroup& g = *c.group;
  if (!(c.x396 < g.rows)) return;
  const AiGroup::Row& r = g.row[c.x396 & 3];
  float x;
  if (!(c.x440 & 0x40u)) {
    x = g.dx * float((c.x395 + 1) >> 1);
    if (c.x395 & 1) x = -x;
  } else {
    x = (g.cols & 1) ? 0.0f : -(g.dx * 0.5f);  // DAT_8019C8D8 / 8019C8DC
  }
  if (g.flags & 0x20000000u) x = -x;
  const float v[3] = {x, 0.0f, 0.0f};
  float w[3];
  rot_y(w, v, r.angle);
  for (int k = 0; k < 3; ++k) c.x410[k] = w[k] + r.pos[k];
  c.x440 |= 0x10000000u;
  const std::uint32_t mode = (g.flags & 0x10000000u) ? 1u : 5u;
  c.x424 = r.path;
  c.x428 = r.link;
  c.x42c = std::uint32_t(r.dir) << 24;  // (+0x08's byte as the word's first)
  std::memcpy(&c.x430, &r.x0c, 4);       // (+0x0C's flags in the float's place)
  c.x434 = r.t;
  c.x438 = r.across;
  c.x440 = (mode << 29) | (c.x440 & 0x1FFFFFFFu);
  const float f[3] = {0.0f, 0.0f, 100.0f};
  rot_y(c.x360, f, r.angle);
  for (int k = 0; k < 3; ++k) c.x360[k] += r.pos[k];
  c.x41c = c.x420 = 0.0f;
  c.x43c = c.x360;
  static const bool trace = std::getenv("LSW_TRACE_FORMATION") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[formation] member %d (row %u col %u%s): to (%.3f %.3f %.3f), row link %d dir %u angle 0x%04X%s, at (%.3f %.3f %.3f) mode %d\n",
                 c.index, unsigned(c.x396), unsigned(c.x395), (c.x440 & 0x40u) ? " commander" : "", c.x410[0],
                 c.x410[1], c.x410[2], r.link, unsigned(r.dir), r.angle & 0xFFFF, (r.x30 & 0x40000000u) ? " turning" : "", c.pos[0], c.pos[1], c.pos[2], g_form_mode);
}

}  // namespace

void AISetDestination(float dist, float radius, Creature& c, const float* pos, const AiPathRef* ref, int mode) {
  // 8008F45C: in a group moving as a formation (group +0x50 0x10000000), modes 1 / 4 go to the formation: the
  // leader (group +0x00) walks the rows first (8008CDE8 with 8008C768 for 1, 8008C13C for 4); every member then
  // takes its place in its row (8008BF14). The arguments are not used.
  if (c.group && (c.group->flags & 0x10000000u) && (mode == 1 || mode == 4)) {
    if (c.group->leader == &c)
      if (AiSys* s = AISys()) formation_walk(*s, *c.group, mode);
    formation_place(c);
    return;
  }
  if (mode == 5) mode = 1;
  if (pos) std::memcpy(c.x410, pos, sizeof c.x410);
  if (ref) {
    c.x424 = ref->path;
    c.x428 = ref->link;
    c.x42c = ref->x28;
    c.x430 = ref->x2c;
    c.x434 = ref->x30;
    c.x438 = ref->x34;
  }
  c.x41c = dist;
  c.x420 = radius;
  c.x440 = (std::uint32_t(mode) << 29) | (c.x440 & 0x1FFFFFFFu);
}

namespace {

// 80089440(aisys, c, rec, link, dir (-1 any), &best, tried): whether the creature (its floor centre +0x3A0) is
// on the link; else the link is a candidate when nearer than *best: the link is taken with +0x124 = the nearest
// point of its corridor. 1 = on it (the search ends).
int track_link(AiPath& p, Creature& c, int li, int dir, float& best, std::vector<std::uint8_t>& tried) {
  const AiLink& L = p.links[std::size_t(li)];
  std::uint8_t& t1 = tried[std::size_t(L.b) * 0x20 + (L.a >> 3)];
  if ((t1 >> (L.a & 7)) & 1) return 0;
  t1 |= std::uint8_t(1u << (L.a & 7));
  tried[std::size_t(L.a) * 0x20 + (L.b >> 3)] |= std::uint8_t(1u << (L.b & 7));
  if (c.chr) {
    const std::uint32_t both = std::uint32_t(L.f4) | std::uint32_t(L.f8);
    if (both) {
      std::uint32_t v = both, m;
      bool gate = true;
      if (dir == -1) {
        m = both & c.x44c;
      } else {
        v = lflags(L, unsigned(dir));
        gate = v != 0;
        m = v & c.x44c;
      }
      if (gate) {
        if (!m) return 0;
        if (v & 0x98000000u) return 0;
      }
    }
  }
  // With a set (not the pad's creature): a link outside it (+0x16) only through the node it shares with the
  // current link (+0x110; none, or the link itself: no) when that node lets the set through (+0x56).
  if (!(c.f20c & 0x1000000u) && c.x40a != 0xFF && !set_bit(std::uint16_t(L.x16), c.x40a)) {
    const int cl = c.x3b0;
    const int n = cl >= 0 && cl != li ? shared_node(L, p.links[std::size_t(cl)]) : -1;
    if (n < 0 || !set_bit(std::uint16_t(p.nodes[std::size_t(n)].x56), c.x40a)) return 0;
  }
  const unsigned d = dir == -1 ? 0u : unsigned(dir);
  const float rad = c.radius;  // +0xBC
  AiNode& A = p.nodes[L.a];
  AiNode& B = p.nodes[L.b];
  float ra = A.r, rb = B.r;
  std::uint32_t small = ra <= rad + 0.05f;
  if (!small) ra -= rad;
  if (rb <= rad + 0.05f) small = 1;
  else rb -= rad;
  node_special(p, L.a);
  node_special(p, L.b);
  const float* pos = c.pos;
  const float cy = c.x3a0[1];
  const float dl[3] = {pos[0] - A.pos[0], 0.0f, pos[2] - A.pos[2]};
  float loc[3];
  rot(loc, dl, -L.x14);
  const float len = L.x1c;
  // On the link: flags (+0x118) 0x8000 and 0x1000 = small; taken; its place along / across; +0x124 = here.
  const auto take_on = [&](void) {
    c.x3b8 = (small << 12) | (c.x3b8 & ~0x1000u) | 0x8000u;
    AIRecSetLink(c, pos, li, d);
    c.x3c0 = loc[0];
    c.x3bc = loc[2] / len;
    std::memcpy(c.x3c4, pos, sizeof c.x3c4);
  };
  const auto take_near = [&](void) {
    AIRecSetLink(c, pos, li, d);
    c.x3c0 = loc[0];
    c.x3bc = loc[2] / len;
  };
  // A node's circle: on it (1), or a candidate at the circle's edge.
  const auto at_node = [&](AiNode& N, int ni, float r, int& res) -> bool {
    const float dy = std::fabs(N.pos[1] - cy);
    const float v[3] = {pos[0] - N.pos[0], 0.0f, pos[2] - N.pos[2]};
    const float dn = std::sqrt(v[0] * v[0] + v[2] * v[2]);  // 8000CD68
    float e;
    if (cy < N.ylo || N.yhi < cy) {
      e = dn - r;
      if (e < dy) e = dy;
    } else {
      if (dn <= r) {
        take_on();
        set_bit(p.x58, ni);
        c.x340 = std::int16_t(ni);
        res = 1;
        return true;
      }
      e = dn - r;
    }
    if (e < best) {
      best = e;
      take_near();
      if (r < dn) {
        c.x3c4[0] = v[0] * r / dn + N.pos[0];
        c.x3c4[2] = v[2] * r / dn + N.pos[2];
      } else {
        c.x3c4[0] = pos[0];
        c.x3c4[2] = pos[2];
      }
      c.x3c4[1] = N.pos[1];
      c.x340 = -1;
    }
    return false;
  };
  int res = 0;
  if (std::fabs(rb - ra) <= len) {
    const std::int32_t ang = asin16((rb - ra) / len);
    float q[3] = {std::fabs(loc[0]), loc[1], loc[2]};
    rot(q, q, -ang);
    const float len2 = len * NuCos(std::uint32_t(ang));
    if (q[2] < 0.0f) {
      if (at_node(A, L.a, ra, res)) return res;
      if (q[2] <= len2) return 0;
    }
    if (len2 < q[2]) {
      at_node(B, L.b, rb, res);
      return res;
    }
    // Between the two circles.
    const float z = loc[2];
    float y, lo, hi;
    if (ra <= z) {
      if (z <= len - rb) {
        const float f = (z - ra) / (len - (ra + rb)), g = 1.0f - f;  // DAT_8019C84C
        hi = B.yhi * f + A.yhi * g;
        y = B.pos[1] * f + A.pos[1] * g;
        lo = B.ylo * f + A.ylo * g;
      } else {
        y = B.pos[1], lo = B.ylo, hi = B.yhi;
      }
    } else {
      y = A.pos[1], lo = A.ylo, hi = A.yhi;
      if (len - rb < z) {
        if (B.ylo < lo) lo = B.ylo;
        if (hi < B.yhi) hi = B.yhi;
      }
    }
    const float dy = std::fabs(y - cy);
    float e;
    if (dy <= 0.0f || (lo <= cy && cy <= hi)) {
      if (q[0] < ra) {
        c.x3b8 = (small << 12) | (c.x3b8 & ~0x1000u) | 0x8000u;
        AIRecSetLink(c, pos, li, d);
        c.x3c0 = loc[0];
        c.x3bc = z / len;
        std::memcpy(c.x3c4, pos, sizeof c.x3c4);
        c.x340 = -1;
        if (ra <= z) {
          if (z <= len2 - rb) return 1;
          if (rb * rb < xz2(pos, B.pos)) return 1;
          set_bit(p.x58, L.b);
          c.x340 = std::int16_t(L.b);
        } else {
          if (ra * ra < xz2(pos, A.pos)) return 1;
          set_bit(p.x58, L.a);
          c.x340 = std::int16_t(L.a);
        }
        return 1;
      }
      e = q[0] - ra;
    } else {
      e = q[0] - ra;
      if (e < dy) e = dy;
    }
    if (best <= e) return 0;
    best = e;
    take_near();
    if (q[0] < ra) {
      c.x3c4[0] = pos[0];
      c.x3c4[2] = pos[2];
    } else {
      float w[3] = {ra, q[1], q[2]};
      rot(w, w, ang);
      if (loc[0] < 0.0f) w[0] = -w[0];
      rot(w, w, L.x14);
      c.x3c4[0] = A.pos[0] + w[0];
      c.x3c4[2] = A.pos[2] + w[2];
    }
    c.x3c4[1] = A.pos[1];
    c.x340 = -1;
    return 0;
  }
  // One circle holds the other: the bigger one.
  const bool b_big = ra < rb;
  AiNode& N = b_big ? B : A;
  const int ni = b_big ? L.b : L.a;
  const float r = b_big ? rb : ra;
  const float dy = std::fabs(N.pos[1] - cy);
  const float v[3] = {pos[0] - N.pos[0], 0.0f, pos[2] - N.pos[2]};
  const float dn = std::sqrt(v[0] * v[0] + v[2] * v[2]);
  float e;
  if (cy < N.ylo || N.yhi < cy) {
    e = dn - r;
    if (e < dy) e = dy;
  } else {
    if (dn <= r) {
      c.x3b8 = (small << 12) | (c.x3b8 & ~0x1000u) | 0x8000u;
      AIRecSetLink(c, pos, li, d);
      c.x3c0 = loc[0];
      c.x3bc = loc[2] / len;
      std::memcpy(c.x3c4, pos, sizeof c.x3c4);
      set_bit(p.x58, ni);
      c.x340 = std::int16_t(ni);
      if (rb * rb < xz2(pos, B.pos)) return 1;
      set_bit(p.x58, L.b);
      c.x340 = std::int16_t(L.b);
      return 1;
    }
    e = dn - r;
  }
  if (best <= e) return 0;
  best = e;
  take_near();
  if (dn <= r) {
    c.x3c4[0] = pos[0];
    c.x3c4[2] = pos[2];
  } else {
    c.x3c4[0] = v[0] * r / dn + N.pos[0];
    c.x3c4[2] = v[2] * r / dn + N.pos[2];
  }
  c.x3c4[1] = N.pos[1];
  c.x340 = -1;
  return 0;
}

// 8008A04C(aisys, c, rec, n, grounded): which link the creature is on: the current one, the links at its two nodes,
// then n nodes' links in turn (+0x118's high half = the next node to test).
void track(AiSys& s, Creature& c, int n, int grounded) {
  std::vector<std::uint8_t> tried(0x1FE0, 0);
  float best = kMax;
  c.x3b8 = (((c.x3b8 >> 15) & 1) << 14) | (c.x3b8 & 0xFFFF2FFFu);
  if (s.paths.empty() || s.paths[0].name.empty()) {
    c.x3b8 &= ~0x8000u;
    AIRecSetPath(c, -1);
    AIRecSetLink(c, c.pos, -1, 0);
    return;
  }
  if (c.x3ac < 0) {
    AIRecSetPath(c, 0 <= s.cur_path && s.cur_path < int(s.paths.size()) ? s.cur_path : 0);  // (aisys +0xC's +8)
    AIRecSetLink(c, c.pos, -1, 0);
    c.x3b8 &= 0x0000FFFFu;  // (+0x118's high half = 0)
  }
  AiPath& p = s.paths[std::size_t(c.x3ac)];
  if (c.x3b0 >= 0) {
    const int li = c.x3b0;
    const unsigned dir = c.x3b4;
    if (track_link(p, c, li, int(dir), best, tried)) return;
    if (!(c.f20c & 0x1000000u)) {
      if (c.x3d8 >= 0 || c.x347 != 0 || grounded == 0) return;
    }
    const AiLink cur = p.links[std::size_t(li)];
    for (unsigned side : {dir, unsigned(dir == 0)}) {
      const int nd = lnode(cur, side);
      const AiNode& N = p.nodes[std::size_t(nd)];
      for (std::size_t k = 0; k < N.nlinks && k < N.links.size(); ++k) {
        const int l2 = N.links[k];
        if (l2 == li) continue;
        if (track_link(p, c, l2, p.links[std::size_t(l2)].a != nd ? 1 : 0, best, tried)) return;
      }
    }
  }
  const int count = int(p.nodes.size());
  if (count < n) n = count;
  for (; n != 0; --n) {
    const unsigned at = c.x3b8 >> 16;
    if (at < p.nodes.size()) {
      const AiNode& N = p.nodes[at];
      for (std::size_t k = 0; k < N.nlinks && k < N.links.size(); ++k)
        if (track_link(p, c, N.links[k], -1, best, tried)) return;
    }
    const unsigned next = count ? (at + 1) % unsigned(count) : 0u;
    c.x3b8 = (next << 16) | (c.x3b8 & 0xFFFFu);
  }
}

void set_anchor(Creature& c, const float* p, float r) {
  std::memcpy(c.x320, p, sizeof c.x320);
  c.x32c = r;
}

// 8000CED8(p1, d1, p2, d2, &t1, &t2): the closest points of two lines p + t d: n = d1 x d2, t1 = det(w, d2, n) / |n|^2,
// t2 = det(w, d1, n) / |n|^2 with w = p2 - p1 (8000E7E4); false when the lines are parallel.
float det3(const float* a, const float* b, const float* n) {  // 8000E7E4 (rows)
  return a[2] * (b[0] * n[1] - b[1] * n[0]) + (a[0] * (b[1] * n[2] - b[2] * n[1]) - a[1] * (b[0] * n[2] - b[2] * n[0]));
}
bool line_params(const float* p1, const float* d1, const float* p2, const float* d2, float& t1, float& t2) {
  const float n[3] = {d1[1] * d2[2] - d1[2] * d2[1], d1[2] * d2[0] - d1[0] * d2[2], d1[0] * d2[1] - d1[1] * d2[0]};
  const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);  // 8000EE58, 8000ECA4
  float k = 0.0f;  // DAT_8018EF60
  if (len != 0.0f) k = 1.0f / len;
  k *= k;
  const float w[3] = {p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2]};
  t1 = det3(w, d2, n) * k;
  t2 = det3(w, d1, n) * k;
  return k != 0.0f;
}

// 8008BA28(c, L1, L2, ang1, ang2, A, M, B, out): the corner on one side of the shared node M between links L1 (A..M)
// and L2 (M..B). Each node's circle less (+0xBC + 0.05) (at least 0); the line from A at +ra across, along L1
// (ang1 + asin16((rm - ra) / L1 length)), and the line from B at -rb across along L2 (ang2 - asin16((rm - rb) / L2
// length)), each one link long; their closest points within both segments -> out.
bool corner_side(const Creature& c, const AiLink& l1, const AiLink& l2, std::int32_t ang1, std::int32_t ang2,
                 const AiNode& A, const AiNode& M, const AiNode& B, float* out) {
  const float rr = c.radius + 0.05f;  // DAT_80408D5C
  const float ra = std::fmax(A.r - rr, 0.0f), rm = std::fmax(M.r - rr, 0.0f), rb = std::fmax(B.r - rr, 0.0f);
  float p1[3] = {ra, 0.0f, 0.0f}, q1[3] = {ra, 0.0f, l1.x1c};
  const std::int32_t a1 = std::int16_t(ang1 + asin16((rm - ra) / l1.x1c));  // 8000B00C
  rot(p1, p1, a1);
  rot(q1, q1, a1);
  float p2[3] = {-rb, 0.0f, 0.0f}, q2[3] = {-rb, 0.0f, l2.x1c};
  const std::int32_t a2 = std::int16_t(ang2 - asin16((rm - rb) / l2.x1c));  // 8000B024
  rot(p2, p2, a2);
  rot(q2, q2, a2);
  for (int k = 0; k < 3; ++k) p1[k] += A.pos[k], q1[k] += A.pos[k], p2[k] += B.pos[k], q2[k] += B.pos[k];
  const float d1[3] = {q1[0] - p1[0], q1[1] - p1[1], q1[2] - p1[2]};
  const float d2[3] = {q2[0] - p2[0], q2[1] - p2[1], q2[2] - p2[2]};
  float t1, t2;
  if (!line_params(p1, d1, p2, d2, t1, t2) || !(0.0f <= t1) || !(0.0f <= t2) || !(t1 <= 1.0f) || !(t2 <= 1.0f))
    return false;
  for (int k = 0; k < 3; ++k) out[k] = p1[k] + d1[k] * t1;  // 8000CA1C, 8000EDD4
  return true;
}

// 8008BCC0(aisys, rec, c, L1, L2): the corner points between two links sharing a node (+0x14C / +0x158, bits
// 0x4000000 / 0x2000000 of +0x1A0), cached for the pair (+0x144 / +0x148). None when B (L2's other node) lies in L1's
// corridor (8008ACD8 radius 0). The angles point both lines at the shared node.
int corners(AiPath& p, Creature& c, int li1, int li2) {
  if (li1 == c.x3e4 && li2 == c.x3e8) return int((c.x440 >> 26) & 1) | int((c.x440 >> 25) & 1);
  c.x3e4 = li1;
  c.x3e8 = li2;
  c.x440 &= 0xF9FFFFFFu;
  const AiLink& l1 = p.links[std::size_t(li1)];
  const AiLink& l2 = p.links[std::size_t(li2)];
  int a, m, b;
  std::int32_t g1, g2;
  if (l1.a == l2.a) a = l1.b, m = l1.a, b = l2.b, g1 = std::int16_t(l1.x14 + 0x8000), g2 = std::int16_t(l2.x14 + 0x8000);
  else if (l1.a == l2.b) a = l1.b, m = l1.a, b = l2.a, g1 = std::int16_t(l1.x14 + 0x8000), g2 = l2.x14;
  else if (l1.b == l2.a) a = l1.a, m = l1.b, b = l2.b, g1 = l1.x14, g2 = std::int16_t(l2.x14 + 0x8000);
  else if (l1.b == l2.b) a = l1.a, m = l1.b, b = l2.a, g1 = l1.x14, g2 = l2.x14;
  else return 0;
  const AiNode& A = p.nodes[std::size_t(a)];
  const AiNode& M = p.nodes[std::size_t(m)];
  const AiNode& B = p.nodes[std::size_t(b)];
  if (on_link(0.0f, p, B.pos, li1, nullptr, c.x40a, li1)) return 0;  // DAT_8019C8D4
  const bool r1 = corner_side(c, l1, l2, g1, g2, A, M, B, c.x3ec);
  c.x440 = (std::uint32_t(r1) << 26) | (c.x440 & 0xFBFFFFFFu);
  const bool r2 = corner_side(c, l2, l1, g2, g1, B, M, A, c.x3f8);
  c.x440 = (std::uint32_t(r2) << 25) | (c.x440 & 0xFDFFFFFFu);
  if (trace())
    std::fprintf(stderr, "[move] %d corners links %d/%d at node %d: %d (%.2f %.2f) %d (%.2f %.2f)\n", c.index, li1, li2,
                 m, int(r1), c.x3ec[0], c.x3ec[2], int(r2), c.x3f8[0], c.x3f8[2]);
  return int(r1) | int(r2);
}

// The corner taken (8008CF0C / 8008E650): +0x158 when the aim lies to its one side (NuAngleDiff(aim, corner) < 0), else
// +0x14C when to its other (> 0); angles from the creature (8000ABDC). True when one replaced the aim.
bool take_corner(const Creature& c, float* aim) {
  const auto ang = [&](const float* q) { return std::int16_t(NuAtan2D(q[0] - c.pos[0], q[2] - c.pos[2])); };
  if (c.x440 & 0x2000000u) {
    if (std::int16_t(ang(aim) - ang(c.x3f8)) < 0) {
      std::memcpy(aim, c.x3f8, 3 * sizeof(float));
      return true;
    }
  }
  if (c.x440 & 0x4000000u) {
    if (0 < std::int16_t(ang(aim) - ang(c.x3ec))) {
      std::memcpy(aim, c.x3ec, 3 * sizeof(float));
      return true;
    }
  }
  return false;
}

bool trace_special() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_SPECIAL_LINKS") != nullptr;
  return on;
}

// The AI pad's buttons (AI +0x61C: +4 held, +8 pressed): 0x20 the jump, 0x80 the zip-up's grab.
void ai_press(Creature& c, std::uint32_t bits, bool hold) {
  if (GamePad* pad = c.ai.pad) {
    if (hold) pad->held |= bits;
    pad->pressed |= bits;
  }
}

// node + (other - node) x max(r, 0) / the link's length +0x1C (8000CA1C, 8000EDD4): the point r along the link
// from a node toward the other, y kept at the node's (the direction's y is 0).
void along_from(const AiNode& from, const AiNode& to, const AiLink& L, float r, float out[3]) {
  if (r < 0.0f) r = 0.0f;  // DAT_801ACF1C
  const float k = r / L.x1c;
  out[0] = from.pos[0] + (to.pos[0] - from.pos[0]) * k;
  out[1] = from.pos[1];
  out[2] = from.pos[2] + (to.pos[2] - from.pos[2]) * k;
}

int node_index(const AiPath& p, const AiNode& n) { return int(&n - p.nodes.data()); }

// 8012AD98 (DAT_80408D9C, from 8008CF0C after the link choice; p4 = the creature's +0x285): the special links. The
// current link's flags in its direction (+0x110 +4 + dir x 4): 0 or 0x40000000 -> the tail. Not the creature's
// (+0x1AC) or 0x98000000: the anchor is the creature itself. A = the node ahead, B = the node behind.
// - Flag 4 on the link (+0x118 0x8000): without 0x800, outside A's circle (+0x14) -> 8012A718 at A, else A becomes
//   the special node (+0x138), stage 0, the jump held and pressed, the anchor A; with 0x800 the anchor is B's edge
//   less the step (+0x9C) toward A, +0x1A0 |= 0x80.
// - Jumps (1 / 2 / 0x20; type 0xF takes them as 0x1000): stages +0xA7 (0 on the link from the start, 1 from a
//   point past B's circle (or, with the far node A seen last frame (path +0x38) and not the last node +0xA0, after
//   8012A718), 2..5): the take-off point B's edge toward A; on the ground there (within 0.1, or 0.1 s at a wall
//   +0x1E8) the anchor is the creature (the take-off); 1 -> 2 (A or B moving and the nodes' specials not shared) or 4;
//   2 / 3 wait while A's distance shrinks (+0xF0C) within 1.5 (0x20) / 1.2 (2) / 0.8 of its circle when moving; 4 ->
//   5 when the link isn't 0x22 or the AI's +0x6EC ran out (+0xF24 0x40000); 5: 8012A718 at A, then unless another AI
//   stands on A (within 2 of its +0x33C + ours, heights overlapping) A becomes the special node and the jump pressed.
//   0x800 sets stage 1 and +0x1A0 |= 0x80; 0x400 skips to 4.
// - 0x18 (the zip-ups): with +0x108C 0: out of states 0x12 / 0x14 / 0 kind 6, 8012A718 at A, then the anchor B and
//   0x80 held and pressed (+0x294 |= 0x2000, 1); in them, A the special node, +0x108A 1, +0x108B 0. Else the anchor
//   is the creature.
// - 0x20000000: the anchor at the near end (+0x11C <= 0.5) moved along the link off its circle, then across by
//   +0x120 (8000C8BC by the link's +0x14). Free play on level 0x42 with char +0x20 +0x18 <= 1: +0xF2C = 0, +0x1A0 |=
//   0x100, 1. Within 0.1 of it: on the destination link (+0x188) not yet past the far node's share (+0x194) stage 0;
//   else (in the direction away from the near end) stage 0 -> 1 when the link's +0x21 is 0, 1 with +0x21 the far end
//   the special node; same direction: 0 (no hook).
// - 0x40 (the tubes): the anchor B; A seen last frame (and no 0x200) -> 8012A718 at A, stage 0; else stage 0 -> 1 in
//   state 0x15, 1 -> (out of the tube state, or above the tube's top +0x1C rising) A the special node, the anchor A.
// - 0x1000 (the big jump): without 0x800, 8012A718 at A, else 800EF8F4(0.5, c, A, 0), A the special node, +0x108A 2,
//   +0x108B 0, +0x108C 0, and 0 (the route goes on). With 0x800 the anchor B, +0x1A0 |= 0x80.
// - The tail: with +0x1A0 bit 2 (not at the destination), no +0xF24 8, the swap timer DAT_804099B0 running (8012BCA4) and the link not 0xD8000000: 8012A718 at A. 0.
// Handled: +0x294 |= 0x2000 and 1 (8008CF0C then sets +0x1A0 |= 0x801 and returns).
int special_link(AiSys& s, AiPath& p, Creature& c, bool grounded) {
  const AiLink& L = p.links[std::size_t(c.x3b0)];
  const unsigned dir = c.x3b4;
  const std::uint32_t f = lflags(L, dir);
  const AiNode& A = p.nodes[std::size_t(lnode(L, dir == 0))];
  const AiNode& B = p.nodes[std::size_t(lnode(L, dir))];
  const int ai_ = node_index(p, A);
  auto done = [&]() {
    c.x294 |= 0x2000u;
    return 1;
  };
  auto tail = [&]() {
    const float swap_timer = g_rejoin_t;  // DAT_804099B0
    if ((c.x440 & 2u) && !(c.f24 & 8u) && 0.0f < swap_timer && !(f & 0xD8000000u)) CreatureWarpToNode(c, A.pos);
    return 0;
  };
  auto warp = [&](const AiNode& n) {
    if (!CreatureWarpToNode(c, n.pos)) return false;
    if (trace_special()) std::fprintf(stderr, "[speclink]   (link %d flags 0x%X)\n", c.x3b0, f);
    return true;
  };
  auto special = [&](const AiNode& n, const char* why) {
    c.x3d8 = node_index(p, n);
    if (trace_special())
      std::fprintf(stderr, "[speclink] creature %d (type 0x%X): link %d flags 0x%X: %s -> node %d (%.2f %.2f %.2f)\n",
                   c.index, c.type, c.x3b0, f, why, c.x3d8, n.pos[0], n.pos[1], n.pos[2]);
  };
  if (f == 0 || (f & 0x40000000u)) return tail();
  std::uint32_t u = f & c.x44c;
  if (u == 0 || (f & 0x98000000u)) {
    set_anchor(c, c.pos, 0.0f);
    return done();
  }
  if ((c.x3b8 & 0x8000u) && (u & 4u)) {
    if (f & 0x800u) {
      float at[3];
      along_from(B, A, L, B.r - c.x33c, at);
      set_anchor(c, at, 0.0f);
      c.x440 |= 0x80u;
      return done();
    }
    if (A.r2 <= xz2(c.pos, A.pos)) {
      if (warp(A)) return 0;
      special(A, "flag 4");
      c.x347 = 0;
      ai_press(c, 0x20u, true);
      set_anchor(c, A.pos, 0.0f);
      return done();
    }
  }
  if (c.type == 0xF) {
    if (u & 0x23u) u |= 0x1000u;
  } else if (u & 0x23u) {
    // The jumps.
    bool go = false;
    if (c.x3b8 & 0x8000u) {
      if (xz2(c.pos, A.pos) < A.r2) {
        c.x347 = 0;
      } else if (!(f & 0x200u) && c.x340 != ai_ && bit(p.x38, ai_)) {
        if (warp(A)) return 0;
        c.x347 = 1;
        go = true;
      } else if (c.x347 == 0) {
        const float t = L.x1c * c.x3bc;
        c.x347 = 1;
        if (dir == 0) {
          if (L.x1c - A.r < t) c.x347 = 0;
        } else if (t < B.r) {
          c.x347 = 0;
        }
        go = c.x347 != 0;
      } else {
        go = true;
      }
    } else {
      c.x347 = 0;
    }
    if (go) {
      float at[3];
      along_from(B, A, L, B.r, at);
      set_anchor(c, at, 0.0f);
      const float d2 = xz2(c.pos, at);
      bool takeoff = false;
      if (grounded && (d2 < 0.1f * 0.1f || 0.1f < c.x1e8)) {  // DAT_804099C8, DAT_804099B8
        takeoff = true;
        std::memcpy(c.x320, c.pos, sizeof c.x320);
      }
      c.x32c = 0.0f;
      const float reach = (u & 0x20u) ? 1.5f : (u & 2u) ? 1.2f : 0.8f;  // DAT_804099D4 / D0 / CC
      if (f & 0x800u) {
        c.x347 = 1;
        c.x440 |= 0x80u;
      }
      const bool moving = ((B.x2b | A.x2b) & 2u) != 0;
      switch (c.x347) {
        case 1:
          if (takeoff) {
            if (!(f & 0x200u) && c.x340 != ai_ && bit(p.x38, ai_)) {
              if (warp(A)) return 0;
            } else if (!(f & 0x800u)) {
              // A moving node waits (2) unless both nodes ride the same special (80013890).
              c.x347 = (!(f & 0x400u) && moving && !NuSpecialSame(A.sp, B.sp)) ? 2 : 4;
            }
          }
          break;
        case 2: {
          if (f & 0x400u) {
            c.x347 = 4;
            break;
          }
          const float d = std::sqrt(d3sq(c.pos, A.pos));  // 8000CCA4
          if (!moving || reach < d - A.r) {
            c.x347 = 3;
            c.xf0c = (A.x2b & 2u) ? 0.0f : d;
          }
          break;
        }
        case 3: {
          if (f & 0x400u) {
            c.x347 = 4;
            break;
          }
          const float d = std::sqrt(d3sq(c.pos, A.pos));
          if (!moving) c.xf0c = 0.0f;
          else if (reach <= d - A.r) break;
          if (c.xf0c < d) {
            c.x347 = 4;
            c.xf0c = 0.0f;
          } else {
            c.xf0c = d;
          }
          break;
        }
        case 4:
          if (!(f & 0x22u)) {
            c.x347 = 5;
            c.f24 &= ~0x40000u;
          } else {
            if (c.ai.x6ec <= 0.0f) {
              c.x347 = 5;
              c.f24 |= 0x40000u;
            }
            break;
          }
          [[fallthrough]];
        case 5: {
          if (warp(A)) return 0;
          bool blocked = false;
          if (!(f & 0x200u)) {
            for (int i = 0; i < CreatureCount() && !blocked; ++i) {
              const Creature& o = *CreatureAt(i);
              if (!(o.f20c & 0x80000000u) || &o == &c || !(o.f20c & 0x80000u) || o.dead) continue;
              if (!(&o == s.p1 || o.x3b0 != c.x3b0 || o.x3d8 >= 0 || c.x347 <= o.x347)) continue;
              const float hi = A.pos[1] + 0.05f, lo = A.pos[1] - 0.05f;  // DAT_804099D8
              const bool test = c.box_min[1] <= hi ? (lo <= c.box_min[1] || lo <= o.box_min[1]) : o.box_min[1] <= hi;
              if (!test) continue;
              const float dx = o.pos[0] - A.pos[0], dz = o.pos[2] - A.pos[2];
              const float R = o.x33c + o.x33c + c.x33c;
              const float ch = (c.top - c.height) * c.x1024;  // +0xC4 = (+0x1018 - +0x1014) x +0x1024 (800D4D64 / 800D197C)
              if (dx < R && -R < dx && dz < R && A.pos[1] <= o.box_max[1] && o.box_min[1] <= A.pos[1] + ch &&
                  dx * dx + dz * dz < R * R)
                blocked = true;
            }
          }
          if (blocked) {
            c.x347 = 1;
          } else {
            special(A, "jump");
            ai_press(c, 0x20u, false);
          }
          break;
        }
        default:
          break;
      }
      return done();
    }
  }
  if (u & 0x18u) {
    // The zip-ups.
    if (c.x108c == 0.0f) {
      const int st = c.ai.state;
      if (st != 0x12 && st != 0x14 && !(st == 0 && c.ai.x7be == 6)) {
        if (warp(A)) return 0;
        set_anchor(c, B.pos, 0.0f);
        ai_press(c, 0x80u, true);
        return done();
      }
      set_anchor(c, A.pos, 0.0f);
      c.x108c = 0.0f;
      special(A, "zip-up");
      c.x108a = 1;
      c.x108b = 0;
    } else {
      set_anchor(c, c.pos, 0.0f);
    }
    return done();
  }
  if (u & 0x20000000u) {
    const unsigned nr = c.x3bc <= 0.5f ? 1u : 0u;  // DAT_801ACF20 (1: near node a)
    const AiNode& F = p.nodes[std::size_t(lnode(L, nr))];       // the far end
    const AiNode& N = p.nodes[std::size_t(lnode(L, nr == 0))];  // the near end
    float at[3];
    along_from(N, F, L, N.r - c.x33c, at);
    const std::uint32_t a = std::uint32_t(std::int32_t(L.x14));
    const float sn = NuSin(a), cs = NuCos(a);  // 8000C8BC: (+0x120, 0, 0) about y
    at[0] += c.x3c0 * cs;
    at[2] -= c.x3c0 * sn;
    set_anchor(c, at, 0.0f);
    // (Free play (DAT_804091F8: not ported) on level 0x42 (DAT_804093AC): +0xF2C = 0, +0x1A0 |= 0x100, 1.)
    if (xz2(c.pos, at) < 0.1f * 0.1f) {  // DAT_804099C8
      if (c.x428 == c.x3b0) {
        const float fr = F.r / L.x1c;
        if (nr == 0) {
          if (!(c.x434 <= fr)) {
            c.x347 = 0;
            return done();
          }
        } else if (!(1.0f - fr <= c.x434)) {
          c.x347 = 0;
          return done();
        }
      }
      if (dir == nr) return 0;
      if (c.x347 == 0) {
        if (L.x21 == 0) c.x347 = 1;
      } else if (c.x347 == 1 && L.x21 != 0) {
        special(F, "flag 0x20000000");
      }
    } else {
      c.x347 = 0;
    }
    return done();
  }
  if (u & 0x40u) {
    // The tubes.
    set_anchor(c, B.pos, 0.0f);
    if (!(f & 0x200u) && bit(p.x38, ai_)) {
      if (warp(A)) return 0;
      c.x347 = 0;
      return done();
    }
    if (c.x347 != 0 && warp(A)) return 0;
    auto out = [&]() {
      const std::vector<Tube>& t = Tubes();
      return c.ai.state != 0x15 ||
             (c.ai.tube < t.size() && t[c.ai.tube].y1 < c.box_min[1] && 0.0f < c.vel[1]);
    };
    if (c.x347 == 0 && c.ai.state == 0x15) c.x347 = 1;
    if (c.x347 == 1 && out()) c.x347 = 2;
    if (c.x347 == 2) {
      special(A, "tube");
      c.x347 = 0;
      set_anchor(c, A.pos, 0.0f);
    }
    return done();
  }
  if (u & 0x1000u) {
    if (f & 0x800u) {
      set_anchor(c, B.pos, 0.0f);
      c.x440 |= 0x80u;
      return done();
    }
    if (warp(A)) return 0;
    CreatureBigJump(c, 0.5f, A.pos, 0);  // DAT_801ACF20
    special(A, "big jump");
    c.x108a = 2;
    c.x108b = 0;
    c.x108c = 0.0f;
    return 0;
  }
  return tail();
}

// 8012A8C8 (DAT_80408DA0, first in 8008EAC4): the special node (+0x3D8) in progress. +0x108C counts down (DAT_801ACF10
// floor). None: +0x108A / +0x108B = 0, 0. 8012A718 at it moves the creature: the node dropped, 0.
// - +0x108A 1 (the zip-up): step 0 in states 0x12 / 0x14 / 0 kind 6 -> the anchor (below); else step 1, 1 s; step 1:
//   the anchor the node; until the node is the last reached (+0x340) or the timer ran out (then all cleared, 0).
// - +0x108A 2 (the big jump): out of state 0x24 all cleared, 0; else the jump's end (+0x5F8) follows the node (type
//   0xF: less +0x101C x +0xB8).
// - Else: stage 5 out of state 0 presses the jump (1); in it, stage 0. The node kept while the creature hasn't been at
//   a wall 2 s (+0x1E8) and either the node moves (its special, +0x2B 2, unless the creature stands on that
//   special's platform) or isn't the last reached, unless jumping below its +0x18. Level 0x42 with link
//   0x20000000 and char flag 0x40 (800CC284(c, 6)) counts as 4. Not 0x40: 4 holds and presses the jump; else
//   +0xF24 0x40000 and falling presses it once (the bit cleared). The anchor the node, +0x294 |= 0x4000, 1.
int special_node(AiSys& s, AiPath* p, Creature& c, float dt) {
  (void)s;
  c.x108c -= dt;  // DAT_80408E9C
  if (c.x108c < 0.0f) c.x108c = 0.0f;
  auto clear = [&]() {
    c.x108b = 0;
    c.x108a = 0;
    return 0;
  };
  if (c.x3d8 < 0 || !p || std::size_t(c.x3d8) >= p->nodes.size()) {
    c.x3d8 = -1;
    return clear();
  }
  const AiNode& N = p->nodes[std::size_t(c.x3d8)];
  if (CreatureWarpToNode(c, N.pos)) {
    c.x3d8 = -1;
    return 0;
  }
  auto hold = [&]() {
    set_anchor(c, N.pos, 0.0f);
    c.x294 |= 0x4000u;
    return 1;
  };
  if (c.x108a == 1) {
    if (c.x108b == 0) {
      const int st = c.ai.state;
      if (st == 0x12 || st == 0x14 || (st == 0 && c.ai.x7be == 6)) return hold();
      c.x108b = 1;
      c.x108c = 1.0f;  // DAT_801ACF14
    } else if (c.x108b != 1) {
      return 0;
    }
    set_anchor(c, N.pos, 0.0f);
    if (c.x340 != c.x3d8 && c.x108c != 0.0f) {
      c.x294 |= 0x4000u;
      return 1;
    }
    c.x108b = 0;
    c.x108c = 1.0f;
    c.x3d8 = -1;
    c.x108a = 0;
    return 0;
  }
  if (c.x108a == 2) {
    if (c.ai.state != 0x24) {
      c.x108b = 0;
      c.x3d8 = -1;
      c.x108c = 1.0f;
      c.x108a = 0;
      return 0;
    }
    std::memcpy(c.ai.x5f8, N.pos, sizeof c.ai.x5f8);
    if (c.type == 0xF) c.ai.x5f8[1] -= c.height * c.scale;
    c.x294 |= 0x4000u;
    return 1;
  }
  std::uint32_t u = 0;
  if (c.x3b0 >= 0 && std::size_t(c.x3b0) < p->links.size()) u = lflags(p->links[std::size_t(c.x3b0)], c.x3b4) & c.x44c;
  if (c.x347 == 5) {
    if (c.ai.state != 0) {
      ai_press(c, 0x20u, false);
      c.x294 |= 0x4000u;
      return 1;
    }
    c.x347 = 0;
  }
  // The node moves: its special exists (800130F4) and +0x2B bit 2 (then 8008A914 once a frame, path +0x18); not
  // when the creature stands (+0x285) on the platform built for that special (platform +0x4A == 800135B0).
  bool moving = false;
  if (NuSpecialExists(&N.sp) && (N.x2b & 2u)) {
    moving = true;
    node_special(*p, c.x3d8);
    if (c.grounded && c.platform != -1 && TerrainActive() &&
        TerrainPlatformRecordId(c.platform) == NuSpecialPlatform(N.sp))
      moving = false;
  }
  if (2.0f < c.x1e8) c.x3d8 = -1;  // DAT_801ACF18
  else if (moving || c.x340 != c.x3d8) {
    if (c.ai.state != 0 && c.pos[1] < N.ylo) c.x3d8 = -1;
  } else {
    c.x3d8 = -1;
  }
  if (c.x3d8 < 0) {
    if (trace_special())
      std::fprintf(stderr, "[speclink] creature %d: node dropped at (%.2f %.2f %.2f) state %d wall %.2f\n", c.index,
                   c.pos[0], c.pos[1], c.pos[2], c.ai.state, c.x1e8);
    return clear();
  }
  if (CurrentLevelId() == 0x42 && (u & 0x20000000u) && (c.chr->flags() & 0x40u)) u |= 4u;  // 800CC284(c, 6)
  if (!(u & 0x40u)) {
    if (u & 4u) {
      ai_press(c, 0x20u, true);
    } else if ((c.f24 & 0x40000u) && c.vel[1] < 0.0f) {
      ai_press(c, 0x20u, false);
      c.f24 &= ~0x40000u;
    }
  }
  return hold();
}

// 8008CF0C(aisys, rec, c, ..): the anchor (+0x80) toward the destination along the path.
void route(AiSys& s, Creature& c) {
  AiPath& p = s.paths[std::size_t(c.x3ac)];
  const float* pos = c.pos;
  float v90[3] = {c.x410[0] - pos[0], c.x410[1] - pos[1], c.x410[2] - pos[2]};
  const float d2 = v90[0] * v90[0] + v90[1] * v90[1] + v90[2] * v90[2];
  int cur = c.x3b0;
  const int dest = c.x428;
  // Near the destination on the same level (y within 0.5) and off a platform (or between two specials): stay.
  bool both_special = false;
  if (c.platform != -1 && cur >= 0) {
    const AiLink& l = p.links[std::size_t(cur)];
    both_special = p.nodes[l.a].has_special && p.nodes[l.b].has_special;
  }
  if ((c.platform == -1 || both_special) && c.x420 != 0.0f && v90[1] < 0.5f && -0.5f < v90[1] &&
      d2 < c.x420 * c.x420) {
    set_anchor(c, pos, 0.0f);
    return;
  }
  if (c.x3ac != c.x424 || dest < 0) {
    set_anchor(c, c.x410, 0.0f);
    return;
  }
  unsigned ldir = 0;
  if (cur != dest) {
    const AiLink& D = p.links[std::size_t(dest)];
    if (on_link(c.radius, p, c.x3a0, dest, nullptr, c.x40a, c.x3b0)) {
      const AiLink& C = p.links[std::size_t(cur)];
      ldir = (D.a == C.a || D.a == C.b) ? 0u : 1u;
      AIRecSetLink(c, pos, dest, ldir);
    }
    if (c.x3b0 != dest) {
      const AiLink& C = p.links[std::size_t(cur)];
      float best = kMax;
      ldir = c.x3b4;
      float t = c.x3bc;
      if (1.0f < t) t = 1.0f;
      else if (t < 0.0f) t = 0.0f;
      const float along[2] = {std::fabs(t * C.x18), std::fabs((1.0f - t) * C.x18)};
      float da = std::fabs(c.x434 * D.x18), db = std::fabs((1.0f - c.x434) * D.x18);
      int target = D.a;
      if (c.x40a != 0xFF) c.x440 |= 0x400u;
      const unsigned dir = c.x3b4;
      // With a set: the candidates in it; none (+0x1A0 0x400 still set) -> the next set the creature and the
      // current link share (8008B204's loop), until one gives a candidate or comes round again (then: no route this
      // frame). A destination link outside the set can't be reached through an end node in it that doesn't let
      // the set through (+0x54 & ~+0x56): that end costs FLT_MAX. (The best isn't reset between sets.)
      std::uint64_t tried = 0;
      for (;;) {
        const unsigned k = c.x40a;
        if (k != 0xFF && !set_bit(std::uint16_t(D.x16), k)) {
          const AiNode& NA = p.nodes[D.a];
          const AiNode& NB = p.nodes[D.b];
          if (set_bit(std::uint16_t(NA.x54 & ~NA.x56), k)) da = kMax;  // DAT_8019C8FC
          if (set_bit(std::uint16_t(NB.x54 & ~NB.x56), k)) db = kMax;
        }
        if (!(lflags(C, dir) & 0x40000000u)) {  // on ahead
          const int n = lnode(C, dir == 0);
          float e = float(double(float(double(AIPathNodeDistance(p, n, D.a, c.x40a, 0)) + along[dir == 0])) + da);
          if (e < best) target = D.a, c.x440 &= ~0x400u, best = e, ldir = dir;
          e = float(double(float(double(AIPathNodeDistance(p, n, D.b, c.x40a, 0)) + along[dir == 0])) + db);
          if (e < best) target = D.b, c.x440 &= ~0x400u, best = e, ldir = dir;
        }
        if (!(lflags(C, dir == 0) & 0x40000000u)) {  // back
          const int n = lnode(C, dir);
          float e = float(double(float(double(AIPathNodeDistance(p, n, D.a, c.x40a, 0)) + along[dir])) + da);
          if (e < best) ldir = dir == 0, target = D.a, c.x440 &= ~0x400u, best = e;
          e = float(double(float(double(AIPathNodeDistance(p, n, D.b, c.x40a, 0)) + along[dir])) + db);
          if (e < best) ldir = dir == 0, target = D.b, c.x440 &= ~0x400u, best = e;
        }
        if (!(c.x440 & 0x400u)) break;
        if (c.x40a != 0xFF) tried |= std::uint64_t(1) << (c.x40a & 0x3F);
        pick_set(c, p, c.x408 & std::uint16_t(p.links[std::size_t(c.x3b0)].x16));
        if ((tried >> (c.x40a & 0x3F)) & 1u) {
          if (trace_sets())
            std::fprintf(stderr, "[pathset] creature %d type %d: every set tried at link %d, no route (set %d; link %d-%d sets %04X, nodes %04X/%04X %04X/%04X; dest link %d %d-%d sets %04X, nodes %04X/%04X %04X/%04X; mask %04X; pos %.1f %.1f %.1f)\n",
                         c.index, c.type, c.x3b0, int(c.x40a), C.a, C.b, unsigned(std::uint16_t(C.x16)),
                         unsigned(std::uint16_t(p.nodes[C.a].x54)), unsigned(std::uint16_t(p.nodes[C.a].x56)),
                         unsigned(std::uint16_t(p.nodes[C.b].x54)), unsigned(std::uint16_t(p.nodes[C.b].x56)), dest, D.a, D.b,
                         unsigned(std::uint16_t(D.x16)), unsigned(std::uint16_t(p.nodes[D.a].x54)),
                         unsigned(std::uint16_t(p.nodes[D.a].x56)), unsigned(std::uint16_t(p.nodes[D.b].x54)),
                         unsigned(std::uint16_t(p.nodes[D.b].x56)), unsigned(c.x408), c.pos[0], c.pos[1], c.pos[2]);
          return;
        }
        da = std::fabs(c.x434 * D.x18), db = std::fabs((1.0f - c.x434) * D.x18);
      }
      c.x3d0 = target;
      AIRecSetLink(c, pos, cur, ldir);
      int nx = next_link(p, c, ldir);
      if (nx < 0) {
        const std::uint32_t both = std::uint32_t(D.f4) | std::uint32_t(D.f8);
        const std::uint32_t u = both & 0xDFFFFFFFu;
        if (!(both & 0xD8000000u) && (u == 0 || (u & c.x44c)) &&
            on_link(c.radius, p, c.x3a0, dest, nullptr, c.x40a, c.x3b0))
          AIRecSetLink(c, pos, dest, 0);
      } else {
        int prev = -1;
        while (nx >= 0 && nx != prev && on_link(c.radius, p, c.x3a0, nx, nullptr, c.x40a, c.x3b0) && cur != dest) {
          AIRecSetLink(c, pos, nx, ldir);
          cur = nx;
          prev = nx;
          if (c.x3b0 == nx && c.x3b4 == ldir) nx = next_link(p, c, ldir);
          else nx = -1;
        }
      }
    }
  }
  // DAT_80408D9C = 8012AD98 (the special links, above), with p4 = +0x285: handled -> +0x1A0 |= 0x801, done.
  if (cur != dest) c.x440 |= 2u;
  cur = c.x3b0;
  if (cur < 0) {
    set_anchor(c, pos, 0.0f);
    return;
  }
  if (special_link(s, p, c, c.grounded != 0)) {
    c.x440 |= 0x801u;
    return;
  }
  {
    const AiLink& C = p.links[std::size_t(cur)];
    const std::uint32_t f = lflags(C, c.x3b4);
    if (f & 0xD8000000u) {
      set_anchor(c, p.nodes[std::size_t(lnode(C, c.x3b4))].pos, 0.0f);
      c.x440 |= 0x100u;
      c.x450 = f;
      return;
    }
  }
  const AiLink& C = p.links[std::size_t(cur)];
  if (cur == dest && (c.x40a == 0xFF || set_bit(std::uint16_t(C.x16), c.x40a))) {
    if (!(c.x3b8 & 0x8000u) || c.x420 == 0.0f) {
      set_anchor(c, c.x410, c.x41c);
      return;
    }
    if (d2 < c.x420 * c.x420) {
      set_anchor(c, pos, 0.0f);
      return;
    }
    const float d = std::sqrt(d2);
    const float k = c.x420 / d;
    c.x320[0] = c.x410[0] - v90[0] * k;
    c.x320[1] = c.x410[1];
    c.x320[2] = c.x410[2] - v90[2] * k;
    c.x32c = c.x41c < c.x420 ? 0.0f : c.x41c;
    return;
  }
  const AiLink& D = p.links[std::size_t(dest)];
  int node = -1;
  if (C.a == D.a) node = D.a, ldir = 0;
  else if (C.a == D.b) node = D.b, ldir = 1;
  else if (C.b == D.a) node = C.b, ldir = 0;
  else if (C.b == D.b) node = C.b, ldir = 1;
  // With a set the destination link doesn't carry, the shared node must let it through (+0x56), else the table.
  if (node >= 0 && c.x40a != 0xFF && !set_bit(std::uint16_t(D.x16), c.x40a) &&
      !set_bit(std::uint16_t(p.nodes[std::size_t(node)].x56), c.x40a))
    node = -1;
  int nx = node >= 0 ? dest : next_link(p, c, ldir);
  if (nx >= 0) {
    const AiLink& N = p.links[std::size_t(nx)];
    const std::uint32_t v = lflags(N, ldir);
    if (v & 0xDFFFFFFFu) {
      if (v & 0xD8000000u) {
        set_anchor(c, pos, 0.0f);
        c.x440 |= 0x100u;
        c.x450 = v;
        return;
      }
      if (!(v & c.x44c)) {
        c.x440 |= 0x300u;
        c.x450 = v;
        nx = -1;
      } else {
        c.x294 |= 0x800u;
        c.x444 |= 0x40000000u;
      }
    }
    if (nx >= 0) {
      float aim[3];
      if (nx == dest) {
        std::memcpy(aim, c.x410, sizeof aim);
      } else {
        std::memcpy(aim, p.nodes[std::size_t(lnode(N, ldir))].pos, sizeof aim);
        c.x440 |= 0x800u;
      }
      if (!on_link(c.radius, p, aim, cur, nullptr, c.x40a, c.x3b0)) {
        if (!corners(p, c, cur, nx)) std::memcpy(aim, p.nodes[std::size_t(lnode(N, ldir))].pos, sizeof aim);
        else if (take_corner(c, aim)) c.x440 |= 0x800u;
      }
      set_anchor(c, aim, 0.0f);
      return;
    }
  }
  set_anchor(c, p.nodes[std::size_t(lnode(C, c.x3b4 == 0))].pos, 0.0f);
  if (d3sq(c.x320, pos) < 1.0f) std::memcpy(c.x320, pos, sizeof c.x320);  // DAT_8019C904
}

// 8008E650 (mode 4): wander. At the node ahead, a link other than the current one is chosen at random (8000C0C0
// mod the node's links, then in turn), the first whose flags in its direction are 0 (+0x13C, direction +0xF7); none:
// within the node's circle the creature turns back on its link (8008B204 with the other direction), and the anchor
// is the node ahead. With a link chosen (+0x1A0 |= 0x800): on it -> taken (8008B204), the anchor = its node ahead;
// else the anchor = the chosen link's far node, then 8008BCC0's corner points (not ported: as when it finds none).
// (The set tests: sets never chosen.)
void wander(AiPath& p, Creature& c) {
  const auto ahead = [&](void) { return lnode(p.links[std::size_t(c.x3b0)], c.x3b4 == 0); };
  int n = ahead();
  if (c.x3dc >= 0) {
    const AiLink& w = p.links[std::size_t(c.x3dc)];
    if (w.a != n && w.b != n) c.x3dc = -1;
  }
  if (c.x3dc < 0) {
    const AiNode& N = p.nodes[std::size_t(n)];
    const std::uint32_t u = AIRandomStep();
    const unsigned cnt = N.nlinks;
    for (unsigned i = 0; i < cnt && i < N.links.size(); ++i) {
      const unsigned k = (i + u % cnt) % cnt;
      const int li = k < N.links.size() ? N.links[k] : -1;
      c.x3dc = li;
      if (li >= 0 && li != c.x3b0) {
        const AiLink& w = p.links[std::size_t(li)];
        c.x397 = w.a == n ? 0 : 1;
        if (lflags(w, c.x397) == 0) break;
      }
      c.x3dc = -1;
    }
    if (c.x3dc < 0) {
      const AiNode& A = p.nodes[std::size_t(n)];
      if (xz2(c.pos, A.pos) < A.r2) {
        AIRecSetLink(c, c.pos, c.x3b0, c.x3b4 == 0 ? 1u : 0u);
        n = ahead();
        c.x3d0 = n;
      }
      set_anchor(c, p.nodes[std::size_t(n)].pos, 0.0f);  // DAT_8019C918
      return;
    }
  }
  c.x440 |= 0x800u;
  if (!on_link(c.radius, p, c.x3a0, c.x3dc, nullptr, c.x40a, c.x3b0)) {
    const AiLink& w = p.links[std::size_t(c.x3dc)];
    float aim[3];
    std::memcpy(aim, p.nodes[std::size_t(lnode(w, c.x397 == 0))].pos, sizeof aim);
    if (corners(p, c, c.x3b0, c.x3dc)) take_corner(c, aim);
    set_anchor(c, aim, 0.0f);
    return;
  }
  AIRecSetLink(c, c.pos, c.x3dc, c.x397);
  n = ahead();
  c.x3d0 = n;
  set_anchor(c, p.nodes[std::size_t(n)].pos, 0.0f);
  c.x3dc = -1;
}

// 8008EAC4(aisys, rec, c, ..): the anchor by the destination's mode, then the mode cleared.
void anchor(AiSys& s, Creature& c, float dt) {
  c.x440 &= ~2u;
  // DAT_80408DA0 = 8012A8C8 (the special node in progress, above): handled -> nothing else.
  if (special_node(s, path_of(s, c), c, dt)) return;
  const unsigned mode = c.x440 >> 29;
  if (c.x3ac < 0 || c.x3b0 < 0) {
    set_anchor(c, c.pos, 0.0f);  // DAT_8019C91C
    if (mode == 1) set_anchor(c, c.x410, c.x41c);
    return;
  }
  set_anchor(c, c.pos, 0.0f);
  switch (mode) {
    case 1:
      route(s, c);
      break;
    case 2: {  // (DAT_80408D68 = 1: always 8008E494)
      // 8008E494: the point at the destination's radius (+0x180) toward the creature (x / z, 8000CD68; (r, 0, 0)
      // when on it); the anchor = the path's nearest point to it: 8008A04C(n 0, grounded) from there, with the
      // record's link state (+0x10C..+0x12C) and position put back after.
      float v[3] = {c.pos[0] - c.x410[0], 0.0f, c.pos[2] - c.x410[2]};
      const float d = std::sqrt(v[0] * v[0] + v[2] * v[2]);
      if (d == 0.0f) v[0] = c.x420, v[2] = 0.0f;  // DAT_8019C914
      else v[0] *= c.x420 / d, v[2] *= c.x420 / d;
      float at[3] = {c.x410[0] + v[0], c.x410[1], c.x410[2] + v[2]};
      std::memcpy(c.x320, at, sizeof at);
      c.x32c = 0.0f;
      const int k3ac = c.x3ac, k3b0 = c.x3b0;
      const std::uint8_t k3b4 = c.x3b4;
      const std::uint32_t k3b8 = c.x3b8;
      const float k3bc = c.x3bc, k3c0 = c.x3c0;
      float k3c4[3], kpos[3];
      std::memcpy(k3c4, c.x3c4, sizeof k3c4);
      std::memcpy(kpos, c.pos, sizeof kpos);
      std::memcpy(c.pos, at, sizeof at);
      track(s, c, 0, 1);
      std::memcpy(c.x320, c.x3c4, sizeof c.x320);
      c.x3ac = k3ac, c.x3b0 = k3b0, c.x3b4 = k3b4, c.x3b8 = k3b8, c.x3bc = k3bc, c.x3c0 = k3c0;
      std::memcpy(c.x3c4, k3c4, sizeof k3c4);
      std::memcpy(c.pos, kpos, sizeof kpos);
      break;
    }
    case 3: {  // round the destination at max(radius, dist), 0.5 ahead (DAT_8019C920, read as a float)
      const float r = c.x420 < c.x41c ? c.x41c : c.x420;
      const std::int32_t a = std::int32_t(NuAtan2D(c.pos[0] - c.x410[0], c.pos[2] - c.x410[2]));  // 8000ABDC
      float w[3] = {0.0f, 0.0f, r};
      rot(w, w, a);
      float on[3] = {c.x410[0] + w[0], c.x410[1] + w[1], c.x410[2] + w[2]};
      const std::int32_t a2 = (c.x440 & 0x400000u) ? std::int16_t(a - 0x4000) : std::int16_t(a + 0x4000);
      float w2[3] = {0.0f, 0.0f, 0.5f};
      rot(w2, w2, a2);
      for (int k = 0; k < 3; ++k) c.x320[k] = on[k] + w2[k];
      c.x32c = 0.0f;
      c.x440 |= 0x200000u;
      break;
    }
    case 4:
      wander(s.paths[std::size_t(c.x3ac)], c);
      break;
    case 6: {
      float keep[3];
      std::memcpy(keep, c.x410, sizeof keep);
      route(s, c);
      std::memcpy(c.x410, keep, sizeof keep);
      break;
    }
    default:
      break;
  }
  c.x440 &= 0x1FFFFFFFu;
}

}  // namespace

void AIFloorCentre(Creature& c, float dt) {
  // 800D3814: +0x1B8 = the next frame's x / z and the collision centre's y (+0x101C x +0xB8 above the feet);
  // +0x3A0 = it with y less AI +0x738 (the hover height: set by the gravity 800E6638 on the frames it hovers,
  // cleared each frame by 800E6BF8; 0 otherwise, so the centre), then raised to the floor (+0x220) when the floor
  // is above it and below the centre + +0xC4 ((+0x1018 - +0x1014) x +0x1024 from 800D4D64 / 800D197C: the entry's
  // top less its bottom). (No test of the floor's 2000000: it fails the second.)
  const float cx = c.vel[0] * dt + c.pos[0], cz = c.vel[2] * dt + c.pos[2];
  const float cy = c.vel[1] * dt + c.height * c.scale + c.pos[1];
  c.x3a0[0] = cx;
  c.x3a0[1] = cy - c.ai.x738;
  c.x3a0[2] = cz;
  const float c4 = (c.top - c.height) * c.x1024;  // +0xC4
  if (c.x3a0[1] < c.floor && c.floor < cy + c4) c.x3a0[1] = c.floor;
}

void AIMoveTrack(AiSys& s, Creature& c, float dt) {  // 8008794C's first part
  if (!(c.x440 & 0x20u) && (!(c.f20c & 0x20000000u) || !(c.x3b8 & 0x8000u) || c.platform != -1)) {
    if (c.x3ac < 0 && s.paths.empty()) {
      std::memcpy(c.x3c4, c.pos, sizeof c.x3c4);
    } else {
      // (DAT_80408D50 = 1 node a frame; 0 with +0x20C 0x2000)
      track(s, c, (c.f20c & 0x2000u) ? 0 : 1, std::int8_t(c.grounded));
    }
    c.x460 = (c.x3b8 & 0x8000u) ? 0.0f : c.x460 + dt;  // DAT_8019C7DC
  } else {
    if (AiPath* p = path_of(s, c); p && c.x3b0 >= 0) {
      const AiLink& l = p->links[std::size_t(c.x3b0)];
      node_special(*p, l.a);
      node_special(*p, l.b);
    }
    if (c.x340 != -1) {
      if (AiPath* p = path_of(s, c)) set_bit(p->x58, c.x340);
    }
    c.x460 = 0.0f;
  }
  c.x43c = nullptr;  // +0x19C
  c.x440 &= 0xEFDFF7DFu;
}

void AIMoveUpdate(float dt, AiSys& s, Creature& c, bool flag20) {  // 8008794C after the script
  (void)dt;
  if ((c.f20c & 0x1800000u) == 0x1000000u) {
    c.x347 = 0;
    c.x3d8 = -1;
    std::memcpy(c.x320, c.pos, sizeof c.x320);
    c.x440 &= 0xFFFFF87Eu;
    c.x444 &= 0x3FFFFFFFu;
  } else {
    c.x450 = 0;
    c.x444 &= 0x3FFFFFFFu;
    const std::uint32_t old = c.x440;
    c.x440 &= 0xFFFFF87Eu;
    if (old & 4u) {  // back to the origin: the spawn record (1) or the record's locator (2)
      const unsigned m = ((old & 0xFFFFF87Fu) >> 3) & 3;
      if (m == 1) {
        if (c.x346 != 0xFF && c.x346 < s.spawns.size()) {
          const AiSpawn& r = s.spawns[c.x346];
          AiPathRef ref;
          ref.path = r.path, ref.link = r.link, ref.x28 = std::uint32_t(std::uint8_t(r.x48));
          AISetDestination(0.0f, 0.0f, c, r.pos, &ref, 1);
        }
      } else if (m == 2) {
        if (c.x39c >= 0 && std::size_t(c.x39c) < s.locators.size()) {
          const AiLocator& l = s.locators[std::size_t(c.x39c)];
          AiPathRef ref;
          ref.path = l.path, ref.link = l.link, ref.x28 = l.x28, ref.x30 = l.x30, ref.x34 = l.x34;
          AISetDestination(0.0f, 0.0f, c, l.pos, &ref, 1);
        }
      } else {
        c.x440 &= ~4u;
      }
    }
    anchor(s, c, dt);
    // The leash (+0x1A8 = +0x448 > 0: SetMaxMovementRange 80132E78 / CreatureAIReset with SetDefaultMovementRange):
    // with a mode (+0x440 bits 3-4), no special link (+0x138) and an AI creature, the origin is the spawn record's
    // point (mode 1) or the record's locator (mode 2). d2 = the x / z squared distance (8000CDFC, v = origin - pos):
    // - not returning (bit 4 clear): past the range but within range + 0.5 (DAT_8019C7E0), a destination leading
    //   away from the origin ((dest - pos) . v < 0, y = 0) is cancelled (dest = pos, +0x8C = 0); past range + 0.5
    //   the creature turns back (bit 4: the next update walks it to the origin, above);
    // - returning: inside the range again clears bit 4.
    const unsigned m = (c.x440 >> 3) & 3;
    if (m && c.x3d8 < 0 && 0.0f < c.x448 && (c.f208 & 0x400u)) {
      const float* origin = nullptr;
      if (m == 1) {
        if (c.x346 != 0xFF && c.x346 < s.spawns.size()) origin = s.spawns[c.x346].pos;  // (the original: no test)
      } else if (m == 2 && c.x39c >= 0 && std::size_t(c.x39c) < s.locators.size()) {
        origin = s.locators[std::size_t(c.x39c)].pos;
      }
      if (origin) {
        static const bool tr = std::getenv("LSW_TRACE_LEASH") != nullptr;
        // LSW_LEASH_TEST (port test, not in the original): once per creature, moved 6 units out along x.
        static const bool test = std::getenv("LSW_LEASH_TEST") != nullptr;
        if (test) {
          static bool sent[256] = {};
          if (c.index >= 0 && c.index < 256 && !sent[c.index]) {
            sent[c.index] = true;
            c.pos[0] = origin[0] + 6.0f, c.pos[2] = origin[2];
          }
        }
        const float r = c.x448;
        const float v[3] = {origin[0] - c.pos[0], 0.0f, origin[2] - c.pos[2]};
        const float d2 = v[0] * v[0] + v[2] * v[2];
        const std::uint32_t was = c.x440;
        if (!(was & 4u)) {
          if (r * r < d2) {
            if (d2 <= (r + 0.5f) * (r + 0.5f)) {
              const float w[3] = {c.x320[0] - c.pos[0], 0.0f, c.x320[2] - c.pos[2]};
              if (w[0] * v[0] + w[1] * v[1] + w[2] * v[2] < 0.0f) {
                for (int k = 0; k < 3; ++k) c.x320[k] = c.pos[k];
                c.x32c = 0.0f;
                if (tr) std::fprintf(stderr, "[leash] creature %d: held at %.2f (range %.2f)\n", c.index,
                                     std::sqrt(d2), r);
              }
            } else {
              c.x440 = was | 4u;
              if (tr) std::fprintf(stderr, "[leash] creature %d: %.2f out (range %.2f): back to the origin\n",
                                   c.index, std::sqrt(d2), r);
            }
          }
        } else if (d2 < r * r) {
          c.x440 = was & ~4u;
          if (tr) std::fprintf(stderr, "[leash] creature %d: back inside (%.2f)\n", c.index, std::sqrt(d2));
        }
      }
    }
  }
  // The point walked to (+0x90): at most +0x9C toward the anchor, stopping +0x8C (+ +0x9C) short of it.
  const float r0 = c.x32c != 0.0f ? c.x33c : 0.0f;
  float v[3] = {c.x320[0] - c.pos[0], c.x320[1] - c.pos[1], c.x320[2] - c.pos[2]};
  if (!flag20) v[1] = 0.0f;  // 8000CD68 (x / z) without level flag 0x20, else 8000CCA4
  const float d = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (d <= r0 + c.x33c + c.x32c) {
    const float num = r0 + c.x32c;
    const float k = (d != 0.0f && num != 0.0f) ? num / d : 0.0f;  // 8000ED58
    for (int i = 0; i < 3; ++i) c.x330[i] = c.x320[i] - v[i] * k;
  } else {
    const float k = (d != 0.0f && c.x33c != 0.0f) ? c.x33c / d : 0.0f;
    for (int i = 0; i < 3; ++i) c.x330[i] = c.pos[i] + v[i] * k;
  }
  static unsigned seen[64] = {};
  if (trace() && ((c.x320[0] != c.pos[0] || c.x320[2] != c.pos[2]) || (seen[c.index & 63]++ % 200) == 0))
    std::fprintf(stderr, "[move] %d pos (%.2f %.2f %.2f) path %d link %d dir %d on %d anchor (%.2f %.2f %.2f) to (%.2f %.2f %.2f) node %d speed %.2f vel (%.2f %.2f) x440 %08X\n",
                 c.index, c.pos[0], c.pos[1], c.pos[2], c.x3ac, c.x3b0, c.x3b4, (c.x3b8 >> 15) & 1, c.x320[0],
                 c.x320[1], c.x320[2], c.x410[0], c.x410[1], c.x410[2], c.x3d0, c.ai.pad ? c.ai.pad->speed : -1.0f,
                 c.vel[0], c.vel[2], c.x440);
}

// 8008F660(rec): with sets on the path, the next one (from +0x40B) the creature (+0x408) and its link (+0x16) share.
void AIPickPathSet(Creature& c) {
  AiSys* s = AISys();
  AiPath* p = s ? path_of(*s, c) : nullptr;
  if (!p || p->sets.empty() || c.x3b0 < 0) return;
  pick_set(c, *p, c.x408 & std::uint16_t(p->links[std::size_t(c.x3b0)].x16));
}

// 8008A04C(aisys, c, rec, n, grounded), for callers outside the AI move code.
void AITrackLinks(AiSys& s, Creature& c, int n, int grounded) { track(s, c, n, grounded); }

// 8008B4D8(aisys, p, ref, 0, 0xFF) on a cleared ref (Jedi_B's 800C1DA8): the ref's flag 0x8000 cleared; no paths (or a
// first one without a name): nothing. The ref's path = the current one (aisys +0xC's +8) with its node counter and
// link 0, so the link tests run from node 0 over min(0xFF, nodes) nodes, each node's links in turn (8008ACD8, radius
// 0, no set test; the tried bits only skip a link already tested, which would fail again). The first link holding
// the point: +0x28 = 0, the link, +0x2C |= 0x8000 (| 0x1000 when a node's radius <= 0.05), +0x34 = the point's x
// across the link, +0x30 = its z along it / the link's length.
// With a link already in the ref (8012D8F8 copies the creature's): that link first, then the other links of its node
// by the direction byte (+0x08: 0 the first node), then of its other node (each skipping the link itself), before the
// node loop. n = the most nodes the loop tests (0xFF, or 1 for 8012D8F8: one node a call, the counter going on).
bool AILocatorTrack(AiSys& s, const float pt[3], AiPathRef& ref, std::uint32_t& flags, int limit) {
  flags &= ~0x8000u;
  if (s.paths.empty() || s.paths[0].name.empty()) return false;
  const int path = 0 <= s.cur_path && s.cur_path < int(s.paths.size()) ? s.cur_path : 0;
  if (ref.path != path) ref.path = path, ref.link = -1, flags &= 0x0000FFFFu;
  AiPath& p = s.paths[std::size_t(path)];
  auto test = [&](int li) {
    float loc[2];
    if (!on_link(0.0f, p, pt, li, loc)) return false;
    const AiLink& L = p.links[std::size_t(li)];
    const bool small = p.nodes[L.a].r <= 0.05f || p.nodes[L.b].r <= 0.05f;  // (DAT_80408D5C)
    ref.x28 = 0;
    ref.link = li;
    flags = (flags & 0xFFFFEFFFu) | (small ? 0x1000u : 0u) | 0x8000u;
    ref.x34 = loc[0];
    ref.x30 = loc[1] / L.x1c;
    return true;
  };
  if (0 <= ref.link && std::size_t(ref.link) < p.links.size()) {
    const int l0 = ref.link;
    if (test(l0)) return true;
    const AiLink& L = p.links[std::size_t(l0)];
    const bool second = ((ref.x28 >> 24) & 0xFFu) != 0;
    const int nodes[2] = {second ? L.b : L.a, second ? L.a : L.b};
    for (int nd : nodes) {
      if (std::size_t(nd) >= p.nodes.size()) continue;
      const AiNode& N = p.nodes[std::size_t(nd)];
      for (std::size_t k = 0; k < N.nlinks && k < N.links.size(); ++k)
        if (N.links[k] != l0 && test(N.links[k])) return true;
    }
  }
  const int count = int(p.nodes.size());
  int n = count < limit ? count : limit;
  for (; n != 0; --n) {
    const unsigned at = flags >> 16;
    if (at < p.nodes.size()) {
      const AiNode& N = p.nodes[at];
      for (std::size_t k = 0; k < N.nlinks && k < N.links.size(); ++k) {
        const int li = N.links[k];
        float loc[2];
        if (!on_link(0.0f, p, pt, li, loc)) continue;
        const AiLink& L = p.links[std::size_t(li)];
        const bool small = p.nodes[L.a].r <= 0.05f || p.nodes[L.b].r <= 0.05f;  // (DAT_80408D5C)
        ref.x28 = 0;
        ref.link = li;
        flags = (flags & 0xFFFFEFFFu) | (small ? 0x1000u : 0u) | 0x8000u;
        ref.x34 = loc[0];
        ref.x30 = loc[1] / L.x1c;
        return true;
      }
    }
    const unsigned next = count ? (at + 1) % unsigned(count) : 0u;
    flags = (next << 16) | (flags & 0xFFFFu);
  }
  return false;
}

}  // namespace lsw
