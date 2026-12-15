// nu2api nu3d/nuspecial.c: special objects (port). A special is a named instance of a scene that the
// game draws itself (a logo, a door, a pick-up place) instead of the scene draw doing it. The handle is
// the original's 0xC-byte record {scene, -> object (non-display scenes), -> instance (display scenes)}.
#pragma once
#include <cstdint>

namespace lsw {

struct NuGScn;

struct NuSpecial {
  NuGScn* scene = nullptr;
  std::uint8_t* inst = nullptr;  // +8: the 0xD0 instance record in the display scene (PSID +0x70)
};

// 80012D00 NuSpecialFind: the special with this name (case folded) in the scene; false (and an empty
// handle) when none. warn: the "Unable to find special" message.
bool NuSpecialFind(NuGScn* scene, NuSpecial* sp, const char* name, int warn);
// 80012E94 NuSpecialFindMulti: up to max specials whose names hold the text (80007CA8: case folded, anywhere), in
// scene order; returns how many.
int NuSpecialFindMulti(NuGScn* scene, NuSpecial* out, const char* text, int max);
// 800130F4: the handle holds a special.
bool NuSpecialExists(const NuSpecial* sp);
// 8001384C: the special's animation record (display scenes: instance +0xC4), null when none.
struct NuInstAnim;
NuInstAnim* NuSpecialAnim(const NuSpecial& sp);
// 80013618: the special's model-space box (display scenes: instance +0x80..+0x88 / +0x90..+0x98).
void NuSpecialBox(const NuSpecial& sp, float lo[3], float hi[3]);
// 80013764: the special's radius (display scenes: the length of instance +0xA0..+0xA8 plus +0xAC).
float NuSpecialRadius(const NuSpecial& sp);
// 800133FC: the special's Nu matrix (instance +0x40; +0xC4, the animated copy, is not ported).
void NuSpecialMatrix(const NuSpecial& sp, float m[4][4]);
// 800133E4: the special's record (display scenes: the instance), read as its base matrix (instance +0x00, the
// pose at load; the turrets turn from it).
void NuSpecialBaseMatrix(const NuSpecial& sp, float m[4][4]);
// The instance's own matrix (+0x40) written (the original writes through 800133FC's pointer).
void NuSpecialSetMatrix(NuSpecial& sp, const float m[4][4]);
// 80013380's position written: the animation record's translation (+0xC4's +0x30) when the instance has one, else
// the instance's +0x30 (its load matrix's translation row).
void NuSpecialSetTranslation(NuSpecial& sp, const float p[3]);
// 80013380 read: that position (0, 0, 0 with no instance).
void NuSpecialTranslation(const NuSpecial& sp, float p[3]);
// 800132C8 / 80013268: the instance's +0xB8 bit 0x80 (set by the door update while a part animates).
bool NuSpecialMoving(const NuSpecial& sp);
void NuSpecialSetMoving(NuSpecial& sp, int moving);
// 800135B0: the special's terrain platform (display scenes: instance +0xC0), -1 when none.
int NuSpecialPlatform(const NuSpecial& sp);
// 80013200: drawn by the scene's own render (instance +0xB8 bit 2) or not.
void NuSpecialSetVisible(NuSpecial& sp, int visible);
// 80013580: the special's name (instance +0xB4), null without one.
const char* NuSpecialName(const NuSpecial& sp);
// 800131B8: drawn by the scene's own render (instance +0xB8 bit 2); false without a special.
// 80013890: the two handles hold the same special (the same instance, not null).
bool NuSpecialSame(const NuSpecial& a, const NuSpecial& b);
// 8012A3F4's last part: another drawn instance of the scene (instance +0xB8 bit 2) at exactly the special's position
// (+0x70..+0x78: each |difference| <= DAT_804099C4, which is 0 and never written); sp takes it. False when none.
bool NuSpecialDrawnAtSamePlace(NuGScn* scene, NuSpecial& sp);
bool NuSpecialVisible(const NuSpecial& sp);
// 800272A0: draw the special at a Nu matrix this frame with an alpha (below 1.0: through the instance
// alpha, 80013184).
void NuSpecialDrawAlpha(float alpha, const NuSpecial& sp, const float m[4][4]);
// 80013070: draw the special at a Nu matrix this frame; 1 when it is in view (800119C8), 0 none / culled.
int NuSpecialDraw(const NuSpecial& sp, const float m[4][4]);

}  // namespace lsw
