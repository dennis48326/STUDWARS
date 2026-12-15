// lego cut.c (port): the game's side of the cut scenes' actors. The callbacks 8011E864 hands to gcutscn
// (CUT_FindCharacters 8011EE98, 8011F0F4, 8011EF88, the character draw 8011C4B8, the rigid reflection 8011D30C)
// and the minicuts' draw 8011E1EC.
#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "game/rtl.hpp"
#include "game/shop.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "nu2/gcutscn.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/nustring.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

namespace {

// The blob shadows' and reflections' values for the cut being drawn (8011E1EC): the level entry's (+0x42 alpha,
// +0x80 fade near, +0x84 fade far, +0x88 reflection range) with no current cut, else the cut record's (+0x11, +0x14,
// +0x18, +0x1C).
std::uint8_t g_blob_alpha = 0;  // DAT_8040A778
float g_blob_near = 0.0f;       // DAT_8040A77C
float g_blob_far = 0.0f;        // DAT_8040A784
float g_refl_range = 0.0f;      // DAT_8040A78C (DAT_8040A790 its square)

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_CUT_ACTORS") != nullptr;  // (not in the original)
  return on;
}

// 800AC178(near, far, k, pos): k, faded out linearly from near to far by the distance from the frame camera
// (DAT_8040AF5C +0x30); 0 for k <= 0 (DAT_8019FF08) or from far on.
float camera_fade(float near_d, float far_d, float k, const float p[3]) {
  if (!(0.0f < k)) return 0.0f;
  const float(&cm)[4][4] = GameCamera().mtx;
  const float dx = p[0] - cm[3][0], dy = p[1] - cm[3][1], dz = p[2] - cm[3][2];  // 8000EDF8
  const float d2 = dz * dz + dx * dx + dy * dy;
  if (!(d2 < far_d * far_d)) return 0.0f;
  if (!(near_d * near_d < d2)) return k;
  return k * (1.0f - (std::sqrt(d2) - near_d) / (far_d - near_d));  // (DAT_8019FF0C = 1)
}

float camera_dist2(const float p[3]) {  // 8000CD08(p, 803E0188 (the camera record's matrix +0x30), 0)
  const float(&cm)[4][4] = GameCamera().mtx;
  const float dx = p[0] - cm[3][0], dy = p[1] - cm[3][1], dz = p[2] - cm[3][2];
  return dx * dx + dy * dy + dz * dz;
}

// The reflecting floor under p: the floor (8005A470(0, 5, p, -1)) when its surface (8005A5B0, < 0x1F) has flag 2
// in the surface table (801DCA3A + 8 t); 2000000 otherwise.
float mirror_floor(const float p[3]) {
  const float h = TerrainFloor(p);
  if (h == 2000000.0f) return h;  // (DAT_801ACA10 / 801ACA24)
  const unsigned t = unsigned(TerrainFloorType());
  if (t < 0x1F && (CreatureSurfaceFlags(int(t)) & 2)) return h;
  return 2000000.0f;
}

// The mirror image about the plane y = h (the matrix's y column negated, its height reflected).
void mirror_y(const float m[4][4], float h, float out[4][4]) {
  std::memcpy(out, m, sizeof(float) * 16);
  out[3][1] = h - (m[3][1] - h);
  out[0][1] = -out[0][1], out[1][1] = -out[1][1], out[2][1] = -out[2][1];
}

// 8013FC1C(scale, pos): the level's lights sampled at pos (the dynamic lights off around it) as the render state's.
void lights_at(const float p[3]) {
  static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;  // (not in the original)
  if (no_rtl) return;
  const LevelWorld* w = CurrentWorld();
  RtlSample b;  // (0x144 bytes zeroed)
  RtlDynEnable(0);  // 80071D90(0)
  RtlSampleAt(1.0f, w ? w->rtl.get() : nullptr, &b, p, nullptr, -1);  // 80071720(.., world +0x760, ..)
  RtlDynEnable(1);
  RtlApply(b);  // 800716D4
}

// 8011C3A8(world, name, 2): the model slot of the level's model list (DAT_804093E8, {type, flag} pairs ending
// 0xFF, at most 0x40) whose character file name (table +0x0C) matches name (80007DA4, case folded): the slot at the
// list's index (DAT_80408DF0 +0x18 + i x 0x54). Mode 0 (8011D4F8: a creature with +0x20C < 0 by its character
// name) is only used for records holding 1, which nothing writes.
CharSlot* model_by_name(const char* name) {
  const std::uint8_t* list = CharLevelModelList();
  if (!list || !name) return nullptr;
  for (int i = 0; list[i * 2] != 0xFF && i < 0x40; ++i)
    if (NuStrICmp(name, Char(list[i * 2]).file) == 0) return CharSlotAt(i);
  return nullptr;
}

// 8011EE98 CUT_FindCharacters(cut): every entry gets flag 2 (+0x5C) and its model slot (+0x50); then its attached
// locators (+0x5E count, +0x54 > 0xFE: +0x60 = 0xFF; else +0x60 = +0x57 and +0x54 the locator entry).
void find_characters(NuGCut& c) {
  const int n = NuGCutCharCount(c);
  const std::uint8_t* ls = c.at(c.word(7));
  for (int i = 0; i < n; ++i) {
    std::uint8_t* e = NuGCutCharEntry(c, i);
    e[0x5C] |= 2;
    CharSlot* s = model_by_name(NuGCutCharName(c, i));
    c.char_ref[std::size_t(i)] = s;
    if (!s) std::fprintf(stderr, "CUT_FindCharacters: cannot fixup %s\n", NuGCutCharName(c, i) ? NuGCutCharName(c, i) : "");
    const std::uint32_t l = be32(e + 0x54);
    if (e[0x5E] == 0 || 0xFE < std::int32_t(l)) {
      e[0x60] = 0xFF;
    } else {
      e[0x60] = e[0x57];
      const std::uint32_t v = (ls ? be32(ls) : 0u) + l * 100u;
      e[0x54] = std::uint8_t(v >> 24), e[0x55] = std::uint8_t(v >> 16), e[0x56] = std::uint8_t(v >> 8),
      e[0x57] = std::uint8_t(v);
    }
    if (trace())
      std::fprintf(stderr, "[cut actors] character %d %s -> %s\n", i, NuGCutCharName(c, i) ? NuGCutCharName(c, i) : "-",
                   s ? "model slot" : "none");
  }
}

// 8011F0F4(entry, record): a flag-2 entry with +0x5F != 0xFF gets its slot.
void char_inst(const NuGCut& c, int i, NuGCutCharRec& r) {
  const std::uint8_t* e = NuGCutCharEntry(c, i);
  if (e[0x5F] == 0xFF || !(e[0x5C] & 2)) return;
  r.ref = std::size_t(i) < c.char_ref.size() ? c.char_ref[std::size_t(i)] : nullptr;
}

// 8011EF88(inst): each record's last animation 0xFF, blend 0 (DAT_801ACB10), not blending.
void char_reset(NuGCutInstance& in) {
  for (NuGCutCharRec& r : in.chars) {
    r.last = 0xFF;
    r.blend = 0.0f;
    r.flags = 0;
  }
}

// One pose of anim at t (80019F08: ANI4 or format 2; none: the rest pose 80018F78).
void pose(const NuHGobj& hg, const NuAnim* a, float t, float (*joints)[4][4]) {
  if (!a) {
    NuHGobjRestPose(hg, joints);
  } else if (a->ani4) {
    NuAnimPose(hg, *a, t, joints);
  } else if (!NuAnimPoseCan(hg, *a, t, joints)) {
    stub_hit(0x80019F08, "cut character: old-format anim (not .can)");
    NuHGobjRestPose(hg, joints);
  }
}

// 8011C4B8(t, inst, cut, record, entry, menu): one cut character drawn.
void char_draw(float t, NuGCutInstance& in, int i, NuGCutCharRec& r, int menu) {
  const NuGCut& c = *in.cut;
  const std::uint8_t* e = NuGCutCharEntry(c, i);
  // The minicut slot playing this instance (world +0x64C): its cut number (+0x11). DAT_8040B1B8 (800D3054: the player
  // who died, for the death cuts) swaps models: area 10 cut 0x3A and the player type 0x79, area 13 cut 0x43 and 0x54:
  // that type's model for every character; area 3, cuts 0x1E / 0x1F, the player type 0x78: its model for type 0x22's
  // (Anakin's pod). A type with no loaded model (DAT_80408DF0 +0x1C: -1) swaps nothing.
  int cut_no = -1;
  const LevelWorld* w = CurrentWorld();
  if (w && w->minicuts)
    for (int k = 0; k < w->minicuts->count && k < 8; ++k)
      if (w->minicuts->slots[k].inst.get() == &in) cut_no = w->minicuts->slots[k].index;
  // (The non-flag-2 path, a creature's record: never; every entry has flag 2.)
  const CharSlot* slot = static_cast<const CharSlot*>(r.ref);
  if (const Creature* dp = CreatureDeathCutPlayer(); dp && w) {
    const CharSlot* swap = nullptr;
    if (w->area == 10 && cut_no == 0x3A && dp->type == 0x79) swap = CharModelSlot(0x79);
    else if (w->area == 13 && cut_no == 0x43 && dp->type == 0x54) swap = CharModelSlot(0x54);
    else if (w->area == 3 && slot && slot->type == 0x22 && dp->type == 0x78 && unsigned(cut_no - 0x1E) < 2u)
      swap = CharModelSlot(0x78);
    if (swap) slot = swap;
  }
  if (!slot || !slot->model || slot->type < 0) return;
  NuHGobj& hg = *slot->model;
  const CharEntry& ch = Char(slot->type);
  NuGCutCharState st;
  st.start = 0.0f;  // (left unset by 8003E9B8 without an animation: the stack's value; 0 here)
  NuGCutCharEval(c, i, t, st);
  if (menu) st.rate = 0.0f;
  if (st.layers == -1) st.layers = int(ch.info()->layers_special);  // (info +0x9C)
  float m[4][4];
  std::memcpy(m, st.m, sizeof m);
  if (in.flags & 0x1000000u) {  // 8000D134(m, m, +0x18)
    float o[4][4];
    for (int a = 0; a < 4; ++a)
      for (int b = 0; b < 4; ++b)
        o[a][b] = m[a][0] * in.mtx[0][b] + m[a][1] * in.mtx[1][b] + m[a][2] * in.mtx[2][b] + m[a][3] * in.mtx[3][b];
    std::memcpy(m, o, sizeof m);
  }
  if (!st.visible) return;
  // 8009536C(slot, out, mask): the mask's bits below the model's layer count (at most 32).
  short layers[32];
  int nl = 0;
  for (int l = 0; l < hg.nlayers && l < 32; ++l)
    if (std::uint32_t(st.layers) & (1u << l)) layers[nl++] = short(l);
  if (nl < 1) return;
  // The animation asked for (+0x15 last, +0x16 current, +0x17 next, +4 blend, +0xC / +0x10 times).
  const std::uint8_t want = std::uint8_t(st.anim);
  if (want != r.last) {
    if (st.blend <= 0.0f || r.last == 0xFF) {
      r.cur = want;
      r.time_a = st.start <= 1.0f ? 1.0f : st.start;
    } else {
      if (!(r.flags & 1)) {
        if (r.last == 0) {
          r.time_a = t;
          r.cur = want;
        } else {
          r.cur = r.last;
        }
      } else {
        r.cur = r.next;
        r.time_a = r.time_b;
      }
      r.next = want;
      r.time_b = st.start <= 1.0f ? 1.0f : st.start;
      if (r.next != r.cur) {
        r.blend = 0.0f;
        r.flags |= 1;
      }
    }
    r.last = want;
  }
  if (r.flags & 1) {
    if (0.0f < st.blend) r.blend += (1.0f / st.blend) * g_frame_dt * 60.0f;  // (DAT_80408E9C, DAT_801ACA0C)
    else r.blend = 1.0f;
    if (1.0f <= r.blend) {
      r.blend = 0.0f;
      r.cur = r.next;
      r.time_a = r.time_b;
      r.flags ^= 1;
    }
  }
  // An animation byte: 0 = the cut's own (entry +0x48, its morphs +0x4C; time = the cut's), n = the model's n - 1
  // (+0xC, morphs +0x10). (0xFF would read past the model's arrays in the original: none here.)
  std::vector<NuAnim> views;  // the cut animations' views
  views.reserve(4);
  auto anim_of = [&](std::uint8_t b, float& time, const NuAnim*& morphs, int& loops) -> const NuAnim* {
    morphs = nullptr;
    loops = 0;
    if (b == 0) {
      time = t;
      const std::uint32_t a = be32(e + 0x48);
      if (const std::uint32_t mo = be32(e + 0x4C)) {
        views.push_back(NuAnimCutView(c.data, mo));
        morphs = &views.back();
      }
      if (!a) return nullptr;
      views.push_back(NuAnimCutView(c.data, a));
      return &views.back();
    }
    const int k = int(b) - 1;
    if (k < 0 || kCharAnims <= k) return nullptr;
    morphs = slot->blends[k];
    loops = slot->anims[k] && (slot->anims[k]->flags & 2) ? 1 : 0;
    return slot->data[k];
  };
  std::vector<float> jbuf(std::size_t(hg.njoints ? hg.njoints : 1) * 16);
  auto* joints = reinterpret_cast<float(*)[4][4]>(jbuf.data());
  float ta = r.time_a, tb = r.time_b;
  const NuAnim* ma = nullptr;
  const NuAnim* mb = nullptr;
  const float* const* morph = nullptr;  // (uVar6: 80024F68's morph weights)
  int la = 0, lb = 0;
  const NuAnim* A = anim_of(r.cur, ta, ma, la);
  if (r.cur == 0) r.time_a = ta;
  // The time advance (not while this cut is the waited-for current one): rate x dt x 60, wrapped for looping anims
  // (record +8 flag 2) else held at the end (800215F0).
  const bool advance_ok = cut_no == -1 || cut_no != MinicutCurrent() || !MinicutWaiting();
  auto advance = [&](float& time, const NuAnim* a, std::uint8_t b, int loops) {
    if (!a || b == 0xFF || b == 0 || !advance_ok) return;
    time += st.rate * g_frame_dt * 60.0f;
    const float len = NuAnimLength(*a);
    if (len < time) time = loops ? (time - len) + 1.0f : len;
  };
  if (!(r.flags & 1)) {
    pose(hg, A, r.time_a, joints);
    if (ma) morph = NuAnimMorphWeights(ma, r.time_a, nl, layers);  // 80019634
    static const bool trace1 = std::getenv("LSW_TRACE_MORPH") != nullptr;  // (not in the original)
    if (trace1 && morph && morph[0]) std::fprintf(stderr, "[morph] char %d t %.1f w0 %.3f\n", int(slot->type), r.time_a, reinterpret_cast<const float*>(reinterpret_cast<const std::uint8_t*>(morph[0]) + 0x18)[0]);
  } else {
    const NuAnim* B = anim_of(r.next, tb, mb, lb);
    if (r.next == 0) r.time_b = tb;
    if (!A && !B) {
      NuHGobjRestPose(hg, joints);
    } else if (!A) {
      pose(hg, B, r.time_b, joints);
    } else if (!B) {
      pose(hg, A, r.time_a, joints);
    } else if (!NuAnimPoseBlend(hg, *A, r.time_a, *B, r.time_b, r.blend, joints)) {  // 80019F30
      stub_hit(0x80019F30, "cut character: blend of old-format / mixed-format anims");
      pose(hg, A, r.time_a, joints);
    }
    if (ma && mb) morph = NuAnimMorphBlend(ma, r.time_a, mb, r.time_b, r.blend, nl, layers);  // 800197B8
    static const bool trace = std::getenv("LSW_TRACE_MORPH") != nullptr;  // (not in the original)
    if (trace && morph) std::fprintf(stderr, "[morph] blend char %d t %.1f/%.1f b %.2f\n", int(slot->type), r.time_a, r.time_b, r.blend);
    advance(r.time_b, B, r.next, lb);
  }
  // 800953D4: the slot locators in the world for this pose (positions for the locator shadows).
  float locs[16][4][4] = {};
  for (int k = 0; k < 16; ++k)
    if (slot->locators[k]) NuHGobjLocatorMatrix(hg, k, m, joints, locs[k]);
  advance(r.time_a, A, r.cur, la);
  const float pos[3] = {m[3][0], m[3][1], m[3][2]};
  if (ExtraOn(1)) RtlLightsBlack();  // 8013FBB4 (silhouettes, DAT_801D59A6)
  else lights_at(pos);              // 8013FC1C(1.0, pos)
  // The model's +0x81 (its shadow records skipped) = 0 only for an entry with 0x10 and not 0x20 of a character with
  // flag 0x40000.
  const std::uint8_t ef = e[0x5C];
  const bool records = !(ef & 0x20) && (ch.flags() & 0x40000) && (ef & 0x10);
  hg.x81 = records ? 0 : 1;  // (+0x81 = 1 in every other case: the records skipped)
  NuHGobjDraw(hg, m, nl, layers, joints, morph);  // 80024F68 (its 7th argument, ef & 8, unread)
  // (800AAA2C(world, type, m, 0): the vehicle models (world +0x1CC ..), never loaded here.)
  // The blob shadows: a character without flag 0x40000, entry flag 0x10, alpha (info +0xC4 below 0xFF, else the
  // cut's). Info +0xBA = 0: one at the floor under the character, radius info +0x94 (99 and up: char +0x2C x +0x38
  // x 2), alpha x fade x the floor normal's y (the fade 800AC178 itself scaled by it); else one per locator bit with a
  // slot locator, radius info +0x94 (99 and up: char +0x2C x +0x38), the fade (scale 1) at the character.
  float floor_h = 2000000.0f;
  bool floor_done = false;
  int floor_type = -1;
  const std::uint8_t* info = ch.info()->raw;
  static const bool no_shadows = std::getenv("LSW_NO_CREATURE_SHADOWS") != nullptr;  // (not in the original)
  if (!(ch.flags() & 0x40000) && (ef & 0x10) && g_blob_alpha && !no_shadows) {
    const int alpha = info[0xC4] < 0xFF ? info[0xC4] : g_blob_alpha;
    if (alpha) {
      const std::uint16_t mask = be16(info + 0xBA);
      if (mask == 0) {
        float rad = bef32(info + 0x94);
        if (99.0f <= rad) rad = (bef32(ch.raw + 0x2C) * bef32(ch.raw + 0x38)) * 2.0f;
        if (0.0f < rad) {
          floor_done = true;
          floor_h = TerrainFloor(pos);  // 8005A470(0, 5, pos, -1)
          if (floor_h != 2000000.0f) {
            floor_type = TerrainFloorType();  // 8005A5B0
            float nrm[3];
            TerrainFloorNormal(nrm);  // (80348074)
            if (0.0f < nrm[1]) {
              float p[3] = {pos[0], floor_h + 0.005f, pos[2]};  // (DAT_8040904C)
              const float f = camera_fade(g_blob_near, g_blob_far, nrm[1], p);
              if (0.0f < f) NuShadowAdd(rad, p, int(float(alpha) * f * nrm[1]));  // 80027C58 (800CFD80's angles unread)
            }
          }
        }
      } else {
        float rad = bef32(info + 0x94);
        if (99.0f <= rad) rad = bef32(ch.raw + 0x2C) * bef32(ch.raw + 0x38);
        const float f = 0.0f < rad ? camera_fade(g_blob_near, g_blob_far, 1.0f, pos) : 0.0f;
        if (0.0f < f)
          for (int k = 0; k < 16; ++k) {
            if (!((mask >> k) & 1) || !slot->locators[k]) continue;
            const float lp[3] = {locs[k][3][0], locs[k][3][1], locs[k][3][2]};
            const float h = TerrainFloor(lp);
            if (h == 2000000.0f) continue;
            float nrm[3];
            TerrainFloorNormal(nrm);
            if (!(0.0f < nrm[1])) continue;
            float p[3] = {lp[0], h + 0.005f, lp[2]};
            NuShadowAdd(rad, p, int(float(alpha) * f * nrm[1]));
          }
      }
    }
  }
  // The reflection (entry flag 0x20): within the reflection range of the camera, over a reflecting floor (the one
  // found for the shadow when there was one), the model again at the mirrored matrix (8001AF60(0) / 8001AF70: the
  // skinned copies reused; the port makes them again, the same).
  static const bool no_refl = std::getenv("LSW_NO_REFLECTIONS") != nullptr;  // (not in the original)
  if ((ef & 0x20) && !no_refl && camera_dist2(pos) < g_refl_range * g_refl_range) {
    float h = floor_h;
    if (!floor_done) {
      h = TerrainFloor(pos);
      if (h != 2000000.0f) floor_type = TerrainFloorType();
    }
    if (h != 2000000.0f && unsigned(floor_type) < 0x1F && (CreatureSurfaceFlags(floor_type) & 2)) {
      float mm[4][4];
      mirror_y(m, h, mm);
      hg.x81 = 1;
      NuHGobjDraw(hg, mm, nl, layers, joints, morph);
    }
  }
  // 8011C4B8's end: with +0x60 != 0xFF, the +0x5E locators from +0x60 through 8003F4DC (no +0x58 skip), placed at
  // the character's matrix, or at its joint +0x5A's matrix x it (8000EB44) unless +0x5A is 0xFF.
  if (e[0x60] != 0xFF && c.word(7)) {
    const std::uint8_t* ents = c.at(be32(c.data + c.word(7)));
    for (int k = 0; k < e[0x5E]; ++k) {
      const int li = e[0x60] + k;
      const std::uint8_t jt = ents[li * 100 + 0x5A];
      if (jt == 0xFF || jt >= hg.njoints) {
        NuGCutLocatorUpdate(in, t, li, m, menu);
      } else {
        float jm[4][4];
        NuMtxMul(jm, joints[jt], m);
        NuGCutLocatorUpdate(in, t, li, jm, menu);
      }
      if (trace()) {
        static int nl = 0;
        if ((nl++ % 30) == 0)
          std::fprintf(stderr, "[cut actors] cut %d char %d locator %d (joint %d)\n", cut_no, i, li, jt);
      }
    }
  }
  if (trace()) {
    static int n = 0;
    if ((n++ % 30) == 0)
      std::fprintf(stderr, "[cut actors] cut %d char %d (%s) at (%.2f %.2f %.2f) anim %d cur %d t %.1f layers 0x%X\n",
                   cut_no, i, Char(slot->type).file, pos[0], pos[1], pos[2], st.anim, r.cur, r.time_a, unsigned(st.layers));
  }
}

// 8011D30C(entry, record, m): a drawn rigid entry with flag 0x10, within the reflection range over a reflecting
// floor: mirrored, drawn as the world special whose name table entry (801D5AA4 + k x 8, k 2..0x29) names the
// entry's special (its "_ref" copy, world special k + 0x28), else the entry's own special.
void rigid_refl(const NuGCut& c, int i, const NuGCutRigidRec& r, const float m[4][4]) {
  (void)c;
  (void)i;
  const std::uint8_t* e = NuGCutRigidEntry(c, i);
  if (!(e[0x58] & 0x10)) return;
  static const bool no_refl = std::getenv("LSW_NO_REFLECTIONS") != nullptr;  // (not in the original)
  if (no_refl) return;
  const float pos[3] = {m[3][0], m[3][1], m[3][2]};
  if (!(camera_dist2(pos) < g_refl_range * g_refl_range)) return;
  const float h = mirror_floor(pos);  // (8005A470(0, 5, ..): DAT_801ACA28 / 801ACA2C)
  if (h == 2000000.0f) return;
  float mm[4][4];
  mirror_y(m, h, mm);
  const LevelWorld* w = CurrentWorld();
  const NuSpecial* sp = &r.sp;
  const char* name = NuSpecialName(r.sp);  // 80013580
  for (int k = 2; w && k < 0x2A; ++k) {
    const NuSpecial& ref = w->specials[k + 0x28];
    if (!ref.inst) continue;
    char buf[0x40];
    const std::uint32_t a = gc::load<std::uint32_t>(0x801D5AA4u + std::uint32_t(k) * 8u);
    int n = 0;
    for (; a && n < 0x3F; ++n)
      if (!(buf[n] = char(gc::load<std::uint8_t>(a + std::uint32_t(n))))) break;
    buf[n] = 0;
    if (name && NuStrICmp(name, buf) == 0) {
      sp = &ref;
      break;
    }
  }
  NuSpecialDraw(*sp, mm);  // 80013070 (between 8001AF60(0) / 8001AF70)
}

}  // namespace

// 801E0CE0: the cut locator types (8003F018): "blaster" (update 8011EDD8: muzzle effects 800BA014(10 / 11) at the
// locator's matrix while it is on, not ported).
const NuGCutLocatorType kLocatorTypes[] = {{"blaster", 0x8011EDD8u}, {nullptr, 0}};

void CutActorsRegister() {  // 8011E864 (from 8009CC00)
  NuGCutSetLocatorTypes(kLocatorTypes);  // 8003F018 (also DAT_8040A42C / 28 = 0: the instance list, empty at boot)
  NuGCutCallbacks cb;
  cb.find_chars = find_characters;
  cb.char_inst = char_inst;
  cb.char_reset = char_reset;
  cb.char_draw = char_draw;
  cb.rigid_refl = rigid_refl;
  NuGCutSetCallbacks(cb);
}

void MinicutsDraw(int menu) {  // 8011E1EC
  if (MinicutsPlaying() <= 0) return;
  // 8013FA74 (the level's lights) first: the port samples them per character (8013FC1C) and for the scene.
  const LevelWorld* w = CurrentWorld();
  const int cur = MinicutCurrent();
  if (cur == -1) {
    const std::uint8_t* raw = w && w->entry ? w->entry->raw : nullptr;
    g_blob_alpha = raw ? raw[0x42] : 0;
    g_refl_range = raw ? bef32(raw + 0x88) : 0.0f;
    g_blob_near = raw ? bef32(raw + 0x80) : 0.0f;
    g_blob_far = raw ? bef32(raw + 0x84) : 0.0f;
  } else {
    const MinicutDef& d = Minicut(cur);
    g_refl_range = d.reflect_range;
    g_blob_alpha = d.blob_alpha;
    g_blob_near = d.blob_near;
    g_blob_far = d.blob_far;
  }
  NuGCutDrawAll(menu);  // 8003F0E0
  static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;
  if (!no_rtl) RtlSampleAmbient();  // (8013FA74 before the level scene below)
  // With draw_world (DAT_8040AFEC) the level scene (world +0x1C0) drawn here: 8002933C, 80043D8C, 80043328, 80067114.
  // The port's scene draw runs before the level draw (SceneViewDraw), unless a flag-2 cut without draw_world hides it.
}

}  // namespace lsw
