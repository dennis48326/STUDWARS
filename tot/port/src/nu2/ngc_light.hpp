// nu2api nu3d/ngc: the render state's lights (port). The game sets lights into one global render state
// (LSW1 803127F0, 0x160 bytes); the display-list manager turns it into LIGHTS commands in each material
// block's dynamic list (80143F1C), and the GEOMCALL handler loads them as GX hardware lights (80149AE8).
//
// Render state (original offsets): +0x1E u16 alpha id, +0x20 version (+1 on every change), +0x24 u16
// light id, +0x26 u16 camera id, +0x28 u16 fog id, +0x2C the built light record (0 = build again),
// +0x148 the built fog record, +0x14C fog on, +0x150 / +0x154 fog near / far, +0x158 fog colour word,
// +0x30 ambient (r, g, b floats, 1.0 = 0x7F), +0x3C / +0x48 / +0x54 light directions, +0x60 / +0x6C /
// +0x78 light colours, +0x88.. a 4x4 matrix (read into the record's +0x38: kind-2 environment maps; set by 801443F0
// from 8013C980), +0xD4 alpha flag, +0xD8 alpha, +0x15C the built alpha record.
#pragma once
#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>

namespace tot {

// 80143820's output (0x6C bytes in the per-frame buffer 8040ACF0).
struct NuLightRecord {
  GXColor ambient{};      // +0x00
  std::uint32_t mask = 0; // +0x04: bit i = light i on (GX_LIGHT0 / 1 / 2 = 1 / 2 / 4)
  struct Light {
    GXColor color{};      // +0x08 / +0x18 / +0x28
    float pos[3]{};       // +0x0C / +0x1C / +0x2C: view rotation x direction x 100000
  } light[3];
  Mtx env{};              // +0x38: rows from the state's +0x88 matrix (transposed)
  GXColor env_color{};    // +0x68
};

// The 0xA6 command's record (80143F1C's fog part, 0x18 bytes): GX fog arguments. Type 6 (GX_FOG_PERSP_REVEXP)
// when the state's fog is on, else 0 (the rest left as it was: zero here); start = the fog near, end = the fog
// far / (the colour word's top byte / 255 x 1.0), the projection's near / far (DAT_8040AD5C / 58, LSW1 800234A8), the
// colour = the word's bytes 2nd / 3rd / 4th and 0xFF.
struct NuFogRecord {
  std::uint32_t type = 0;  // +0x00
  float start = 0.0f;      // +0x04
  float end = 0.0f;        // +0x08
  float near_z = 0.0f;     // +0x0C
  float far_z = 0.0f;      // +0x10
  GXColor color{};         // +0x14
};

// The 0xA5 command's record (80143F1C's third part): {flag byte, alpha}.
struct NuAlphaRecord {
  std::uint8_t flag = 0;  // +0
  float alpha = 255.0f;   // +4
};

struct NuRenderState {
  std::uint16_t alpha_id = 0xFFFF;   // +0x1E
  std::int32_t version = -1;         // +0x20
  std::uint16_t light_id = 0xFFFF;   // +0x24
  std::uint16_t camera_id = 0xFFFF;  // +0x26 (no camera changes are ported: stays as reset)
  std::uint16_t fog_id = 0xFFFF;     // +0x28 (no fog changes are ported: stays as reset)
  const NuLightRecord* record = nullptr;  // +0x2C
  float ambient[3]{};                // +0x30
  float dir[3][3]{};                 // +0x3C / +0x48 / +0x54
  float color[3][3]{};               // +0x60 / +0x6C / +0x78
  float env[4][4]{};                 // +0x88..+0xC4
  float env_color[3]{};              // +0xC8
  std::uint32_t alpha_flag = 0;      // +0xD4
  float alpha = 0.0f;                // +0xD8
  const NuFogRecord* fog_record = nullptr;  // +0x148
  std::uint32_t fog_on = 0;          // +0x14C
  float fog_near = 0.0f;             // +0x150
  float fog_far = 0.0f;              // +0x154
  std::uint32_t fog_color = 0;       // +0x158 (a << 24 | b << 16 | g << 8 | r as LSW1 800A039C packs it)
  const NuAlphaRecord* alpha_record = nullptr;  // +0x15C
};

// LSW1 803127F0: the global render state.
NuRenderState& NuRenderStateGlobal();
// 80144284: reset the ids (start of the game).
void NuRenderStateInit();
// 80144110: three directional lights (direction, colour each; colour 1.0 = 0x7F).
void NuLightSetDirectional(const float d1[3], const float c1[3], const float d2[3], const float c2[3],
                           const float d3[3], const float c3[3]);
// 801441B8: the ambient colour.
void NuLightSetAmbient(const float c[3]);
// 801443F0: the environment matrix (state +0x88, 4x4) and colour (+0xC8) for texgen kind 2.
void NuLightSetEnv(const float m[4][4], const float c[3]);
// 8013C980: the environment matrix from the light direction (DAT_LSW1 801B18B8, kept when dir is null) and the
// frame camera (LSW1 80313268: camera to world, Nu rows); colour DAT_LSW1 801B18C4 (kept when null).
void NuLightEnvUpdate(const float cam[4][4], const float* dir, const float* col);
// LSW1 8002DBA8: the alpha of following instances (flag, alpha; 801230AC passes DAT_80407BAC / BB0).
void NuRenderStateSetAlpha(float alpha, std::uint32_t flag);
// 801442AC: a scene's copy of the global state (its records cleared).
void NuRenderStateSnapshot(NuRenderState& to);
// LSW1 8002DBE4: after the dynamic lists are hooked in: the copy's records cleared and the global ids reset.
void NuRenderStateFrameReset(NuRenderState& snapshot);

// 80143820: the state's light record, built once per state change (per-frame storage).
const NuLightRecord* NuLightRecordOf(NuRenderState& s);
// 80143F1C's alpha part: the state's alpha record (per-frame storage).
const NuAlphaRecord* NuAlphaRecordOf(NuRenderState& s);
// 80143F1C's fog part: the state's fog record (per-frame storage), with the projection's near / far.
const NuFogRecord* NuFogRecordOf(NuRenderState& s, float proj_near, float proj_far);
// 80144310: the global state's fog on / off (+0x14C; the record dropped, fog id and version + 1).
void NuFogEnable(std::uint32_t on);
// LSW1 8002DD28: the global state's fog near / far / colour (the record dropped, fog id and version + 1).
void NuFogSet(float near_v, float far_v, std::uint32_t color);
// LSW1 8002823C: the frame's fog (DAT_8040AD8C / 90 / 94 kept): on (80144310(1) + LSW1 8002DD28) when the colour word is
// not 0 and neither distance is 0.0 (DAT_LSW1 80191850), else 80144310(0).
void NuRndrFog(float near_v, float far_v, std::uint32_t color);
// LSW1 80033E9C: the 0xA6 command stores its record in DAT_8040A3B0, which nothing reads in this build (the GX fog
// stays as 80148944 set it: off).
void NuFogUse(const NuFogRecord* rec);
// 80149C78 (from 80145F8C, TOT): the fog record in use set as GX fog; additive = the material's alpha mode is 2
// (black fog).
void NuFogApply(bool additive);
void NuFogMaterialChanged();
// Port helper: the view (LSW1 80340404) whose rotation turns light directions into view space (LSW1 80340434).
void NuLightSetView(const Mtx view);
// Port helper: the per-frame buffer's records are released (8040ACF0 reset at the end of the frame).
void NuLightFrameEnd();

// LSW1 80033E94: the LIGHTS command (the current record, DAT_8040ADB4).
void NuLightUse(const NuLightRecord* rec);
const NuLightRecord* NuLightCurrent();
// 80149AE8 (from 80145F8C): load the current record's lights when it changed since the last bind
// (DAT_8040A3A8), and for a lit material's channel turn GX lighting on with the record's ambient.
void NuLightApply(bool lit_channel, GXColorSrc mat_src);
// Port helper (the missing-colour emulation in NuGeomDraw): the lit colour channel again with another
// material colour source (the applied record's mask and ambient).
void NuLightChanSource(GXColorSrc mat_src);
// 80148AFC's part: binding a material makes the next geometry load the lights again.
void NuLightForget();

}  // namespace tot
