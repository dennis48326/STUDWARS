// The PC's controllers: aurora's PAD (SDL gamepads by aurora's GameCube mapping, plus keyboard defaults for
// port 1) stands in for the SDK's PAD on the console. The game reads them through nupad (800340E0).
//
// Keyboard (port 1): arrows = d-pad, WASD = stick, IJKL = C stick, Space / Enter = A, Backspace = B, E = X,
// R = Y, Tab = Z, Escape = Start, Q / F = L / R.
//
// LSW_PAD_TEST="<frame>:<buttons>[,...]" (tests, headless too): from that frame (counted in pad reads) port 1
// holds the given buttons for 2 reads ("A", "B", "X", "Y", "Z", "START", "UP", "DOWN", "LEFT", "RIGHT", joined
// with '+', or a hex mask). LSW_STICK_TEST="<from>-<to>:<x>,<y>[;...]": port 1's main stick held at x, y
// (-1..1, y up) for reads from..to-1.
#pragma once
#include <dolphin/pad.h>

namespace lsw {

void PcPadInit();
// PADRead + PADClamp into out[4] (headless: no pads, only LSW_PAD_TEST).
void PcPadRead(PADStatus out[4]);

}  // namespace lsw
