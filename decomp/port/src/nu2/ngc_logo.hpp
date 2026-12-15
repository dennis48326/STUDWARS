// ngc (port): the Nintendo logo shown while the sound effects load at start-up (80037E1C / 80037FEC / 80038058).
#pragma once

namespace lsw {

// The frame's end the logo's frames call (the game's 80025A70 with the run's frame limit); false = stop.
void NuLogoSetFrame(bool (*frame)());

// 80037E1C, from 8006C748 when Audio\Audio.fpk's size (80003C34) is not 0 (-1 for a missing file counts too) and
// from 80044400 when no pack was loaded (DAT_80408710 0): "stuff\nintendo" (80024DC8: .ctx, into the buffers
// DAT_803407FC / 80342FFC) -> DAT_8040A41C; when above 0 a material (numtl 80024BF0(1): the defaults, then +0xB8 1
// blend, +0xF4 the texture, +0xC0 1 vertex colour, compiled 80024CD4) -> DAT_8040A420, kept for the hold and the fade
// out. Then frames with t from 0 by (2 when the last frame took two retraces (80037220), else 1) x 1/60 (DAT_80192B74):
// alpha min(1.1 t, 1) (DAT_80192B5C) clamped at 0; each frame 800274BC(0), the clear 8002765C(0, 0x100, 0) (colour
// only, black), 80025C38(0x400, 0x64C, 0x2000, 0x10C, (int)(alpha x 255) << 24 | 0xFFFFFF, material) (640 x 224 units
// of 1/16: x 64, y 100.75, 512 x 16.75), 80027564, 80025A70; the frame where t reaches 1 is drawn at 1 and ends it.
void NuLogoFadeIn();
// 80037FEC, from 8006C748 while the loader thread has work (8009D414) after Audio.fpk was queued (8009D320): one frame
// of the logo at full alpha (clear 0x100 colour 0, the quad 0xFFFFFFFF, end, swap).
void NuLogoHold();
// 80038058, from 80044400 / 800450C0 after a sample is loaded once more than 3 s (DAT_801940B0, ticks / (bus / 4))
// passed since 80044400 began loading (DAT_8040A4B4, flag DAT_8040A4B8): "stuff\nintendo" loaded again (its id
// replaces DAT_8040A41C; the material keeps the first), then the fade in's frames with alpha 1 - 1.1 t (DAT_80192B84)
// clamped to 0..1, the material's; afterwards the second texture freed (80024F18) and the material (80024C64).
// Test hook (not in the original): headless runs skip the frames unless LSW_LOGOS=1, as the legal screens.
void NuLogoFadeOut();

}  // namespace lsw
