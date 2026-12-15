// The level config's effects ("rippleeffects_start" .. "rippleeffects_end") and the effect pool DAT_804098D8
// (port). Ripples and force-field sparks: flat quads (a diamond strip) that grow and fade on a surface.
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct NuMtl;

// A world +0x758 entry (0x2C bytes in the original).
struct LevelEffect {
  std::uint8_t start_colour[4] = {0x40, 0x40, 0x40, 0xFF};  // +0x00 RGBA
  std::uint8_t end_colour[4] = {0, 0, 0, 0};                 // +0x04
  float life = 2.0f;                                         // +0x08 (DAT_801ABD30)
  float start_radius = 0.0f;                                 // +0x0C (DAT_801ABD34)
  float end_radius = 1.0f;                                   // +0x10 (DAT_801ABD38)
  char texture[16] = {};                                     // +0x14 (at most 15 characters)
  NuMtl* mtl = nullptr;                                      // +0x28 (0: no texture)
};

// 801409B4 (800CA018, once): the pool of 0x40 instances.
void EffectsBootLoad();
// 80118E74 (WorldLoad): the config's entries into the world (+0x758 / +0x75C), their materials (8010B7D8).
void EffectsConfigure(LevelWorld& w);
// The world has entries (+0x758 != 0).
bool LevelEffectsPresent();
// The world's entry for an effect type (DAT_8040B1A0[type]: 0 WATEREFFECT, 1 FORCEFIELD), null without entries or when the
// table names an entry past the count (the original would read past them).
const LevelEffect* LevelEffectOfType(int type);
// 8010B940: the matrix of a quad on a surface: RotX(pitch) x RotY(yaw) of the normal (800CFE08), at pos.
void EffectMatrix(float m[4][4], const float normal[3], const float pos[3]);
// 80141158: one instance into the pool (scales start / end, duration, delay, the matrix, the colours as RGBA
// bytes, flags 1 scale / 2 alpha / 4 RGB / 8 velocity, the material, the velocity or null).
void EffectAdd(float scale0, float scale1, float duration, float delay, const float m[4][4],
               const std::uint8_t col0[4], const std::uint8_t col1[4], std::uint16_t flags, NuMtl* mtl,
               const float vel[3]);
// 80140ACC (the game update, every frame): time, the lerps, the expired ones back to the free list.
void EffectsUpdate();
// 801410F4 (the main loop's draw, after 80060F58(.., 1)): every instance (80140E78).
void EffectsDraw();
void EffectsWorldSwitch(int from, int to);

}  // namespace lsw
