// See nupad.hpp.
#include "nu2/nupad.hpp"
#include "platform/pc_gfx.hpp"

#include "nu2/ngc_reset.hpp"

#include "platform/pad_input.hpp"
#include "platform/pc_frame.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace lsw {

float ScriptRand01();  // 8000C038 (game/aiscript.cpp: the shared seed DAT_80407B40)

namespace {

PADStatus g_status[PAD_CHANMAX];  // 802292C0
int g_port[2] = {-1, -1};         // DAT_8040A3C4 / 8040A3C8
std::uint32_t g_connected = 0;    // DAT_80407F40: bit 0x80000000 >> port
NuPad g_pads[2] = {NuPad{0}, NuPad{1}};

std::uint32_t port_bit(int port) { return 0x80000000u >> port; }

struct Motor {
  bool allowed = false;     // +0x2F0
  int state = 0;            // +0x300
  float sustain = 0.0f;     // +0x310
  float fade_len = 0.0f;    // +0x320
  float fade = 0.0f;        // +0x330
  std::uint32_t mask = 0;   // +0x340
  int run = 0;              // +0x350
  int cool = 0;             // +0x360
};
Motor g_motor[PAD_CHANMAX];
std::uint32_t g_tick = 0;        // DAT_80407F3C
bool g_rumble = true;            // DAT_80407F30
bool g_rumble_pad[2] = {1, 1};   // DAT_80407F34 / 80407F38
constexpr std::uint32_t kEvery = 3;  // DAT_80407F4C
constexpr int kRunMax = 600;         // DAT_80407F44
constexpr int kRest = 300;           // DAT_80407F48

bool trace_rumble() {  // (trace not in the original)
  static const bool on = std::getenv("LSW_TRACE_RUMBLE") != nullptr;
  return on;
}

void motor(int ch, std::uint32_t cmd) {  // PADControlMotor (aurora; nothing to drive headless)
  static std::uint32_t last[PAD_CHANMAX] = {2, 2, 2, 2};
  if (trace_rumble() && last[ch] != cmd)
    std::fprintf(stderr, "[rumble] tick %u port %d motor %s\n", g_tick, ch, cmd == 1 ? "on" : "off");
  last[ch] = cmd;
  if (!PcHeadless()) PADControlMotor(ch, cmd);
}

// 800340E0's motor part, after the read.
void motors() {
  for (Motor& m : g_motor) {  // the rest after a long run
    if (m.state == 0) m.run = 0;
    else if (m.state < 4) ++m.run;
    if (kRunMax < m.run) m.run = 0, m.cool = kRest;
    if (m.cool) m.state = 4, --m.cool;
  }
  // (step: 1/60 s at one retrace a frame (DAT_8040A3F0), 1/30 at two, else 0.05; the port runs at 60.)
  const float step = 1.0f / 60.0f;
  for (int ch = 0; ch < PAD_CHANMAX; ++ch) {
    Motor& m = g_motor[ch];
    if (m.state == 0) continue;
    if (!m.allowed) m.state = 0;
    const bool pattern = (g_tick & m.mask) % kEvery == 0;
    switch (m.state) {
      case 1:
        motor(ch, PAD_MOTOR_RUMBLE);
        m.state = 2;
        break;
      case 2:
        if (0.0f <= m.sustain) {
          motor(ch, pattern ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
          m.sustain -= step;
          if (m.sustain < 0.0f) m.sustain = 0.0f, m.state = 3;
        } else {  // held at a level (80034A9C)
          motor(ch, !pattern || m.fade <= ScriptRand01() ? PAD_MOTOR_STOP : PAD_MOTOR_RUMBLE);
        }
        break;
      case 3:
        if (m.fade_len == 0.0f) {
          motor(ch, g_tick % kEvery != 0 || 0.0f <= ScriptRand01() ? PAD_MOTOR_STOP : PAD_MOTOR_RUMBLE);
        } else {
          motor(ch, pattern && ScriptRand01() < m.fade / m.fade_len ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
        }
        m.fade -= step;
        if (m.fade < 0.0f) m.fade = 0.0f, m.state = 4;
        break;
      case 4:
        motor(ch, PAD_MOTOR_STOP);
        m.state = 0;
        break;
    }
  }
  ++g_tick;
}

// fn_80034BB8: the port's buttons masked by table 801B1CF8[n].
bool button(int pad, int n) {
  static const std::uint16_t kMask[12] = {0x1000, 0x10, 0x8, 0x4, 0x1, 0x2, 0x100, 0x200, 0x400, 0x800, 0x40, 0x20};
  if (g_port[pad] == -1) return false;
  return (g_status[g_port[pad]].button & kMask[n]) != 0;
}

float clamp1(float v) { return std::min(1.0f, std::max(-1.0f, v)); }

}  // namespace

void NuPadRead() {  // 800340E0
  if (NuResetActive()) {  // 800385BC: the status words zeroed (connected, nothing held), every motor stopped hard
    for (PADStatus& s : g_status) s = PADStatus{};
    for (int ch = 0; ch < PAD_CHANMAX; ++ch) motor(ch, PAD_MOTOR_STOP_HARD);
  } else {
    PcPadRead(g_status);
  }
  for (int i = 0; i < PAD_CHANMAX; ++i) {
    const std::int8_t err = g_status[i].err;
    if (err == PAD_ERR_NOT_READY) continue;  // -2: unchanged
    if (err == PAD_ERR_NONE || err == PAD_ERR_TRANSFER) g_connected |= port_bit(i);
    else g_connected &= ~port_bit(i);  // -1: no controller (the original also PADResets it)
  }
  for (int pad = 0; pad < 2; ++pad) {
    int& p = g_port[pad];
    if (p != -1 && !(g_connected & port_bit(p))) p = -1;
    if (p == -1)
      for (int i = 0; i < PAD_CHANMAX; ++i)
        if ((g_connected & port_bit(i)) && i != g_port[1 - pad]) {
          p = i;
          break;
        }
  }
  // +0x2F0: the original asks SIGetType for a standard controller (0x09000000); here a port that reads.
  // (The same early-out for some video / card states (DAT_80407B00 4..6 or 0xB, DAT_80408350 4..6 or 0xB) is not
  // modelled: the port has no such states.)
  for (int i = 0; i < PAD_CHANMAX; ++i) g_motor[i].allowed = g_status[i].err == PAD_ERR_NONE;
  // (One motor step a retrace: PC, above 60 frames a second a frame may stand for none or several, pc_gfx.hpp.)
  for (int r = 0; r < PcRetraces(); ++r) motors();
}

bool NuPadConnected(int pad) { return g_port[pad] != -1; }  // fn_80034B98

bool NuPadUpdate(NuPad* p) {  // 800395E8
  if (!p) return false;
  p->lx = p->ly = p->rx = p->ry = 0x7F;
  p->trig_l = p->trig_r = 0;
  std::uint32_t held = 0;
  if (NuPadConnected(p->port)) {
    if (button(p->port, 0)) held |= 0x4000;  // Start
    if (button(p->port, 1)) held |= 0x8000;  // Z
    if (button(p->port, 2)) held |= 1;       // up
    if (button(p->port, 5)) held |= 8;       // right
    if (button(p->port, 3)) held |= 2;       // down
    if (button(p->port, 4)) held |= 4;       // left
    if (button(p->port, 6)) held |= 0x20;    // A
    if (button(p->port, 7)) held |= 0x40;    // B
    if (button(p->port, 8)) held |= 0x80;    // X
    if (button(p->port, 9)) held |= 0x10;    // Y
    const PADStatus& s = g_status[g_port[p->port]];
    p->trig_l = std::uint8_t(int(s.triggerLeft / 255.0f * 127.0f));    // fn_80034EFC x 127
    p->trig_r = std::uint8_t(int(s.triggerRight / 255.0f * 127.0f));   // fn_80034F68 x 127
    if (p->trig_l > 10) held |= 0x100 | 0x200;  // (0x200 / 0x800: DAT_80408104 = 0)
    if (p->trig_r > 10) held |= 0x400 | 0x800;
    p->lx = std::uint8_t(int(clamp1(s.stickX * 1.25f / 65.0f) * 127.0f + 127.0f));       // fn_80034C5C
    p->ly = std::uint8_t(int(127.0f - clamp1(s.stickY * 1.25f / 65.0f) * 127.0f));       // fn_80034D04
    p->rx = std::uint8_t(int(clamp1(s.substickX * 1.25f / 43.8f) * 127.0f + 127.0f));    // fn_80034DAC
    p->ry = std::uint8_t(int(127.0f - clamp1(s.substickY * 1.25f / 43.8f) * 127.0f));    // fn_80034E54
  }
  const std::uint32_t changed = held ^ p->prev;
  p->pressed = held & changed;
  p->released = p->prev & changed;
  p->prev = held;
  p->held = held;
  // (The analog values at +0x20.. (stick floats with dead zones) are not ported: no reader yet.)
  return NuPadConnected(p->port);
}

NuPad* NuPadGet(int pad) { return pad == 0 || pad == 1 ? &g_pads[pad] : nullptr; }

void NuPadRumble(int pad, float sustain, float fade) {  // 80034FD4
  if (pad < 0 || pad > 1) return;
  const int ch = g_port[pad];
  if (ch == -1 || !g_rumble || !g_rumble_pad[pad]) return;
  Motor& m = g_motor[ch];
  m.state = 1, m.mask = 0xFF, m.sustain = sustain, m.fade_len = m.fade = fade;
  if (trace_rumble()) std::fprintf(stderr, "[rumble] pad %d: %.2f s + fade %.2f s\n", pad, sustain, fade);
}

void NuPadRumbleLevel(float level, int pad) {  // 80034A9C
  if (pad < 0 || pad > 1) return;
  const int ch = g_port[pad];
  if (ch == -1) return;
  Motor& m = g_motor[ch];
  if (0.01f <= level) {  // DAT_80192440
    if (m.state == 2) {
      m.fade = level;
    } else {
      m.mask = 0, m.state = 1, m.sustain = -1.0f, m.fade_len = m.fade = level;
      if (trace_rumble()) std::fprintf(stderr, "[rumble] pad %d: level %.2f\n", pad, level);
    }
  } else if (m.state != 0 && m.state != 4) {
    m.mask = 0xFF, m.state = 4, m.sustain = m.fade_len = m.fade = 0.0f;
  }
}

void NuPadRumbleStop(int pad) {  // 80035050
  if (pad < 0 || pad > 1) return;
  const int ch = g_port[pad];
  if (ch == -1) return;
  Motor& m = g_motor[ch];
  m.state = 4, m.mask = 0xFF, m.sustain = m.fade_len = m.fade = 0.0f;
}

void NuPadRumbleStopAll() {  // 80044FD4
  NuPadRumbleStop(0);
  NuPadRumbleStop(1);
}

void NuPadRumbleEnable(bool on) { g_rumble = on; }  // 800451B4

void NuPadRumblePads(bool pad0, bool pad1) {  // 80044F6C
  if (!pad0) NuPadRumbleStop(0);
  g_rumble_pad[0] = pad0;
  if (!pad1) NuPadRumbleStop(1);
  g_rumble_pad[1] = pad1;
}

void NuSoundRumble(float sustain, float fade, const NuPad* p) {  // 80044F28
  if (p && (0.0f < sustain || 0.0f < fade)) NuPadRumble(p->port, sustain, fade);
}

}  // namespace lsw
