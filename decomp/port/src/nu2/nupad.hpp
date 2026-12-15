// nu2api nucore/ngc/nupad_ngc.c (port): the controllers as the game sees them.
//
// 800340E0 reads the SDK pads once a frame (PADRead into 802292C0, 12 bytes per port) and keeps two logical
// pads (DAT_8040A3C4 / 8040A3C8): each the first connected port the other doesn't hold, dropped when its port
// goes. 800395E8 then turns a logical pad's port into the Nu pad record (the PS2-style button word):
//   +0x5C held, +0x60 the previous frame's, +0x64 pressed (held & ~previous), +0x68 released;
//   bits (table 801B1CF8): Start 0x4000, Z 0x8000, Up 1, Down 2, Left 4, Right 8, A 0x20, B 0x40, X 0x80,
//   Y 0x10, L / R trigger past 10 of 127: 0x100 / 0x400 (and 0x200 / 0x800 unless DAT_80408104);
//   +0x79 / +0x7A main stick x / y and +0x77 / +0x78 C stick as bytes, 127 = centre (x: 127 + 127 v,
//   y: 127 - 127 v; v = stick x 1.25 / 65 (C stick / 43.8), clamped to -1..1).
// Rumble (the rest of 800340E0): a motor record per port (802292F0 + 0x10 x field):
//   +0x2F0 allowed (a standard controller), +0x300 state (0 off, 1 start, 2 run, 3 fade, 4 stop), +0x310 sustain
//   seconds (< 0: hold at a level), +0x320 fade length, +0x330 fade left (or the level), +0x340 pattern mask,
//   +0x350 frames running, +0x360 cool-down frames.
// The motor buzzes on frames where (tick & mask) % 3 == 0 (DAT_80407F3C / 80407F4C); a fade buzzes with the
// chance fade left / fade length. After 600 frames running (DAT_80407F44) a motor rests for 300 (80407F48).
#pragma once
#include <cstdint>

namespace lsw {

struct NuPad {
  int port = 0;                // +0x00: the logical pad (0 / 1)
  std::uint32_t held = 0;      // +0x5C
  std::uint32_t prev = 0;      // +0x60
  std::uint32_t pressed = 0;   // +0x64
  std::uint32_t released = 0;  // +0x68
  // +0x6C: flag word. The hardware init 80038628 clears both records (0x94 bytes at 80289420 / 802894B4) and sets
  // bit 0x20000000 in each; no code clears it (scans for an oris / rlwinm of the bit stored at +0x6C, and the
  // decompile, find only that set), so the game pads' "removed" test 800A1B50 never passes in this build.
  std::uint32_t flags = 0x20000000u;
  std::uint8_t rx = 0x7F, ry = 0x7F, lx = 0x7F, ly = 0x7F;  // +0x77 / +0x78 / +0x79 / +0x7A
  std::uint8_t trig_l = 0, trig_r = 0;                      // +0x83 / +0x84
};

// 800340E0 (the read and the port assignment).
void NuPadRead();
// fn_80034B98: the logical pad has a port.
bool NuPadConnected(int pad);
// 800395E8: refresh the record from its port; false when the pad has no port.
bool NuPadUpdate(NuPad* p);
// The two records the game uses (DAT_80408F68.. from NuInitHardware 80038A98).
NuPad* NuPadGet(int pad);

// 80034FD4: start the logical pad's motor: buzz for `sustain` seconds, then fade out over `fade` (needs the
// global switch DAT_80407F30 and the pad's own, 80407F34 / 38).
void NuPadRumble(int pad, float sustain, float fade);
// 80034A9C: hold the motor at a level 0..1 (the chance of a buzz each frame); below 0.01 stops it.
void NuPadRumbleLevel(float level, int pad);
// 80035050: stop the pad's motor.
void NuPadRumbleStop(int pad);
// 80044FD4 (nusound.c): both pads' motors stopped (80035050(0), 80035050(1)).
void NuPadRumbleStopAll();
// 800451B4: the global switch.
void NuPadRumbleEnable(bool on);
// 80044F6C: the per-pad switches (pad 0 / 1; turning one off stops it).
void NuPadRumblePads(bool pad0, bool pad1);
// 80044F28 (nusound): rumble the Nu pad's motor when sustain or fade is above 0.
void NuSoundRumble(float sustain, float fade, const NuPad* p);

}  // namespace lsw
