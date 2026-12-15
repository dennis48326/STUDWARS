// lego: the hint panel (port): the hint texts' records 801DCB5C (16 bytes: s16 text id, u16 flags (bit 0: once only),
// float shown time (+4; 0 = until replaced), float repeat delay (+8), float delay left (+0xC)), the once-only bits
// 803E04A0 (in the progress block, +0x208), the current hint DAT_80409570, its fade DAT_80409578 and shown time
// DAT_8040B1E4. Show 800D875C, hide 800D9A60, update 800D88B8 (from the game update 8009FB78), draw 800D8B70 (from the
// 2D pass 800D8038): the text with its buttons, blue-white pulsing, beside the turning "info" special (0xEB).
#pragma once

namespace lsw {

struct LevelWorld;

// 800D875C(id, force): the hint with this text shown (none: ids past 0x4DF or without text; a hint already shown
// stays). Without force, not a once-only hint already seen nor one still in its repeat delay; a once-only hint is
// marked seen. Its delay starts again; its fade from 0.
void HintShow(int id, bool force);
// 800D9A60: the current hint ends: it fades out over its last 0.5 s (if it has a shown time) and its delay is cleared.
void HintHide();
// 800D8664: HintShow(id, false) would show it.
bool HintCanShow(int id);
// 800D98F0: a once-only hint already seen.
bool HintSeen(int id);
// 800D99C8: a hint marked seen.
void HintMarkSeen(int id);
// 800D99AC: the current hint's text id, -1 for none.
int HintCurrent();
// 800D98B4 (with 800D875C(-1, 0), at the mode start 800B44EC): every delay 0, no current hint.
void HintModeStart();
// 800D88B8: the free-play hint 600, the queued hint 80141DEC, the delays, the fade (to 0 while the minikit count is
// up), the shown time.
void HintUpdate(const LevelWorld& w);
// 80141DEC's queue: DAT_80409AC0 shown after DAT_8040A794 seconds once nothing is shown (8014165C's minikit hints).
void HintQueue(int id, float delay);
// 800D8B70 in the 2D pass (the port's phase 0: the special; 1: the text).
void HintDraw(const LevelWorld& w, int phase);
// The status screen's choice (800DCFC4): the record with this text drawn at an alpha for this call (800D9878 +
// 800D8B70 with DAT_80409570 / DAT_80409578 set around it).
void HintDrawRecord(const LevelWorld& w, int id, float alpha, int phase);

// DAT_80409578 = 0: the hint panel's fade restarted (8009EC80, the pause opened).
void HintAlphaReset();

}  // namespace lsw
