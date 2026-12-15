// lego part.c's emitter half (see emitters.hpp).
#include "game/emitters.hpp"
#include "game/sfx.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "game/debris.hpp"
#include "game/level.hpp"
#include "game/parts.hpp"
#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/nustring.hpp"

namespace lsw {
namespace {

constexpr int kTemplates = 0x40, kEmitters = 0x20, kFiles = 8;
constexpr int kNullInstance = 9999;

EmitterTemplate g_tmpl[kTemplates];  // DAT_803D5680
int g_tmpl_count = 0;                // DAT_804088A8
Emitter g_em[kEmitters];             // DAT_803D8280
int g_em_count = 0;                  // DAT_804088AC
float g_clock = 0.0f;                // DAT_804088A4
std::uint32_t g_seed = 0x005C0999u;  // DAT_804088A0 (.sdata)
int g_file_used[kFiles] = {};        // DAT_803D9000
int g_file_on[kFiles] = {};          // DAT_803D9020
NuGScn* g_file_scene[kFiles] = {};   // DAT_803D9040
int g_cur_file = 0;                  // DAT_804088B0
int g_general = -1;                  // (800CA018's result, kept at r13-0x6158)
long g_parts_thrown = 0;             // (not in the original: the trace's count)

bool no_emitters() {
  static const bool t = std::getenv("LSW_NO_EMITTERS") != nullptr;  // (not in the original)
  return t;
}

// 80007E2C(a, b, 0x10): 0 when equal over 16 characters (b null: 1).
bool same16(const char* a, const char* b) { return b && std::strncmp(a, b, 16) == 0; }

float rand01() {  // 8000C07C(&DAT_804088A0)
  g_seed = g_seed * 0x19660Du + 0x3C6EF35Fu;
  const std::uint32_t bits = (g_seed & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}
float rand_pm(float range) {  // (2 r - 1) x range, as 80072D10 computes it
  const float r = rand01();
  return float(double(r) + double(r)) * range - range;
}

// 8000C934 / 8000C8BC / 8000C844: a vector turned about z / y / x.
void vrot_z(float* v, int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float x = v[0], y = v[1];
  v[0] = float(double(x) * c - double(float(double(y) * s)));
  v[1] = float(double(x) * s + double(float(double(y) * c)));
}
void vrot_y(float* v, int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float x = v[0], z = v[2];
  v[0] = float(double(x) * c + double(float(double(z) * s)));
  v[2] = float(double(z) * c - double(float(double(x) * s)));
}
void vrot_x(float* v, int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float y = v[1], z = v[2];
  v[1] = float(double(y) * c - double(float(double(z) * s)));
  v[2] = float(double(z) * c + double(float(double(y) * s)));
}

// 80021738(&h, scene, i): the handle of the display scene's instance i.
NuSpecial special_of(NuGScn* s, int i) {
  NuSpecial h;
  if (!s || !s->disp || i < 0) return h;
  h.scene = s;
  h.inst = const_cast<std::uint8_t*>(Rel(s->disp + 0x70)) + std::size_t(i) * 0xD0;
  return h;
}

// The .par readers (8006F28C f32, 8006F37C i32, 8006F46C u32, 8006F55C i16, 8006F71C i8, 8006F7E8 16 bytes):
// the files are little-endian.
struct Reader {
  const std::vector<std::uint8_t>& b;
  std::size_t p = 0;
  bool over = false;
  void take(void* d, std::size_t n) {
    if (b.size() < p + n) {
      std::memset(d, 0, n);
      over = true;
      p = b.size();
      return;
    }
    std::memcpy(d, b.data() + p, n);
    p += n;
  }
  std::int32_t i32() {
    std::uint8_t q[4];
    take(q, 4);
    return std::int32_t(std::uint32_t(q[0]) | std::uint32_t(q[1]) << 8 | std::uint32_t(q[2]) << 16 |
                        std::uint32_t(q[3]) << 24);
  }
  float f32() {
    const std::uint32_t u = std::uint32_t(i32());
    float f;
    std::memcpy(&f, &u, 4);
    return f;
  }
  std::int16_t i16() {
    std::uint8_t q[2];
    take(q, 2);
    return std::int16_t(q[0] | q[1] << 8);
  }
  std::int8_t i8() {
    std::uint8_t q = 0;
    take(&q, 1);
    return std::int8_t(q);
  }
  void name(char out[17]) {
    take(out, 16);
    out[16] = 0;
  }
};

// 80074F48's instance lookup: "NULL instance" = 9999, else the index of the display-scene instance (scene +0x1A0:
// +0x6C count, +0x70 records of 0xD0, name +0xB4) in the file's scene (source 0) or the things scene (source 1,
// DAT_8040848C = DAT_80408F60, set at boot by 8006647C); -1.
std::int16_t find_instance(const char* name, int src, NuGScn* file_scene) {
  if (src != 0 && src != 1) return -1;
  NuGScn* s = src == 0 ? file_scene : ThingsScene();
  if (!name[0]) return -1;
  if (same16(name, "NULL instance")) return kNullInstance;  // 801BB51C
  if (!s || !s->disp) return -1;  // (no scene; a scene without a display scene: none on the disc)
  const int n = std::int32_t(be32(s->disp + 0x6C));
  const std::uint8_t* inst = Rel(s->disp + 0x70);
  for (int i = 0; i < n; ++i)
    if (same16(name, reinterpret_cast<const char*>(Rel(inst + std::size_t(i) * 0xD0 + 0xB4)))) return std::int16_t(i);
  return -1;
}

int sfx_by_name(const char* name) {  // 8006DDC4(name, 0x10)
  return SfxFindN(name, 0x10);
}

// 80074F48(t, version, scene): one template.
void read_template(Reader& r, EmitterTemplate& t, int v, NuGScn* scene) {
  char nm[17];
  const bool old = v < 6;
  r.name(nm);
  std::memcpy(t.name, nm, 16);
  if (old) {
    t.src[0] = v < 2 ? 0 : r.i8();
    for (int k = 1; k < 8; ++k) t.src[k] = -1;
    r.name(nm);
    t.inst[0] = find_instance(nm, t.src[0], scene);  // (+0x12.. keep what the slot had)
  } else {
    for (int k = 0; k < 8; ++k) t.src[k] = r.i8();
    for (int k = 0; k < 8; ++k) {
      r.name(nm);
      t.inst[k] = find_instance(nm, t.src[k], scene);
    }
  }
  t.count = 0;
  for (int k = 0; k < 8; ++k)
    if (t.inst[k] != -1 && t.inst[k] != kNullInstance) ++t.count;
  t.pick = old ? 0 : r.i8();
  t.life = r.f32();
  t.vy = r.f32();
  t.gravity = r.f32();
  t.rate = r.f32();
  t.bounce = v < 8 ? 0.75f : r.f32();  // DAT_8019A958
  for (float& f : t.pos_rand) f = r.f32();
  for (float& f : t.vel_rand) f = r.f32();
  t.on_base = r.f32();
  t.on_rand = r.f32();
  t.off_base = r.f32();
  t.off_rand = r.f32();
  for (std::int16_t& a : t.ang) a = r.i16();
  for (std::int16_t& a : t.ang_rand) a = r.i16();
  t.flags = std::uint32_t(r.i32());
  if (t.inst[0] == kNullInstance) t.flags |= 0x10;
  const float k60 = 60.0f;  // DAT_8019A95C
  if (8 < v) {
    r.name(nm), t.trail_a = DebrisFindEffect(nm);  // 80064A28
    r.name(nm), t.trail_b = DebrisFindEffect(nm);
    r.name(nm), t.fx = DebrisFindEffect(nm);
    t.rate_a = r.f32();
    t.rate_b = r.f32();
  } else if (v < 5) {
    t.fx = t.trail_a = t.trail_b = -1;
    if (v < 3) {
      t.rate_a = t.rate_b = k60;
    } else {
      const int k = r.i8();
      r.name(nm);
      if (k == 0) t.trail_a = DebrisFindEffect(nm);
      else if (k == 1) t.fx = DebrisFindEffect(nm);
      t.rate_a = r.f32();
      t.rate_b = k60;
    }
  } else {
    r.name(nm), t.trail_a = DebrisFindEffect(nm);
    t.trail_b = -1;
    r.name(nm), t.fx = DebrisFindEffect(nm);
    t.rate_a = r.f32();
    t.rate_b = k60;
  }
  if (v < 4) {
    t.end_fx = t.hit_fx = -1;
  } else {
    r.name(nm), t.end_fx = DebrisFindEffect(nm);  // +0x94 first
    r.name(nm), t.hit_fx = DebrisFindEffect(nm);  // then +0x8C
  }
  if (v < 12) {
    t.sub = -1;
  } else {
    r.name(nm);
    t.sub = EmitterTemplateFind(nm);  // 80074B88 (templates read before this one)
  }
  if (v < 7) {
    for (int k = 0; k < 4; ++k) t.sfx[k] = -1, t.sfx_kind[k] = 0;
  } else {
    for (int k = 0; k < 4; ++k) r.name(nm), t.sfx[k] = sfx_by_name(nm);
    for (int k = 0; k < 4; ++k) t.sfx_kind[k] = std::uint8_t(r.i8());
  }
  t.range = v < 10 ? 25.0f : r.f32();  // DAT_8019A960
}

// 8007452C(t0, i): the emitter's on / off times from now. Fixed periods (no random parts, DAT_80199AE4): on at
// t0 + whole periods, advanced past the clock; else on now, off after on + random. The last part a whole interval
// back (or one before the on time when already off).
void resync(float t0, int i) {
  if (i == -1) return;
  Emitter& e = g_em[i];
  if (e.tmpl == -1) return;
  const EmitterTemplate& t = g_tmpl[e.tmpl];
  if (t.on_rand == 0.0f && t.off_rand == 0.0f) {
    const double c = g_clock;
    const double p = double(float(double(t.on_base) + double(t.off_base)));
    const int whole = p != 0.0 ? int(c / p) : 0;  // (port guard: no period)
    const float a = float(p * double(float(whole)) + double(t0));
    float b = float(double(a) + double(t.on_base));
    e.t_on = a;
    e.t_off = b;
    if (double(a) < c) {
      for (int guard = 0; double(b) < c && guard < 100000; ++guard) {  // (port guard)
        if (e.t_on < e.t_off) e.t_on = e.t_off + t.off_base;
        else e.t_off = e.t_on + t.on_base;
        if (c <= double(e.t_on)) break;
        b = e.t_off;
      }
    }
  } else {
    e.t_on = g_clock;
    const float r = rand01();
    e.t_off = float(double(r) * double(t.on_rand) + double(e.t_on + t.on_base));
  }
  float f = 1.0f / t.rate;  // DAT_80199AF0
  if (g_clock <= e.t_off) f = f * float(int(g_clock / f));
  else f = e.t_on - f;
  e.next = f;
  e.time = g_clock;
}

// 8006DE5C(id, the emitter's position): the template's sounds of a kind (1 / 2 the throwing's start / end, 3 a
// part thrown); every frame 8006DA58 (the request) for each, and kind 4 played.
void sounds_of_kind(const Emitter& e, const EmitterTemplate& t, int kind) {
  for (int k = 0; k < 4; ++k)
    if (t.sfx[k] != -1 && t.sfx_kind[k] == kind) SfxPlayId(t.sfx[k], e.pos);
}
void sounds_every_frame(const Emitter& e, const EmitterTemplate& t) {
  for (int k = 0; k < 4; ++k) {
    if (t.sfx[k] == -1) continue;
    SfxRequest(t.sfx[k]);
    if (t.sfx_kind[k] == 4) SfxPlayId(t.sfx[k], e.pos);
  }
}

// 80072D10's part: one part from the template (descriptor 801BB478 + the template), 80072410. False when the picked
// instance's source byte is neither 0 nor 1 (the original leaves the emitter's loop then).
bool throw_part(Emitter& e, const EmitterTemplate& t) {
  PartDesc d;
  float pos[3], vel[3];
  for (int k = 0; k < 3; ++k) pos[k] = rand_pm(t.pos_rand[k]);
  vrot_z(pos, e.rot[0]);  // (+0x2C)
  vrot_y(pos, e.rot[1]);  // (+0x2E)
  vrot_x(pos, e.rot[2]);  // (+0x30)
  for (int k = 0; k < 3; ++k) pos[k] = pos[k] + e.pos[k];  // 8000EDD4
  vel[0] = 0.0f, vel[1] = t.vy, vel[2] = 0.0f;
  for (int k = 0; k < 3; ++k) vel[k] = vel[k] + rand_pm(t.vel_rand[k]);
  vrot_z(vel, e.rot[0]);
  vrot_y(vel, e.rot[1]);
  vrot_x(vel, e.rot[2]);
  d.gravity = t.gravity;
  d.bounce = t.bounce;
  int k = 0;
  if (t.count != 0) {
    if (t.pick == 0) {
      const int v = int(double(rand01()) * 65535.0);  // DAT_80199AA0
      k = v % int(t.count);
    } else if (t.pick == 1) {
      e.cycle = std::int8_t(e.cycle + 1);
      if (t.count <= e.cycle) e.cycle = 0;
      k = e.cycle;
    }
  }
  NuSpecial h;
  d.special_id = t.inst[k];
  if (d.special_id == kNullInstance) {
    d.x28 = 0;
  } else if (d.special_id != -1) {
    if (t.src[k] == 0) h = special_of(g_file_scene[t.file & 7], d.special_id);
    else if (t.src[k] == 1) h = special_of(ThingsScene(), d.special_id);
    else return false;
    d.special = &h;
  }
  d.life = t.life;
  float m[4][4];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) m[r][c] = r == c ? 1.0f : 0.0f;  // 8000DC10
  int ang[3];
  for (int a = 0; a < 3; ++a) {
    const float r = rand01();
    const float range = float(t.ang_rand[a]);
    ang[a] = int((float(double(r) + double(r)) * range + float(t.ang[a])) - range);
  }
  NuMtxRotateX(m, std::uint32_t(std::int16_t(ang[0])));  // 8000E250
  NuMtxRotateY(m, std::uint32_t(std::int16_t(ang[1])));  // 8000E3C0
  NuMtxRotateZ(m, std::uint32_t(std::int16_t(ang[2])));  // 8000E540
  for (int a = 0; a < 3; ++a) d.spin[a] = t.ang_rand[a];
  d.flags = t.flags & 0xFFF9FFFFu;
  for (int c = 0; c < 3; ++c) m[3][c] = pos[c];
  if (t.trail_a != -1) d.flags |= 0x40000, d.trail_a = t.trail_a;
  if (t.trail_b != -1) d.flags |= 0x40000, d.trail_b = t.trail_b;
  if (t.fx != -1) d.flags |= 0x20000, d.fx = t.fx;
  d.hit_fx = t.hit_fx;
  d.rate_a = t.rate_a;
  d.rate_b = t.rate_b;
  d.sub = t.sub;
  d.end_fx = t.end_fx;
  d.mtx = m;
  d.pos = pos;
  d.vel = vel;
  Part* p = PartAdd(d);
  ++g_parts_thrown;
  if (EmittersTrace() && (g_parts_thrown <= 20 || g_parts_thrown % 200 == 0))
    std::fprintf(stderr, "[emitters] %s: part %ld (%d, instance %d) at (%.2f %.2f %.2f) v (%.2f %.2f %.2f) flags 0x%X\n",
                 std::string(t.name, strnlen(t.name, 16)).c_str(), g_parts_thrown, p ? p->index : -1, d.special_id,
                 pos[0], pos[1], pos[2], vel[0], vel[1], vel[2], d.flags);
  if (e.has_sfx) sounds_of_kind(e, t, 3);
  return true;
}

// 80109550(arena, .., size, n, names, file): {n, size, entries {template (80074C00), name}}: the n names, then
// every template with instances (+0x28 > 0), the rest -1.
void build_table(EffectTable& tab, int file) {
  static const char* const kNames[6] = {"TRAINING_P", "ENG_POP", "DOOKU_PART", "MAUL_P_1", "MAUL_P_2", "MAUL_P_3"};
  tab.named = 6;
  tab.size = 0x40;
  int i = 0;
  for (; i < tab.named; ++i) {
    std::memset(tab.entries[i].name, 0, 16);
    std::strncpy(tab.entries[i].name, kNames[i], 15);
    tab.entries[i].id = EmitterTemplateFindIn(tab.entries[i].name, file);
  }
  for (int k = 0; k < kTemplates && i < tab.size; ++k) {
    if (g_tmpl[k].count <= 0) continue;
    std::memcpy(tab.entries[i].name, g_tmpl[k].name, 16);
    tab.entries[i].id = EmitterTemplateFindIn(g_tmpl[k].name, file);
    ++i;
  }
  for (; i < tab.size; ++i) tab.entries[i].id = -1, tab.entries[i].name[0] = 0;
}

}  // namespace

bool EmittersTrace() {
  static const bool t = std::getenv("LSW_TRACE_EMITTERS") != nullptr;  // (not in the original)
  return t;
}

float EmitterRand() { return rand01(); }

void EmittersInit() {  // InitParts' part
  for (EmitterTemplate& t : g_tmpl) t = EmitterTemplate{};
  g_tmpl_count = 0;
  for (Emitter& e : g_em) e = Emitter{};
  g_em_count = 0;
  for (int i = 0; i < kFiles; ++i) g_file_used[i] = g_file_on[i] = 0;
  // (DAT_8040AF00, the parts' platform list: not ported.)
}

int EmitterTemplateFind(const char* name) {  // 80074B88
  if (!name[0]) return -1;
  for (int i = 0; i < kTemplates; ++i)
    if (same16(name, g_tmpl[i].name)) return i;
  return -1;
}

int EmitterTemplateFindIn(const char* name, int file) {  // 80074C00
  if (!name[0]) return -1;
  if (unsigned(file - 1) < 7u)
    for (int i = 0; i < kTemplates; ++i)
      if (g_tmpl[i].file == file && same16(name, g_tmpl[i].name)) return i;
  for (int i = 0; i < kTemplates; ++i)
    if (g_tmpl[i].file == 0 && same16(name, g_tmpl[i].name)) return i;
  return -1;
}

const EmitterTemplate* EmitterTemplateAt(int i) { return 0 <= i && i < kTemplates ? &g_tmpl[i] : nullptr; }
const Emitter* EmitterAt(int i) { return 0 <= i && i < kEmitters ? &g_em[i] : nullptr; }

int EmitterAdd(int tmpl, const float pos[3]) {  // 800746F8
  if (g_em_count == kEmitters || tmpl < 0 || kTemplates <= tmpl || g_tmpl[tmpl].inst[0] == -1) return -1;
  for (int i = 0; i < kEmitters; ++i) {
    Emitter& e = g_em[i];
    if (e.tmpl != -1) continue;
    e.pos[0] = pos[0], e.pos[1] = pos[1], e.pos[2] = pos[2];
    e.tmpl = tmpl;
    std::memcpy(e.name, g_tmpl[tmpl].name, 16);  // 80007BA8(.., 0x10)
    resync(0.0f, i);  // DAT_80199AF4
    e.rot[2] = 0;
    e.file = std::int8_t(g_cur_file);
    e.rot[1] = e.rot[0] = 0;
    e.count = 0;
    e.cycle = 0;
    ++g_em_count;
    e.dist = 9999.9f;  // DAT_80199AF8
    e.trig = 0;
    e.state = 1;
    e.mode = 0;
    // (+0x3C, the sounds flag, is not set: it keeps the record's last value.)
    return i;
  }
  return -1;
}

int PartEffectFind(const EffectTable* t, const char* name) {  // 8010B6FC
  if (!t || !name) return -1;
  for (int i = t->named; i < t->size; ++i)
    if (NuStrICmp(name, t->entries[i].name) == 0) return t->entries[i].id;  // nustring_80007DA4
  return -1;
}

void PartEffectAt(const EffectTable* t, int index, const float pos[3]) {  // 8010B780
  if (!t || index < 0 || 6 <= index) return;
  const int tmpl = t->entries[index].id;
  if (tmpl != -1) EmitterStartAt(tmpl, pos, 1);  // 80074D14
}

const EffectTable* LevelPartEffects(const LevelWorld& w) { return w.part_names.get(); }

int EmitterStartAt(int tmpl, const float pos[3], int count) {  // 80074D14
  if (tmpl == -1 || tmpl < 0 || kTemplates <= tmpl) return -1;
  if (g_tmpl[tmpl].inst[0] == -1) return -1;
  const int i = EmitterAdd(tmpl, pos);
  if (i == -1) return -1;
  Emitter& e = g_em[i];
  e.count = count;
  e.t_on = g_clock;
  const float r = rand01();
  const float on_rand = g_tmpl[tmpl].on_rand;
  const float base = g_clock + g_tmpl[tmpl].on_base;
  e.next = g_clock;
  e.t_off = float(double(r) * double(on_rand) + double(base));
  if (EmittersTrace())
    std::fprintf(stderr, "[emitters] start %s at (%.1f %.1f %.1f), %d throwings: emitter %d\n",
                 std::string(e.name, strnlen(e.name, 16)).c_str(), pos[0], pos[1], pos[2], count, i);
  return i;
}

void EmitterFree(int i) {  // 80074CD8
  if (i == -1 || i < 0 || kEmitters <= i) return;
  if (g_em[i].tmpl == -1) return;
  g_em[i].tmpl = -1;
  --g_em_count;
}

void ParOff(int file) {  // 80075CD8
  if (file < 0 || kFiles <= file) return;
  g_file_on[file] = 0;
  if (g_cur_file == file) g_cur_file = 0;
}

void ParFree(int file) {  // 80075B44
  if (file < 0 || kFiles <= file) return;
  // (8000A8A8 / 8000A8A4 and 8007483C around it: interrupts and a lock.)
  if (g_file_on[file] != 0) {
    g_file_on[file] = 0;
    if (g_cur_file == file) g_cur_file = 0;
  }
  for (EmitterTemplate& t : g_tmpl) {
    if (t.file != file || t.inst[0] == -1) continue;
    t.inst[0] = -1;
    --g_tmpl_count;
    t.name[0] = 0;
  }
  for (Emitter& e : g_em) {
    if (e.file != file || e.tmpl == -1) continue;
    e.tmpl = -1;
    --g_em_count;
  }
  g_file_used[file] = 0;
}

void ParStart(int file) {  // 80075C78
  if (file < 0 || kFiles <= file) return;
  for (Emitter& e : g_em)
    if (e.tmpl != -1 && e.file == file) e.dist = 9999.9f;  // DAT_8019AEF4
  g_file_on[file] = 1;
  g_cur_file = file;
}

int ParLoad(const char* path, int kind, NuGScn* scene) {  // 80075760
  int file = 0;
  if (kind != 0) {
    file = -1;
    for (int i = 1; i <= 7; ++i)
      if (!g_file_used[i]) {
        file = i;
        break;
      }
  }
  if (file == -1) return -1;
  // (8006F7E0(1): disc files; 8006F0BC opens, 8006F8A8(1) little-endian reads, 8006F1D8 closes.)
  const int size = NuFileSize(path);
  if (size <= 0) return -1;
  std::vector<std::uint8_t> buf(std::size_t(size), 0);
  if (NuFileLoadBuffer(path, buf.data(), size) != size) return -1;
  Reader r{buf};
  const int v = r.i32();
  if (!(0 < v && v < 13)) {
    if (EmittersTrace()) std::fprintf(stderr, "[emitters] %s: version %d refused\n", path, v);
    return -1;
  }
  int n = r.i32();
  int extra = 0;
  if (kTemplates < n + g_tmpl_count) {
    extra = n + g_tmpl_count - kTemplates;
    n -= extra;
  }
  int slot = 0, added = 0;
  for (int k = 0; k < n; ++k) {
    while (slot < kTemplates && g_tmpl[slot].name[0]) ++slot;
    if (kTemplates <= slot) break;  // (port guard: n was cut to the free count)
    EmitterTemplate& t = g_tmpl[slot];
    read_template(r, t, v, scene);
    if (t.name[0]) {
      t.file = std::int8_t(file);
      ++g_tmpl_count;
      t.kind = std::int8_t(kind);
      ++added;
    }
  }
  for (; 0 < extra; --extra) {  // the rest read and dropped
    EmitterTemplate scratch;
    read_template(r, scratch, v, scene);
  }
  int m = r.i32();
  if (kEmitters < m + g_em_count) m = kEmitters - g_em_count;
  int e_i = 0, placed = 0;
  for (int k = 0; k < m; ++k) {
    while (e_i < kEmitters && g_em[e_i].tmpl != -1) ++e_i;
    if (kEmitters <= e_i) break;  // (port guard)
    Emitter& e = g_em[e_i];
    e.pos[0] = r.f32();
    e.pos[1] = r.f32();
    e.pos[2] = r.f32();
    char nm[17];
    r.name(nm);
    std::memcpy(e.name, nm, 16);
    e.tmpl = EmitterTemplateFindIn(nm, file);
    e.rot[2] = r.i16();  // +0x30
    e.rot[1] = r.i16();  // +0x2E
    e.rot[0] = r.i16();  // +0x2C
    if (v < 11) {
      e.mode = 0, e.trig = 0;
    } else {
      e.mode = r.i16();
      e.trig = r.i16();
    }
    e.has_sfx = 0;
    e.file = std::int8_t(file);
    if (e.tmpl == -1) continue;  // (the slot stays free; the original also reads template -1's sounds)
    const EmitterTemplate& t = g_tmpl[e.tmpl];
    for (int s = 0; s < 4; ++s)
      if (t.sfx[s] != -1 && t.sfx_kind[s] != 0) {
        e.has_sfx = 1;
        break;
      }
    ++g_em_count;
    resync(0.0f, e_i);  // DAT_8019A964
    e.state = 1;
    ++placed;
  }
  // (8007483C, 8006F8A8(0), the file closed (8006F1D8), then 80074DDC(1.0): a debug pick of the emitter nearest
  // 803D9060, not used.)
  g_file_used[file] = 1;
  if (file == 0) g_file_on[0] = 1;
  g_file_scene[file] = scene;
  if (EmittersTrace())
    std::fprintf(stderr, "[emitters] %s: v%d, file %d: %d templates, %d emitters (read to %zu of %zu)%s\n", path, v,
                 file, added, placed, r.p, buf.size(), r.over ? " OVERRUN" : "");
  if (EmittersTrace())
    for (int i = 0; i < kTemplates; ++i) {
      const EmitterTemplate& t = g_tmpl[i];
      if (t.file != file || !t.name[0]) continue;
      std::fprintf(stderr, "[emitters]   template %d %s: instances", i, std::string(t.name, strnlen(t.name, 16)).c_str());
      for (int k = 0; k < 8; ++k)
        if (t.inst[k] != -1) std::fprintf(stderr, " %d(src %d)", t.inst[k], t.src[k]);
      std::fprintf(stderr, ", flags 0x%X, rate %.2f, fx %d trails %d %d hit %d sub %d end %d\n", t.flags, t.rate, t.fx,
                   t.trail_a, t.trail_b, t.hit_fx, t.sub, t.end_fx);
    }
  return file;
}

void EmittersClockAdvance(float dt) {  // 8007373C's first part
  g_clock = float(double(g_clock) + double(dt));
  if (900.0f < g_clock) {  // DAT_80199ABC
    for (Emitter& e : g_em) {
      if (e.tmpl == -1) continue;
      e.next -= 800.0f;
      e.t_on -= 800.0f;
      e.t_off -= 800.0f;
    }
    g_clock -= 800.0f;  // DAT_80199AC0
  }
}

void EmittersUpdate(float dt) {  // 80072D10
  if (no_emitters()) return;
  std::uint8_t* cmd = DebrisEmitterCommands();
  for (int i = 0; i < kEmitters; ++i) {
    Emitter& e = g_em[i];
    if (!g_file_on[e.file & 7] || e.tmpl == -1) continue;
    const EmitterTemplate& t = g_tmpl[e.tmpl];
    if (t.inst[0] == -1) continue;
    const float f = 1.0f / t.rate;  // DAT_80199A90
    if (e.mode == 1 && e.state != 2) {  // driven by DAT_8038E7A0[+0x46]
      const int k = e.trig;
      if (k != -1 && unsigned(k) < 0x80u) {  // (port guard: the array's size)
        const std::uint8_t c = cmd[k];
        if (c == 2) cmd[k] = 4, e.state = 2;
        else if (c == 0 || c == 1) e.state = c;
        else if (c == 3) cmd[k] = 0, e.state = 2;
        else if (c == 4) cmd[k] = 0;
      }
      if (e.state == 2) {
        resync(0.0f, i);  // DAT_80199A94
        const float d = e.t_on - g_clock;
        e.t_off -= d;
        e.t_on -= d;
        e.next = g_clock - f;
      }
    }
    const float prev = e.dist;
    e.dist = DebrisEyeDistance(e.pos);  // 80064A58
    if (e.has_sfx) sounds_every_frame(e, t);
    if (t.flags & 0x400000) {  // only near the eye
      if (t.range <= e.dist || prev < t.range) {
        if (e.t_off < e.t_on) {  // resting: the rest doesn't run out of view
          e.t_off = float(double(e.t_off) + double(dt));
          e.t_on = float(double(e.t_on) + double(dt));
          e.next = float(double(e.next) + double(dt));
        }
      } else {  // just came in range: on now
        e.t_on = g_clock;
        e.next = (g_clock - f) + 0.001f;  // DAT_80199A98
        e.t_off = g_clock - 1.0f;
      }
    }
    const float end = float(double(g_clock) + double(dt));
    float next = e.next + f;
    if (!(next < end)) continue;
    for (int iter = 1;; ++iter) {
      while (e.t_off <= next && e.t_on < next && next < end) {
        if (e.t_on < e.t_off) {  // the throwing ended: rest
          const float r = rand01();
          const float on = e.t_off + float(double(r) * double(t.off_rand) + double(t.off_base));
          next = on + 0.001f;
          e.t_on = on;
          e.next = (next - f) + 0.001f;
          if (e.state == 2) e.state = 0;
          if (e.has_sfx && e.state != 0) sounds_of_kind(e, t, 2);
        } else {  // the rest ended: throw
          const float r = rand01();
          e.t_off = float(double(r) * double(t.on_rand) + double(e.t_on + t.on_base));
          if (e.has_sfx && e.state != 0) sounds_of_kind(e, t, 1);
          if (e.count != 0 && --e.count == 0) {
            EmitterFree(i);
            next = g_clock + 99999.9f;  // DAT_80199A9C
          }
        }
      }
      if (next < end) {
        if (e.state != 0 && (t.range == 0.0f || e.dist < t.range))
          if (!throw_part(e, t)) break;
        e.next = next;
        next += f;
      }
      if (end <= next || 99 < iter) break;
    }
  }
}

void LevelParLoad(LevelWorld& w) {  // 8010BCF0
  w.par_file = -1;
  if (w.flags & 0x5000) return;
  const std::string path = w.base + ".par";  // "%s.par" (801A9D04)
  if (0 < NuFileSize(path.c_str())) w.par_file = ParLoad(path.c_str(), 1, w.scene.get());  // (8000A3D0)
  if (!w.part_names) w.part_names = std::make_unique<EffectTable>();
  build_table(*w.part_names, w.par_file);  // 80109550(.., 0x40, 6, 801DEB0C, +0x5E4)
}

void ParLevelFree(LevelWorld& w) {  // 800CBF60's part
  if (w.par_file != -1) {
    ParOff(int(std::int8_t(w.par_file)));   // (+0x5E7: the low byte)
    ParFree(int(std::int8_t(w.par_file)));
  }
  w.par_file = -1;  // (port: the world record is reused)
  for (int i = 1; i <= 7; ++i)  // (with DAT_80408FD8 0)
    if (g_file_on[i]) ParOff(i), ParFree(i);
}

void EmittersBootLoad() {  // 800CA018's (after stuff\things.gsc)
  const char* path = "stuff\\general.par";  // 801A4CE4
  if (0 < NuFileSize(path)) g_general = ParLoad(path, 0, ThingsScene());
}

}  // namespace lsw
