#pragma once
// The path-connection controllers (world +0x570): a level script's CnxController (80133AD8) ties one path link's
// flags to a scene special's animation frame or a minicut's frame. Pool 8012CA84 / reset 8012CB04, create 8012BD1C,
// frames 8012CBA8, update 8012BF24 (from the game update 8009FB78 after the turrets).
#include "nu2/nuspecial.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lsw {

struct AiSys;
struct NuGCutInstance;

// A controller (0xA8 bytes).
struct PathCnxCtrl {
  int path = -1, link = -1;          // +0x08: the AiLink (path + link index here)
  NuSpecial sp;                      // +0x0C..+0x14: "obj=" (80012D00 in the world scene)
  NuGCutInstance* cut = nullptr;     // +0x18: "cutscene=" (8011EBF4's instance)
  std::uint32_t on = 0, off = 0;     // +0x1C / +0x20: the link flags set when on / when off
  std::uint32_t frames[32] = {};     // +0x24..+0xA3: 1024 frame bits (frame i: word i % 32, bit i / 32)
  std::uint32_t flags = 0;           // +0xA4: bit 31 the link's direction word (1: +8, 0: +4), 0x40000000 bothways,
                                     //   0x20000000 CheckVisible, 0x10000000 on's obstacle value, 0x08000000 off's
};

// The pool (0x18 bytes: +0 count, +4 records, +8 free list, +0x10 used list).
struct PathCnxPool {
  int count = 0;
  std::vector<PathCnxCtrl> recs;
  std::vector<int> free_list, used;  // in list order (80007610 appends, 800076C4 the head)
};

// 8012CA84(ai, alloc, count): the pool, reset (800CAEC0 after the .ai2 load: count 0x20).
std::shared_ptr<PathCnxPool> PathCnxPoolCreate(int count);
// 8012CB04: every record cleared and on the free list (AISysModeStart 8012C884).
void PathCnxPoolReset(PathCnxPool* p);
// 8012BD1C AIPathCnxControllerCreate(pool, aisys, path, from, to, obj, cutscene): path -1 = the current one.
PathCnxCtrl* AIPathCnxControllerCreate(PathCnxPool* p, AiSys* s, int path, const char* from, const char* to,
                                       const char* obj, const char* cut);
// 8012CBA8(ctrl, a, b): frames a..b on (-1: the last frame).
void PathCnxSetFrames(PathCnxCtrl* c, int a, int b);
// 8012BF24: each used controller sets its link's flags by the frame.
void PathCnxUpdate(PathCnxPool* p, AiSys* s);
// 8008A6D4(ai, path, from, to, &dir): the link (index in the path) out of node "from" to node "to" (names exact,
// case folded; path -1 = the current one), -1 none; dir 1 when "to" is the link's +0, 0 when its +1.
int AIPathFindLink(AiSys* s, int path, const char* from, const char* to, int* dir);
// The object controllers (world +0x574, gameobstacle.c): a level script's ObjectController (80133EB0) shows / hides
// up to 16 scene specials by a "controller=" special's animation frame. Pool 80108AAC / reset 80108B3C, create
// 80108BE0, release 80108CCC, frames 80108D2C, update 8010859C. No level script on the disc uses ObjectController:
// the pool is made for every level and stays empty.
struct ObjCtrl {  // 0x160 bytes
  NuSpecial ctrl;                    // +0x08..+0x10: "controller=" (80012D00 in the pool's scene)
  int count = 0;                     // +0x14: specials in use
  NuSpecial objs[16];                // +0x18..+0xD7 (0xC each)
  std::uint16_t on = 0, off = 0;     // +0xD8 / +0xDA: bit i = objs[i] shown when the frame bit is on / off
  std::uint32_t frames[32] = {};     // +0xDC..+0x15B: 1024 frame bits (frame i: word i % 32, bit i / 32)
  std::uint32_t flags = 0;           // +0x15C: bit 31 CheckVisible
};
struct ObjCtrlPool {  // 0x1C bytes: +0 count, +4 records, +8 free list, +0x10 used list, +0x18 the scene
  int count = 0;
  std::vector<ObjCtrl> recs;
  std::vector<int> free_list, used;
  NuGScn* scene = nullptr;
};
// 80108AAC(ai, alloc, scene, count) (800CAEC0: world +0x1C0, 0x10) -> world +0x574. No scene: no records.
std::shared_ptr<ObjCtrlPool> ObjCtrlPoolCreate(NuGScn* scene, int count);
// 80108B3C: lists and records cleared, every record on the free list.
void ObjCtrlPoolReset(ObjCtrlPool* p);
// 80108BE0 ObjectControllerCreate(pool, name): a free record moved to the used list with the special "name"; none
// found: released again (80108CCC), null.
ObjCtrl* ObjectControllerCreate(ObjCtrlPool* p, const char* name);
// 80108D2C(ctrl, a, b): frames a..b on (a < 1 -> 1, b at most 0x400).
void ObjCtrlSetFrames(ObjCtrl* c, int a, int b);
// 8010859C: each used controller shows / hides its specials by its frame.
void ObjCtrlUpdate(ObjCtrlPool* p);
// 8013392C: a flag name's link bit (exact, case folded), 0 none.
std::uint32_t PathCnxFlag(const char* name);

}  // namespace lsw
