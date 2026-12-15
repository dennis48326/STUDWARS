// nu2api nucore/ngc/ngcapi.c (port): the console reset machine (DAT_804080F8), ticked at the frame's end
// (80038210 from 80036858).
//
// States: 0 none; 1 / 2 the reset button held / let go (from the periodic alarm 800385D4: OSGetResetButtonState);
// 3 the hot reset (OSResetSystem(0 or the boot flag, 0, 0)); 4 / 5 / 6 the reset to the console's menu, asked by
// 800385A4 (the boot card menu's "Manage Memory Card"): 4 waits out DAT_804080F4 (0.25 s after a card mount,
// 4 s after a card write, else 0), 5 fades: DAT_804080FC += 0.02 / 0.04 / 0.06 a frame (one / two / more
// retraces) up to 1.0, the screen's black quad at that alpha (8003735C -> DAT_80407F78, drawn by 80035A24) and the
// master volume DAT_804082AC = 1 - fade; then 6 (3 from state 2): OSResetSystem(1, 0, 1), the IPL's menu.
// While the machine runs (800385BC) the pads read as connected with nothing pressed and the motors stop hard
// (800340E0), and the sound loads skip their work (80044400 / 800450C0).
//
// PORT: there is no reset button (states 1-3 never start) and no console menu to reset into: state 6 ends the run.
#pragma once

namespace lsw {

// 800385A4: the reset to the console's menu asked (DAT_804080F8 = 4 when it is 0).
void NuResetToMenu();
// 800385BC: the machine is running (DAT_804080F8 != 0).
bool NuResetActive();
// DAT_804082AC: the master volume factor (1 - the fade; 1 until a reset to the menu fades).
float NuResetVolume();
// 80035A24 (from 80036858): the black quad over the frame at alpha DAT_80407F78 x 255, when above 0.
void NuResetFadeDraw();
// 80038210 (the end of 80036858): one step. False once the console would reset (the run ends).
bool NuResetTick(int retraces, int card_mount_busy, int card_write_busy);

}  // namespace lsw
