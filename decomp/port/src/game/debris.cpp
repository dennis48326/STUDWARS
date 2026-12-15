// TT's particle system: .ptl files (8006A6C8 / 80069C40 / 80069ACC, the reader 8006F0BC .. 8006F8A8), the slots
// (8006B1E0 / 8006AE9C / 8006B03C), name lookup 800633A4, the effect tables 800911D0, the spawn calls 800958F8 /
// 80095A44 / 800959D4, the particles' pools, instances, generators, clocks and wheel (part 46), their per-frame
// work (80061454, 8005DA6C, 800622F0; part 47) and the placed emitters' start (8006AD0C, 8010B5F0; part 48).
// The .anm effects are part 49, the draw (80060F58 / 80026F0C / 80026710, 8006E3E0) part 50, class 7's heat
// haze part 51; the .obj objects (80066524) are game/obj_effects.cpp. Not yet: pass 4 (2D).
#include "game/burnout.hpp"
#include "game/debris.hpp"
#include "game/effects.hpp"
#include "game/sfx.hpp"
#include "game/aiscript.hpp"
#include "game/camera.hpp"
#include "game/emitters.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "nu2/nurndr.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/numath.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/nustring.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace lsw {
namespace {

constexpr int kRecords = 0x100;   // DAT_804083F4 (800CA018 -> 8005CDF4(.., 0x100, 0x200, 0x100))
constexpr int kEmitters = 0x200;  // 803AC5B8

std::vector<PtlRecord> g_records(kRecords);  // DAT_80408400
PtlRecord* g_list[kRecords] = {};            // DAT_804083FC (index = effect id; 0 = the default record)
int g_loaded = 0;                            // DAT_804085D8 (record 0 counts)
PtlEmitter g_emitters[kEmitters];            // 803AC5B8
int g_emitter_count = 0;                     // DAT_804085E4
int g_slot_used[8] = {};                     // DAT_8038E820
const NuPortalSet* g_slot_portals[8] = {};   // DAT_803B6DB8: the scene each slot was loaded with (its portals)
int g_slot_started[8] = {};                  // DAT_803B6DD8: 8006AD0C has run for the slot
int g_general_slot = -1, g_char_slot = -1, g_level_slot = -1;  // DAT_80408494 / 98 / 9C
EffectTable g_global;                        // DAT_80408F74's table

// 8006F0BC .. 8006F8A8: the file in 0x1000-byte reads (here at once), values byte-swapped (DAT_804087D4 = 1 while a
// .ptl is read: the files are little-endian).
struct Reader {
  std::vector<std::uint8_t> b;
  std::size_t p = 0;
  bool over = false;
  void take(void* dst, std::size_t n) {
    if (p + n > b.size()) {  // (past the end the original keeps its buffer's old bytes: zeros here)
      std::memset(dst, 0, n);
      over = true;
      p = b.size();
      return;
    }
    std::memcpy(dst, b.data() + p, n);
    p += n;
  }
  std::int32_t i32() {  // 8006F37C
    std::uint8_t v[4];
    take(v, 4);
    return std::int32_t(std::uint32_t(v[0]) | std::uint32_t(v[1]) << 8 | std::uint32_t(v[2]) << 16 |
                        std::uint32_t(v[3]) << 24);
  }
  float f32() {  // 8006F28C
    const std::uint32_t u = std::uint32_t(i32());
    float f;
    std::memcpy(&f, &u, 4);
    return f;
  }
  std::int16_t i16() {  // 8006F55C / 8006F63C
    std::uint8_t v[2];
    take(v, 2);
    return std::int16_t(v[0] | v[1] << 8);
  }
  std::uint8_t u8() {  // 8006F71C
    std::uint8_t v;
    take(&v, 1);
    return v;
  }
  void name(char* dst) {  // 8006F7E8(dst, 0x10)
    take(dst, 16);
  }
};

void pairs(Reader& r, float (*a)[2]) {
  for (int i = 0; i < 8; ++i) a[i][0] = r.f32(), a[i][1] = r.f32();
}

// 80069C40(record, version, kind). Short-to-float fields of old versions are / 60 (DAT_80197FB0).
void read_record(Reader& r, PtlRecord& e, int v, int kind) {
  e = PtlRecord{};
  r.name(e.name);
  e.kind = std::uint8_t(kind);
  if (v < 0x1C) {  // the rate in particles a frame: x 60 (or one every -n frames)
    const int n = r.i16();
    e.x14 = std::int16_t(n > 0 ? n * 0x3C : n < 0 ? 0x3C / -n : 0);
  } else {
    e.x14 = r.i16();
  }
  e.x12 = r.i16();
  for (float& f : e.x18) f = v < 0x1C ? float(r.i16()) / 60.0f : r.f32();
  e.x2c = r.u8(), e.x2d = r.u8(), e.x2e = r.u8(), e.x2f = r.u8();
  e.x30 = r.f32();
  if (v < 6) e.x34 = 0.0f, e.x38 = 25.0f;  // DAT_80197FB4 / B8
  else e.x34 = r.f32(), e.x38 = r.f32();
  e.x3c = v < 10 ? 0.0f : r.f32();
  e.x40 = v > 0x16 ? r.f32() : 0.0f;
  e.x44 = v < 0x18 ? 0.5f : r.f32();  // DAT_80197FBC
  if (v < 7) r.i32(), r.i32();
  e.x48 = r.f32(), e.x4c = r.f32(), e.x50 = r.f32(), e.x54 = r.f32();
  if (v <= 0x11) r.f32(), r.f32(), r.f32();
  e.x58 = r.f32(), e.x5c = r.f32(), e.x60 = r.f32();
  if (v <= 0x11) r.f32(), r.f32(), r.f32();
  if ((v == 0x12 || v == 0x13) && e.x2c == 6) e.x54 += e.x54, e.x60 += e.x60;
  if (v < 0x1D) e.x64 = e.x68 = e.x6c = 0.0f;
  else e.x64 = r.f32(), e.x68 = r.f32(), e.x6c = r.f32();
  for (float& f : e.x70) f = r.f32();
  e.xa8 = r.i16();
  e.xaa = r.u8(), e.xab = r.u8();
  for (float& f : e.xac) f = r.f32();
  for (PtlRecord::Colour& c : e.colours) {
    c.t = r.f32();
    if (v < 0x21) {  // (char)(int) of floats
      for (int k = 0; k < 3; ++k) c.c[k] = std::uint8_t(int(r.f32()));
    } else {
      for (int k = 0; k < 3; ++k) c.c[k] = r.u8();
      r.u8();
    }
  }
  pairs(r, e.x100);
  if (v < 0x15) e.x140 = e.x144 = 0.125f;  // DAT_80197FC0
  else e.x140 = r.f32(), e.x144 = r.f32();
  e.x148 = r.f32(), e.x14c = r.f32();
  pairs(r, e.x150);
  pairs(r, e.x190);
  e.x1d0 = r.f32(), e.x1d4 = r.f32();
  pairs(r, e.x1d8);
  pairs(r, e.x218);
  pairs(r, e.x258);
  e.x298 = r.f32(), e.x29c = r.f32(), e.x2a0 = r.f32(), e.x2a4 = r.f32();
  if (v < 3) {
    e.x2ec = 0;
  } else {
    pairs(r, e.x2ac);
    e.x2ec = r.u8();
  }
  e.x2ed = v < 0x11 ? 0 : r.u8();
  if (e.x2e == 7) e.x2ed = 2;
  if (e.x2ed == 4 && DebrisTrace()) std::fprintf(stderr, "[debris] %s: list 4 (the 2D pass)\n", e.name);  // (not in the original)
  e.x2ee = v > 0x1E ? r.u8() : 3;
  if (v > 0x1F) {
    e.x2ef = r.u8();
    e.x2f0 = r.f32(), e.x2f4 = r.f32(), e.x2f8 = r.f32();
  } else {
    e.x2ef = 0;
    e.x2f0 = e.x2f4 = e.x2f8 = 1.0f;  // DAT_80197FC4
  }
  if (v > 0x1D) {
    e.x2fc = r.f32(), e.x300 = r.f32(), e.x304 = r.f32();
    pairs(r, e.x308);
    pairs(r, e.x348);
    pairs(r, e.x388);
  } else {  // (the defaults as written: some pair entries only)
    e.x388[0][1] = 0.0f;   // +0x38C
    e.x300 = 0.1f;         // DAT_80197FC8
    e.x388[1][1] = 1.0f;   // +0x394
    e.x2fc = 1.0f;
    e.x304 = 0.0f;
    e.x308[0][0] = 0.0f, e.x308[0][1] = 0.0f, e.x308[1][0] = 1.0f, e.x308[1][1] = 1.0f;
    e.x348[0][0] = 0.0f, e.x348[0][1] = 0.0f, e.x348[1][0] = 1.0f, e.x348[1][1] = 1.0f;
    e.x388[0][0] = 0.0f, e.x388[1][0] = 1.0f;
  }
  for (std::int16_t& s : e.x3c8) s = -1;
  if (v > 0x16) {
    const int n = r.i32();
    for (int i = 0; i < n; ++i) {
      char nm[16];
      r.name(nm);
      const int id = SfxFindN(nm, 0x10);  // 8006DDC4(name, 0x10)
      const std::int32_t a = r.i32(), b = r.i32();
      if (i < 4) {  // (the original writes on past the fourth: no file has more)
        e.sfx[i].id = id, e.sfx[i].a = a, e.sfx[i].b = b;
        std::memcpy(e.sfx[i].name, nm, 16);
      }
    }
    for (int i = n; i < 4; ++i) e.sfx[i].id = -1;
  } else {
    for (PtlRecord::Sfx& s : e.sfx) {
      if (v < 0xB) s.id = -1, s.a = 0, s.b = 0;
      else s.id = r.i32(), s.a = r.i32(), s.b = r.i32();
    }
  }
  if (v > 0xF) e.x408 = std::int16_t(r.i32()), e.x40c = r.f32();
  else e.x408 = 0, e.x40c = 0.0f;
  if (v > 0x18) e.x40a = std::int16_t(r.i32()), e.x414 = r.f32();
  else e.x40a = 5, e.x414 = 0.5f;
  e.x410 = v > 0x19 ? r.f32() : 0.0f;
}

// 80069ACC: +0x12 = the particles alive at once: rate x (on / (on + off) over the life) x life, at least 1, x (+0x408
// + 1). (Running emitters of the record are resized, 80064424: none run here.)
void record_counts(PtlRecord& e) {
  const float life = e.x70[13];  // +0xA4
  float on = 0.0f, t = 0.0f;
  if (0.0f < life) {
    const float burst = e.x18[1] + e.x18[2];  // +0x1C + +0x20
    float l = life;
    do {
      float d = burst;
      if (l - t < burst) d = l - t;
      on += d;
      float off = e.x18[3];  // +0x24
      const float rest = e.x70[13] - (t + d);
      if (rest < off) off = rest;
      t = t + d + off;
      l = e.x70[13];
    } while (t < l);
  }
  int n = int(float(e.x14) * (on / t) * e.x70[13]);
  std::int16_t s = std::int16_t(n);
  if (s < 1) s = 1;
  e.x12 = std::int16_t(s * (e.x408 + 1));
}

int priority_of(int effect) {  // 8006A6C8 / 80063F80: by the record's +0x2E
  if (effect == -1 || !g_list[effect]) return 30000;
  switch (g_list[effect]->x2e) {
    case 2: return 50000;
    case 3: return 40000;
    case 7: return 20000;
    default: return 30000;
  }
}

void read_emitters(Reader& r, int v, int slot) {  // 8006A6C8's kinds 1 / 2
  int n = r.i32();
  if (0x200 < g_emitter_count + n) n = 0x200 - g_emitter_count;
  int i = 0;
  for (int k = 0; k < n; ++k) {
    while (g_emitters[i].state != -1) ++i;
    PtlEmitter& m = g_emitters[i];
    m = PtlEmitter{};
    m.slot = std::int8_t(slot);
    m.pos[0] = r.f32(), m.pos[1] = r.f32(), m.pos[2] = r.f32();
    if (v > 6) {
      m.x14 = r.i16(), m.x16 = r.i16(), m.x18 = r.i16(), m.x1a = r.i16();
    } else {
      m.x14 = 0, m.x16 = 0;
      m.x18 = std::int16_t(r.i32()), m.x1a = std::int16_t(r.i32());
    }
    m.x1c = v > 0x15 ? r.i16() : 0;
    if (v > 0x21) m.x20 = r.f32();
    else if (v < 8) m.x20 = 0.0f;
    else m.x20 = float(r.i32()) / 60.0f;  // DAT_80197FD8
    r.name(m.name);
    m.state = 99999;
    m.effect = DebrisFind(m.name, slot);
    // (DAT_804085FC counts the names not found.)
    if (v < 9) m.x34 = 0, m.x38 = -1, m.x3c = 0.0f;
    else m.x34 = r.i32(), m.x38 = r.i32(), m.x3c = r.f32();
    if (v < 0xC) m.x42 = 0, m.x40 = 0, m.x44 = 0.0f;
    else m.x40 = r.i16(), m.x42 = r.i16(), m.x44 = r.f32();
    m.x48 = v < 0xD ? 0.9f : r.f32();  // DAT_80197FE0
    m.x4c = v < 0xF ? 0 : r.i16();
    if (v < 0x1B) {
      m.priority = std::int16_t(std::uint16_t(priority_of(m.effect)));
      m.x50 = 0;
    } else {
      m.priority = r.i16();
      m.x50 = r.u8();
    }
    ++g_emitter_count;
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The particles (part 46): pools (8005CDF4 / 8005CB34), instances (8005D9C0, 80060120, 8005EF6C), spawning
// (8005F114, 8005F254, 8005FF74, the generators 801BB3D8 and motion functions 801BB40C), the clocks and the timer
// wheel (80062FF8, 80062DA0, 800621C8, 80062B38) and stopping (8005EB80, 8005E80C, 8005ECC8). The per-frame work
// on the particles (80061454 timers, 8005DA6C bursts, 800622F0) is part 47; the draw is part 50 (below).
namespace {

constexpr int kBlocks = 0x100;      // DAT_804083CC (800CA018 -> 8005CDF4's param_6): blocks of 32 particles
constexpr int kBlocks7 = 0x20;      // DAT_804083D0 (.sdata): class-7 blocks of 12 particles
constexpr int kInstances = 0x200;   // DAT_804083F0 (param_7)
constexpr int kTimers = (kBlocks + kBlocks7) * 2;  // 8005CB34: 0x2C-byte entries at DAT_8040AE84, pointers DAT_8040AE78
constexpr int kNodes = kBlocks + kBlocks7;         // DAT_8040AE90: 100-byte draw nodes
constexpr bool kRetrace60 = true;  // 80027348: NgcVideo_GetCurrentRetraceRate() != 50 (an NTSC console)

// A particle (0x20 bytes at block + 0x20 + i x 0x20).
struct Particle {
  float pos[3];   // +0x00 (where it starts; the draw moves it by its age)
  float time;     // +0x0C: birth time on the instance's clock
  float vel[3];   // +0x10
  float rate;     // +0x1C: 64 / life (DAT_801954A4); new blocks start at time 0, 32768.0
};
struct Block {  // 8005CB34: 0x430 bytes a block (0x1B0 for class 7, 12 particles)
  // +0x00: a PS2 DMA tag (80039E78) that the draw walks (80026F0C): +0x03's high nibble 2 = more blocks
  // follow (the next at +0x04), 6 = the last. 8003A0E0 sets them.
  std::uint8_t tag = 0;
  Block* link = nullptr;  // +0x04
  Particle p[32] = {};    // +0x20
};
// 8003A0E0(blocks, n): the blocks chained in order for the draw (the last one tagged 6).
void chain_blocks(Block** b, int n) {
  if (n <= 0) return;
  b[n - 1]->tag = 6, b[n - 1]->link = nullptr;
  for (int i = n - 2; i >= 0; --i) b[i]->tag = 2, b[i]->link = b[i + 1];
}
struct Instance;
void shape_build(PtlRecord& r);  // 8006E3E0 (the draw, below)
using GenFn = Particle* (*)(float t, Instance& in, PtlRecord& r);
using MotionFn = void (*)(Instance& in, const PtlRecord& r, Particle& p);
struct TrailPoint {  // +0x168 + k x 0x1C
  float pos[3], vel[3], time;
};
// A particle instance (DAT_80408404 + i x 0x2EC). Fields by their offset.
struct Instance {
  Block* blocks[32] = {};       // +0x000
  float a[4][4] = {};           // +0x080 (8005F254's matA, translation zeroed)
  float b[4][4] = {};           // +0x0C0: the generators' frame (matB, translation zeroed)
  std::int16_t nblocks = 0;     // +0x100
  std::int16_t effect = 0;      // +0x102: the record (0 = free)
  std::int16_t mode = 0;        // +0x104: 1 = a burst (8005F114), 2 = restarted (800621C8)
  std::int16_t count = 0;       // +0x106: particles
  std::int16_t timed = 0;       // +0x108: blocks given trash timers
  std::int16_t cursor = 0;      // +0x10A: the next particle written
  std::int16_t nblocks_seen = 0, count_seen = 0;  // +0x10C / +0x10E
  float origin[3] = {};         // +0x110
  float pos[3] = {};            // +0x11C
  float vel[3] = {};            // +0x128
  float extra[3] = {};          // +0x134 (8005F114's 4th argument)
  GenFn gen = nullptr;          // +0x140
  MotionFn motion = nullptr;    // +0x144
  Instance* next = nullptr;     // +0x148: wheel bucket links
  Instance* prev = nullptr;     // +0x14C
  std::int16_t x150 = 0, x152 = 0;  // generator 7's yaw / roll
  std::int32_t x154 = 0;
  std::int16_t delay = 0;       // +0x158: wheel frames to wait
  float x15c = 0, x160 = 0, x164 = 0;  // 8005EF6C's times
  TrailPoint trail[8] = {};     // +0x168
  std::int16_t trail_i = 0, trail_n = 0;  // +0x248 / +0x24A
  float trail_next = 0;         // +0x24C
  std::int32_t x250 = 0, x254 = -1;
  float x258 = 0;
  std::int16_t x25c = 0, x25e = 0;  // +0x25E: generator 10's plane yaw
  float x260 = 0;               // +0x260: generators 9 / 10's ground height / plane distance
  float x264 = 0;               // +0x264: their bounce (0.9)
  std::int16_t sfx[4] = {};     // +0x268 (9999 none)
  std::int16_t x270 = 0;        // +0x270: an area (800622F0, against DAT_8040840C)
  std::int16_t x272 = -1;
  std::uint8_t x274 = 0, x275 = 0, x276 = 0, x277 = 0, x278 = 0, x279 = 0;
  const NuPortalSet* x27c = nullptr;  // +0x27C: the scene whose portal room +0x272 is (800648F4)
  float x280 = 0;               // +0x280: the bounds' radius (80060BF8; 0 = not made)
  float box[6] = {};            // +0x284: the bounds' min x, y, z, max x, y, z (in bmtx's frame)
  float bmtx[4][4] = {};        // +0x29C: matrix A with the origin added when the bounds were made
  float x2dc = 0;               // +0x2DC: the camera distance (800622F0)
  float start = 0;              // +0x2E0
  float last = 0;               // +0x2E4: the last spawn time
  std::uint16_t priority = 0;   // +0x2E8
};
// A trash / event timer (0x2C bytes).
struct Timer {
  Block* block = nullptr;   // +0x00
  int frames = 0;           // +0x04
  int type = 0;             // +0x08: 1 block life, 2 / 9 release, 5 ground hit, 6 plane hit
  Instance* inst = nullptr; // +0x0C
  Timer* next = nullptr;    // +0x10
  int index = 0;            // +0x14: the particle in the block
  float time = 0;           // +0x18
  std::int16_t effect = 0, x1e = 0, x20 = 0;  // +0x1C / +0x1E / +0x20
  float ground = 0, bounce = 0;               // +0x24 / +0x28
};
// A draw node (100 bytes).
struct DrawNode {
  Block* first = nullptr;      // +0x00
  PtlRecord* rec = nullptr;    // +0x04
  Instance* inst = nullptr;    // +0x08
  std::uint32_t w[19] = {};    // +0x0C .. +0x54 (the draw's)
  DrawNode* prev = nullptr;    // +0x58
  DrawNode* next = nullptr;    // +0x5C
  std::uint16_t priority = 0;  // +0x60
};

std::vector<Block> g_block_mem(kBlocks), g_block7_mem(kBlocks7);
Block* g_blocks[kBlocks] = {};    // DAT_8040AE88 (a stack: [0, used) handed out)
Block* g_blocks7[kBlocks7] = {};  // DAT_8040AE8C
int g_blocks_used = 0, g_blocks7_used = 0;  // DAT_8040AE98 / DAT_8040AE94
bool g_haze_ready = false;  // DAT_80408428 (80063BCC)
std::vector<Instance> g_inst(kInstances);   // DAT_80408404
std::int16_t g_inst_free[kInstances] = {};  // DAT_804083E0
int g_inst_used = 0;                        // DAT_8040AEB4
Timer g_timer_mem[kTimers];                 // DAT_8040AE84
Timer* g_timers[kTimers] = {};              // DAT_8040AE78
int g_timers_used = 0;                      // DAT_8040AE74
Timer* g_tbucket[2][32] = {};               // DAT_8038E5D8: [clock][bucket] (clock 1 = the always clock)
int g_tcur[2] = {};                         // DAT_8040AE7C / DAT_8040AE80
DrawNode g_nodes[kNodes];                   // DAT_8040AE90
DrawNode* g_draw_lists[5] = {};             // DAT_8038E6D8 (by the record's +0x2ED)
Instance* g_wheel[32] = {};                 // DAT_8038E714
int g_wheel_cur = 0;                        // DAT_8040AEB0
std::uint8_t g_emitter_cmd[0x80] = {};      // DAT_8038E7A0 (800621C8, by the instance's +0x254)
float g_clock = 0;                          // DAT_804083BC: the game clock
float g_clock_always = 0;                   // DAT_804083C0: runs while paused too (records with +0x2ED 4)
float g_dt = 1.0f / 60.0f;                  // DAT_804083C8 (800649FC)
int g_frame_count = 0;                      // DAT_804083C4
std::uint32_t g_seed = 0x005C0999;          // DAT_80408410 (.sdata)
int g_recycle_frames = 0, g_recycle_rec = 0;  // DAT_8040841C / DAT_80408420
long g_spawned = 0;                         // (not in the original: the trace's count)

// 8000C07C(&DAT_80408410): a float in [0, 1).
float rand01() {
  g_seed = g_seed * 0x19660Du + 0x3C6EF35Fu;
  const std::uint32_t bits = (g_seed & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}
float rand_pm(float range) {  // (2 rand - 1) x range, as the generators compute it
  const float r = rand01();
  return float(double(r) + double(r)) * range - range;
}

// 80155684: MSL rand(). Its only caller in the DOL is debris (80064E08), so its state here is the original's, from 1
// (the library's start).
std::uint32_t g_rand_next = 1;
int msl_rand() {
  g_rand_next = g_rand_next * 0x41C64E6Du + 0x3039u;
  return int(g_rand_next & 0x7FFFFFFFu);
}

// 8000AEC4: asin as a 16-bit angle (as aimove.cpp's).
std::int32_t asin16(float v) {
  const bool neg = v < 0.0f;
  if (neg) v = -v;
  if (!(v < 1.0f)) return neg ? -0x4000 : 0x4000;
  const float r = std::sqrt(1.0f - v);
  const float poly = v * -0.018729299f * v * v + (v * 0.074261002f * v + (v * -0.21211439f + 1.5707288f));
  std::int16_t a = std::int16_t(int((1.5707964f - r * poly) * 10430.378f));
  if (neg) a = std::int16_t(-a);
  return a;
}

// 8000C934: about z (x' = x c - y s, y' = x s + y c). 8000C8BC: about y.
void rot_z(float* o, const float* v, int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float x = v[0], y = v[1];
  o[0] = float(double(x) * c - double(float(double(y) * s)));
  o[1] = float(double(x) * s + double(float(double(y) * c)));
  o[2] = v[2];
}
void rot_y(float* o, const float* v, int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float x = v[0];
  o[0] = float(double(x) * c + double(float(double(v[2]) * s)));
  o[1] = v[1];
  o[2] = float(double(v[2]) * c - double(float(double(x) * s)));
}
// 8000ED80: v x m (row vector, with the translation row).
void xform(float* o, const float* v, const float m[4][4]) {
  const float x = v[0], y = v[1], z = v[2];
  o[0] = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
  o[1] = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
  o[2] = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
}
// 8000E540 / 8000E3C0 / 8000E250: m = m x Rot(angle) about z / y / x (per row).
void mtx_rot_z(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  for (int r = 0; r < 4; ++r) {
    const float x = m[r][0], y = m[r][1];
    m[r][1] = float(double(x) * s + double(float(double(y) * c)));
    m[r][0] = float(double(x) * c - double(float(double(y) * s)));
  }
}
void mtx_rot_x(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  for (int r = 0; r < 4; ++r) {
    const float y = m[r][1], z = m[r][2];
    m[r][2] = float(double(y) * s + double(float(double(z) * c)));
    m[r][1] = float(double(y) * c - double(float(double(z) * s)));
  }
}
void identity(float m[4][4]) {  // DAT_801B0F08
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = r == k ? 1.0f : 0.0f;
}
void copy_mtx(float d[4][4], const float s[4][4]) { std::memcpy(d, s, sizeof(float) * 16); }

// 80064A58: the distance to DAT_804083DC (800CA018 -> 80064A50(&DAT_80313298): the frame camera's eye, 80313268's
// translation row; here the game camera's).
float eye_distance(const float* p) {
  const float* e = GameCamera().mtx[3];
  const float d[3] = {p[0] - e[0], p[1] - e[1], p[2] - e[2]};
  return std::sqrt(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
}

// 80064CA4: append to a timer list.
void timer_append(Timer* t, Timer** head) {
  while (*head) head = &(*head)->next;
  *head = t;
  t->next = nullptr;
}
void timer_unlink(Timer* t, Timer** head) {
  for (Timer** p = head; *p; p = &(*p)->next)
    if (*p == t) {
      *p = t->next;
      break;
    }
  t->next = nullptr;
}
Timer* timer_alloc() {  // DAT_8040AE78[DAT_8040AE74++] (unchecked in the original)
  if (g_timers_used >= kTimers) return nullptr;  // (port guard)
  return g_timers[g_timers_used++];
}
void timer_free(Timer* t) {
  t->next = nullptr;
  g_timers[--g_timers_used] = t;
  t->block = nullptr;
}

// 80064BF4: the wheel bucket holding an instance. 80064C54: unlink from it. The head insert (80060120 / 80062B38).
Instance** wheel_bucket_of(Instance& in) {
  for (Instance*& head : g_wheel)
    for (Instance* p = head; p; p = p->next)
      if (p == &in) return &head;
  return nullptr;
}
void wheel_unlink(Instance& in, Instance** bucket) {
  if (!in.prev) {
    *bucket = in.next;
    if (in.next) in.next->prev = nullptr;
  } else {
    in.prev->next = in.next;
    if (in.next) in.next->prev = in.prev;
  }
  in.next = in.prev = nullptr;
}
void wheel_push(Instance& in, Instance** bucket) {
  if (*bucket) (*bucket)->prev = &in;
  in.next = *bucket;
  *bucket = &in;
}

PtlRecord* record_of(const Instance& in) { return g_list[in.effect & 0xFF]; }
int inst_index_of(const Instance& in) { return int(&in - g_inst.data()); }
int priority_by_class(const PtlRecord& r) {  // 80060120 / 8005FF74 / 80063F80: by +0x2E
  return r.x2e == 2 ? 50000 : r.x2e == 3 ? 40000 : r.x2e == 7 ? 20000 : 30000;
}

// 8005D9C0: an instance from the free list, or -1.
int inst_alloc() {
  if (kInstances <= g_inst_used) return -1;
  const int i = g_inst_free[g_inst_used++];
  Instance& in = g_inst[std::size_t(i)];
  for (Block*& b : in.blocks) b = nullptr;
  in.x274 = 1;
  in.timed = 0;
  in.x272 = -1;
  in.x27c = nullptr;
  in.nblocks = in.cursor = in.count = in.nblocks_seen = in.count_seen = 0;
  in.x276 = in.x277 = 1;
  return i;
}

// 8005EF6C(t, instance): the instance's on / off times.
void set_times(float t, Instance& in) {
  const PtlRecord& r = *record_of(in);
  const float clock = r.x2ed == 4 ? g_clock_always : g_clock;
  if (r.x18[2] == 0.0f && r.x18[4] == 0.0f) {  // +0x20, +0x28 (DAT_80195610)
    const double p = double(r.x18[1] + r.x18[3]);  // +0x1C on + +0x24 off
    const double base = float(p * double(float(int(double(clock) / p))));
    if (r.x2c == 7 && r.x18[3] == 0.0f) {
      const float k = float(int(double(t) * 60.0));  // DAT_8019560C
      in.x150 = std::int16_t(int(k * r.x50));
      in.x152 = std::int16_t(int(k * r.x54));
      in.x160 = float(base + p);
    } else {
      in.x160 = float(double(float(base + double(t))) + p);
    }
    double v = in.x160;
    if (double(clock) < v) {
      double w;
      do {
        w = v - p;
        v = float(w);
      } while (double(clock) < v);
      in.x160 = float(w);
    }
  } else {
    in.x160 = clock;
  }
  const double rnd = rand01();
  in.x15c = -10.0f;  // DAT_80195620
  in.x164 = float(rnd * double(r.x18[2]) + double(in.x160 + r.x18[1]));
}

// --- the generators (801BB3D8 by the record's +0x2C) ---

Particle& particle_at(Instance& in, const PtlRecord& r, int c) {
  if (r.x2e == 7) return in.blocks[c / 12]->p[c % 12];
  return in.blocks[c >> 5]->p[c & 31];
}
// The next particle at the cursor (wrapping at +0x106); class 7 (+0x2E) blocks hold 12.
Particle& next_particle(Instance& in, const PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  return particle_at(in, r, in.cursor++);
}
void stamp(Instance& in, const PtlRecord& r, Particle& p, float t) {
  p.time = t;
  in.last = t;
  p.rate = 64.0f / r.x70[13];  // 64 (DAT_801954A4 ..) / +0xA4
}
// The motion function, then the instance's position and velocity added.
void move_add(Instance& in, const PtlRecord& r, Particle& p) {
  if (in.motion) in.motion(in, r, p);
  for (int k = 0; k < 3; ++k) p.pos[k] += in.pos[k];
  for (int k = 0; k < 3; ++k) p.vel[k] += in.vel[k];
}
// The tail most share: +0x408 copies, each +0x40C later; the record's shape table (8006E3E0, the draw's).
Particle* copies_and_shape(Instance& in, PtlRecord& r, Particle& p) {
  for (int i = 1; i <= r.x408; ++i) {
    Particle& q = next_particle(in, r);
    q = p;
    q.time = float(i) * r.x40c + q.time;
  }
  if (r.x2a8 == 0) shape_build(r);  // 8006E3E0
  return &p;
}
void spoke(float* o, float len_y, int roll, int yaw, const float m[4][4]) {  // (0, len, 0) about z, y, the frame
  float v[3] = {0.0f, len_y, 0.0f};
  rot_z(v, v, roll);
  rot_y(v, v, yaw);
  xform(o, v, m);
}

// 8005A8E4 (and 80064CD4, its wrapper, for 1..5): a box of +0x58.. through the frame, moved by +0x64 x age;
// velocity a box of +0x4C.. (+0x48 up).
Particle* gen_box(float t, Instance& in, PtlRecord& r) {
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);
  const float s = float(double(t) - double(in.x160));
  const float age[3] = {r.x64 * s, r.x68 * s, r.x6c * s};  // 8000CA1C
  float v[3];
  v[0] = rand_pm(r.x58);
  v[1] = rand_pm(r.x5c);
  v[2] = rand_pm(r.x60);
  xform(v, v, in.b);
  for (int k = 0; k < 3; ++k) p.pos[k] = v[k] + age[k];
  v[0] = rand_pm(r.x4c);
  v[1] = rand_pm(r.x50) + r.x48;
  v[2] = rand_pm(r.x54);
  xform(p.vel, v, in.b);
  move_add(in, r, p);
  return copies_and_shape(in, r, p);
}

// 8005ACFC: a spoke of +0x58 (grown over +0x410 seconds from the start) turned by roll (+0x60 +- +0x54) and yaw
// (+0x5C +- +0x50); the speed along it.
Particle* gen_spoke(float t, Instance& in, PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);  // DAT_801954B0
  const int yaw = int(rand_pm(r.x50) + r.x5c);
  const int roll = int(rand_pm(r.x54) + r.x60);
  float len = r.x58;
  const float age = g_clock - in.start;
  if (r.x410 != 0.0f && age < r.x410) len = r.x58 * (age / r.x410);
  spoke(p.pos, len, roll, yaw, in.b);
  spoke(p.vel, rand_pm(r.x4c) + r.x48, roll, yaw, in.b);
  move_add(in, r, p);
  return copies_and_shape(in, r, p);
}

// 8005B0BC: a spoke along (+0x58 + age x +0x64).x, turned by yaw +0x150 + .y and roll +0x152 + .z; the instance's
// +0x150 / +0x152 then step by +0x50 / +0x54.
Particle* gen_sweep(float t, Instance& in, PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);  // DAT_801954C0
  const float s = float(double(t) - double(in.x160));
  const float b[3] = {r.x64 * s + r.x58, r.x68 * s + r.x5c, r.x6c * s + r.x60};  // 8000CA1C, 8000EDD4
  const int yaw = int(float(in.x150) + b[1]);
  const int roll = int(float(in.x152) + b[2]);
  spoke(p.pos, b[0], roll, yaw, in.b);
  spoke(p.vel, rand_pm(r.x4c) + r.x48, roll, yaw, in.b);
  move_add(in, r, p);
  copies_and_shape(in, r, p);
  in.x150 = r.x50 == 0.0f ? 0 : std::int16_t(int(float(in.x150) + r.x50));
  in.x152 = r.x54 == 0.0f ? 0 : std::int16_t(int(float(in.x152) + r.x54));
  return &p;
}

// 8005B9DC: a ball: radius sqrt(rand) in a random direction, scaled by +0x58 / +0x5C / +0x60; velocity a box.
Particle* gen_ball(float t, Instance& in, PtlRecord& r) {
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);  // DAT_801954F0
  float v[3] = {std::sqrt(rand01()), 0.0f, 0.0f};  // 8000ECA4 of the first rand
  const int yaw = int(double(rand01()) * 65536.0);  // DAT_801954F8
  const float u = rand01();
  const int pitch = asin16(float(double(u) + double(u)) - 1.0f);
  rot_z(v, v, pitch);
  rot_y(v, v, yaw);
  float sc[4][4];
  identity(sc);
  sc[0][0] = r.x58, sc[1][1] = r.x5c, sc[2][2] = r.x60;
  xform(v, v, sc);
  xform(p.pos, v, in.b);
  v[0] = rand_pm(r.x4c);
  v[1] = rand_pm(r.x50) + r.x48;
  v[2] = rand_pm(r.x54);
  xform(p.vel, v, in.b);
  move_add(in, r, p);
  return copies_and_shape(in, r, p);
}

// 8005BE2C: a box, then a ground hit at height +0x260 under gravity +0xA0 within the life: a type-5 timer (no
// copies).
Particle* gen_ground(float t, Instance& in, PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Block* blk = in.blocks[in.cursor >> 5];
  Particle& p = blk->p[in.cursor & 31];
  stamp(in, r, p, t);  // DAT_80195508
  float v[3];
  v[0] = rand_pm(r.x58);
  v[1] = rand_pm(r.x5c);
  v[2] = rand_pm(r.x60);
  xform(p.pos, v, in.b);
  v[0] = rand_pm(r.x4c);
  v[1] = rand_pm(r.x50) + r.x48;
  v[2] = rand_pm(r.x54);
  xform(p.vel, v, in.b);
  // a t^2 + v t + (y - ground) = 0, a = +0xA0.
  const double a = r.x70[12], vy = p.vel[1], dy = double(p.pos[1] - in.x260);
  bool hit = false;
  double t1 = 0, t2 = 0;  // f28 / f29
  if (a == 0.0) {
    if (vy != 0.0) hit = true, t1 = t2 = float(-dy / vy);
  } else {
    const float vv = float(vy * vy), k = float(double(float(a * 4.0)) * dy);  // DAT_80195510
    if (!(vv < k)) {
      hit = true;
      if (k == vv) {
        t1 = t2 = float(-vy / double(float(a + a)));
      } else {
        const double q = std::sqrt(double(vv - k));
        t2 = float(float(-vy + q) / float(a + a));
        t1 = float(float(-vy - q) / float(a + a));
      }
    }
  }
  if (hit && (t1 <= t2 ? 0.0 < t2 : 0.0 < t1)) {
    const double tmax = t2 < t1 ? t1 : t2;
    if (tmax < double(r.x70[13]) && g_timers_used < kBlocks + kBlocks7) {
      Timer* e = g_timers[g_timers_used];
      e->block = blk;
      e->frames = int((t1 <= t2 ? t2 : t1) * 60.0);  // DAT_80195514
      e->type = 5;
      e->inst = nullptr;
      e->effect = in.effect;
      e->x20 = 0;
      e->x1e = 0;
      e->ground = in.x260;
      e->bounce = in.x264;
      e->index = in.cursor % 0x20;
      e->time = float(tmax);
      timer_append(e, &g_tbucket[0][g_tcur[0]]);
      ++g_timers_used;
    }
  }
  if (in.motion) in.motion(in, r, p);
  ++in.cursor;
  for (int k = 0; k < 3; ++k) p.pos[k] += in.pos[k];
  for (int k = 0; k < 3; ++k) p.vel[k] += in.vel[k];
  if (r.x2a8 == 0) shape_build(r);  // 8006E3E0
  return &p;
}

// 8005C29C: a box, then a crossing of the vertical plane +0x260 along the yaw +0x25E (x / z, within the life):
// a type-6 timer (no copies).
Particle* gen_plane(float t, Instance& in, PtlRecord& r) {
  float dir[3] = {1.0f, 0.0f, 0.0f};  // DAT_80195518..20
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Block* blk = in.blocks[in.cursor >> 5];
  Particle& p = blk->p[in.cursor & 31];
  stamp(in, r, p, t);  // DAT_80195524
  float v[3];
  v[0] = rand_pm(r.x58);
  v[1] = rand_pm(r.x5c);
  v[2] = rand_pm(r.x60);
  xform(p.pos, v, in.b);
  v[0] = rand_pm(r.x4c);
  v[1] = rand_pm(r.x50) + r.x48;
  v[2] = rand_pm(r.x54);
  xform(p.vel, v, in.b);
  rot_y(dir, dir, in.x25e);
  const float pt[3] = {float(double(dir[0]) * double(in.x260)), float(double(dir[1]) * double(in.x260)),
                       float(double(dir[2]) * double(in.x260))};
  const float end[3] = {r.x70[13] * p.vel[0] + p.pos[0], 0.0f, r.x70[13] * p.vel[2] + p.pos[2]};
  const float d0 = (p.pos[0] - pt[0]) * dir[0] + (p.pos[2] - pt[2]) * dir[2];
  const float d1 = (end[0] - pt[0]) * dir[0] + (end[2] - pt[2]) * dir[2];
  if (((d0 < 0.0f && 0.0f < d1) || (0.0f < d0 && d1 < 0.0f)) && g_timers_used < kBlocks + kBlocks7) {
    const float th = r.x70[13] * ((0.0f - d0) / (d1 - d0));
    Timer* e = g_timers[g_timers_used];
    e->block = blk;
    e->frames = int(th * 60.0f);  // DAT_8019552C
    e->type = 6;
    e->inst = nullptr;
    e->effect = in.effect;
    e->x20 = in.x25e;
    e->x1e = 0;
    e->ground = in.x260;
    e->bounce = in.x264;
    e->index = in.cursor % 0x20;
    e->time = th;
    timer_append(e, &g_tbucket[0][g_tcur[0]]);
    ++g_timers_used;
  }
  if (in.motion) in.motion(in, r, p);
  ++in.cursor;
  for (int k = 0; k < 3; ++k) p.pos[k] += in.pos[k];
  for (int k = 0; k < 3; ++k) p.vel[k] += in.vel[k];
  if (r.x2a8 == 0) shape_build(r);  // 8006E3E0
  return &p;
}

// 8005B56C: a cone: (+0x58 + age x +0x64).x along x, yaw +- +0x50 half-turns around .y, roll an even pick on
// the sphere between .z -+ +0x54; the speed (+0x48 +- +0x4C) along it.
Particle* gen_cone(float t, Instance& in, PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);  // DAT_801954D4
  const float s = float(double(t) - double(in.x160));
  const float b[3] = {r.x64 * s + r.x58, r.x68 * s + r.x5c, r.x6c * s + r.x60};
  const double u = rand01();
  const double s0 = NuSin(std::uint32_t(int(b[2] - r.x54)));
  const double s1 = NuSin(std::uint32_t(int(b[2] + r.x54)));
  const double w = rand01();
  const int roll = asin16(float(w * double(float(s1 - s0)) + s0));
  const int k = int(u * 65536.0 - 32768.0);  // DAT_801954D8 / DC
  const int yaw = int(float(int(float(k) * r.x50 * 3.0517578e-05f)) + b[1]);  // DAT_801954E8
  float v[3] = {b[0], 0.0f, 0.0f};
  rot_z(v, v, roll);
  rot_y(v, v, yaw);
  xform(p.pos, v, in.b);
  v[0] = rand_pm(r.x4c) + r.x48, v[1] = 0.0f, v[2] = 0.0f;
  rot_z(v, v, roll);
  rot_y(v, v, yaw);
  xform(p.vel, v, in.b);
  move_add(in, r, p);
  return copies_and_shape(in, r, p);
}

// 8005C6C8: 8005ACFC's spoke, its length shaped by +0x40A lobes around the yaw (+0x414 the low point).
Particle* gen_lobes(float t, Instance& in, PtlRecord& r) {
  if (in.count <= in.cursor) in.cursor = 0;
  if (r.x2e == 7) return nullptr;
  Particle& p = next_particle(in, r);
  stamp(in, r, p, t);  // DAT_80195530
  const int yaw = int(rand_pm(r.x50) + r.x5c);
  const int roll = int(rand_pm(r.x54) + r.x60);
  float len = r.x58;
  const float age = g_clock - in.start;
  if (r.x410 != 0.0f && age < r.x410) len = r.x58 * (age / r.x410);
  // 0x10000 / +0x40A (divw; no record on the disc uses this generator, none with +0x40A 0).
  const int lobe = r.x40a != 0 ? 0x10000 / int(r.x40a) : 0x10000;
  const int m = (yaw + 0x10000) - ((yaw + 0x10000) / lobe) * lobe;
  const int ang = int((float(m) / float(lobe)) * 32768.0f);  // DAT_80195540
  const double sn = NuSin(std::uint32_t(ang));
  len = float(double(len) * double(float(double(float(1.0 - double(r.x414))) * double(float(1.0 - sn)) +
                                          double(r.x414))));
  spoke(p.pos, len, roll, yaw, in.b);
  spoke(p.vel, rand_pm(r.x4c) + r.x48, roll, yaw, in.b);
  move_add(in, r, p);
  return copies_and_shape(in, r, p);
}

const GenFn kGens[13] = {gen_box,  gen_box,  gen_box,   gen_box,   gen_box,  gen_box,  gen_spoke,
                         gen_sweep, gen_ball, gen_ground, gen_plane, gen_cone, gen_lobes};

// --- the motion functions (801BB40C by +0x2D; no record on the disc uses one) ---
void mo_double(Instance&, const PtlRecord&, Particle& p) { p.vel[0] = p.pos[0] + p.pos[0], p.vel[2] = p.pos[2] + p.pos[2]; }  // 80064CF4
void mo_in(Instance&, const PtlRecord&, Particle& p) { p.vel[0] = -p.pos[0], p.vel[2] = -p.pos[2]; }  // 80064D40
void mo_x4(Instance&, const PtlRecord&, Particle& p) { p.vel[0] = p.pos[0] * 4.0f, p.vel[2] = p.pos[2] * 4.0f; }  // 80064D5C
void mo_x16(Instance&, const PtlRecord&, Particle& p) { p.vel[0] = p.pos[0] * 16.0f, p.vel[2] = p.pos[2] * 16.0f; }  // 80064D80
void mo_x54(Instance&, const PtlRecord&, Particle& p) {  // 80064D10
  for (int k = 0; k < 3; ++k) p.vel[k] = p.pos[k] * 5.4f;
}
void mo_swirl(Instance&, const PtlRecord& r, Particle& p) {  // 80064DA4
  const float x = p.pos[0], z = p.pos[2];
  p.vel[2] = z * -0.6f + p.vel[2];  // DAT_8019576C
  p.vel[0] = x * -0.6f + p.vel[0];
  p.pos[1] -= std::sqrt(x * x + z * z) * 0.4f;  // DAT_80195770
  const float life = r.x70[13];
  p.rate = 64.0f / (life + life * float(msl_rand()) / 1503238528.0f);  // DAT_80195784 / 80195780
}
// 7 is 0; 8.. are data words (a jump there would crash): none on the disc.
const MotionFn kMotions[7] = {nullptr, mo_double, mo_in, mo_x4, mo_x16, mo_swirl, mo_x54};

GenFn gen_of(const PtlRecord& r) {
  if (r.x2c < 13) return kGens[r.x2c];
  stub_hit(0x801BB3D8, "generator index past the table");
  return nullptr;
}
MotionFn motion_of(const PtlRecord& r) {
  if (r.x2d < 7) return kMotions[r.x2d];
  stub_hit(0x801BB40C, "motion index past the functions");
  return nullptr;
}

// --- instances ---

// 80060120(x, y, z, &id, effect): (re)start an instance: times, functions, sounds, the frames, at the head of the
// current wheel bucket.
void inst_start(float x, float y, float z, int& id, int effect) {
  if (unsigned(effect + 1) < 2u) return;
  PtlRecord* r = effect < kRecords ? g_list[effect] : nullptr;
  if (!r) return;
  bool fresh = false;
  if (id == -1) {
    id = inst_alloc();
    fresh = true;
    if (id == -1) return;
  }
  const float clock = r->x2ed == 4 ? g_clock_always : g_clock;
  Instance& in = g_inst[std::size_t(id)];
  in.effect = std::int16_t(effect);
  in.mode = 0;
  set_times(r->x18[0], in);
  in.gen = gen_of(*r);
  in.motion = motion_of(*r);
  in.x154 = 0;
  in.x150 = in.x152 = 0;
  in.trail_i = 0;
  in.trail_next = 0.0f;  // DAT_8019564C
  for (int k = 0; k < r->x2ec && k < 8; ++k) in.trail[k].time = -1.0f;  // DAT_80195650
  for (int k = 0; k < 3; ++k) in.pos[k] = in.vel[k] = in.extra[k] = 0.0f;
  in.x272 = -1;
  in.x27c = nullptr;
  in.x280 = 0.0f;
  in.x2dc = 999999.0f;  // DAT_80195654
  in.x275 = 0;
  in.start = clock;
  in.x279 = 1;
  in.last = clock <= in.x164 ? clock : in.x164;
  in.delay = 0;
  in.priority = std::uint16_t(priority_by_class(*r));
  for (int k = 0; k < 4; ++k) {  // +0x3D8 sounds (ids are -1 here: the sfx table isn't ported)
    in.sfx[k] = 9999;
    if (r->sfx[k].id != -1) {
      if (unsigned(r->sfx[k].a - 3) < 2u) in.sfx[k] = 1;
      in.x275 = 1;
    }
  }
  in.origin[0] = x, in.origin[1] = y, in.origin[2] = z;
  identity(in.b);
  mtx_rot_z(in.b, 0);
  NuMtxRotateY(in.b, 0);
  mtx_rot_x(in.b, 0);
  identity(in.a);
  mtx_rot_z(in.a, 0);
  NuMtxRotateY(in.a, 0);
  in.x264 = 0.9f;  // DAT_80195658
  in.x25c = in.x25e = 0;
  in.x260 = 0.0f;
  in.x258 = 0.0f;
  in.x250 = 0;
  in.x254 = -1;
  if (!fresh)
    if (Instance** b = wheel_bucket_of(in)) wheel_unlink(in, b);
  wheel_push(in, &g_wheel[g_wheel_cur]);
}

// 8005E80C(&id): the instance's blocks handed to release timers (type 2, 9 for class 7) 4 frames on; its draw
// node cleared; no particles left.
void inst_release_blocks(int id) {
  Instance& in = g_inst[std::size_t(id)];
  if (in.effect == 0) return;
  PtlRecord& r = *record_of(in);
  const int cls = r.x2ed == 4;
  for (int i = 0; i < in.nblocks; ++i) {
    Block* blk = in.blocks[i];
    for (auto& clock : g_tbucket)
      for (Timer*& head : clock)
        for (Timer* t = head; t;) {
          Timer* nx = t->next;
          if (t->block == blk) {
            timer_unlink(t, &head);
            timer_free(t);
          }
          t = nx;
        }
    if (Timer* t = timer_alloc()) {
      t->block = blk;
      t->frames = 0;
      t->type = r.x2e == 7 ? 9 : 2;
      t->inst = nullptr;
      timer_append(t, &g_tbucket[cls][(g_tcur[cls] + 4) & 31]);
    }
  }
  for (DrawNode& n : g_nodes) {
    if (n.first != in.blocks[0]) continue;
    if (in.x276) {
      DrawNode*& list = g_draw_lists[r.x2ed % 5];
      if (list == &n) {
        list = n.next;
        if (n.next) n.next->prev = nullptr;
      } else if (n.prev) {
        n.prev->next = n.next;
        if (n.next) n.next->prev = n.prev;
      }
      n.prev = n.next = nullptr;
    }
    n.first = nullptr;
    n.rec = nullptr;
  }
  for (int i = 0; i < in.nblocks; ++i) in.blocks[i] = nullptr;
  in.nblocks = 0;
  in.count = 0;
}

// 8005EB80(&id): stop an instance and give it back (id -1 after).
void inst_stop(int& id) {
  if (id == -1) return;
  for (int k = g_inst_used; k < kInstances; ++k)
    if (g_inst_free[k] == id) {
      id = -1;
      return;
    }
  Instance& in = g_inst[std::size_t(id)];
  if (in.effect == 0) return;
  PtlRecord* r = record_of(in);
  inst_release_blocks(id);
  if (Instance** b = wheel_bucket_of(in)) wheel_unlink(in, b);
  if (r)
    for (std::int16_t& s : r->x3c8)
      if (s == id) s = -1;
  --g_inst_used;
  in.effect = 0;
  g_inst_free[g_inst_used] = std::int16_t(id);
  id = -1;
}

// 8005ECC8(record): the record's detached draw nodes (no instance) released the same way.
void record_release_nodes(PtlRecord& r) {
  for (DrawNode& n : g_nodes) {
    if (n.inst != nullptr || n.rec != &r) continue;
    Block* blk = n.first;
    for (auto& clock : g_tbucket)
      for (Timer*& head : clock)
        for (Timer* t = head; t;) {
          Timer* nx = t->next;
          if (t->block == blk) {
            timer_unlink(t, &head);
            timer_free(t);
          }
          t = nx;
        }
    const int cls = r.x2ed == 4;
    if (Timer* t = timer_alloc()) {
      t->block = blk;
      t->frames = 0;
      t->type = r.x2e == 7 ? 9 : 2;
      t->inst = nullptr;
      timer_append(t, &g_tbucket[cls][(g_tcur[cls] + 4) & 31]);
    }
    DrawNode*& list = g_draw_lists[r.x2ed % 5];
    if (list == &n) {
      list = n.next;
      if (n.next) n.next->prev = nullptr;
    } else if (n.prev) {
      n.prev->next = n.next;
      if (n.next) n.next->prev = n.prev;
    }
    n.prev = n.next = nullptr;
    n.first = nullptr;
    n.rec = nullptr;
  }
}

// The draw node insert (8005F254): by priority, highest first.
void node_insert(Instance& in, PtlRecord& r, std::uint16_t prio) {
  for (DrawNode& n : g_nodes) {
    if (n.first) continue;
    n.rec = &r;
    n.first = in.blocks[0];
    n.inst = &in;
    n.priority = prio;
    n.prev = n.next = nullptr;
    DrawNode*& head = g_draw_lists[r.x2ed % 5];
    if (!head) {
      head = &n;
    } else if (head->priority < prio) {
      n.next = head;
      head->prev = &n;
      head = &n;
    } else {
      DrawNode* prev = head;
      DrawNode* cur = head->next;
      for (; cur && prio < cur->priority; cur = cur->next) prev = cur;
      prev->next = &n;
      n.prev = prev;
      if (cur) {
        n.next = cur;
        cur->prev = &n;
      }
    }
    return;
  }
}

// 8005F254(dt, effect, pos, vel, rate, matB, matA, priority, byte): spawn this frame's share of `rate` particles a
// second into one of the record's 8 instances (+0x3C8), adding blocks as needed.
void spawn(float dt, int effect, const float* pos, const float* vel, int rate, const float (*matb)[4],
           const float (*mata)[4], unsigned prio, std::uint8_t byte9) {
  const double step = double(1.0f / float(rate));  // DAT_80195630
  if (unsigned(effect + 1) < 2u || effect >= kRecords) return;  // (DAT_804083B8, 1, never cleared)
  PtlRecord* rp = g_list[effect];
  if (!rp) return;
  PtlRecord& r = *rp;
  float ident[4][4];
  identity(ident);
  if (!matb) matb = ident;
  if (!mata) mata = ident;
  const int cls = r.x2ed == 4;
  const float clock = cls ? g_clock_always : g_clock;
  const double end = float(double(clock) + double(dt));
  const double d = eye_distance(pos);
  if (!(double(r.x34) <= d && (double(r.x38) <= 0.0 || d < double(r.x38)))) return;
  const float base = float(step * double(float(int(double(clock) / step))));
  int steps = 0;
  double v = float(double(base) + step);
  if (v < end) {
    for (int i = 99; i; --i) {
      v = float(v + step);
      ++steps;
      if (end <= v) break;
    }
  }
  const int n = steps * (r.x408 + 1);
  // The instance: the first of +0x3C8's 8 that is free (allocated here) or has room (0x400 particles, 0x180 for
  // class 7). With none, the last full one goes on (and runs out of blocks below).
  Instance* in = nullptr;
  int slot = -1;
  for (int s = 0; s < 8; ++s) {
    std::int16_t& is = r.x3c8[s];
    if (is == -1) {
      if (g_inst_used < kInstances) {
        is = std::int16_t(inst_alloc());
        in = &g_inst[std::size_t(is)];
        in->effect = std::int16_t(effect);
        in->x154 = 0;
        in->gen = gen_of(r);
        in->motion = motion_of(r);
        copy_mtx(in->a, mata);
        in->a[3][0] = in->a[3][1] = in->a[3][2] = 0.0f;
        in->x280 = 0.0f;
        in->origin[0] = in->origin[1] = in->origin[2] = 0.0f;
        in->x278 = byte9;
        in->priority = std::uint16_t(prio);
        slot = s;
        break;
      }
      continue;
    }
    in = &g_inst[std::size_t(is)];
    if (!(r.x2e == 7 ? 0x180 < in->count + n : 0x400 < in->count + n)) {
      slot = s;
      break;
    }
  }
  if (!in) return;
  // Blocks for the new particles.
  const bool c7 = r.x2e == 7;
  const int per = c7 ? 12 : 32;
  if (in->nblocks * per < in->count + n) {
    if (in->nblocks < 0) in->nblocks = 0;
    const int want = c7 ? (in->count + n + 11) / 12 : (in->count + n + 31) >> 5;
    const int add = want - in->nblocks;
    if (c7 ? kBlocks7 <= g_blocks7_used + add : kBlocks <= g_blocks_used + add) return;
    if (0x20 < want) return;
    for (int i = 0; i < add; ++i) {
      Block* blk = c7 ? g_blocks7[g_blocks7_used++] : g_blocks[g_blocks_used++];
      in->blocks[in->nblocks] = blk;
      for (int k = 0; k < per; ++k) {
        blk->p[k].time = 0.0f;
        blk->p[k].rate = 32768.0f;  // DAT_80195638
      }
      ++in->nblocks;
    }
    in->nblocks = std::int16_t(want);
    chain_blocks(in->blocks, want);  // 8003A0E0
    if (want == add) node_insert(*in, r, std::uint16_t(prio));
  }
  if (slot == -1) return;  // (not reached: a full instance has run out of blocks above)
  in->count = std::int16_t(in->count + n);
  for (int k = 0; k < 3; ++k) in->pos[k] = pos[k];
  for (int k = 0; k < 3; ++k) in->vel[k] = vel ? vel[k] : 0.0f;
  double t = float(double(base) + step);
  copy_mtx(in->b, matb);
  in->x280 = 0.0f;
  in->b[3][0] = in->b[3][1] = in->b[3][2] = 0.0f;
  in->last = base;
  int made = 0;
  const Particle* lastp = nullptr;  // (the trace's)
  if (t < end && in->gen) {
    for (int k = 1;; ++k) {
      Particle* p = in->gen(float(t), *in, r);
      ++made;
      if (p) lastp = p;
      if (r.x2ec != 0 && k == 1 && p && double(in->trail_next) <= t) {  // the trail history (first step only)
        if (in->trail_n < 1) {
          TrailPoint& tp = in->trail[in->trail_i];
          tp.time = float(t);
          for (int j = 0; j < 3; ++j) tp.pos[j] = p->pos[j] + in->origin[j];
          for (int j = 0; j < 3; ++j) tp.vel[j] = p->vel[j];
          ++in->trail_i;
          if (r.x2ec <= in->trail_i) in->trail_i = 0;
          in->trail_n = in->trail_i;
          in->trail_next = float(t + double(r.x70[13] / float(r.x2ec)));
        } else {
          --in->trail_n;
        }
      }
      t = float(double(in->last) + step);
      if (!(t < end) || 100 <= k + 1) break;
    }
  }
  g_spawned += made;
  // Trash timers for the new blocks: (+0x408 x +0x40C + life) x 60 frames, at the end of the clock's bucket.
  const int life_frames = int((float(r.x408) * r.x40c + r.x70[13]) * 60.0f);  // DAT_8019563C
  for (int i = in->timed; i < in->nblocks; ++i) {
    if (g_timers_used >= kTimers) continue;
    Timer* e = g_timers[g_timers_used];
    e->block = in->blocks[i];
    e->frames = life_frames;
    e->type = 1;
    e->inst = in;
    timer_append(e, &g_tbucket[cls][g_tcur[cls]]);
    ++g_timers_used;
    ++in->timed;
  }
  // All blocks timed: the last one's timer is renewed (and moved to the current bucket).
  if (in->timed == in->nblocks && in->timed > 0) {
    Block* last = in->blocks[in->timed - 1];
    for (int b = 0; b < 32; ++b) {
      Timer* e = g_tbucket[cls][b];
      while (e && e->block != last) e = e->next;
      if (!e) continue;
      e->frames = life_frames;
      if (b != g_tcur[cls]) {
        timer_unlink(e, &g_tbucket[cls][b]);
        timer_append(e, &g_tbucket[cls][g_tcur[cls]]);
      }
      break;
    }
  }
  in->count_seen = in->count;
  in->nblocks_seen = in->nblocks;
  if (DebrisTrace()) {
    std::fprintf(stderr, "[debris]   %s: instance %d, %d made (count %d, blocks %d), at (%.1f %.1f %.1f)", r.name,
                 inst_index_of(*in), made, in->count, in->nblocks, pos[0], pos[1], pos[2]);
    if (lastp)
      std::fprintf(stderr, "; last (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) t %.3f life %.2f", lastp->pos[0], lastp->pos[1],
                   lastp->pos[2], lastp->vel[0], lastp->vel[1], lastp->vel[2], lastp->time, 64.0f / lastp->rate);
    std::fputc('\n', stderr);
  }
}

// 8005F114(&id, effect, pos, extra, vel, param): a burst instance (its particles come from the update, 8005DA6C).
void burst(int& id, int effect, const float* pos, const float* extra, const float* vel, int param) {
  inst_start(pos[0], pos[1], pos[2], id, effect);
  if (id == -1) return;
  Instance& in = g_inst[std::size_t(id)];
  in.x154 = param;
  in.delay = 0;
  const float d = in.x160 - g_clock;
  in.x160 -= d;
  in.x164 -= d;
  in.last = in.start;
  in.mode = 1;
  if (extra)
    for (int k = 0; k < 3; ++k) in.extra[k] = extra[k];
  if (vel)
    for (int k = 0; k < 3; ++k) in.vel[k] = vel[k];
  if (DebrisTrace())
    std::fprintf(stderr, "[debris]   %s: burst instance %d at (%.1f %.1f %.1f), %d in use\n", record_of(in)->name, id,
                 pos[0], pos[1], pos[2], g_inst_used);
}

// 8005FF74(effect, pos, count, a, b, matA): count x 50 (x 60) a second through Rot z(a) x Rot y(b).
void trail(int effect, const float* pos, int count, int a, int b, const float (*mata)[4]) {
  float m[4][4];
  identity(m);
  mtx_rot_z(m, a);
  NuMtxRotateY(m, std::uint32_t(b));
  static const float zero[3] = {};
  if (effect < 0 || effect >= kRecords || !g_list[effect]) return;
  const unsigned prio = unsigned(priority_by_class(*g_list[effect]));
  if (!kRetrace60) spawn(0.02f, effect, pos, zero, count * 50, m, mata, prio, 0);  // DAT_80195644
  else spawn(1.0f / 60.0f, effect, pos, zero, count * 60, m, mata, prio, 0);       // DAT_80195648
}

// 80062DA0(clock): a clock past 900 goes back 800, with every time on it.
void rebase(int which) {
  const float k = 800.0f;  // DAT_801956B4
  if (which == 0) g_clock -= k;
  else g_clock_always -= k;
  for (Instance& in : g_inst) {
    const PtlRecord* r = record_of(in);
    if (!r) continue;  // (port guard: the original reads through record 0 for free instances)
    if ((r->x2ed == 4) != (which == 1)) continue;
    in.start -= k, in.x164 -= k, in.last -= k, in.x160 -= k, in.x15c -= k;
    for (Block* blk : in.blocks) {
      if (!blk) continue;
      const int per = r->x2e == 7 ? 12 : 32;
      for (int i = 0; i < per; ++i) blk->p[i].time -= k;
    }
  }
  // (Each record's +0x2A8 shape table +0x1C: none built here.)
}

// 800621C8: the current bucket's instances under an emitter command (+0x250 1, +0x254 into DAT_8038E7A0).
void emitter_commands() {
  for (Instance* in = g_wheel[g_wheel_cur]; in;) {
    Instance* nx = in->next;
    if (in->x250 == 1 && in->mode != 2) {
      if (in->x254 != -1) {
        std::uint8_t& c = g_emitter_cmd[in->x254 & 0x7F];
        if (c == 2) {
          in->mode = 2;
          c = 3;
        } else if (c < 3) {
          if (c == 0 || c == 1) in->mode = c;
        } else {
          if (c == 4) in->mode = 2;
          if (c == 3 || c == 4) c = 0;
        }
      }
      if (in->mode == 2) {
        set_times(0.0f, *in);  // DAT_8019569C
        const float d = in->x160 - g_clock;
        in->last = g_clock;
        in->delay = 0;
        in->x164 -= d;
        in->x160 -= d;
      }
    }
    in = nx;
  }
}

// 80062B38: the wheel turns: each instance of the current bucket waits its +0x158 frames (trails: one bucket on).
void wheel_advance() {
  const int cur = g_wheel_cur;
  const int nxt = (cur + 1) & 31;
  for (Instance* in = g_wheel[cur]; in;) {
    Instance* nx = in->next;
    const PtlRecord* r = record_of(*in);
    const auto tick_sfx = [&](int by) {
      if (!in->x275) return;
      for (std::int16_t& s : in->sfx)
        if (0 < s && s != 9999) s = std::int16_t(s - by);
    };
    if (r && r->x2ec == 0) {
      if (in->delay < 0x20) {
        wheel_unlink(*in, &g_wheel[cur]);
        wheel_push(*in, &g_wheel[(cur + in->delay) & 31]);
        tick_sfx(in->delay);
        in->delay = 0;
      } else {
        in->delay = std::int16_t(in->delay - 0x20);
        tick_sfx(0x20);
      }
    } else {
      wheel_unlink(*in, &g_wheel[cur]);
      wheel_push(*in, &g_wheel[nxt]);
      in->delay = std::int16_t(in->delay - 1);
      tick_sfx(1);
    }
    in = nx;
  }
  g_wheel_cur = (g_wheel_cur + 1) & 31;
}

// --- the per-frame half: timers, block counts, bursts ---

int g_area = 0;  // DAT_8040840C (8006497C: 1 from 8010B5F0 / 8011D78C, a minicut's render group from 8011D6A4)

// (+0x408 x +0x40C + life) x 60: a block's frames (8005F254 / 8005DA6C / 8005E2EC; DAT_801955F8 60).
int life_frames(const PtlRecord& r) { return int((float(r.x408) * r.x40c + r.x70[13]) * 60.0f); }

// A draw node detached from its instance keeps the instance's matrix A (w[0..15]) and origin (w[16..18]).
void node_detach_copy(DrawNode& n, const Instance& in) {
  std::memcpy(&n.w[0], &in.a[0][0], 16 * sizeof(float));
  std::memcpy(&n.w[16], in.origin, 3 * sizeof(float));
}
// Link a node into its class list by priority, highest first (8005F254 / 8005DA6C).
void node_link(DrawNode& n, const PtlRecord& r, std::uint16_t prio) {
  n.prev = n.next = nullptr;
  DrawNode*& head = g_draw_lists[r.x2ed % 5];
  if (!head) {
    head = &n;
  } else if (head->priority < prio) {
    n.next = head;
    head->prev = &n;
    head = &n;
  } else {
    DrawNode* prev = head;
    DrawNode* cur = head->next;
    for (; cur && prio < cur->priority; cur = cur->next) prev = cur;
    prev->next = &n;
    n.prev = prev;
    if (cur) {
      n.next = cur;
      cur->prev = &n;
    }
  }
}
// Unlink a node from its class list (80061454 / 8005E80C).
void node_unlink(DrawNode& n, const PtlRecord& r) {
  DrawNode*& list = g_draw_lists[r.x2ed % 5];
  if (list == &n) {
    list = n.next;
    if (n.next) n.next->prev = nullptr;
  } else if (n.prev) {
    n.prev->next = n.next;
    if (n.next) n.next->prev = n.prev;
  }
}
void reset_particles(Block* blk, int per, float time, float rate) {
  for (int k = 0; k < per; ++k) {
    blk->p[k].time = time;
    blk->p[k].rate = rate;
  }
}

// 8005DA6C(instance): the block count follows +0x10C (set by 800622F0). Fewer: the last blocks leave with a
// type-0 timer (7 for class 7) for one life, each with its own draw node (block 0 keeps the instance's, detached).
// More: blocks from the pool, particles reset, a draw node for the first.
void inst_sync_blocks(Instance& in) {
  PtlRecord& r = *record_of(in);
  int diff = in.nblocks_seen - in.nblocks;
  if (diff == 0) return;
  const bool c7 = r.x2e == 7;
  if (diff < 0) {
    if (kTimers < g_timers_used - diff) return;
    const int cls = r.x2ed == 4;
    for (; diff < 0; ++diff) {
      const int i = in.nblocks + diff;
      Block* blk = in.blocks[i];
      Timer* t = g_timers[g_timers_used];
      t->block = blk;
      t->frames = life_frames(r);
      t->type = c7 ? 7 : 0;
      timer_append(t, &g_tbucket[cls][g_tcur[cls]]);
      ++g_timers_used;
      chain_blocks(&in.blocks[i], 1);  // 8003A0E0: the block on its own
      if (diff == -in.nblocks) {  // block 0: the instance's node, detached
        for (DrawNode& n : g_nodes) {
          if (n.first != in.blocks[0]) continue;
          n.inst = nullptr;
          n.rec = &r;
          node_detach_copy(n, in);
          n.priority = in.priority;
          break;
        }
      } else {
        for (DrawNode& n : g_nodes) {
          if (n.first) continue;
          n.first = blk;
          n.rec = &r;
          n.inst = nullptr;
          node_detach_copy(n, in);
          n.priority = in.priority;
          if (in.x276) node_link(n, r, in.priority);
          break;
        }
      }
      in.blocks[i] = nullptr;
    }
    in.count = in.count_seen;
    in.nblocks = in.nblocks_seen;
    if (in.count_seen != 0) chain_blocks(in.blocks, in.nblocks);  // 8003A0E0
    return;
  }
  const int per = c7 ? 12 : 32;
  Block** stack = c7 ? g_blocks7 : g_blocks;
  int& used = c7 ? g_blocks7_used : g_blocks_used;
  if ((c7 ? kBlocks7 : kBlocks) <= diff + used) return;
  for (int k = 0; k < diff; ++k) {
    Block* blk = stack[used + k];
    in.blocks[in.nblocks + k] = blk;
    reset_particles(blk, per, 0.0f, 32768.0f);  // DAT_801955E4 / DAT_801955E8
  }
  if (in.nblocks == 0) {
    for (DrawNode& n : g_nodes) {
      if (n.first) continue;
      n.rec = &r;
      n.first = in.blocks[0];
      n.inst = &in;
      n.priority = in.priority;
      if (in.x276) node_link(n, r, in.priority);
      break;
    }
  }
  in.nblocks = std::int16_t(in.nblocks + diff);
  if (DebrisTrace())
    std::fprintf(stderr, "[debris]   %s: instance %d gets %d blocks (%d particles)\n", r.name, inst_index_of(in),
                 int(in.nblocks), int(in.count_seen));
  if (in.nblocks == in.nblocks_seen) in.count = in.count_seen;
  else in.count = std::int16_t(in.count + per);
  used += diff;
  chain_blocks(in.blocks, in.nblocks);  // 8003A0E0
}

// 8005E2EC(&id): a burst's end. Its blocks' timers are dropped and each gets a type-0 timer (7) for one life; the
// draw node is detached (matrix A, origin); the instance leaves the wheel and the record's slots, back to the free
// list (id -1 after).
void inst_finish(int& id) {
  if (id == -1) return;
  for (int k = g_inst_used; k < kInstances; ++k)
    if (g_inst_free[k] == id) {
      id = -1;
      return;
    }
  Instance& in = g_inst[std::size_t(id)];
  if (in.effect != 0) {
    PtlRecord& r = *record_of(in);
    if (DebrisTrace())
      std::fprintf(stderr, "[debris]   %s: burst instance %d ends (count %d, blocks %d detached)\n", r.name, id,
                   in.count, in.nblocks);
    if (in.nblocks != 0) {
      const int cls = r.x2ed == 4;
      for (int i = 0; i < in.nblocks; ++i) {
        Block* blk = in.blocks[i];
        for (auto& clock : g_tbucket)
          for (Timer*& head : clock)
            for (Timer* t = head; t;) {
              Timer* nx = t->next;
              if (t->block == blk) {
                timer_unlink(t, &head);
                timer_free(t);
              }
              t = nx;
            }
        if (kTimers <= g_timers_used) continue;  // (port guard: unchecked in the original)
        Timer* t = g_timers[g_timers_used];
        t->block = blk;
        t->frames = life_frames(r);
        t->type = r.x2e == 7 ? 7 : 0;
        t->inst = nullptr;
        timer_append(t, &g_tbucket[cls][g_tcur[cls]]);
        ++g_timers_used;
      }
      for (DrawNode& n : g_nodes) {
        if (n.first != in.blocks[0]) continue;
        n.inst = nullptr;
        n.rec = &r;
        node_detach_copy(n, in);
        break;
      }
    }
    if (Instance** b = wheel_bucket_of(in)) wheel_unlink(in, b);
    for (std::int16_t& s : r.x3c8)
      if (s == id) s = -1;
    for (int i = 0; i < in.nblocks; ++i) in.blocks[i] = nullptr;
    --g_inst_used;
    in.nblocks = 0;
    in.effect = 0;
    g_inst_free[g_inst_used] = std::int16_t(id);
  }
  id = -1;
}

// 80061454(clock): the clock's current timer bucket. Timers wait in 32-frame laps; at 0 by type:
// 5 a ground hit (bounce, the next hit), 6 a plane hit, 1 a block's life end (out of its instance, the instance freed
// with its last block), 0 / 7 a detached block's end (its draw node), 2 / 9 a release in 4 frames, 3 / 8 the block
// back to its pool.
void timers(int clock) {
  Timer** bucket = &g_tbucket[clock][g_tcur[clock]];
  const auto move_on = [&](Timer* t, int frames_on) {
    timer_unlink(t, bucket);
    timer_append(t, &g_tbucket[clock][(g_tcur[clock] + frames_on) & 31]);
    t->frames = 0;
  };
  const auto drop = [&](Timer* t) {  // LAB_800619E8
    timer_unlink(t, bucket);
    timer_free(t);
  };
  for (Timer* t = *bucket; t;) {
    Timer* nx = t->next;
    if (t->frames != 0) {
      if (t->frames < 0x20) move_on(t, t->frames);
      else t->frames -= 0x20;
      t = nx;
      continue;
    }
    switch (t->type) {
      case 5: {  // the ground: bounce, then the next hit within the life
        const PtlRecord& rec = *g_list[t->effect & 0xFF];
        Particle& p = t->block->p[t->index];
        const float tt = t->time;
        const float oldv = p.vel[1];
        float fv = tt * rec.x70[12];  // +0xA0
        fv = fv + fv;
        const float nv = -t->bounce * (oldv + fv) - fv;
        p.vel[1] = nv;
        p.pos[1] = p.pos[1] - float(double(nv) * double(tt) - double(oldv * tt));
        const double a = rec.x70[12];
        const double dy = double(p.pos[1] - t->ground);
        bool hit = false;
        double r28 = 0, r29 = 0;
        if (a == 0.0) {  // DAT_80195684
          if (double(nv) != 0.0) {
            hit = true;
            r28 = r29 = float(-dy / double(nv));
          }
        } else {
          const float v2 = float(double(nv) * double(nv));
          const float k = float(double(float(a * 4.0)) * dy);  // DAT_80195688
          if (!(v2 < k)) {
            hit = true;
            if (k == v2) {
              r28 = r29 = float(-double(nv) / double(float(a + a)));
            } else {
              const double sq = std::sqrt(double(v2 - k));  // 8000ECA4
              r29 = float(float(-double(nv) + sq) / float(a + a));
              r28 = float(float(-double(nv) - sq) / float(a + a));
            }
          }
        }
        bool keep = false;
        if (hit) {
          const double mx = r29 < r28 ? r28 : r29;
          if (mx < double(rec.x70[13])) {
            const int fr = int(float(mx - double(tt)) * 60.0f);  // DAT_8019568C
            t->frames = fr;
            t->time = float(mx);
            if (fr == 0) {
              if (r28 != r29) {
                p.pos[1] = t->ground;
                p.vel[1] = 0.0f;
              }
            } else {
              if (fr < 0x20) move_on(t, fr);
              else t->frames = fr - 0x20;
              keep = true;
            }
          }
        }
        if (!keep) drop(t);
        break;
      }
      case 6: {  // the plane: the velocity across it reflected by the bounce
        Particle& p = t->block->p[t->index];
        float dir[3] = {1.0f, 0.0f, 0.0f};  // DAT_80195518
        rot_y(dir, dir, t->x20);
        const float vx = p.vel[0], vz = p.vel[2];
        const float tt = t->time;
        const float k = (vx * dir[0] + vz * dir[2]) * -(t->bounce + 1.0f);  // DAT_80195690
        const float nvx = k * dir[0] + vx;
        const float nvz = k * dir[2] + vz;
        p.vel[0] = nvx;
        p.vel[2] = nvz;
        p.pos[0] = p.pos[0] - (nvx * tt - vx * tt);
        p.pos[2] = p.pos[2] - (nvz * tt - vz * tt);
        drop(t);
        break;
      }
      case 3:  // the block back to the pool, its particles out of time
        g_blocks[--g_blocks_used] = t->block;
        reset_particles(t->block, 32, 1e10f, 128.0f);  // DAT_80195694 / DAT_80195698
        drop(t);
        break;
      case 8:
        g_blocks7[--g_blocks7_used] = t->block;
        reset_particles(t->block, 12, 1e10f, 128.0f);
        drop(t);
        break;
      case 2:
      case 9:
        chain_blocks(&t->block, 1);  // 8003A0E0(timer, 1)
        move_on(t, 4);
        t->type = t->type == 2 ? 3 : 8;
        t->frames = 0;
        break;
      case 0:
      case 7:  // a detached block's life end: its draw node goes
        for (DrawNode& n : g_nodes) {
          if (n.first != t->block) continue;
          node_unlink(n, *n.rec);
          n.inst = nullptr;
          n.prev = n.next = nullptr;
          n.first = nullptr;
          n.rec = nullptr;
          break;
        }
        move_on(t, 4);
        t->frames = 0;
        t->type = t->type == 0 ? 2 : 9;
        break;
      case 1: {  // a block's life end: out of its instance
        Instance& in = *t->inst;
        const PtlRecord& r = *g_list[in.effect & 0xFF];
        int i = 0;
        for (int k = 0; k < in.nblocks; ++k)
          if (in.blocks[k] == t->block) {
            i = k;
            break;
          }
        for (int k = i; k < in.nblocks - 1; ++k) in.blocks[k] = in.blocks[k + 1];
        if (in.nblocks > 0) in.blocks[in.nblocks - 1] = nullptr;
        --in.nblocks;
        --in.nblocks_seen;
        --in.timed;
        const int per = r.x2e == 7 ? 12 : 32;
        if (in.nblocks < 1) {
          in.count = in.count_seen = 0;
        } else {
          in.count = std::int16_t(in.count - per);
          in.count_seen = std::int16_t(in.count_seen - per);
          if ((i + 1) * per < in.cursor) in.cursor = std::int16_t(in.cursor - per);
        }
        if (in.nblocks < 1) {  // the instance's last block: the instance freed from the record's slots
          for (std::int16_t& s : const_cast<PtlRecord&>(r).x3c8)
            if (s != -1 && &g_inst[std::size_t(s)] == &in) {
              in.effect = 0;
              g_inst_free[--g_inst_used] = s;
              s = -1;
            }
          in.blocks[0] = nullptr;
        } else {
          chain_blocks(in.blocks, in.nblocks);  // 8003A0E0
        }
        if (i == 0)
          for (DrawNode& n : g_nodes) {
            if (n.first != t->block) continue;
            n.first = in.blocks[0];
            if (in.nblocks == 0) {
              node_unlink(n, r);
              n.inst = nullptr;
              n.prev = n.next = nullptr;
              n.rec = nullptr;
            }
            break;
          }
        move_on(t, 4);
        t->frames = 0;
        t->type = r.x2e == 7 ? 9 : 2;
        break;
      }
      default:
        break;
    }
    t = nx;
  }
  g_tcur[clock] = (g_tcur[clock] + 1) & 31;
}

// 800622F0: the current wheel bucket's instances with no delay left. Each: the camera distance (off when out of
// +0x34 / +0x38, back on when within), sounds by distance (8006DA58 / 8006B328), the block count from +0x12 while on
// (8005DA6C), position = extra x age, then its rate (+0x14 a second) of steps to now: on / off phases from
// 8005EF6C's times (a burst ends at the start of its +0x154th next phase: 8005E2EC), a generator call per step.
void wheel_instances() {
  for (Instance* in = g_wheel[g_wheel_cur]; in;) {
    Instance* nx = in->next;
    PtlRecord& r = *record_of(*in);
    const float clock = r.x2ed == 4 ? g_clock_always : g_clock;
    if (in->delay != 0) {
      in = nx;
      continue;
    }
    const float d = eye_distance(in->origin);
    in->x2dc = d;
    if (in->mode != 0) {
      if ((double(d) < double(r.x34) || (0.0 < double(r.x38) && double(r.x38) < double(d))) && r.x2ef == 0 &&
          r.x2ed != 4)
        in->mode = 0;
      if (g_area != 0 && in->x270 != 0 && in->x270 != g_area) in->mode = 0;
    }
    float range = r.x40;  // the sound range: +0x40, else +0x3C, else +0x38
    if (range == 0.0f) {
      range = r.x3c;
      if (range == 0.0f) range = r.x38;
    }
    float vol = 1.0f;  // DAT_801956A4
    if (in->x2dc < range) {
      for (const auto& s : r.sfx)
        if (s.id != -1) SfxRequest(s.id);  // 8006DA58
      vol = (range - in->x2dc) / range;
    }
    const auto sounds = [&](int kind) {  // 8006B328(vol, 1.0, id, &origin) for the sounds of this kind
      if (!in->x275 || in->mode == 0 || !(in->x2dc < range)) return;
      for (const auto& s : r.sfx)
        if (s.id != -1 && s.a == kind) SfxPlay(vol, 1.0f, s.id, in->origin);  // (+0x110)
    };
    if (in->x275 && in->mode != 0 && in->x2dc < range)
      for (const auto& s : r.sfx)
        if (s.id != -1 && s.a == 4) SfxPlay(vol, 1.0f, s.id, in->origin);  // 8006B328(vol, 1.0, id, +0x110)
    if (in->x274 == 0) in->mode = 0;
    if (in->x274 == 2) in->mode = 1;
    const auto set_seen = [&](int count) {
      in->count_seen = std::int16_t(count);
      const bool c7 = record_of(*in)->x2e == 7;
      in->nblocks_seen = std::int16_t(c7 ? (count + 11) / 12 : (count + 31) / 32);
      if (0x20 < in->nblocks_seen) {
        in->nblocks_seen = 0x20;
        in->count_seen = c7 ? 0x180 : 0x400;
      }
      if (in->nblocks_seen == in->nblocks) in->count = in->count_seen;
      else inst_sync_blocks(*in);
    };
    if (in->mode != 0 && in->nblocks_seen == 0) set_seen(r.x12);
    const float age = clock - in->start;
    for (int k = 0; k < 3; ++k) in->pos[k] = in->extra[k] * age;
    float step = 0.0f;  // DAT_801956A0
    if (0.0 < double(r.x14)) step = float(1.0 / double(r.x14));
    double t = float(double(in->last) + double(step));
    if (t < double(clock + g_dt)) {
      for (int k = 1;; ++k) {
        double skip = 0.0;
        if (double(in->x164) < t && double(in->x160) < t) {
          if (in->x160 < in->x164) {  // the off phase starts
            in->x15c = in->x160;
            skip = float(double(rand01()) * double(r.x18[4]) + double(r.x18[3]));  // +0x28 x rand + +0x24
            in->x160 = float(double(in->x164) + skip);
            if (in->mode == 2) in->mode = 0;
            sounds(2);
          } else {  // the on phase starts
            in->x164 = float(double(rand01()) * double(r.x18[2]) + double(in->x160 + r.x18[1]));  // +0x20, +0x1C
            sounds(1);
            if (in->x154 != 0 && --in->x154 == 0) {  // a burst's last phase: it ends
              int id = inst_index_of(*in);
              inst_finish(id);
              in->delay = 0x21;
              t = float(t + 99999.0);  // DAT_801956B0
            }
          }
        }
        if (skip <= 0.0) {
          if (0 < in->nblocks && in->mode != 0) {
            Particle* p = in->gen ? in->gen(float(t), *in, r) : nullptr;
            if (p) ++g_spawned;
            if (r.x2ec != 0 && k == 1 && p && double(in->trail_next) <= t) {
              if (in->trail_n < 1) {
                TrailPoint& tp = in->trail[in->trail_i];
                tp.time = float(t);
                for (int j = 0; j < 3; ++j) tp.pos[j] = p->pos[j] + in->origin[j];
                for (int j = 0; j < 3; ++j) tp.vel[j] = p->vel[j];
                ++in->trail_i;
                if (r.x2ec <= in->trail_i) in->trail_i = 0;
                in->trail_next = float(t + double(r.x70[13] / float(r.x2ec)));
              } else {
                --in->trail_n;
              }
            }
            if (in->x275 && in->x2dc < range) sounds(3);
          }
        } else {
          t = float(t + skip);
        }
        in->last = float(t);
        t = float(t + double(step));
        if (!(t < double(clock + g_dt)) || 100 <= k + 1) break;
      }
    }
    if (in->mode == 0) {
      if (in->x254 == -1 && double(r.x34) <= double(in->x2dc) &&
          (double(r.x38) == 0.0 || double(in->x2dc) <= double(r.x38)) &&
          (g_area == 0 || in->x270 == 0 || in->x270 == g_area))
        in->mode = 1;
      if (in->mode == 0 && in->nblocks_seen != 0) {
        in->count_seen = 0;
        in->nblocks_seen = 0;
        if (in->nblocks_seen == in->nblocks) in->count = in->count_seen;
        else inst_sync_blocks(*in);
      }
    }
    in = nx;
  }
}

// 800631DC(name, slot, skip) (80064A04 = (name, slot, 0)): the effect id of a name: first in the slot (when used),
// then in general (0) / char (1), then in any used slot; never record `skip`; -1.
int find_effect(const char* name, int slot, int skip) {
  const unsigned s = unsigned(slot) & 0xFFu;
  if (s < 8 && g_slot_used[s])
    for (int i = 1; i < kRecords; ++i)
      if (i != skip && g_list[i] && g_list[i]->slot == slot && std::strcmp(g_list[i]->name, name) == 0) return i;
  for (int i = 1; i < kRecords; ++i) {
    const PtlRecord* e = g_list[i];
    if (i == skip || !e) continue;
    if (((e->slot == 0 && g_slot_used[0]) || (e->slot == 1 && g_slot_used[1])) && std::strcmp(e->name, name) == 0)
      return i;
  }
  for (int i = 1; i < kRecords; ++i) {
    const PtlRecord* e = g_list[i];
    if (i == skip || !e) continue;
    if (unsigned(e->slot) < 8u && g_slot_used[e->slot] && std::strcmp(e->name, name) == 0) return i;
  }
  return -1;
}

// The instance setters 8006AD0C uses (each does nothing for id -1).
void inst_set_mat_a(int id, int z, int y) {  // 800644E4: matrix A = RotZ(z) x RotY(y)
  Instance& in = g_inst[std::size_t(id)];
  identity(in.a);
  mtx_rot_z(in.a, z);
  NuMtxRotateY(in.a, std::uint32_t(y));
  in.x280 = 0.0f;  // DAT_8019572C
}
void inst_set_mat_b(int id, int z, int y, int x) {  // 80064730: matrix B = RotZ(z) x RotY(y) x RotX(x)
  Instance& in = g_inst[std::size_t(id)];
  identity(in.b);
  mtx_rot_z(in.b, z);
  NuMtxRotateY(in.b, std::uint32_t(y));
  mtx_rot_x(in.b, x);
  in.x280 = 0.0f;  // DAT_80195738
}
void inst_set_command(float x258, int id, int cmd, int index) {  // 800648B4: +0x258, +0x250 / +0x254 (800621C8)
  Instance& in = g_inst[std::size_t(id)];
  in.x258 = x258;
  in.x250 = cmd;
  in.x254 = index;
}
void inst_set_hits(float x260, float bounce, int id, int x25c, int yaw) {  // 80064860: generators 9 / 10
  Instance& in = g_inst[std::size_t(id)];
  in.x264 = bounce;
  in.x25c = std::int16_t(x25c);
  in.x25e = std::int16_t(yaw);
  in.x260 = x260;
}
void inst_set_portal_room(int id, const NuPortalSet* ps) {  // 800648F4: the portal room of the origin (8001E430)
  Instance& in = g_inst[std::size_t(id)];
  if (!ps) {
    in.x27c = nullptr;
    in.x272 = -1;
    return;
  }
  const int room = NuPortalRoomOfPoint(*ps, in.origin);
  in.x272 = std::int16_t(room);
  in.x27c = room == -1 ? nullptr : ps;
}

// The draw's shape tables (8003A134: 0x48 bytes + 64 entries of 0x28; DAT_804083EC, a stack: [0, DAT_8040AEAC)
// handed out). A record's +0x2A8 holds one while it is drawn (8006E3E0); one record gives its back every 6
// frames (800621C8's recycling) and all of a slot's when the slot is freed (8006B03C).
struct ShapeEntry {  // +0x48 + i x 0x28: frame i of 64 over the particle's life
  float a[3], c[3], b[3];  // the quad's corners A, C, B (the fourth is B - C + A); 1/2048 units
  std::uint8_t rgba[4];    // +0x24
};
struct ShapeTable {
  float gravity = 0;         // +0x14 (DAT_80192F30 = 0 at build; the record's +0xA0)
  float time = 0;            // +0x1C (80026F0C: the draw's clock)
  std::int16_t uv[4] = {0x38, 0x48, 200, 0x48};  // +0x40..+0x46: u0, v0, u1, v1 (frac 14)
  ShapeEntry e[64] = {};     // +0x48
};
constexpr int kShapes = 0x40;  // DAT_804083F8 (.sdata)
ShapeTable g_shape_mem[kShapes];
ShapeTable* g_shapes[kShapes] = {};
int g_shapes_used = 0;  // DAT_8040AEAC
void shapes_setup() {
  for (int i = 0; i < kShapes; ++i) g_shape_mem[i] = ShapeTable{}, g_shapes[i] = &g_shape_mem[i];
}
ShapeTable* shape_of(const PtlRecord& r) { return r.x2a8 ? &g_shape_mem[r.x2a8 - 1] : nullptr; }
void shape_give_back(PtlRecord& r) {
  if (!r.x2a8) return;
  g_shapes[--g_shapes_used] = shape_of(r);
  r.x2a8 = 0;
}

// 8005CB34: the pools emptied (blocks, timers, nodes, buckets).
void trashable_setup() {
  for (int i = 0; i < kBlocks; ++i) g_blocks[i] = &g_block_mem[std::size_t(i)];
  for (int i = 0; i < kBlocks7; ++i) g_blocks7[i] = &g_block7_mem[std::size_t(i)];
  g_blocks_used = g_blocks7_used = 0;
  shapes_setup();  // DAT_804083EC: 0x40 shape tables (8003A134)
  for (auto& clock : g_tbucket)
    for (Timer*& h : clock) h = nullptr;
  g_tcur[0] = g_tcur[1] = 0;
  for (int i = 0; i < kTimers; ++i) {
    g_timer_mem[i] = Timer{};
    g_timers[i] = &g_timer_mem[i];
  }
  g_timers_used = 0;
  for (DrawNode& n : g_nodes) n = DrawNode{};
  for (DrawNode*& l : g_draw_lists) l = nullptr;
}

// 801BAFC0: record 0, "null" (the default, effect id 0 = no instance's record).
void default_record(PtlRecord& e) {
  e = PtlRecord{};
  std::strcpy(e.name, "null");
  e.x12 = 100;
  e.x14 = 60;
  e.x18[1] = 1.0f;
  e.x30 = 40000.0f;
  e.x38 = 25.0f;
  e.x44 = 0.5f;
  e.x48 = 1.0f;
  e.x70[13] = 1.0f;  // +0xA4
  e.colours[0].c[0] = e.colours[0].c[1] = e.colours[0].c[2] = 0x40;
  e.colours[1].t = 1.0f;
  e.x100[0][1] = 64.0f;
  e.x100[1][0] = 1.0f;
  e.x140 = 0.125f, e.x144 = 0.125f, e.x14c = 500.0f;
  e.x150[0][1] = 500.0f, e.x150[1][0] = 1.0f, e.x150[1][1] = 500.0f;
  e.x190[0][1] = 500.0f, e.x190[1][0] = 1.0f, e.x190[1][1] = 500.0f;
  e.x1d0 = -360.0f, e.x1d4 = 360.0f;
  e.x1d8[1][0] = 1.0f;
  e.x218[1][0] = 1.0f;
  e.x258[1][0] = 1.0f;
  e.x2a0 = 256.0f, e.x2a4 = 256.0f;
  e.x2ac[1][0] = 1.0f;
  e.x2ee = 3;
  e.x2f0 = e.x2f4 = e.x2f8 = e.x2fc = 1.0f;
  e.x300 = 0.1f;
  e.x308[1][0] = e.x308[1][1] = 1.0f;
  e.x348[1][0] = e.x348[1][1] = 1.0f;
  e.x388[1][0] = e.x388[1][1] = 1.0f;
  for (std::int16_t& s : e.x3c8) s = -1;
  for (PtlRecord::Sfx& s : e.sfx) s.id = -1;
  // 8005CDF4's pass over the records then present (record 0 only): +0xAB at least 1; +0xAC = +0xA8 x 60 / +0xAB
  // with its low 11 bits replaced by (+0xA8 x (+0xAA - 1)) & 0x3FF; +0x104 /= +0xA4; +0x298..+0x2A4 += 524288.
  if (e.xab == 0) e.xab = 1;
  e.xac[0] = float((e.xa8 * 60) / int(std::int8_t(e.xab)));
  std::uint32_t bits;
  std::memcpy(&bits, &e.xac[0], 4);
  bits = (bits & 0xFFFFF800u) + (std::uint32_t(e.xa8 * (int(std::int8_t(e.xaa)) - 1)) & 0x3FFu);
  std::memcpy(&e.xac[0], &bits, 4);
  e.x100[0][1] /= e.x70[13];
  e.x298 += 524288.0f, e.x2a0 += 524288.0f, e.x29c += 524288.0f, e.x2a4 += 524288.0f;  // DAT_801955D0
  e.x2a8 = 0;
}

// ---- The draw (part 50): 800A0474's particle part. Per pass (80060F58) each draw node's blocks become one
// quad list (80026F0C -> 80026710) appended to its class material's dynamic list (9 materials made by
// 8005CDF4 on "stuff\particle.pnt", sorted into the fake scene's range 0x100).

// fctiwz: float to int, saturating (NaN -> 0x80000000).
int ftoi(double v) {
  if (!(v == v) || v <= -2147483648.0) return std::numeric_limits<int>::min();
  if (v >= 2147483647.0) return std::numeric_limits<int>::max();
  return int(v);
}
void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}
void put_bef(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  put_be32(p, u);
}

// The materials (DAT_8038E6EC[9], by the record's +0x2E) and their texture.
constexpr int kMtls = 9;
std::uint8_t g_mtl_src[kMtls][0x11C] = {};  // the 0x11C-byte descriptions (big-endian, as 80024A34 makes them)
NuMtl g_mtls[kMtls];
bool g_mtls_made = false;
std::vector<std::uint8_t> g_ptex_file;  // "stuff\particle.ctx" (32-aligned inside)
int g_ptex = 0;

// nutex 80024DC8 (".pnt" -> ".ctx"), loaded as 80040A88 does: NuFileSize / NuFileLoadBuffer into a 32-aligned
// buffer, then 80024F44.
int load_particle_texture() {
  const char* ctx = "stuff\\particle.ctx";
  const int size = NuFileSize(ctx);
  if (size <= 0x40) return 0;
  g_ptex_file.assign(std::size_t(size) + 32, 0);
  std::uint8_t* at = g_ptex_file.data() + ((32 - (reinterpret_cast<std::uintptr_t>(g_ptex_file.data()) & 31)) & 31);
  if (NuFileLoadBuffer(ctx, at, size) != size) return 0;
  return NuTexCreate(at);
}

// 80024A34: a material's defaults (memset 0; +0xB9 1, +0xC2 1, +0xC7 1, +0xBF 2, +0xF0 1.0, +0xA7 the layer
// DAT_80407D20 = 0).
void mtl_defaults(std::uint8_t* s, int layer) {
  std::memset(s, 0, 0x11C);
  s[0xB9] = 1, s[0xC2] = 1, s[0xC7] = 1, s[0xBF] = 2;
  put_bef(s + 0xF0, 1.0f);
  s[0xA7] = std::uint8_t(layer);
}
// The common part of [1] .. [8]: cull none, colour 1, alpha 0.999 (DAT_801955BC), clamp off (+0xBB / +0xBC 1),
// +0xC4 1, the texture and sort value of [0] (+0xF4 / +0xF8).
void mtl_common(std::uint8_t* s) {
  s[0xBD] = 2;
  put_bef(s + 0xD0, 1.0f), put_bef(s + 0xD4, 1.0f), put_bef(s + 0xD8, 1.0f);
  put_bef(s + 0xF0, 0.999f);
  s[0xBB] = 1, s[0xBC] = 1, s[0xC4] = 1;
  std::memcpy(s + 0xF4, g_mtl_src[0] + 0xF4, 4);
  s[0xF8] = g_mtl_src[0][0xF8], s[0xF9] = g_mtl_src[0][0xF9];
}

// 8005CDF4's middle: the texture and the 9 materials, each compiled (numtl_80024CD4) and registered as a
// dynamic material (80012AB4) by its sort key (short) +0xF8 + 0x20000 x +0xA7.
void draw_setup() {
  if (g_mtls_made) return;
  g_mtls_made = true;
  g_ptex = load_particle_texture();
  if (!g_ptex) std::fprintf(stderr, "[debris] stuff\\particle.ctx not loaded: particles untextured\n");
  // [0] (80040A88(.., 1, 2, 0x100, 0)): colour 1, cull none, z mode 0 then 1, alpha 0.999, alpha mode 2
  // (additive), +0xC5 1, the texture, sort value 0x100.
  std::uint8_t* s = g_mtl_src[0];
  mtl_defaults(s, 0);
  put_bef(s + 0xD0, 1.0f), put_bef(s + 0xD4, 1.0f), put_bef(s + 0xD8, 1.0f);
  s[0xBD] = 2, s[0xBE] = 1, s[0xB8] = 2, s[0xC5] = 1, s[0xC2] = 1;
  put_bef(s + 0xF0, 0.999f);
  put_be32(s + 0xF4, std::uint32_t(g_ptex));
  s[0xF8] = 0x01, s[0xF9] = 0x00;
  struct { int b8, b9, be, c5; } k[8] = {
      {0, 0, 3, 0},  // [1]: opaque, z off
      {1, 1, 1, 1},  // [2]: blended
      {3, 1, 1, 1},  // [3]: subtractive
      {1, 1, 1, 0},  // [4]
      {2, 1, 1, 0},  // [5]: additive
      {0, 1, 0, 0},  // [6]: opaque, z on
      {1, 0, 1, 0},  // [7] (80024C40, layer 1): the heat haze, below
      {6, 1, 0, 0},  // [8]
  };
  for (int i = 1; i < kMtls; ++i) {
    s = g_mtl_src[i];
    mtl_defaults(s, i == 7 ? 1 : 0);
    mtl_common(s);
    s[0xB8] = std::uint8_t(k[i - 1].b8), s[0xB9] = std::uint8_t(k[i - 1].b9), s[0xBE] = std::uint8_t(k[i - 1].be);
    if (k[i - 1].c5) s[0xC5] = 1;
  }
  // [7]: vertex colour (+0xC0 1), no texture (-1), sort value 0x80, +0xDC 0.25, special kind 0x97 (the
  // screen-texture heat haze 80063BCC).
  s = g_mtl_src[7];
  s[0xC0] = 1;
  put_be32(s + 0xF4, 0xFFFFFFFFu);
  s[0xF8] = 0x00, s[0xF9] = 0x80;
  put_bef(s + 0xDC, 0.25f);
  s[0x111] = 0x97;
  for (int i = 0; i < kMtls; ++i) {
    NuMtl& m = g_mtls[i];
    m = NuMtl{};
    m.src = g_mtl_src[i];
    m.index = i;
    const std::int32_t tid = std::int32_t(be32(g_mtl_src[i] + 0xF4));
    m.tid = tid > 0 ? tid : 0;
    NuMtlCompile(m);
    const int key = int(std::int16_t(be16(g_mtl_src[i] + 0xF8))) + 0x20000 * g_mtl_src[i][0xA7];
    NuDlRegisterDynamicMaterial(m, key);
  }
}

// A record's +0x2A8 shape curve (7 segments {t, v}): inside a segment the value at its start when t is the
// start, else the lerp; 0 outside every segment.
float curve(const float (*c)[2], float t) {
  for (int k = 0; k < 7; ++k) {
    const float t0 = c[k][0];
    if (t0 <= t && t <= c[k + 1][0])
      return t - t0 == 0.0f ? c[k][1] : (t - t0) / (c[k + 1][0] - t0) * (c[k + 1][1] - c[k][1]) + c[k][1];
  }
  return 0.0f;
}

// 8006E3E0: the record's shape table (pool DAT_804083EC; none when it is used up): the UVs, the gravity, then
// for 64 frames of the life the quad's corners (width +0x150, height +0x190, rotation +0x1D8 curves; wobble
// +0xAC; 1/2048 units) and colour (+0xC0 curve, alpha 2 x the +0x100 curve).
void shape_build(PtlRecord& r) {
  if (g_shapes_used == kShapes) return;
  if (r.x2a8 == 0) r.x2a8 = int(g_shapes[g_shapes_used++] - g_shape_mem) + 1;
  ShapeTable& t = *shape_of(r);
  t.gravity = r.x70[12];  // +0xA0
  const float uv[4] = {r.x298, r.x29c, r.x2a0, r.x2a4};  // (each + 524288 at load)
  for (int k = 0; k < 4; ++k) t.uv[k] = std::int16_t(ftoi((uv[k] - 524288.0f) / 255.0f * 16383.0f));
  constexpr float kUnit = 1.0f / 2048.0f;  // DAT_80198770
  for (int i = 0; i < 64; ++i) {
    const float tt = float(i) * 0.015625f;
    const float w = curve(r.x150, tt), h = curve(r.x190, tt), rot = curve(r.x1d8, tt);
    const float wobx = r.xac[2] * float(NuSin(std::uint32_t(ftoi(r.xac[1] * tt * 65536.0f))));
    const float woby = r.xac[4] * float(NuSin(std::uint32_t(ftoi(r.xac[3] * tt * 65536.0f))));
    const std::uint32_t a = std::uint32_t(ftoi(rot));
    const float c = float(NuCos(a)), s = float(NuSin(a));
    const float q = w * 0.25f, hh = h * 0.25f, half = h * 0.5f;
    const float cx = q * c - hh * s + wobx, cy = -q * s - hh * c + woby;
    ShapeEntry& e = t.e[i];
    e.a[0] = (-q * c - hh * s + wobx) * kUnit, e.a[1] = (q * s - hh * c + woby) * kUnit, e.a[2] = 0.0f;
    e.c[0] = cx * kUnit, e.c[1] = cy * kUnit, e.c[2] = 0.0f;
    e.b[0] = (cx + half * s) * kUnit, e.b[1] = (half * c + cy) * kUnit, e.b[2] = 0.0f;
    float rgb[3] = {0.0f, 0.0f, 0.0f};
    for (int k = 0; k < 7; ++k) {
      const PtlRecord::Colour& c0 = r.colours[k];
      const PtlRecord::Colour& c1 = r.colours[k + 1];
      if (c0.t <= tt && tt <= c1.t) {
        if (tt - c0.t == 0.0f) {
          for (int j = 0; j < 3; ++j) rgb[j] = float(c0.c[j]);
        } else {
          const float f = (tt - c0.t) / (c1.t - c0.t);
          for (int j = 0; j < 3; ++j) rgb[j] = f * (float(c1.c[j]) - float(c0.c[j])) + float(c0.c[j]);
        }
        break;
      }
    }
    const float alpha = curve(r.x100, tt);
    for (int j = 0; j < 3; ++j) e.rgba[j] = std::uint8_t(ftoi(rgb[j]));
    e.rgba[3] = std::uint8_t(ftoi(alpha + alpha));
  }
}

// 80060BF8: an instance's bounds (in matrix A with the origin added): the reach of its particles over a life
// (+0x64.. x on time + +0x4C.. x life + +0x58..), turned by matrix B, padded (+0x14C / 10000 + 0.2), the
// gravity's drop or rise added below or above.
void inst_bounds(const PtlRecord& r, Instance& in) {
  float m[4][4];
  copy_mtx(m, in.a);
  for (int k = 0; k < 3; ++k) m[3][k] += in.origin[k];  // 8000DEF0
  const float on = r.x18[1] + r.x18[2], life = r.x70[13];
  float v[3] = {std::fabs(r.x64) * on + r.x4c * life + r.x58,
                std::fabs(r.x68) * on + (std::fabs(r.x48) + r.x50) * life + r.x5c,
                std::fabs(r.x6c) * on + r.x54 * life + r.x60};
  float rv[3];  // 8000C700: v x B (3 x 3)
  for (int c = 0; c < 3; ++c) rv[c] = v[0] * in.b[0][c] + v[1] * in.b[1][c] + v[2] * in.b[2][c];
  const float pad = r.x14c / 10000.0f;
  for (int c = 0; c < 3; ++c) v[c] = std::fabs(rv[c]) + pad + 0.2f;
  float lo_y = -v[1];
  const float g = r.x70[12];  // +0xA0
  if (g > 0.0f) v[1] = g * life * life + v[1];
  else if (g < 0.0f) lo_y = g * life * life + -v[1];
  const float xz = std::max(v[0], v[2]), yy = std::max(-lo_y, v[1]);
  in.x280 = std::max(xz, yy);
  in.box[0] = -v[0], in.box[1] = lo_y, in.box[2] = -v[2];
  in.box[3] = v[0], in.box[4] = v[1], in.box[5] = v[2];
  copy_mtx(in.bmtx, m);
}

// 80019F58: the wrap box (DAT_80313250 origin, DAT_8031325C size): 8 corners (801B15D8) in the camera's frame
// (80313268; DAT_8040AD30's freeze is never set) scaled by the size; origin = the corners' middle - size / 2.
float g_wrap_org[3] = {}, g_wrap_size[3] = {};
void wrap_box(const float size[3]) {
  static const float kCorners[8][3] = {{-0.2f, -0.2f, -0.05f}, {0.2f, -0.2f, -0.05f}, {-0.2f, 0.2f, -0.05f},
                                       {0.2f, 0.2f, -0.05f},   {-0.5f, -0.5f, 0.8f},  {0.5f, -0.5f, 0.8f},
                                       {-0.5f, 0.5f, 0.8f},    {0.5f, 0.5f, 0.8f}};
  const float(&M)[4][4] = GameCamera().mtx;
  for (int k = 0; k < 3; ++k) g_wrap_size[k] = size[k];
  float mn[3], mx[3];
  for (int i = 0; i < 8; ++i) {
    float p[3];
    for (int c = 0; c < 3; ++c)
      p[c] = M[2][c] * size[2] * kCorners[i][2] + M[1][c] * size[1] * kCorners[i][1] +
             M[0][c] * size[0] * kCorners[i][0] + M[3][c];
    for (int c = 0; c < 3; ++c) {
      if (i == 0 || p[c] < mn[c]) mn[c] = p[c];
      if (i == 0 || mx[c] < p[c]) mx[c] = p[c];
    }
  }
  for (int c = 0; c < 3; ++c) g_wrap_org[c] = (mx[c] + mn[c]) * 0.5f - size[c] * 0.5f;
}
// 800265C4: a point wrapped into the box.
void wrap_point(float* p) {
  for (int c = 0; c < 3; ++c) {
    const float f = (p[c] - g_wrap_org[c]) / g_wrap_size[c];
    p[c] = (f - float(ftoi(f + 65536.0f) - 65536)) * g_wrap_size[c] + g_wrap_org[c];
  }
}

// DAT_8021F9A4: the billboard (8001D02C from 801B1638: the view's axes, x and z negated) with the particle's
// world position as its translation (DAT_8021F9D4).
float g_bill[4][4] = {};
// DAT_8040AD70..7C (80027DC8): the camera's forward axis and its offset (depth = p . fwd - eye . fwd).
float g_fwd[3] = {}, g_fwd_d = 0;

// 80026710: a block's 32 particles as quads (20-byte vertices: position, colour, UV) where their age is in
// [0, 64) frames of the shape table and they are at least `zmin` (+0x44) in front of the camera.
// The heat haze (material 0x97): four triangles round the middle M = (A + B) / 2 instead (32-byte vertices:
// position, normal f32, colour, UV; 12 a particle). The normals are the texture coordinates of the haze's
// indirect stage: the billboard's row 2 at M; at the corners rows 0 / 1 times hx = +0x140 x 0.05 and
// hy = +0x144 x 0.05 (DAT_80407DF8) with the corner's signs. M has the entry's colour, the corners the same
// colour with alpha 0. (The UVs, 0 / 1 in units of 1/16384, aren't used: kind-3 texgens.)
void heat_quads(const float A[3], const float B[3], const float C[3], const float D[3], const std::uint8_t rgba[4],
                float hx, float hy, std::vector<std::uint8_t>& out) {
  const float M[3] = {(A[0] + B[0]) * 0.5f, (A[1] + B[1]) * 0.5f, (A[2] + B[2]) * 0.5f};  // (DAT_801915A8)
  auto nrm = [](float sx, float sy, float* n) {
    for (int c = 0; c < 3; ++c) n[c] = g_bill[0][c] * sx + g_bill[1][c] * sy;
  };
  float nC[3], nA[3], nD[3], nB[3];
  nrm(hx, -hy, nC), nrm(hx, hy, nA), nrm(-hx, hy, nD), nrm(-hx, -hy, nB);
  const std::uint8_t edge[4] = {rgba[0], rgba[1], rgba[2], 0};  // (& 0xFFFFFF00)
  struct V { const float* p; const float* n; const std::uint8_t* c; int u, v; };
  const V vs[12] = {
      {M, g_bill[2], rgba, 0, 0}, {C, nC, edge, 1, 0}, {A, nA, edge, 1, 1},
      {M, g_bill[2], rgba, 0, 0}, {A, nA, edge, 1, 1}, {D, nD, edge, 0, 1},
      {M, g_bill[2], rgba, 0, 0}, {D, nD, edge, 0, 1}, {B, nB, edge, 0, 0},
      {M, g_bill[2], rgba, 0, 0}, {B, nB, edge, 0, 0}, {C, nC, edge, 1, 0},
  };
  for (const V& x : vs) {
    std::uint8_t v[32];
    for (int c = 0; c < 3; ++c) put_bef(v + 4 * c, x.p[c]), put_bef(v + 12 + 4 * c, x.n[c]);
    std::memcpy(v + 24, x.c, 4);
    v[28] = 0, v[29] = std::uint8_t(x.u), v[30] = 0, v[31] = std::uint8_t(x.v);
    out.insert(out.end(), v, v + 32);
  }
}

void block_quads(float clock, float zmin, const ShapeTable& t, const Block& b, const float m[4][4], int mode,
                 std::vector<std::uint8_t>& out, int& count, bool heat, float hx, float hy) {
  for (const Particle& p : b.p) {
    const float age = clock - p.time;
    const int i = ftoi(p.rate * age);
    if (std::uint32_t(i) >= 0x40) continue;
    float frac = p.rate * age - float(i);
    int j = i + 1;
    if (j > 0x3E) j = 0x3F, frac = 0.0f;
    const float local[3] = {p.vel[0] * age + p.pos[0], t.gravity * age * age * 0.945f + p.vel[1] * age + p.pos[1],
                            p.vel[2] * age + p.pos[2]};  // (DAT_80407DF4)
    float* world = g_bill[3];
    xform(world, local, m);
    if (mode == 6 || mode == 7) wrap_point(world);
    const float d = world[2] * g_fwd[2] + world[0] * g_fwd[0] + world[1] * g_fwd[1] + g_fwd_d;
    if (!(zmin <= d)) continue;
    const ShapeEntry& e0 = t.e[i];
    const ShapeEntry& e1 = t.e[j];
    const float w0 = 1.0f - frac;
    float A[3], B[3], C[3];
    for (int c = 0; c < 3; ++c) {
      A[c] = e0.a[c] * w0 + e1.a[c] * frac;
      B[c] = e0.b[c] * w0 + e1.b[c] * frac;
      C[c] = e0.c[c] * w0 + e1.c[c] * frac;
    }
    xform(A, A, g_bill), xform(B, B, g_bill), xform(C, C, g_bill);
    const float D[3] = {B[0] - C[0] + A[0], B[1] - C[1] + A[1], B[2] - C[2] + A[2]};
    if (heat) {
      heat_quads(A, B, C, D, e0.rgba, hx, hy, out);
      count += 12;
      continue;
    }
    const float* pos[4] = {C, A, D, B};
    const int us[4] = {2, 2, 0, 0}, vs[4] = {1, 3, 3, 1};
    for (int k = 0; k < 4; ++k) {
      std::uint8_t v[20];
      put_bef(v, pos[k][0]), put_bef(v + 4, pos[k][1]), put_bef(v + 8, pos[k][2]);
      std::memcpy(v + 12, e0.rgba, 4);
      v[16] = std::uint8_t(std::uint16_t(t.uv[us[k]]) >> 8), v[17] = std::uint8_t(t.uv[us[k]]);
      v[18] = std::uint8_t(std::uint16_t(t.uv[vs[k]]) >> 8), v[19] = std::uint8_t(t.uv[vs[k]]);
      out.insert(out.end(), v, v + 20);
    }
    count += 4;
  }
}

// The frames' geometry (the original's per-frame display-list buffer, DAT_8040ACF0): kept for 4 frames, then
// forgotten by the geometry cache and freed (not in the original: its buffer is recycled by the frame).
struct GeomBuf {
  std::unique_ptr<std::uint8_t[]> mem;
  const std::uint8_t* base = nullptr;
  std::size_t size = 0;
};
std::vector<GeomBuf> g_geom_ring[4];
int g_geom_cur = 0;
std::vector<std::uint8_t> g_verts;
long g_draw_quads = 0, g_draw_nodes = 0, g_draw_calls = 0;  // (not in the original: the trace's counts)

// 80026F0C's end: the display list ({NOP, QUADS, count}, the vertices, zero padding to 32) and its 0x50-byte
// geometry record (+0 1, +4 0xE80 = direct f32 positions, RGBA8 colours, s16 frac-14 UVs; +0x24 the list,
// +0x28 its size).
const std::uint8_t* make_geom(const std::vector<std::uint8_t>& verts, int count, bool heat) {
  const std::size_t dl = (4 + verts.size() + 31) & ~std::size_t(31);
  GeomBuf g;
  g.mem = std::make_unique<std::uint8_t[]>(dl + 0x50 + 32);  // (zeroed)
  std::uint8_t* base = g.mem.get() + ((32 - (reinterpret_cast<std::uintptr_t>(g.mem.get()) & 31)) & 31);
  // (The heat haze: GX_TRIANGLES 0x90 and flag 0x40000, direct f32 normals.)
  base[0] = 0, base[1] = heat ? 0x90 : 0x80, base[2] = std::uint8_t(count >> 8), base[3] = std::uint8_t(count);
  std::memcpy(base + 4, verts.data(), verts.size());
  std::uint8_t* rec = base + dl;
  rec[0] = 1;
  put_be32(rec + 4, heat ? 0xE80u | 0x40000u : 0xE80u);
  put_be32(rec + 0x24, std::uint32_t(std::int32_t(base - (rec + 0x24))));
  put_be32(rec + 0x28, std::uint32_t(dl));
  g.base = base, g.size = dl + 0x50;
  g_geom_ring[g_geom_cur].push_back(std::move(g));
  return rec;
}

// 80026F0C(clock, +0x140, +0x144, +0x38, +0x44, blocks, table, material, matrix, mode): the material made
// unlit with vertex colour (+0xBF 2, +0xC0 1) if it isn't, the billboard, then the block chain walked by its
// tags (at most 0x101 steps: 6 the last block, 2 more follow, 0 the next one only; 1 and 7+ stop, 3..5 spin)
// and the quads appended to the material's dynamic list. (+0x140 / +0x144 are only the heat haze's; +0x38
// isn't read.)
void draw_blocks(float clock, float x140, float x144, float zmin, Block* first, ShapeTable& t, int mi,
                 const float m[4][4], int mode) {
  std::uint8_t* s = g_mtl_src[mi];
  if (s[0xBF] != 2 || s[0xC0] != 1) {
    s[0xBF] = 2, s[0xC0] = 1;
    NuMtlCompile(g_mtls[mi]);  // numtl_80024CD4
  }
  const float(&V)[4][4] = NuDlCurrentCamera().nu_view;  // 8001D02C
  for (int c = 0; c < 3; ++c) {
    g_bill[0][c] = -V[c][0];
    g_bill[1][c] = V[c][1];
    g_bill[2][c] = -V[c][2];
  }
  t.time = clock;
  g_verts.clear();
  int count = 0;
  const bool heat = s[0x111] == 0x97;
  const float hx = x140 * 0.05f, hy = x144 * 0.05f;  // (DAT_80407DF8)
  Block* cur = first;
  bool stop = false;
  for (int it = 0; it < 0x101 && !stop; ++it) {
    const int kind = cur->tag;
    Block* next = cur->link;
    if (kind == 6) {
      block_quads(clock, zmin, t, *cur, m, mode, g_verts, count, heat, hx, hy), stop = true;
    } else if (kind == 0) {
      if (next) block_quads(clock, zmin, t, *next, m, mode, g_verts, count, heat, hx, hy), stop = true;
    } else if (kind == 2) {
      if (next) block_quads(clock, zmin, t, *cur, m, mode, g_verts, count, heat, hx, hy), cur = next;
    } else if (kind == 1 || kind >= 7) {
      stop = true;
    }
  }
  ++g_draw_nodes;
  if (count > 0)
    NuDlDrawDynamic(g_mtls[mi], make_geom(g_verts, count, heat)), ++g_draw_calls,
        g_draw_quads += heat ? count / 12 : count / 4;
}

// 80060F58(pass): the class list's nodes drawn. A node whose instance is gone (detached, the matrix and
// origin copied at +0x0C) hides beyond the record's +0x3C from the eye; one with an instance hides beyond it
// by the instance's camera distance (unless it is one of the record's own +0x3C8 instances), when +0x277 is
// clear, and, for records of generator kind 0 without the wrap box, outside the camera (its bounds made once,
// 80060BF8).
void draw_pass(int pass) {
  auto mul = [](float out[4][4], const float a[4][4], const float b[4][4]) {  // 8000D134: a x b
    float t[4][4];
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c) t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + a[r][3] * b[3][c];
    std::memcpy(out, t, sizeof t);
  };
  for (DrawNode* n = g_draw_lists[pass]; n; n = n->next) {
    if (!n->first) continue;
    PtlRecord& r = *n->rec;
    if (r.x2a8 == 0) {
      shape_build(r);  // 8006E3E0
      if (r.x2a8 == 0) continue;
    }
    float m[4][4];
    bool visible = true;
    if (!n->inst) {
      float w[19];
      std::memcpy(w, n->w, sizeof w);
      if (0.0f < r.x3c && !r.x2ef && r.x3c < eye_distance(w + 16)) visible = false;
      if (!visible) continue;
      std::memcpy(m, w, sizeof m);
      for (int k = 0; k < 3; ++k) m[3][k] += w[16 + k];  // 8000DEF0
    } else {
      Instance& in = *n->inst;
      bool own = false;
      for (std::int16_t i : r.x3c8)
        if (i != -1 && &g_inst[std::size_t(i)] == &in) {
          own = true;
          break;
        }
      if (!own && 0.0f < r.x3c && !r.x2ef && r.x3c < in.x2dc) visible = false;
      if (!in.x277) visible = false;
      if (!visible) continue;
      if (!r.x2c && !r.x2ef && !own) {
        if (in.x280 == 0.0f) inst_bounds(r, in);  // (DAT_804084A4, "always", is never set)
        // 8001FAEC(radius, +0x27C, origin, +0x272): the bounds' sphere against the last walk's frusta into its
        // portal room (DAT_804084A4, "always", is never set).
        if (in.x27c && in.x272 != -1 && !NuPortalSphereVisible(*in.x27c, in.x280, in.origin, in.x272)) continue;
        if (!NuDlFrustumTest(0.0f, in.box, in.box + 3, in.bmtx)) continue;  // 80023628
      }
      copy_mtx(m, in.a);
      for (int k = 0; k < 3; ++k) m[3][k] += in.origin[k];  // 8000DEF0
    }
    // Pass 4 (from the 2D pass 800D8038): the node's matrix is in the camera's frame, m x the frame camera
    // (80023D8C = 80313268), and the always clock (DAT_804083C0).
    float clock = g_clock;  // DAT_804083BC
    if (pass == 4) {
      mul(m, m, GameCamera().mtx);
      clock = g_clock_always;
    }
    if (r.x2e >= kMtls) continue;  // (past DAT_8038E6EC's 9 in the original)
    int mode = 0;
    if (r.x2e == 7) {
      mode = 4;  // the heat haze (material 0x97): no wrap box
    } else if (r.x2ef) {
      const float size[3] = {r.x2f0, r.x2f4, r.x2f8};
      wrap_box(size);  // 80019F58
      mode = 6;
    }
    draw_blocks(clock, r.x140, r.x144, r.x44, n->first, *shape_of(r), r.x2e, m, mode);
  }
}

int g_sort_list = 0;  // DAT_80408414: the list 8005D6E4 sorts (and 8005D8BC rates)
int g_prio_list = 0;  // DAT_80408418

// 8005D8BC: DAT_80408418 moved on to a list with nodes (none: nothing), then the nodes of list DAT_80408414
// (sic) whose instance has +0x278 get priority min(camera distance x 500 + the instance's, 65535).
void rate_nodes() {
  const int start = g_prio_list;
  while (!g_draw_lists[g_prio_list]) {
    if (++g_prio_list > 4) g_prio_list = 0;
    if (g_prio_list == start) return;
  }
  for (DrawNode* n = g_draw_lists[g_sort_list]; n; n = n->next) {
    const Instance* in = n->inst;
    if (in && in->x278) {
      float p = in->x2dc * 500.0f + float(in->priority);
      if (65535.0f < p) p = 65535.0f;
      n->priority = std::uint16_t(ftoi(p));
    }
  }
}

// 8005D6E4: DAT_80408414 moved on to a list with nodes, then one step of an insertion sort (highest first): the
// first node ranked above the one before it is taken out and put back in its place.
void sort_step() {
  const int start = g_sort_list;
  while (!g_draw_lists[g_sort_list]) {
    if (++g_sort_list > 4) g_sort_list = 0;
    if (g_sort_list == start) return;
  }
  DrawNode*& head = g_draw_lists[g_sort_list];
  DrawNode* x = nullptr;
  for (DrawNode* c = head; c && c->next; c = c->next)
    if (c->priority < c->next->priority) {
      x = c->next;
      break;
    }
  if (!x) return;
  if (head == x) {
    head = x->next;
    if (head) head->prev = nullptr;
  } else if (x->prev) {
    x->prev->next = x->next;
    if (x->next) x->next->prev = x->prev;
  }
  x->prev = x->next = nullptr;
  if (!head) {
    head = x;
    return;
  }
  if (head->priority < x->priority) {
    x->next = head, head->prev = x, head = x;
    return;
  }
  DrawNode* prev = head;
  DrawNode* cur = head->next;
  while (cur && x->priority < cur->priority) prev = cur, cur = cur->next;
  prev->next = x, x->prev = prev;
  if (cur) x->next = cur, cur->prev = x;
}

}  // namespace

void DebrisDraw() {  // 800A0474's particle part (after 800B7F70)
  // (Not in the original: last frames' geometry forgotten and freed; see make_geom.)
  g_geom_cur = (g_geom_cur + 1) & 3;
  for (GeomBuf& g : g_geom_ring[g_geom_cur]) NuGeomForget(g.base, g.size);
  g_geom_ring[g_geom_cur].clear();
  // 80027DC8 (DAT_8040AD70..7C): the frame camera's forward axis (80313268's third row) and offset.
  const NuCamera& cam = GameCamera();
  for (int k = 0; k < 3; ++k) g_fwd[k] = cam.mtx[2][k];
  g_fwd_d = -(cam.mtx[3][2] * g_fwd[2] + cam.mtx[3][0] * g_fwd[0] + cam.mtx[3][1] * g_fwd[1]);
  draw_pass(1);          // 80060F58(.., 1)
  EffectsDraw();         // 801410F4(DAT_804098D8) (main loop, after 80060F58(.., 1))
  BurnoutDraw();         // 8010BC24
  NuRndrEnd(NuDlFlushViewport());  // 80027564 (with the world's ranges)
  NuRndrSetPost();  // 80027C00(DAT_8040AF5C, 803E04C4): the next record's post flag (8002E4D8 after its layer)
  NuRndrBegin();  // 800274BC(-1)
  rate_nodes();          // 8005D8BC
  sort_step();           // 8005D6E4
  draw_pass(0);          // 80060F58(.., 0)
  NuRndrEnd(NuDlFlushViewport());  // 800275E0
  // 80064984: pass 2 when DAT_80408428 (set by 80063BCC at world start) and class-7 blocks are in use.
  static const bool no_haze = std::getenv("LSW_NO_HAZE") != nullptr;  // (not in the original: A/B test)
  if (g_haze_ready && g_blocks7_used > 0 && !no_haze) {
    NuRndrBegin();  // 80027510 (800274BC's twin)
    draw_pass(2);
    NuRndrEnd(NuDlFlushViewport());  // 800275E0
  }
  // (List 4 is drawn by the 2D pass 800D8038: DebrisDrawList4.)
  if (DebrisTrace() && g_frame_count % 60 == 0)  // (not in the original)
    std::printf("[debris] draw frame %d: %ld nodes walked, %ld lists, %ld quads (shape tables %d)\n", g_frame_count,
                g_draw_nodes, g_draw_calls, g_draw_quads, g_shapes_used);
  g_draw_nodes = g_draw_calls = g_draw_quads = 0;
}

void DebrisDrawList4() {  // 80060F58(.., 4) from 800D8038
  // Test hook (not in the original): LSW_LIST4_TEST=1 bursts GENERAL.PTL's PANEL_TEST (list 4) every 30 frames at
  // (0, 0, 3) in the camera's frame, the only list-4 record on the disc (nothing in the game places it).
  static const bool test = std::getenv("LSW_LIST4_TEST") != nullptr;
  static int n = 0;
  if (test && (n++ % 30) == 0) {
    const int fx = DebrisFind("PANEL_TEST", 0);
    static const float at[3] = {0.0f, 0.0f, 3.0f};
    int inst = -1;
    if (fx > 0) burst(inst, fx, at, nullptr, nullptr, 1);
    if (n == 1) std::fprintf(stderr, "[debris] LSW_LIST4_TEST: PANEL_TEST = effect %d\n", fx);
  }
  draw_pass(4);
}

// 80063BCC: once, DAT_80408428 = 1. It also makes a texture (80024F10, which returns 0 in this build), the
// screen's used fraction of the next powers of two (DAT_8040A60C / 10) and an unlit material DAT_80408424;
// nothing reads any of them: the haze uses material [7] and the screen copy of the 0x97 bind.
void DebrisHazeStart() { g_haze_ready = true; }

bool DebrisTrace() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_DEBRIS") != nullptr;
  return on;
}

void DebrisInit() {  // 8005CDF4
  draw_setup();  // "stuff\particle.pnt" and the 9 materials (80040A88 / 80024C18 / 80024C40)
  g_shapes_used = 0;  // DAT_8040AEAC
  for (PtlRecord& e : g_records) e = PtlRecord{};
  for (PtlRecord*& p : g_list) p = nullptr;
  default_record(g_records[0]);  // 801BAFC0 (0x418 bytes)
  g_list[0] = &g_records[0];
  g_loaded = 1;
  // (Every record's +0x2A8 = 0: in default_record / the loader.)
  trashable_setup();  // 8005CB34
  for (int i = 0; i < kInstances; ++i) {
    g_inst_free[i] = std::int16_t(i);
    Instance& in = g_inst[std::size_t(i)];
    in.mode = in.cursor = in.x150 = in.x152 = 0;
    in.x154 = 0;
    in.effect = 0;
  }
  g_inst_used = 0;
  for (Instance*& w : g_wheel) w = nullptr;
  g_wheel_cur = 0;
}

void DebrisClearSlots() {  // 8006B1E0
  for (PtlEmitter& m : g_emitters) m.state = -1;
  for (int& u : g_slot_used) u = 0;
  for (int& v : g_slot_started) v = 0;
  g_emitter_count = 0;
}

int DebrisLoad(const char* path, int kind, const NuPortalSet* portals) {  // 8006A6C8
  const int k = kind == 6 ? 1 : kind;
  int slot;
  if (k == 0) {
    slot = 0;
  } else if (k == 5) {
    slot = 1;
  } else if (!g_slot_used[2]) {
    slot = 2;
  } else {
    slot = -1;
    for (int i = 3; i <= 7; ++i)
      if (!g_slot_used[i]) { slot = i; break; }
  }
  if (slot == -1) return -1;
  // (8006F7E0(1): disc files; with DAT_804085DC, 2 = memory: not set in this build.)
  const int size = NuFileSize(path);
  if (size <= 0) return -1;
  Reader r;
  r.b.resize(std::size_t(size));
  if (NuFileLoadBuffer(path, r.b.data(), size) != size) return -1;
  const int v = r.i32();
  if (v < 5 || 0x22 < v) {
    if (DebrisTrace()) std::fprintf(stderr, "[debris] %s: version %d refused\n", path, v);
    return -1;
  }
  g_slot_portals[slot] = portals;  // 803B6DB8[slot] = the scene given
  g_slot_used[slot] = 1;
  int n = r.i32(), skip = 0;
  if (kRecords < g_loaded + n) {  // (DAT_804084A8 = 300: an on-screen warning's timer)
    skip = g_loaded + n - kRecords;
    n = kRecords - g_loaded;
  }
  int idx = 1;
  for (int i = 0; i < n; ++i) {
    while (idx < kRecords && g_list[idx]) ++idx;
    if (idx >= kRecords) {  // (the original walks on unchecked; never reached with the disc's files)
      ++skip;
      continue;
    }
    PtlRecord& e = g_records[std::size_t(idx)];
    read_record(r, e, v, k);
    e.slot = std::int8_t(slot);
    g_list[idx] = &e;
    record_counts(e);
    ++g_loaded;
  }
  for (; skip > 0; --skip) {
    PtlRecord scratch;
    read_record(r, scratch, v, k);
  }
  int emitters = -1;
  if (kind == 1 || kind == 2) {  // (param_2 - 1 < 2: 6 not included)
    const int before = g_emitter_count;
    read_emitters(r, v, slot);
    emitters = g_emitter_count - before;
  }
  // 8006998C(1.0): the emitter nearest the point 803B6DF8 into DAT_8040AEE8, which nothing else reads: not ported.
  if (kind == 0) g_general_slot = slot;
  else if (kind == 5) g_char_slot = slot;
  else if (kind == 1) g_level_slot = slot;
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] %s: version %d, %d records, %d emitters, slot %d, read %zu of %zu%s\n", path, v, n,
                 emitters, slot, r.p, r.b.size(), r.over ? " (past the end)" : "");
  return slot;
}

void DebrisFreeSlot(int slot) {
  if (slot < 0 || slot > 7) return;
  g_slot_started[slot] = 0;  // (8006AE9C)
  // 8006AE9C: running emitters (state not -1 / 99999) of the slot stop (8005EB80) back to 99999; those running an
  // effect of the slot from another one stop and are freed. Their particles: none run here.
  for (PtlEmitter& m : g_emitters) {
    if (m.state == -1 || m.state == 99999) continue;
    if (m.slot == slot) {
      int id = m.state;
      inst_stop(id);  // 8005EB80
      m.state = 99999;
    } else if (m.effect > 0 && g_list[m.effect] && g_list[m.effect]->slot == slot) {
      int id = m.state;
      inst_stop(id);
      m.state = -1;
      --g_emitter_count;
    }
  }
  // The instances of the slot's records stopped (8005EB80), then their detached draw nodes (8005ECC8).
  for (int i = 1; i < kRecords; ++i) {
    if (!g_list[i] || g_list[i]->slot != slot) continue;
    for (int k = 0; k < kInstances; ++k)
      if (g_inst[std::size_t(k)].effect == i) {
        int id = k;
        inst_stop(id);
      }
    record_release_nodes(*g_list[i]);
  }
  // 8006B03C:
  g_slot_used[slot] = 0;
  for (PtlEmitter& m : g_emitters) {
    if (m.slot == slot && m.state != -1) {
      if (m.state != 99999) {
        int id = m.state;
        inst_stop(id);
      }
      m.state = -1;
      --g_emitter_count;
    }
  }
  for (int i = 1; i < kRecords; ++i) {
    if (!g_list[i] || g_list[i]->slot != slot) continue;
    shape_give_back(*g_list[i]);  // its +0x2A8 shape table back to DAT_804083EC
    --g_loaded;
    g_list[i] = nullptr;
  }
  if (slot == g_level_slot) g_level_slot = -1;
}

int DebrisFind(const char* name, int slot) {  // 800633A4
  const unsigned s = unsigned(slot) & 0xFFu;
  if (s < 8 && g_slot_used[s])
    for (int i = 1; i < kRecords; ++i)
      if (g_list[i] && g_list[i]->slot == slot && std::strcmp(g_list[i]->name, name) == 0) return i;
  for (int i = 1; i < kRecords; ++i) {
    const PtlRecord* e = g_list[i];
    if (!e) continue;
    if (((e->slot == 0 && g_slot_used[0]) || (e->slot == 1 && g_slot_used[1])) && std::strcmp(e->name, name) == 0)
      return i;
  }
  return -1;
}

const PtlRecord* DebrisRecord(int id) { return id > 0 && id < kRecords ? g_list[id] : nullptr; }

void DebrisBuildTable(EffectTable& t, int slot) {  // 800911D0(.., 0x100, 0x42, &PTR_s_SABER_RED_801DE70C, slot)
  t = EffectTable{};
  t.named = 0x42;
  t.size = 0x100;
  const int s = int(std::int8_t(slot));  // (passed as a char)
  int n = 0;
  for (; n < t.named; ++n) {
    EffectTable::Entry& en = t.entries[n];
    const std::uint32_t nm = gc::load<std::uint32_t>(0x801DE70Cu + std::uint32_t(n) * 4);
    for (int k = 0; k < 15; ++k) {
      const char ch = char(gc::load<std::uint8_t>(nm + std::uint32_t(k)));
      en.name[k] = ch;
      if (!ch) break;
    }
    en.id = DebrisFind(en.name, s);
  }
  // Then every loaded record's name, by effect id, while there is room.
  for (int i = 1; n < t.size && i < kRecords; ++i) {
    t.entries[n].id = -1;
    if (!g_list[i]) continue;
    std::memcpy(t.entries[n].name, g_list[i]->name, 16);
    t.entries[n].name[15] = 0;
    t.entries[n].id = DebrisFind(t.entries[n].name, s);
    ++n;
  }
  for (; n < t.size; ++n) t.entries[n].id = -1;
}

EffectTable& DebrisGlobalTable() { return g_global; }

void DebrisBootLoad() {  // 800CA018's part
  if (!gc::InitMemory()) return;
  DebrisInit();         // 8005CDF4 (the pools, "stuff\particle.pnt" and the draw's materials)
  DebrisClearSlots();   // 8006B1E0
  AnmInit();            // 80066328 (the .anm table)
  DebrisLoad("stuff\\general.ptl", 0);  // DAT_804098E0
  DebrisLoad("stuff\\char.ptl", 5);     // DAT_804098E4
  DebrisBuildTable(g_global, 0);        // DAT_80408F74
  if (DebrisTrace()) {
    int found = 0;
    for (int i = 0; i < g_global.size; ++i) found += g_global.entries[i].id != -1;
    std::fprintf(stderr, "[debris] boot: %d records, global table %d of %d entries with an effect\n", g_loaded, found,
                 g_global.size);
  }
}

void DebrisLevelLoad(LevelWorld& w) {  // 8010BC60
  w.ptl_slot = -1;
  const std::string path = w.base + ".ptl";
  if (NuFileSize(path.c_str()) > 0)  // (8000A3D0: it opens)
    w.ptl_slot = DebrisLoad(path.c_str(), 1, w.scene ? &w.scene->portals : nullptr);  // (.., world +0x1C0)
  if (!w.effects) w.effects = std::make_unique<EffectTable>();
  DebrisBuildTable(*w.effects, w.ptl_slot);
  if (DebrisTrace()) {
    int found = 0, named = 0;
    for (int i = 0; i < w.effects->size; ++i) {
      found += w.effects->entries[i].id != -1;
      if (i < w.effects->named) named += w.effects->entries[i].id != -1;
    }
    std::fprintf(stderr, "[debris] %s: slot %d, table %d of %d entries (%d of the 0x42 named) with an effect\n",
                 path.c_str(), w.ptl_slot, found, w.effects->size, named);
  }
}

void DebrisLevelFree(LevelWorld& w) {  // 800CBF60's part
  if (w.ptl_slot != -1) DebrisFreeSlot(int(std::int8_t(w.ptl_slot)));  // (8006AE9C + 8006B03C on +0x5E3)
  w.ptl_slot = -1;
  // With DAT_80408FD8 0, slots 2..7 flagged in 803B6DD8 are freed too: that flag is set by code not ported (never
  // here).
}

const EffectTable* LevelEffects(const LevelWorld& w) { return w.effects.get(); }

int EffectFind(const EffectTable* t, const char* name) {  // 8009587C (no null check in the original)
  if (!t || !name) return -1;
  for (int i = t->named; i < t->size; ++i)
    if (NuStrICmp(name, t->entries[i].name) == 0) return i;  // nustring_80007DA4
  return -1;
}

namespace {
const char* effect_name(const EffectTable* t, int id) {
  return t && id >= 0 && id < t->size ? t->entries[id].name : "?";
}
int entry_effect(const EffectTable* t, int id) {
  if (!t || id < 0 || id >= t->size) return -1;
  return t->entries[id].id;
}
}  // namespace

int EffectId(const EffectTable* t, int id) { return entry_effect(t, id); }

int EffectAt(const EffectTable* t, int id, const float pos[3]) {  // 800958F8
  const int fx = entry_effect(t, id);
  if (fx == -1) return 0;
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] effect %d %s (%d) at (%.1f %.1f %.1f)\n", id, effect_name(t, id), fx, pos[0],
                 pos[1], pos[2]);
  int inst = -1;
  burst(inst, fx, pos, nullptr, nullptr, 1);  // 80063E14(&-1, effect, pos, 1) -> 8005F114(.., 0, 0, 1)
  return 1;
}

int EffectParticles(const EffectTable* t, int id, const float pos[3], int count, const float* vel) {  // 80095A44
  const int fx = entry_effect(t, id);
  if (fx == -1 || count <= 0) return 0;
  static const float zero[3] = {};
  if (!vel) vel = zero;
  // 80063F80(effect, pos, vel, count, 0, 0) -> 8005F254(0.02 (1/60 when 80027348), effect, pos, vel, count x 50 (x 60),
  // 0, 0, priority by +0x2E, 0).
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] effect %d %s (%d) x %d at (%.1f %.1f %.1f) vel (%.1f %.1f %.1f), priority %d\n", id,
                 effect_name(t, id), fx, count, pos[0], pos[1], pos[2], vel[0], vel[1], vel[2], priority_of(fx));
  if (!kRetrace60) spawn(0.02f, fx, pos, vel, count * 50, nullptr, nullptr, unsigned(priority_of(fx)), 0);
  else spawn(1.0f / 60.0f, fx, pos, vel, count * 60, nullptr, nullptr, unsigned(priority_of(fx)), 0);
  return 1;
}

int EffectTrail(const EffectTable* t, int id, const float pos[3], int count, int a, int b) {  // 800959D4
  const int fx = entry_effect(t, id);
  if (fx == -1 || count <= 0) return 0;
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] effect %d %s (%d) x %d (%d, %d) at (%.1f %.1f %.1f)\n", id, effect_name(t, id), fx,
                 count, a, b, pos[0], pos[1], pos[2]);
  trail(fx, pos, count, a, b, nullptr);  // 80063E40 -> 8005FF74(.., 0)
  return 1;
}

void DebrisStartEmitters(int slot) {  // 8006AD0C
  int started = 0, failed = 0;
  for (PtlEmitter& m : g_emitters) {
    if (m.slot != slot || m.state != 99999) continue;
    m.state = -1;
    m.effect = find_effect(m.name, slot, 0);  // 80064A04
    inst_start(m.pos[0], m.pos[1], m.pos[2], m.state, m.effect);  // 80060120
    if (m.state == -1) {
      m.state = 99999;
      ++failed;
      continue;
    }
    const int id = m.state;
    g_inst[std::size_t(id)].x279 = 0;
    inst_set_mat_a(id, m.x14, m.x16);                // 800644E4
    inst_set_mat_b(id, m.x18, m.x1a, m.x1c);         // 80064730
    set_times(m.x20, g_inst[std::size_t(id)]);       // 80064888 -> 8005EF6C
    inst_set_command(m.x3c, id, m.x34, m.x38);       // 800648B4
    inst_set_hits(m.x44, m.x48, id, m.x40, m.x42);   // 80064860
    g_inst[std::size_t(id)].x270 = m.x4c;            // 800648D8
    inst_set_portal_room(id, unsigned(m.slot) < 8u ? g_slot_portals[m.slot] : nullptr);  // 800648F4
    ++started;
  }
  if (unsigned(slot) < 8u) g_slot_started[slot] = 1;
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] slot %d: %d placed emitters started, %d not (%d instances in use)\n", slot, started,
                 failed, g_inst_used);
}

namespace {
// --- the level .anm: effects on animated scene objects (80065C14, 80064E6C) ---

// An .anm entry (DAT_8038E840 + i x 0x2D4, 64 of them). Fields by their offset.
struct AnmEntry {
  std::int32_t special = -1;    // +0x000: the level scene's special (its index; -1 free)
  std::int32_t neffects = 0;    // +0x004 (at most 8)
  std::int32_t nsounds = 0;     // +0x008 (at most 8)
  std::int32_t mode = 0;        // +0x00C: how the special's animation is driven (80064E6C)
  std::int32_t cmd = -1;        // +0x010: an index into DAT_8038E7A0 (the emitter commands), -1 none
  float dist = 0;               // +0x014: the trigger distance (modes 4..6)
  float x18 = 0;                // +0x018 (read, not used)
  char names[8][16] = {};       // +0x01C: the effects' names
  std::int32_t ids[8] = {};     // +0x09C: their effect ids (-1: found at the first update, 80064A28)
  std::int32_t rates[8] = {};   // +0x0BC: particles a second
  std::int32_t always[8] = {};  // +0x0DC: 0 = always, else only while the animation plays
  float offs[8][3] = {};        // +0x0FC: points in the special's frame
  std::int16_t rz[8] = {};      // +0x15C: the effect's frame turned about z
  std::int16_t ry[8] = {};      // +0x16C: then about y
  float last = 0;               // +0x17C: the animation time last frame (negative while +0x50 bit 0x08000000)
  char snames[8][16] = {};      // +0x180: the sounds' names
  std::int32_t sids[8] = {};    // +0x200 (-1)
  std::int32_t skind[8] = {};   // +0x220
  float stime[8] = {};          // +0x240
  float soffs[8][3] = {};       // +0x260
  std::int32_t platform = -1;   // +0x2C0: the special's terrain platform (8005A5F8)
  float drift[3] = {};          // +0x2C4 .. +0x2CC (8005A72C into the platform)
  std::int8_t file = 0;         // +0x2D0: the .anm slot
};
AnmEntry g_anm[0x40];                // DAT_8038E840
int g_anm_count = 0;                 // DAT_8040846C
int g_anm_active[8] = {};            // DAT_80399D40: 8006638C (each new mode)
NuGScn* g_anm_scene[8] = {};         // DAT_80399D60
int g_anm_loaded[8] = {};            // DAT_80399D8C
int g_anm_frames = 0;                // DAT_80408480 (80064E6C: + frames each call; the sounds' clock)
bool g_anm_init = false;             // (80066328 has run: boot, 800CA018)

// 800076E4(a, b, n): case-folded compare of at most n characters (0 = equal).
int str_nicmp(const char* a, const char* b, int n) {
  for (int i = 0; i < n; ++i) {
    const int x = std::tolower(static_cast<unsigned char>(a[i])), y = std::tolower(static_cast<unsigned char>(b[i]));
    if (x != y) return x < y ? -1 : 1;
    if (!x) return 0;
  }
  return 0;
}
// 80021738(&h, scene, i): the handle of special i (display scenes: instance record i).
NuSpecial special_at(NuGScn* s, int i) {
  NuSpecial h;
  if (!s || !s->disp || i < 0) return h;  // (scenes without a display scene: none on the disc)
  h.scene = s;
  h.inst = const_cast<std::uint8_t*>(Rel(s->disp + 0x70)) + std::size_t(i) * 0xD0;
  return h;
}
int special_count(const NuGScn* s) {  // 8002171C
  if (!s || !s->disp) return 0;
  const std::uint8_t* p = s->disp + 0x6C;
  return std::int32_t(std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3]);
}
float be_f(const std::uint8_t* p) {
  const std::uint32_t u = std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
// 80066294(name, scene): the index of the special whose name matches name's first 0x13 characters; -1.
int anm_special(const char* name, NuGScn* s) {
  if (!s) return -1;
  for (int i = 0; i < special_count(s); ++i) {
    const NuSpecial h = special_at(s, i);
    if (!NuSpecialExists(&h)) continue;
    const char* n = reinterpret_cast<const char*>(Rel(h.inst + 0xB4));  // 80013580
    if (n && str_nicmp(n, name, 0x13) == 0) return i;
  }
  return -1;
}
void anm_name(Reader& r, char* out, int n) {  // 8006F7E8(buf, n)
  r.take(out, std::size_t(n));
}

// 80065AE0 / 800659B8(i, k): effect / sound k removed from entry i (the later ones moved down).
void anm_remove_effect(AnmEntry& e, int k) {
  for (; k < e.neffects - 1; ++k) {
    e.ids[k] = e.ids[k + 1];
    e.rates[k] = e.rates[k + 1];
    e.always[k] = e.always[k + 1];
    for (int j = 0; j < 3; ++j) e.offs[k][j] = e.offs[k + 1][j];
    std::memcpy(e.names[k], e.names[k + 1], 16);  // (80155FB4: strcpy)
  }
  --e.neffects;
}
void anm_remove_sound(AnmEntry& e, int k) {
  for (; k < e.nsounds - 1; ++k) {
    e.sids[k] = e.sids[k + 1];
    e.stime[k] = e.stime[k + 1];
    for (int j = 0; j < 3; ++j) e.soffs[k][j] = e.soffs[k + 1][j];
    std::memcpy(e.snames[k], e.snames[k + 1], 16);
  }
  --e.nsounds;
}

// 8005A72C(a, b, c, platform) through the terrain module (TerrainPlatformDrift).

// 8000D364: the inverse of a matrix's 3x3 part, row 3 = (0, 0, 0, 1).
void inv3x3(float r[4][4], const float m[4][4]) {
  const float* a = &m[0][0];
  const float c0 = a[5] * a[10] - a[6] * a[9];
  const float c1 = a[4] * a[10] - a[6] * a[8];
  const float c2 = a[4] * a[9] - a[5] * a[8];
  const float inv = 1.0f / (a[2] * c2 + (a[0] * c0 - a[1] * c1));
  float o[16] = {};
  o[0] = c0 * inv;
  o[1] = -(a[1] * a[10] - a[2] * a[9]) * inv;
  o[2] = (a[1] * a[6] - a[2] * a[5]) * inv;
  o[4] = -c1 * inv;
  o[5] = (a[0] * a[10] - a[2] * a[8]) * inv;
  o[6] = -(a[0] * a[6] - a[2] * a[4]) * inv;
  o[8] = c2 * inv;
  o[9] = -(a[0] * a[9] - a[1] * a[8]) * inv;
  o[10] = (a[0] * a[5] - a[1] * a[4]) * inv;
  o[15] = 1.0f;
  std::memcpy(r, o, sizeof o);
}
void mul4(float out[4][4], const float a[4][4], const float b[4][4]) {  // 8000D134: a x b
  float t[4][4];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + a[r][3] * b[3][c];
  std::memcpy(out, t, sizeof t);
}

int g_anm_spawns = 0;  // (trace counts, not in the original)
int g_anm_trace_frame = 0;

// 80064E6C(dt) for one entry.
void anm_update_entry(int i, AnmEntry& e, float dt, float frame_rate) {
  NuGScn* const scene = g_anm_scene[int(e.file)];
  NuSpecial h;
  if (scene) h = special_at(scene, e.special);  // 80021738
  NuInstAnim* const anim = NuSpecialExists(&h) ? NuSpecialAnim(h) : nullptr;  // 800130F4 / 8001384C
  const bool none = anim == nullptr;
  if (anim) {
    // The distance (8006EB90: DAT_80408738, never written in this build: always 0, so dist = 0.0).
    const float dist = 0.0f;  // DAT_801957F8
    const bool cmd = e.cmd != -1 && unsigned(e.cmd) < sizeof g_emitter_cmd && g_emitter_cmd[e.cmd] != 0;
    std::uint32_t& f = anim->flags;
    switch (e.mode) {
      case 5:  // started once when near
        f &= 0xEFFFFFFFu;
        if (dist < e.dist && !(f & 0x80000000u)) anim->time = 1.0f, f = (f & 0x9FFFFFFFu) | 0x80000000u;
        break;
      case 2: {  // started once by the command
        const std::uint32_t o = f;
        f = o & 0xEFFFFFFFu;
        if (cmd && !(f & 0x80000000u)) anim->time = 1.0f, f = (o & 0x8FFFFFFFu) | 0x80000000u;
        break;
      }
      case 1:  // plays while the command is on
        f &= 0x7FFFFFFFu;
        if (cmd) f |= 0x80000000u;
        break;
      case 3: {  // loops while the command is on
        const std::uint32_t o = f;
        f = o | 0x10000000u;
        if (cmd) f = o | 0x90000000u;
        break;
      }
      case 4:  // plays while near
        f = dist < e.dist ? (f | 0x80000000u) : (f & 0x7FFFFFFFu);
        break;
      case 6:  // loops while near
        f |= 0x10000000u;
        if (dist < e.dist) f |= 0x80000000u;
        break;
      case 10:  // held at the start
        anim->time = 1.0f, f &= 0x7FFFFFFFu;
        break;
      case 11: f |= 0x80000000u; break;
      case 12: f |= 0x90000000u; break;
      default: break;  // 0, 7, 8, 9
    }
    // (80065250: i == DAT_8040AEBC with DAT_8040AEC0 / AEC4 set restarts it: AEC0 is only ever written 0 and AEC4
    // never, so not ported.)
  }
  // 800131B8: drawn by the scene (instance +0xB8 bit 2).
  const bool drawn = h.scene && h.inst && (be32(h.inst + 0xB8) & 2);
  if (drawn) {
    for (int k = 0; k < e.neffects; ++k) {
      const int id = e.ids[k];
      if (id == -1 || !DebrisRecord(id)) {
        if (e.names[k][0]) {
          e.ids[k] = find_effect(e.names[k], 0, 0);  // 80064A28 -> 800631DC(name, 0, 0)
          if (e.ids[k] == -1) {
            if (DebrisTrace())
              std::fprintf(stderr, "[debris] anm %d: effect \"%.16s\" not found, removed\n", i, e.names[k]);
            anm_remove_effect(e, k);  // 80065AE0
            --k;
          } else if (DebrisTrace()) {
            std::fprintf(stderr, "[debris] anm %d: effect \"%.16s\" = %d, rate %d, %s\n", i, e.names[k], e.ids[k],
                         e.rates[k], e.always[k] ? "while animating" : "always");
          }
        }
        continue;
      }
      bool on = e.always[k] == 0;
      if (!on && !none && (anim->flags & 0x80000000u)) {
        const std::uint8_t* a =
            std::size_t(anim->anim) < scene->anims.size() ? scene->anims[std::size_t(anim->anim)] : nullptr;
        on = a && anim->time < be_f(a);  // the animation's end time
      }
      if (!on) continue;
      // m = Inv3x3(the instance's +0x00 matrix, 800133E4) x (the animated matrix, else 800133FC's).
      float base[4][4], m[4][4], x[4][4];
      for (int q = 0; q < 16; ++q) base[q / 4][q % 4] = be_f(h.inst + q * 4);
      inv3x3(m, base);
      if (none) NuSpecialMatrix(h, x);
      else std::memcpy(x, anim->mtx, sizeof x);
      mul4(m, m, x);
      float pos[3];
      xform(pos, e.offs[k], m);  // 8000ED80
      float r[4][4];
      identity(r);  // DAT_801B0F08
      mtx_rot_z(r, e.rz[k]);  // 8000E540
      NuMtxRotateY(r, e.ry[k]);  // 8000E3C0
      mul4(m, r, m);
      // 8006436C(dt / 60 (50), id, pos, rate, m, identity) -> 8005F254(.., zero velocity, .., priority by class, 0).
      static const float zero[3] = {};
      float ident[4][4];
      identity(ident);
      spawn(dt / frame_rate, id, pos, zero, e.rates[k], m, ident, unsigned(priority_of(id)), 0);
      ++g_anm_spawns;
    }
    // The sounds: 8006648C(name) returns -1 in this build, so every named sound goes at the first update (800659B8)
    // and the rest of the sound part (80066494, empty) never runs.
    for (int k = 0; k < e.nsounds; ++k) {
      if (e.sids[k] != -1 || !e.snames[k][0]) continue;
      anm_remove_sound(e, k);
      --k;
    }
  }
  if (anim) e.last = (anim->flags & 0x08000000u) ? -anim->time : anim->time;
}

}  // namespace

void AnmInit() {  // 80066328 (800CA018, boot)
  for (int i = 0x3F; 0 <= i; --i) g_anm[i].special = -1;
  g_anm_count = 0;  // DAT_8040846C (and DAT_8040AECC)
  for (int i = 0; i < 8; ++i) g_anm_loaded[i] = 0, g_anm_active[i] = 0;
  g_anm_init = true;
}

int AnmLoad(const char* path, NuGScn* scene) {  // 80065C14
  if (!g_anm_init) AnmInit();
  int slot = -1;
  for (int i = 0; i < 8; ++i)
    if (!g_anm_loaded[i]) { slot = i; break; }
  if (slot == -1) return -1;
  const int size = NuFileSize(path);
  if (size <= 0) return -1;
  Reader r;
  r.b.resize(std::size_t(size));
  if (NuFileLoadBuffer(path, r.b.data(), size) != size) return -1;
  const int v = r.i32();
  if (6 < v) return -1;
  int n = r.i32();
  if (0x40 < g_anm_count + n) n = 0x40 - g_anm_count;
  int at = 0, placed = 0;
  for (int c = 0; c < n; ++c) {
    // The next free entry; an entry whose special isn't found stays free, so the next one overwrites it (the count
    // still goes up).
    while (at < 0x40 && g_anm[at].special != -1) ++at;
    if (0x40 <= at) continue;
    AnmEntry& e = g_anm[at];
    char name[0x14];
    anm_name(r, name, 0x14);
    e.special = anm_special(name, scene);  // 80066294
    e.neffects = r.i32();
    e.nsounds = v < 2 ? 0 : r.i32();
    e.mode = r.i32();
    e.cmd = r.i32();
    e.dist = r.f32();
    e.x18 = r.f32();
    // (8 - count when over 8: negative, so the extra effects are never skipped and the reads go out of step.)
    int skip = 0;
    if (8 < e.neffects) skip = 8 - e.neffects, e.neffects = 8;
    for (int k = 0; k < e.neffects; ++k) {
      anm_name(r, e.names[k], 16);
      e.ids[k] = -1;
      if (v < 5) {
        const int q = r.i32();
        e.rates[k] = q > 0 ? q * 60 : q < 0 ? 60 / -q : 0;
      } else if (v == 5) {
        e.rates[k] = int(r.f32());
      } else {
        e.rates[k] = r.i32();
      }
      e.always[k] = r.i32();
      for (float& f : e.offs[k]) f = r.f32();
      if (v < 3) e.rz[k] = e.ry[k] = 0;
      else e.rz[k] = r.i16(), e.ry[k] = r.i16();
    }
    for (; 0 < skip; --skip) {  // (never runs)
      char t[16];
      anm_name(r, t, 16), r.i32(), r.i32(), anm_name(r, t, 12);
      if (2 < v) r.i16(), r.i16();
    }
    e.last = 0.99f;  // DAT_8019582C
    if (2 <= v) {
      int sskip = 0;
      if (8 < e.nsounds) sskip = 8 - e.nsounds, e.nsounds = 8;
      for (int k = 0; k < e.nsounds; ++k) {
        anm_name(r, e.snames[k], 16);
        e.sids[k] = -1;
        e.skind[k] = r.i32();  // (stored as a float of the int; compared as an int: dead, see the update)
        e.stime[k] = r.f32();
        for (float& f : e.soffs[k]) f = r.f32();
      }
      for (; 0 < sskip; --sskip) {  // (never runs)
        char t[16];
        anm_name(r, t, 16), r.i32(), r.f32(), anm_name(r, t, 12);
      }
    }
    // 8006624C: the special's platform id (800135B0) -> 8005A5F8: its terrain platform.
    int pid = -1;
    if (scene) {
      const NuSpecial h = special_at(scene, e.special);
      if (NuSpecialExists(&h)) pid = NuSpecialPlatform(h);
    }
    e.platform = TerrainPlatformOfId(pid);
    if (v < 4) e.drift[0] = e.drift[1] = e.drift[2] = 0.0f;  // DAT_80195830
    else for (float& f : e.drift) f = r.f32();
    if (e.platform != -1) TerrainPlatformDrift(e.platform, e.drift[0], e.drift[1], e.drift[2]);  // 8005A72C
    ++g_anm_count;
    e.file = std::int8_t(slot);
    if (e.special != -1) ++placed;
    if (DebrisTrace())
      std::fprintf(stderr,
                   "[debris] anm %d: \"%.20s\" special %d, mode %d, cmd %d, dist %.1f, %d effects, %d sounds, "
                   "platform %d\n",
                   at, name, e.special, e.mode, e.cmd, e.dist, e.neffects, e.nsounds, e.platform);
  }
  g_anm_scene[slot] = scene;
  g_anm_loaded[slot] = 1;
  // (DAT_8040AEC0 = 0, DAT_8040AECC = n, DAT_8040AEBC / AEC8 = -1, DAT_804084A0 = slot, then 80065820(1.0): the
  // nearest entry for a consumer that needs DAT_8040AEC0 / AEC4 set, which nothing does: not ported.)
  if (DebrisTrace())
    std::fprintf(stderr, "[debris] %s: version %d, %d entries, %d on a special (slot %d, %d in use)%s\n", path, v, n,
                 placed, slot, g_anm_count, r.over ? ", read past the end" : "");
  return slot;
}

void AnmActivate(int slot) {  // 8006638C
  if (unsigned(slot) >= 8u || !g_anm_loaded[slot] || !g_anm_scene[slot] || g_anm_active[slot]) return;
  g_anm_active[slot] = 1;
}

void AnmFree(int slot) {  // 800663D8 + 800663F0 (800CBF60)
  if (unsigned(slot) >= 8u) return;
  g_anm_active[slot] = 0;  // 800663D8
  for (AnmEntry& e : g_anm)  // 800663F0
    if (e.file == slot) {
      // (Every entry with this file byte counts down, free ones too: never-used entries hold 0 (.bss) and freed ones
      // keep their byte, so freeing file 0 takes the count well below 0. It only clamps the next load's count.)
      e.special = -1;
      --g_anm_count;
    }
  g_anm_scene[slot] = nullptr;
  g_anm_loaded[slot] = 0;
}

void AnmUpdate(float dt) {  // 80064E6C
  if (!g_anm_init) return;
  const float rate = kRetrace60 ? 60.0f : 50.0f;  // DAT_801957F0 / EC
  for (int i = 0; i < 0x40; ++i) {
    AnmEntry& e = g_anm[i];
    if (e.special == -1 || !g_anm_active[int(e.file)]) continue;
    anm_update_entry(i, e, dt, rate);
  }
  g_anm_frames += int(dt);  // DAT_80408480
  if (DebrisTrace() && ++g_anm_trace_frame % 300 == 0)
    std::fprintf(stderr, "[debris] anm: frame %d, %d spawn calls so far\n", g_anm_trace_frame, g_anm_spawns);
}

void DebrisNewMode(const LevelWorld& w) {  // 8010B5F0
  if (w.ptl_slot != -1) DebrisStartEmitters(int(std::int8_t(w.ptl_slot)));  // (+0x5E3: the slot's low byte)
  if (w.par_file != -1) ParStart(w.par_file);  // 80075C78(+0x5E4)
  DebrisSetCurrentArea(1);  // 8006497C(1)
  if (w.anm_slot >= 0) AnmActivate(w.anm_slot);  // 8006638C(+0x5E8)
}

void DebrisSetFrameTime(float dt) { g_dt = dt; }  // 800649FC

void DebrisUpdate(bool paused) {  // 80062FF8 (DAT_804083B8 is 1, never cleared)
  g_clock_always += g_dt;
  if (900.0f < g_clock_always) rebase(1);  // DAT_801956B8
  timers(1);  // 80061454(1)
  if (paused) return;
  g_clock += g_dt;
  if (900.0f < g_clock) rebase(0);
  ++g_frame_count;
  emitter_commands();  // 800621C8
  for (Instance* in = g_wheel[g_wheel_cur]; in;) {
    Instance* nx = in->next;
    if (in->count_seen != in->count) inst_sync_blocks(*in);  // 8005DA6C
    in = nx;
  }
  wheel_instances();  // 800622F0
  for (Instance* in = g_wheel[g_wheel_cur]; in; in = in->next)
    if (in->delay == 0) in->delay = 1;
  wheel_advance();  // 80062B38
  timers(0);  // 80061454(0)
  if (5 < ++g_recycle_frames) {  // one record's shape table back to the pool every 6 frames
    g_recycle_frames = 0;
    PtlRecord* r = g_list[g_recycle_rec];
    if (r) shape_give_back(*r);  // DAT_804083EC[--DAT_8040AEAC] = it
    if (kRecords <= ++g_recycle_rec) g_recycle_rec = 0;
  }
  if (DebrisTrace() && g_frame_count % 300 == 0)
    std::fprintf(stderr, "[debris] frame %d: clock %.2f, instances %d, blocks %d + %d, timers %d, particles made %ld\n",
                 g_frame_count, g_clock, g_inst_used, g_blocks_used, g_blocks7_used, g_timers_used, g_spawned);
}

int EffectCount(float rate, float dt) {  // 80095750: rate x 65536 x dt x 60, in 1/65536ths
  int n = 0;
  std::uint32_t u = std::uint32_t(float(double(rate) * 65536.0) * float(double(dt) * 60.0));
  while (0xFFFF < int(u)) ++n, u -= 0x10000;
  if ((AIRandomStep() >> 16) < u) ++n;
  return n;
}

int EffectCountPerFrame(float rate, float dt) {  // 800957E0: (rate / 60) x 65536 x dt x 60
  int n = 0;
  // fctiwz: a signed, saturating conversion; the random compare is unsigned, so a negative rate gives 1.
  const double v = double(float(double(rate) / 60.0) * 65536.0f * float(double(dt) * 60.0));
  const std::int32_t iv = v >= 2147483647.0 ? 2147483647 : v <= -2147483648.0 ? INT32_MIN : std::int32_t(v);
  std::uint32_t u = std::uint32_t(iv);
  while (0xFFFF < int(u)) ++n, u -= 0x10000;
  if ((AIRandomStep() >> 16) < u) ++n;
  return n;
}

// --- part.c's calls into the particles (part 69) ---

int DebrisFindEffect(const char* name) { return find_effect(name, 0, 0); }  // 80064A28 -> 800631DC(name, 0, 0)
float DebrisEyeDistance(const float p[3]) { return eye_distance(p); }      // 80064A58
std::uint8_t* DebrisEmitterCommands() { return g_emitter_cmd; }            // DAT_8038E7A0
void DebrisInstStart(const float pos[3], int& id, int effect) { inst_start(pos[0], pos[1], pos[2], id, effect); }
void DebrisInstStop(int& id) { inst_stop(id); }  // 8005EB80

// ---- Hazards: particles that hurt (80063A58 / 80063834 / 800634E8 / 80064B40 / 80064A94) ----
namespace {
struct HazardEntry { int inst; std::uint32_t flags; };
std::vector<HazardEntry> g_haz_trail;  // DAT_8040AE9C (count DAT_8040AEA8)
std::vector<HazardEntry> g_haz_ring;   // DAT_8040AEA0 (count DAT_8040AEA4)

const PtlRecord* hazard_record(const Instance& in, std::uint8_t mask) {
  if (std::uint16_t(in.effect + 1) <= 1) return nullptr;
  const PtlRecord* r = g_list[in.effect];
  if (!r || !(r->x2ee & mask)) return nullptr;
  return r;
}

// 80063834(r, yscale, i, p, mask): the instance's trail points (+0x168, record +0x2EC of them) moved by their
// velocity and the record's gravity (+0xA0) over their age; the radius from the record's curve +0x2AC by
// age / life (+0xA4). 1 when p is inside one sphere grown by r (y scaled when yscale is not 1).
bool hit_trail(double rad, double yscale, int i, const float* p, std::uint8_t mask) {
  const Instance& in = g_inst[i];
  const PtlRecord* r = hazard_record(in, mask);
  if (!r || std::int8_t(r->x2ec) <= 0) return false;
  for (int k = 0; k < std::int8_t(r->x2ec); k++) {
    const TrailPoint& t = in.trail[k];
    double size = 0.0;  // DAT_801956E0
    const double age = static_cast<double>(g_clock - t.time);
    float c[3] = {};
    if (0.0 <= age && age <= static_cast<double>(r->x70[13])) {
      c[0] = static_cast<float>(static_cast<double>(t.vel[0]) * age) + t.pos[0];
      c[1] = r->x70[12] * static_cast<float>(age * age) + static_cast<float>(static_cast<double>(t.vel[1]) * age) + t.pos[1];
      c[2] = static_cast<float>(static_cast<double>(t.vel[2]) * age) + t.pos[2];
      const float f = static_cast<float>(age / static_cast<double>(r->x70[13]));
      for (int j = 0; j < 7; j++) {
        const float t0 = r->x2ac[j][0];
        if (t0 <= f) {
          const float t1 = r->x2ac[j + 1][0];
          if (f <= t1) {
            size = static_cast<double>(((f - t0) / (t1 - t0)) * (r->x2ac[j + 1][1] - r->x2ac[j][1]) + r->x2ac[j][1]);
            break;
          }
        }
      }
    }
    if (0.0 < size) {
      const float rr = static_cast<float>(size + rad);
      float dy = p[1] - c[1];
      if (yscale != 1.0) dy = dy * (rr / static_cast<float>(rad * yscale + size));
      if ((p[2] - c[2]) * (p[2] - c[2]) + (p[0] - c[0]) * (p[0] - c[0]) + dy * dy < rr * rr) return true;
    }
  }
  return false;
}

float curve7(const float (*k)[2], float f) {  // the first segment of 8 keys holding f; 0 for none
  for (int j = 0; j < 7; j++)
    if (k[j][0] <= f && f <= k[j + 1][0]) return ((f - k[j][0]) / (k[j + 1][0] - k[j][0])) * (k[j + 1][1] - k[j][1]) + k[j][1];
  return 0.0f;
}

// 800634E8(r, yscale, i, p, mask): a ring about the instance's origin (+0x110) over the record's time +0x304
// (from +0x15C until the clock passes +0x160, then from +0x160): radius curve +0x308 x +0x2FC, its thickness
// across (+0x348) and up (+0x388) x +0x300. p's nearest ring point on the origin's level; 1 when p is inside.
bool hit_ring(double rad, double yscale, int i, const float* p, std::uint8_t mask) {
  const Instance& in = g_inst[i];
  const PtlRecord* r = hazard_record(in, mask);
  if (!r || r->x304 == 0.0f) return false;
  float from = in.x160;
  if (g_clock <= from) from = in.x15c;
  float f = g_clock - from;
  if (!(0.0f < f && f < r->x304)) return false;
  f = f / r->x304;
  const float rad_k = curve7(r->x308, f), across_k = curve7(r->x348, f), up_k = curve7(r->x388, f);
  float v[3] = {p[0] - in.origin[0], 0.0f, p[2] - in.origin[2]};  // DAT_8038E794
  {  // 8000CB74 (zero stays zero: threshold 8018EF44 = 0, 8018EF48 = 1), then 8000CA1C (x the ring's radius)
    const double l2 = static_cast<double>(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    const double l = l2 <= 0.0 ? 0.0 : static_cast<float>(std::sqrt(l2));
    const double n = 0.0 < l ? static_cast<float>(1.0 / l) : 0.0;
    const double k = static_cast<double>(rad_k * r->x2fc);
    for (float& x : v) x = static_cast<float>(static_cast<double>(static_cast<float>(static_cast<double>(x) * n)) * k);
  }
  v[0] += in.origin[0], v[1] += in.origin[1], v[2] += in.origin[2];
  const double up = static_cast<double>(up_k * r->x300), across = static_cast<double>(across_k * r->x300);
  float dy = p[1] - v[1];
  float rr = static_cast<float>(across + rad);
  if (yscale != 1.0 || across != up) dy = dy * (rr / static_cast<float>(rad * yscale + up));
  return (p[2] - v[2]) * (p[2] - v[2]) + (p[0] - v[0]) * (p[0] - v[0]) + dy * dy < rr * rr;
}
}  // namespace

// 80063A58(r, centre): the hazard lists rebuilt from the running instances (instances whose record is gone are
// stopped, 8005EB80): those with a trail sphere / ring (mask 3, yscale 1.0) within r of the centre, with their
// record's +0x2EE.
int DebrisHazardsGather(float rad, const float centre[3]) {
  g_haz_trail.clear(), g_haz_ring.clear();
  static const bool list = std::getenv("LSW_TRACE_HAZARDS") != nullptr;  // (not in the original)
  static const PtlRecord* listed[kRecords] = {};
  if (list)
    for (int e = 0; e < kRecords; e++)
      if (g_list[e] && (g_list[e]->x2ee & 3) && (g_list[e]->x2ec || g_list[e]->x304 != 0.0f) && listed[e] != g_list[e]) {
        listed[e] = g_list[e];
        std::fprintf(stderr, "[hazards] record %d %.16s: +0x2EE %02X, trail points %d, ring time %g\n", e,
                     g_list[e]->name, g_list[e]->x2ee, std::int8_t(g_list[e]->x2ec), g_list[e]->x304);
      }
  for (int i = 0; i < kInstances; i++) {
    const std::int16_t e = g_inst[i].effect;
    if (std::uint16_t(e + 1) <= 1) continue;
    if (!g_list[e]) {
      int id = i;
      inst_stop(id);  // 8005EB80
      continue;
    }
    if (hit_trail(rad, 1.0, i, centre, 3)) g_haz_trail.push_back({i, g_list[g_inst[i].effect]->x2ee});
    if (hit_ring(rad, 1.0, i, centre, 3)) g_haz_ring.push_back({i, g_list[g_inst[i].effect]->x2ee});
  }
  return int(g_haz_trail.size() + g_haz_ring.size());
}
// 80064B40 / 80064A94(r, yscale, p): the first listed instance (flags & 3) whose trail / ring holds p; -1.
int DebrisHazardTrailAt(float rad, float yscale, const float p[3]) {
  for (const HazardEntry& h : g_haz_trail)
    if ((h.flags & 3) && hit_trail(rad, yscale, h.inst, p, 3)) return h.inst;
  return -1;
}
int DebrisHazardRingAt(float rad, float yscale, const float p[3]) {
  for (const HazardEntry& h : g_haz_ring)
    if ((h.flags & 3) && hit_ring(rad, yscale, h.inst, p, 3)) return h.inst;
  return -1;
}
void DebrisBurstAt(int& id, int effect, const float pos[3], int param) {  // 80063E14 -> 8005F114(.., 0, 0, param)
  burst(id, effect, pos, nullptr, nullptr, param);
}

void DebrisInstSetMatrix(int id, const float m[4][4]) {  // 800645CC: matrix A = m, translation 0, bounds remade
  if (id == -1) return;
  Instance& in = g_inst[std::size_t(id)];
  copy_mtx(in.a, m);
  in.x280 = 0.0f;  // DAT_80195730
  in.a[3][0] = in.a[3][1] = in.a[3][2] = 0.0f;
}

void DebrisInstSetMatrixAt(int id, const float m[4][4]) {  // 80064670: as 800645CC, and the origin = m's row 3
  if (id == -1) return;
  DebrisInstSetMatrix(id, m);
  Instance& in = g_inst[std::size_t(id)];
  in.origin[0] = m[3][0], in.origin[1] = m[3][1], in.origin[2] = m[3][2];  // +0x110..+0x118
}

void DebrisInstSetMatB(int id, int z, int y, int x) {  // 80064730
  if (id != -1) inst_set_mat_b(id, z, y, x);
}
float DebrisFrameTime() { return g_dt; }  // DAT_804083C8

void DebrisInstSetOrigin(float x, float y, float z, int id) {  // 80064830
  if (id == -1) return;
  Instance& in = g_inst[std::size_t(id)];
  in.x280 = 0.0f;  // DAT_80195740
  in.origin[0] = x, in.origin[1] = y, in.origin[2] = z;
}

void DebrisInstClear274(const int& id) {  // 80063D78: +0x274 = 0
  if (id == -1) return;
  g_inst[std::size_t(id)].x274 = 0;
}

// 800641F8(dt, effect, pos, rate, z, y, matA): 8005F254 with matB = identity x RotZ(z) x RotY(y), velocity 0
// (DAT_80195720), the priority by the record's class, byte 0.
void DebrisTrailSpawn(float dt, int effect, const float pos[3], int rate, int rz, int ry, const float (*mata)[4]) {
  float m[4][4];
  identity(m);  // DAT_801B0F08
  mtx_rot_z(m, rz);
  NuMtxRotateY(m, std::uint32_t(ry));
  static const float zero[3] = {};
  if (effect < 0) return;
  if (effect >= kRecords || !g_list[effect]) return;
  spawn(dt, effect, pos, zero, rate, m, mata, unsigned(priority_by_class(*g_list[effect])), 0);
}

// 800608E0(t, id): run an instance's generator over the last t seconds (0: the record's life +0xA4) so it starts
// full: the blocks sized as 800622F0 would (+0x10C / +0x10E from +0x12, 8005DA6C), burst mode, then one particle
// every 1 / +0x14 seconds up to the clock + the frame time (at most 999), with the trail points (+0x2EC).
void DebrisInstPrewarm(float t, int id) {
  if (!(0.0f <= t) || id == -1) return;  // DAT_8019565C
  Instance& in = g_inst[std::size_t(id)];
  PtlRecord* rp = record_of(in);
  if (!rp) return;  // (port guard: a free instance reads record 0 in the original)
  PtlRecord& r = *rp;
  if (t == 0.0f) t = r.x70[13];
  const float clock = r.x2ed == 4 ? g_clock_always : g_clock;
  const float start = float(double(clock) - double(t));
  const double end = double(float(double(clock) + double(g_dt)));
  if (in.nblocks_seen == 0) {
    const int n = r.x12;
    in.count_seen = r.x12;
    if (r.x2e == 7) {
      in.nblocks_seen = std::int16_t((n + 11) / 12);
    } else {
      int v = n + 0x1F;
      if (v < 0) v = n + 0x3E;
      in.nblocks_seen = std::int16_t(v >> 5);
    }
    if (0x20 < in.nblocks_seen) {
      in.nblocks_seen = 0x20;
      in.count_seen = r.x2e == 7 ? 0x180 : 0x400;
    }
    if (in.nblocks_seen == in.nblocks) in.count = in.count_seen;
    else inst_sync_blocks(in);  // 8005DA6C
  }
  in.mode = 1;
  if (in.nblocks <= 0 || !in.gen) return;
  in.last = start;
  const float step = 1.0f / float(r.x14);  // DAT_80195668
  double tt = double(start + step);
  int k = 1;
  while (tt < end) {
    const Particle* p = in.gen(float(tt), in, r);
    const int n = int(std::int8_t(r.x2ec));
    if (n != 0 && p && double(in.trail_next) <= tt) {
      if (in.trail_n < 1) {
        TrailPoint& q = in.trail[in.trail_i & 7];
        q.time = float(tt);
        for (int c = 0; c < 3; ++c) q.pos[c] = p->pos[c] + in.origin[c], q.vel[c] = p->vel[c];
        if (n <= ++in.trail_i) in.trail_i = 0;
        in.trail_next = float(tt + double(r.x70[13] / float(n)));
      } else {
        --in.trail_n;
      }
    }
    tt = double(in.last + step);
    if (!(tt < end) || 1000 <= ++k) break;
  }
}

void DebrisSetCurrentArea(int area) {  // 8006497C
  static const bool trace = std::getenv("LSW_TRACE_DEBRIS_AREA") != nullptr;  // (not in the original)
  if (trace && area != g_area) std::fprintf(stderr, "[debris] current area %d -> %d\n", g_area, area);
  g_area = area;
}

}  // namespace lsw
