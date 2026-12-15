// nu2api nu3d/ngc: the render state's lights (port). See ngc_light.hpp.
#include "nu2/ngc_light.hpp"

#include <cmath>
#include <deque>

namespace tot {

namespace {

NuRenderState g_state;                     // LSW1 803127F0
Mtx g_view_rot = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};  // LSW1 80340434: the view, translation 0
const NuLightRecord* g_current = nullptr;  // DAT_8040ADB4
const NuLightRecord* g_applied = nullptr;  // DAT_8040A3A8
std::deque<NuLightRecord> g_records;       // the per-frame buffer's records
std::deque<NuAlphaRecord> g_alpha_records;
std::deque<NuFogRecord> g_fog_records;
const NuFogRecord* g_fog_used = nullptr;  // DAT_80403A80 (8014B7A8)
const NuFogRecord* g_fog_applied = nullptr;  // DAT_80403A7C
bool g_fog_dirty = true;  // (port: the material changed, so the additive rule may differ)
float g_rndr_fog_near = 0.0f, g_rndr_fog_far = 0.0f;  // DAT_8040AD8C / 90
std::uint32_t g_rndr_fog_color = 0;                   // DAT_8040AD94

// 80143820's colour conversion: 1.0 = 0x7F, over 2.0 = 0xFF.
std::uint8_t c127(float v) { return v <= 2.0f ? std::uint8_t(int(v * 127.0f)) : 0xFF; }

void changed_lights() {
  ++g_state.light_id;  // LSW1 80312814
  g_state.record = nullptr;  // LSW1 8031281C
  ++g_state.version;  // LSW1 80312810
}

}  // namespace

NuRenderState& NuRenderStateGlobal() { return g_state; }

void NuRenderStateInit() {  // 80144284
  g_state.alpha_id = 0xFFFF, g_state.version = -1, g_state.light_id = 0xFFFF;
  g_state.camera_id = 0xFFFF, g_state.fog_id = 0xFFFF;
  g_state.record = nullptr, g_state.alpha_record = nullptr;
}

void NuLightSetDirectional(const float d1[3], const float c1[3], const float d2[3], const float c2[3],
                           const float d3[3], const float c3[3]) {  // 80144110
  const float* d[3] = {d1, d2, d3};
  const float* c[3] = {c1, c2, c3};
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 3; ++k) g_state.dir[i][k] = d[i][k], g_state.color[i][k] = c[i][k];
  changed_lights();
}

void NuLightSetAmbient(const float c[3]) {  // 801441B8
  for (int k = 0; k < 3; ++k) g_state.ambient[k] = c[k];
  changed_lights();
}

void NuLightSetEnv(const float m[4][4], const float c[3]) {  // 801443F0
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) g_state.env[r][k] = m[r][k];  // LSW1 80312878
  for (int k = 0; k < 3; ++k) g_state.env_color[k] = c[k];    // LSW1 803128B8
  changed_lights();
}

namespace {
float g_env_dir[3] = {0.0f, 0.0f, 1.0f};  // DAT_LSW1 801B18B8
float g_env_col[3] = {1.0f, 1.0f, 1.0f};  // DAT_LSW1 801B18C4
// 8011D0C4: v / |v| (|v| > 0, else 0 x v).
void normalize3(float o[3], const float v[3]) {
  const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  const float k = 0.0f < l ? 1.0f / l : 0.0f;
  for (int i = 0; i < 3; ++i) o[i] = v[i] * k;
}
}  // namespace

void NuLightEnvUpdate(const float cam[4][4], const float* dir, const float* col) {  // 8013C980
  if (dir) g_env_dir[0] = dir[0], g_env_dir[1] = dir[1], g_env_dir[2] = dir[2];
  if (col) g_env_col[0] = col[0], g_env_col[1] = col[1], g_env_col[2] = col[2];
  // 8011CD30: the direction in camera space (dot with the camera matrix's rows); 8011D3DC: half way to
  // (0, 0, -1) (DAT_LSW1 801B18D0, t = 0.5); 8011CC50: back to world; normalized.
  float v[3], h[3];
  for (int j = 0; j < 3; ++j)
    v[j] = g_env_dir[2] * cam[j][2] + g_env_dir[0] * cam[j][0] + g_env_dir[1] * cam[j][1];
  const float b[3] = {0.0f, 0.0f, -1.0f};
  for (int j = 0; j < 3; ++j) v[j] = v[j] * 0.5f + b[j] * (1.0f - 0.5f);
  for (int k = 0; k < 3; ++k) h[k] = v[0] * cam[0][k] + v[1] * cam[1][k] + v[2] * cam[2][k];
  normalize3(v, h);
  float L[3];
  normalize3(L, g_env_dir);
  const float d = -cam[2][2] * L[2] + -cam[2][0] * L[0] + -cam[2][1] * L[1];  // camera back . light
  // The matrix (from the identity DAT_LSW1 801B0F08): the half vector's frame.
  float M[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  const float wx = v[0], wy = v[1], wz = v[2];
  const float len = std::sqrt(wz * wz + wx * wx);
  if (len > 1.1754943508222875e-38f) {  // DAT_LSW1 8019153C
    M[0][0] = wz / len, M[0][1] = 0.0f, M[0][2] = wx / len;
    M[1][0] = (wx * wy) / len, M[1][1] = len, M[1][2] = (-wy * wz) / len;
    M[2][0] = -wx, M[2][1] = wy, M[2][2] = wz;
  } else {
    M[2][1] = wy, M[1][1] = 0.0f, M[1][2] = -wy, M[2][2] = 0.0f;
  }
  M[3][0] = 0.5f, M[3][1] = 0.5f;  // DAT_LSW1 80191538
  if (d < 0.0f) {
    // Facing the light: the first two columns pulled toward +-L by t = d^32.
    float t = d * d;
    t *= t, t *= t, t *= t, t *= t;
    const float k = 1.0f - t;
    for (int c = 0; c < 2; ++c) {
      const float sd = M[1][c] * L[1] + M[0][c] * L[0] + M[2][c] * L[2];
      const float sg = (sd < 0.0f) ? -1.0f : 1.0f;  // (NaN adds, as the original's cror)
      for (int r = 0; r < 3; ++r) M[r][c] = M[r][c] * k + sg * (L[r] * t);
    }
  }
  NuLightSetEnv(M, g_env_col);
}

void NuRenderStateSetAlpha(float alpha, std::uint32_t flag) {  // LSW1 8002DBA8
  g_state.alpha_flag = flag;
  ++g_state.alpha_id;
  g_state.alpha = alpha;
  g_state.alpha_record = nullptr;  // LSW1 8031294C
  ++g_state.version;
}

void NuRenderStateSnapshot(NuRenderState& to) {  // 801442AC
  to = g_state;
  to.alpha_record = nullptr;  // +0x15C
  to.record = nullptr;        // +0x2C (+0xF0 camera, +0x148 fog: not kept)
}

void NuRenderStateFrameReset(NuRenderState& snapshot) {  // LSW1 8002DBE4
  snapshot.alpha_record = nullptr, snapshot.record = nullptr, snapshot.fog_record = nullptr;
  g_state.alpha_id = 0xFFFF, g_state.version = -1, g_state.light_id = 0xFFFF;
  g_state.camera_id = 0xFFFF, g_state.fog_id = 0xFFFF;
}

const NuLightRecord* NuLightRecordOf(NuRenderState& s) {  // 80143820 (cached at +0x2C by 80143F1C)
  if (s.record) return s.record;
  NuLightRecord& r = g_records.emplace_back();
  r.ambient = GXColor{c127(s.ambient[0]), c127(s.ambient[1]), c127(s.ambient[2]), 0xFF};
  for (int i = 0; i < 3; ++i) {
    const float* col = s.color[i];
    // Light 0's position is computed whether it is on or not; lights 1 and 2 only when on.
    const bool on = col[0] > 0.0f || col[1] > 0.0f || col[2] > 0.0f;
    if (on) {
      r.mask |= 1u << i;
      r.light[i].color = GXColor{c127(col[0]), c127(col[1]), c127(col[2]), 0};
    }
    if (on || i == 0) {
      Vec v{s.dir[i][0], s.dir[i][1], s.dir[i][2]}, o;
      MTXMultVec(g_view_rot, &v, &o);
      r.light[i].pos[0] = o.x * 100000.0f, r.light[i].pos[1] = o.y * 100000.0f, r.light[i].pos[2] = o.z * 100000.0f;
    }
  }
  for (int c = 0; c < 4; ++c)
    for (int k = 0; k < 3; ++k) r.env[k][c] = s.env[c][k];
  r.env_color = GXColor{std::uint8_t(int(s.env_color[0] * 255.0f)), std::uint8_t(int(s.env_color[1] * 255.0f)),
                        std::uint8_t(int(s.env_color[2] * 255.0f)), 0xFF};
  s.record = &r;
  return &r;
}

const NuAlphaRecord* NuAlphaRecordOf(NuRenderState& s) {  // 80143F1C (+0x15C)
  if (s.alpha_record) return s.alpha_record;
  NuAlphaRecord& r = g_alpha_records.emplace_back();
  r.flag = std::uint8_t(s.alpha_flag);  // the low byte (+0xD7)
  r.alpha = s.alpha < 1.0f ? s.alpha * 255.0f : 255.0f;
  s.alpha_record = &r;
  return &r;
}

const NuFogRecord* NuFogRecordOf(NuRenderState& s, float proj_near, float proj_far) {  // 80143F1C (+0x148)
  if (s.fog_record) return s.fog_record;
  NuFogRecord& r = g_fog_records.emplace_back();
  if (s.fog_on) {
    const std::uint32_t c = s.fog_color;
    r.type = 6;
    r.color = GXColor{std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c), 0xFF};
    r.start = s.fog_near;
    r.near_z = proj_near, r.far_z = proj_far;  // DAT_8040AD5C / 58
    r.end = s.fog_far / ((float(c >> 24) / 255.0f) * 1.0f);  // (DAT_LSW1 80191FE8 255, DAT_80407EE0 1.0)
  }
  s.fog_record = &r;
  return &r;
}

void NuFogEnable(std::uint32_t on) {  // 80144310
  g_state.fog_on = on;
  g_state.fog_record = nullptr;
  ++g_state.fog_id, ++g_state.version;
}

void NuFogSet(float near_v, float far_v, std::uint32_t color) {  // LSW1 8002DD28
  g_state.fog_near = near_v, g_state.fog_far = far_v, g_state.fog_color = color;
  g_state.fog_record = nullptr;
  ++g_state.fog_id, ++g_state.version;
}

void NuRndrFog(float near_v, float far_v, std::uint32_t color) {  // LSW1 8002823C
  g_rndr_fog_near = near_v, g_rndr_fog_far = far_v, g_rndr_fog_color = color;
  if (color != 0 && near_v != 0.0f && far_v != 0.0f) {
    NuFogEnable(1);
    NuFogSet(near_v, far_v, color);
  } else {
    NuFogEnable(0);
  }
}

void NuFogUse(const NuFogRecord* rec) { g_fog_used = rec; }  // 8014B7A8

void NuFogMaterialChanged() { g_fog_dirty = true; }

void NuFogApply(bool additive) {  // 80149C78 (TOT: LSW1 kept the record and never set fog)
  // (The original sets fog only when the record changed since the last geometry (DAT_80403A7C) and its values
  // differ from the last set (DAT_80403A88..9C); the port sets it at every geometry, the same result.)
  if (g_fog_used == g_fog_applied && !g_fog_dirty) return;
  g_fog_applied = g_fog_used, g_fog_dirty = false;
  const NuFogRecord* r = g_fog_used;
  if (!r || r->type == 0) {
    GXSetFog(GX_FOG_NONE, 0.0f, 0.0f, 0.0f, 0.0f, GXColor{0, 0, 0, 0});
    return;
  }
  // An additive material (alpha mode +0xB8 = 2) fades to black; the others to the record's colour.
  const GXColor c = additive ? GXColor{0, 0, 0, 0} : r->color;
  GXSetFog(GXFogType(r->type), r->start, r->end, r->near_z, r->far_z, c);
}

void NuLightSetView(const Mtx view) {  // 8014FC6C's LSW1 80340434 copy
  MTXCopy(view, g_view_rot);
  g_view_rot[0][3] = g_view_rot[1][3] = g_view_rot[2][3] = 0.0f;
}

void NuLightFrameEnd() {
  // The original's buffer is reused; DAT_8040ADB4 keeps pointing into it. Here the records go, so the
  // pointers are dropped (the next frame's first block brings a LIGHTS command again: 8011FCF8 resets
  // every block's state ids).
  g_records.clear();
  g_alpha_records.clear();
  g_fog_records.clear();
  g_fog_used = nullptr;
  g_fog_applied = nullptr;
  g_state.fog_record = nullptr;
  g_current = g_applied = nullptr;
  g_state.record = nullptr;
  g_state.alpha_record = nullptr;
}

void NuLightUse(const NuLightRecord* rec) { g_current = rec; }  // LSW1 80033E94
const NuLightRecord* NuLightCurrent() { return g_current; }
void NuLightForget() { g_applied = nullptr; }

void NuLightApply(bool lit_channel, GXColorSrc mat_src) {  // 80149AE8
  if (g_current == g_applied) return;
  if (!g_current) {  // (the original reads through a null pointer here; no LIGHTS command ran yet)
    g_applied = nullptr;
    return;
  }
  const NuLightRecord& r = *g_current;
  static const GXLightID ids[3] = {GX_LIGHT0, GX_LIGHT1, GX_LIGHT2};
  for (int i = 0; i < 3; ++i) {
    if (!(r.mask & (1u << i))) continue;
    GXLightObj lo;
    GXInitLightAttn(&lo, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);  // LSW1 80192278 / LSW1 8019227C
    GXInitLightPos(&lo, r.light[i].pos[0], r.light[i].pos[1], r.light[i].pos[2]);
    GXInitLightColor(&lo, r.light[i].color);
    GXLoadLightObjImm(&lo, ids[i]);
  }
  if (lit_channel) {
    GXSetChanCtrl(GX_COLOR0, GX_TRUE, GX_SRC_REG, mat_src, r.mask, GX_DF_CLAMP, GX_AF_NONE);
    GXSetChanAmbColor(GX_COLOR0A0, r.ambient);
  }
  g_applied = g_current;
}

void NuLightChanSource(GXColorSrc mat_src) {
  const std::uint32_t mask = g_applied ? g_applied->mask : 0;
  GXSetChanCtrl(GX_COLOR0, GX_TRUE, GX_SRC_REG, mat_src, mask, GX_DF_CLAMP, GX_AF_NONE);
}

}  // namespace tot
