#include "game/music.hpp"

#include "game/gcmem.hpp"
#include "game/sfx.hpp"
#include "nu2/gcutscn.hpp"
#include "nu2/nusound.hpp"
#include "nu2/nusfx.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace lsw {

namespace {

constexpr std::uint32_t kTable = 0x801DD388u;  // {name, 0xEB3, +8 no loop, +0xC volume (0x3FFF), 0} x 0x14
int g_count = 0;                                // DAT_804086E0
// DAT_804086E8 / DAT_804086EC (sound off): 0.
constexpr bool kOff = false;

std::int16_t g_state = 0;     // 801BB44C
std::int16_t g_next = -1;     // 801BB44E (a music waiting for its voice)
std::int16_t g_voice = 0;     // 801BB450 (the current voice)
std::int16_t g_music = -1;    // 801BB452 (the level's music)
std::int16_t g_count1 = 0;    // 801BB454 (frames since the last start)
std::int16_t g_prev = -1;     // 801BB456 (the music faded from)
std::int16_t g_wait = 0;      // 801BB458 (g_next asked for while a start was too recent)
std::int16_t g_stopped = 0;   // 801BB45A (frames the cut has not been playing)
std::int16_t g_started = 0;   // 801BB45C (the voice started last)
std::uint8_t g_cnt[2] = {};   // 801BB45E / 801BB45F (frames before a voice's open is tested)
float g_fade_arg = 0.0f;      // 801BB460
float g_fade = 0.0f;          // 801BB464
const NuGCutInstance* g_inst = nullptr;  // 801BB468

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_MUSIC") != nullptr;
  return t;
}

// An entry's volume (+0xC), read where the original reads it (an index of -1 reads the word before the table).
float vol_of(int id) { return float(gc::load<std::int32_t>(kTable + std::uint32_t(id) * 0x14u + 0xCu)); }

constexpr float kCutScale = 0.8f;   // DAT_80408700
float kMusicScale = 1.0f;  // DAT_804086FC (the music volume: options +3 / 10 x +4 / 10)

void play(int v, int id, unsigned vol, bool held) {  // 80044B7C(v) + 80044668(2, v, 3, id, 6, vol, [0xC], 1)
  NuSoundStreamStop(v);
  NuSoundStreamPlay(v, id, vol, held);
}

}  // namespace

void MusicSetTable() {  // 8006DF1C
  g_count = 0;
  if (!gc::InitMemory()) return;  // (the table is main.dol data)
  std::vector<std::string> names;
  std::vector<bool> loops;
  while (const std::uint32_t name = gc::load<std::uint32_t>(kTable + std::uint32_t(g_count) * 0x14u)) {
    // 8006C748 copies the entry with its name + ".dsp" (801985D8); 80044400 turns an id < 0x1000 into the stream
    // "<name without its last 6 characters>.gcm" ("..._L.dsp" -> ".gcm").
    std::string s = reinterpret_cast<const char*>(gc::host(name, 1));
    s += ".dsp";
    s = s.size() >= 6 ? s.substr(0, s.size() - 6) + ".gcm" : s;
    names.push_back(s);
    loops.push_back(gc::load<std::uint32_t>(kTable + std::uint32_t(g_count) * 0x14u + 8u) == 0);
    ++g_count;
  }
  NuSoundSetStreams(std::move(names), std::move(loops));
}

void MusicNext(int id) {  // 8006C9E0
  if (kOff || id < 0) return;
  const std::int16_t s = std::int16_t(id);
  if (id <= g_count - 1 && g_state == 4 && (g_next != id || g_wait != 0)) {
    g_next = s;
    g_prev = s;
    g_cnt[g_voice] = 0;
    if (g_count1 < 0x40) {
      g_wait = 1;
    } else {
      const int v = 1 - g_voice;
      g_wait = 0;
      play(v, id, 0, true);
      g_started = std::int16_t(v);
      g_count1 = 0;
      g_fade_arg = 0.0f;  // (8019866C)
    }
  }
  if (id <= g_count - 1 && unsigned(g_state - 0xB) < 3 && (g_music != id || g_wait != 0)) {
    g_state = 0xB;
    g_next = s;
    g_music = s;
    g_prev = s;
    g_cnt[g_voice] = 0;
    const std::int16_t sv = g_voice;
    if (g_count1 < 0x40) {
      g_wait = 1;
    } else {
      g_wait = 0;
      if (!kOff) {
        play(g_voice, id, 0, true);
        g_started = sv;
      }
      g_fade_arg = 0.0f;
      g_count1 = 0;
    }
  }
}

void MusicLevel(float fade, int id) {  // 8006CC1C
  if (fade < 0.0f) fade = g_fade_arg;  // (80198670; the fade then goes to 80044668's tag 10, which ignores it)
  (void)fade;
  if (id < 0) return;
  const std::int16_t s = std::int16_t(id);
  if (g_count - 1 < id || unsigned(g_state - 0xB) > 2) {
    if (id <= g_count - 1) {
      g_state = 4;
      g_wait = 0;
      g_count1 = 0;
      g_next = g_music = g_prev = s;
      g_cnt[g_voice] = 0;
      const std::int16_t sv = g_voice;
      if (!kOff) {
        play(g_voice, id, unsigned(int(vol_of(id) * kMusicScale)), true);
        g_count1 = 0;
        g_started = sv;
      }
    }
  } else if (g_music != id || g_wait != 0) {
    g_state = 0xB;
    g_next = -1;
    g_music = g_prev = s;
    g_cnt[g_voice] = 0;
    const std::int16_t sv = g_voice;
    if (g_count1 < 0x40) {
      g_wait = 1;
    } else {
      g_wait = 0;
      if (!kOff) {
        play(g_voice, id, unsigned(int(vol_of(id) * kMusicScale)), true);
        g_started = sv;
      }
      g_fade_arg = 0.0f;
      g_count1 = 0;
    }
  }
}

bool MusicCutStreamStarted() {  // 8006CECC
  std::uint8_t& c = g_cnt[1 - g_voice];
  if (c != 0) {
    --c;
    return false;
  }
  if (kOff) return false;
  return NuSoundStreamState(1 - g_voice) != 2;
}

void MusicCutStream(int id, int kind, const NuGCutInstance* inst) {  // 8006CF50
  if (kOff || id < 0 || id > g_count - 1) return;
  g_count1 = 0;
  g_prev = std::int16_t(id);
  g_cnt[1 - g_voice] = 6;
  NuSoundStreamPause(g_voice);
  NuSoundStreamVolume(g_voice, int(vol_of(id) * kCutScale));
  if (g_next == id && g_wait == 0) {
    NuSoundStreamResume(1 - g_voice);
    NuSoundStreamVolume(1 - g_voice, int(vol_of(id) * kCutScale));
  } else {
    const int v = 1 - g_voice;
    if (!kOff) {
      play(v, id, unsigned(int(vol_of(id) * kCutScale)), false);
      g_count1 = 0;
      g_started = std::int16_t(v);
    }
  }
  g_fade = 1.0f;  // (80198688)
  g_next = -1;
  g_wait = 0;
  g_inst = inst;
  if (kind == 0xD) {
    g_state = 0xD;
  } else {
    const bool idle = g_state == 0;
    g_state = idle ? 0xC : 0xB;
  }
  if (trace()) std::fprintf(stderr, "[music] cut soundtrack %d (state %d)\n", id, g_state);
}

void MusicCutSkip(const NuGCutInstance* inst) {  // (PC addition)
  if (kOff || g_inst != inst || g_state < 0xB || g_state > 0xD) return;
  NuSoundStreamStop(1 - g_voice);
  if (trace()) std::fprintf(stderr, "[music] cut soundtrack stopped (skip)\n");
}

void MusicChange(int id, int mode) {  // 8006D1BC
  if (kOff || id < 0 || id > g_count - 1) return;
  g_count1 = 0;
  g_prev = g_music;
  g_music = std::int16_t(id);
  constexpr int kD298 = 0;  // DAT_80408298 (voice 1's AX handle check): 0
  if (g_state == 0 || mode == 1 || kD298 == -1) {
    g_cnt[g_voice] = 0;
    if (g_next == id) g_voice = std::int16_t(1 - g_voice);
    NuSoundStreamStop(1 - g_voice);
    const std::int16_t sv = g_voice;
    if (g_next == id && g_wait == 0) {
      NuSoundStreamResume(g_voice);
      NuSoundStreamVolume(g_voice, int(vol_of(id) * kMusicScale));
    } else if (!kOff) {
      play(g_voice, id, unsigned(int(vol_of(id) * kMusicScale)), false);
      g_count1 = 0;
      g_started = sv;
    }
    g_fade = 1.0f;  // (80198698)
    g_state = 4;
  } else {
    g_voice = std::int16_t(1 - g_voice);
    g_cnt[g_voice] = 0;
    const std::int16_t sv = g_voice;
    if (g_next == id && g_wait == 0) {
      g_state = mode == 3 ? 9 : 7;
      NuSoundStreamResume(g_voice);
      NuSoundStreamVolume(g_voice, 0);
    } else {
      g_state = mode == 3 ? 10 : 8;
      if (!kOff) {
        play(g_voice, id, 0, false);
        g_count1 = 0;
        g_started = sv;
      }
    }
    g_fade = 0.0f;  // (8019869C)
  }
  g_wait = 0;
  g_next = -1;
}

void MusicSwap(int mode) {  // 8006D4F0
  if (kOff) return;
  const int old = g_prev;
  g_voice = std::int16_t(1 - g_voice);
  g_prev = g_music;
  g_music = std::int16_t(old);
  NuSoundStreamResume(g_voice);
  if (mode == 1) {
    NuSoundStreamVolume(g_voice, int(vol_of(old) * kMusicScale));
    NuSoundStreamPause(1 - g_voice);
    NuSoundStreamVolume(g_voice, 0);  // (as decoded: the same voice again)
    g_state = 4;
    g_fade = 1.0f;  // (801986A8)
  } else {
    float f = 0.0f;  // (801986AC)
    if (unsigned(g_state - 5) < 2) f = 1.0f - g_fade;
    g_fade = f;
    NuSoundStreamVolume(g_voice, int(vol_of(old) * f));
    g_state = mode == 3 ? 6 : 5;
  }
}

void MusicUpdate(float dt) {  // 8006D69C
  if (dt == 0.0f) return;  // (801986B0)
  const auto settle = [] {  // (states 4 / 0xB..0xD: a waiting g_next once 0x40 frames have passed)
    if (NuSoundStreamState(g_started) == 2) return;
    if (g_count1 < 0x80) ++g_count1;
    if (g_count1 < 0x41 || g_wait == 0) return;
    MusicNext(g_next);
  };
  if (g_state == 8 || g_state == 10) {
    if (NuSoundStreamState(g_voice) != 2) g_state = 7;
    return;
  }
  if (g_state == 4) return settle();
  if (g_state < 4 || g_state > 0xD) return;
  if (g_state >= 0xB) {
    // The cut: its instance not playing (+0x88 bit 0x40000000) for 8 frames brings the level music back (not for
    // 0xD). (An instance destroyed since counts as not playing.)
    const bool playing = g_inst && NuGCutInstanceLive(g_inst) && (g_inst->flags & 0x40000000u);
    if (!playing) {
      if (g_stopped < 0x40) ++g_stopped;
    } else {
      g_stopped = 0;
    }
    if (g_stopped > 8 && g_music != -1 && g_state != 0xD && NuSoundStreamState(g_voice) != 2 && g_wait == 0) {
      g_state = 4;
      g_fade = 1.0f;  // (801986B8)
      NuSoundStreamStop(1 - g_voice);
      NuSoundStreamResume(g_voice);
      NuSoundStreamVolume(g_voice, int(vol_of(g_music) * kMusicScale));
      g_count1 = 0;
      g_next = -1;
      if (trace()) std::fprintf(stderr, "[music] cut over: music %d back\n", g_music);
    }
    return settle();
  }
  // 5, 6, 7, 9: the fade.
  if (g_state == 9 || g_state == 6) g_fade += dt + dt;
  else g_fade = dt * 0.2f + g_fade;  // (801986B4)
  if (1.0f <= g_fade) {
    g_fade = 1.0f;
    if (unsigned(g_state - 5) < 2) NuSoundStreamPause(1 - g_voice);
    else NuSoundStreamStop(1 - g_voice);
    g_state = 4;
    g_count1 = 0;
  }
  NuSoundStreamVolume(g_voice, int(g_fade * vol_of(g_music) * kMusicScale));
  NuSoundStreamVolume(1 - g_voice, int((1.0f - g_fade) * vol_of(g_prev) * kMusicScale));
}

void MusicCutSilent(const NuGCutInstance* inst, int kind) {  // 8006E288
  g_inst = inst;
  if (unsigned(g_state - 0xB) > 2) return;
  g_state = kind == 0xD ? 0xD : 0xB;
}

void MusicStopEffects() {  // 8006DEE4 (DAT_804086E8 = 0)
  NuSfxStopAll();  // 80044F04 -> 80046090 (the sound-effect voices playing set to stop); 80044F24 is empty
}

int MusicTableCount() { return g_count; }  // DAT_804086E0

// 8006E1EC (part 456): with sound on (DAT_804086E8 / DAT_804086EC 0) both music voices stop (80044B7C(0 / 1)) and the
// state is cleared (801BB44C..801BB464: state 0, voice 0, the next / level / previous music -1, counters 0, fade
// DAT_801986EC = 0.0); then always 80044D8C (empty), 80044D20 (the effect voices set to stop 80046090, voice 0's
// stream stopped 800472C0, 800460C4) and 80044D4C.
void MusicStopAll() {
  if (!kOff) {
    NuSoundStreamStop(0);  // 80044B7C(0)
    NuSoundStreamStop(1);  // 80044B7C(1)
    g_cnt[1] = 0;
    g_state = 0;
    g_prev = -1;
    g_fade = 0.0f;  // DAT_801986EC
    g_stopped = 0;
    g_next = -1;
    g_music = -1;
    g_voice = 0;
    g_count1 = 0;
    g_wait = 0;
    g_cnt[0] = 0;
  }
  NuSfxStopAll();         // 80046090
  NuSoundStreamStop(0);   // 800472C0
  NuSfxKeepAlive();       // 800460C4
  SfxFrame();             // 80044D4C
  if (trace()) std::fprintf(stderr, "[music] all sounds stopped (8006E1EC)\n");
}

}  // namespace lsw

namespace lsw {

int MusicState() { return g_state; }     // 8006E2C0
int MusicCurrent() { return g_music; }   // 8006DF50
int MusicPrevious() { return g_prev; }   // 8006DF5C

void MusicClearNext() {  // 8006E328
  if (g_state == 0xB) {
    g_music = -1;
  } else {
    g_wait = 0;
    g_next = -1;
    g_prev = -1;
  }
  g_fade_arg = 0.0f;  // (801986F0)
}

void MusicSetStart(float t) { g_fade_arg = t; }  // 8006E370

void MusicSetVolume(float v) {  // 8006DF68
  if (kOff) return;
  kMusicScale = v;
  if (g_state == 4) NuSoundStreamVolume(g_voice, int(vol_of(g_music) * v));  // (80044C30)
}

bool MusicOpening() {  // 8006E2CC
  if (g_wait != 0) return true;
  if (kOff) return false;
  return NuSoundStreamState(0) == 2 || NuSoundStreamState(1) == 2;
}

// The four below also need sound on (DAT_804086E8 / 804086EC 0) and voice 1's AX handle (DAT_80408298 != -1: 0 here).
void MusicPause() {  // 8006E11C
  if (g_state == 0xB || g_state == 0xD) NuSoundStreamPause(1 - g_voice);  // 80044BF4
}

void MusicResume() {  // 8006E184
  if (g_state == 0xB || g_state == 0xD) NuSoundStreamResume(1 - g_voice);  // 80044BB8
}

void MusicFreeze() {  // 8006E00C
  if (unsigned(std::uint16_t(g_state) - 0xB) <= 2u) return;  // (lhz, cmplwi)
  NuSoundStreamPause(g_voice);
  if (5 <= g_state && g_state <= 10) NuSoundStreamPause(1 - g_voice);
}

void MusicUnfreeze() {  // 8006E094
  if (unsigned(std::uint16_t(g_state) - 0xB) <= 2u) return;
  NuSoundStreamResume(g_voice);
  if (5 <= g_state && g_state <= 10) NuSoundStreamPause(1 - g_voice);
}

}  // namespace lsw
