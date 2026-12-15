// The ".obj" objects (80068F14 / 80066524): see obj_effects.cpp. Never loaded in the shipped data.
#pragma once

namespace lsw {

struct LevelWorld;
struct NuGScn;

// 800698B8: every object free (-1), count 0.
void ObjReset();
// 800A1DF4 (from 800CAEC0): reset, then "<base>.obj" with level flag 0x8000 (never set: a stub).
void ObjLevelLoad(const LevelWorld& w);
// 800CB8F0's 800698B0 / 80066474 / 80066290: the scene (twice).
void ObjWorldStart(const NuGScn* scene);
// 80066524 (8009FB78 with 1.0, 800CB8F0 with 0.0): the contact record taken, objects updated, clock + dt.
void ObjUpdate(float dt);

}  // namespace lsw
