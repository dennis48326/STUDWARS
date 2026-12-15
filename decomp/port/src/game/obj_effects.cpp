// The ".obj" objects (80068F14 loader, 80066524 update; table reset 800698B8, scene 800698B0): effects and
// sounds tied to the level scene's instances, a second system beside the .anm effects (80064E6C, part 49).
// A level loads "<base>.obj" only with level flag 0x8000, which only the level config keyword ".obj" sets
// (8011AFA4, table 801DED90). No level .txt on the disc has it and the disc has no .obj file, so the loader
// and the per-object work never run in the shipped game; what runs every frame is ported: the table stays
// free, the terrain's contact record is consumed (8005A7A4) and the clock DAT_804085D0 advances.
// The format and the per-object update are mapped in docs/stage6.md (part 52).
#include "game/obj_effects.hpp"

#include "game/level.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"

#include <cstdint>

namespace lsw {

namespace {

constexpr int kObjects = 0x40;
// DAT_80399DAC (64 x 0x50): +0x40 (short) the instance's special, -1 = free. DAT_8039B1AC (64 x 0x3EC):
// +0 the scene instance (80069900 by name), -1 = none.
std::int16_t g_special[kObjects];
std::int32_t g_instance[kObjects];
int g_count = 0;                  // DAT_8040AEDC
float g_clock = 0.0f;             // DAT_804085D0
const NuGScn* g_scene = nullptr;  // DAT_804085C0
const NuGScn* g_anm_scene = nullptr;  // DAT_80408488 (80066474; read by 80065820, not ported)

}  // namespace

void ObjReset() {  // 800698B8
  for (int i = 0; i < kObjects; ++i) g_instance[i] = -1, g_special[i] = -1;
  g_count = 0;
}

void ObjLevelLoad(const LevelWorld& w) {  // 800A1DF4
  ObjReset();
  // "%s.obj" (8019EAAC) with the level's base name (+0x80), when it opens (8000A3D0).
  if (w.flags & 0x8000)
    stub_hit(0x80068F14, ".obj objects (level config keyword \".obj\"; none in the shipped data)");
}

void ObjWorldStart(const NuGScn* scene) {  // 800698B0, 80066474, 80066290 (empty)
  g_scene = scene;
  g_anm_scene = scene;
  // (80066484: DAT_80408490 = world +0x1C4, the terrain; no reader is ported.)
}

void ObjUpdate(float dt) {  // 80066524
  float pos[3];
  unsigned a = 0, b = 0;
  const int contact = TerrainTakeContact(pos, &a, &b);  // 8005A7A4 (modes 7 / 8 / 9 compare it)
  (void)contact;
  for (int i = 0; i < kObjects; ++i)
    if (g_special[i] != -1) stub_hit(0x80066524, ".obj object update (never loaded in the shipped data)");
  g_clock += dt;
}

}  // namespace lsw
