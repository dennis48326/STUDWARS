// See frontend.hpp.
#include "game/camera.hpp"
#include "game/frontend.hpp"
#include "game/credits.hpp"
#include "game/sfx.hpp"
#include "game/apisave.hpp"
#include "game/character.hpp"
#include "game/options.hpp"

#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/music.hpp"
#include "game/status.hpp"
#include "game/gamepad.hpp"
#include "nu2/nufmv.hpp"
#include "nu2/nusfx.hpp"
#include "nu2/nusound.hpp"
#include "lsw/port.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace lsw {

float g_frontend_fade = 0.0f;  // DAT_8040B0BC

namespace {

int g_state = 0;            // DAT_8040B0C0
std::uint32_t g_marks = 0;  // DAT_8040B02C (pads used at the front end: 1 / 2)
float g_wait = 0.0f;        // DAT_8040A648

constexpr float kPi = 3.14159265358979f;
float sin16(std::int32_t a) { return std::sin(float(a & 0xFFFF) * (2.0f * kPi / 65536.0f)); }  // 8000B080

int g_skipped = 0;  // DAT_8040B24C (the attract movie skipped by a pad: 8010C920; read by nothing else)

void set_music(float v) {  // 8006DF68 (the options keep the value too: g_music_volume)
  g_music_volume = v;
  MusicSetVolume(v);
}

// The music volume each update: 0 on the titles with the music off (options +5), else the options' (800B9D44).
float music_now() {
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == kLevelTitles && !g_options.b[5]) {  // (PTR_DAT_80409410 +0x198, 803E02A0 +1)
    set_music(0.0f);
    return 0.0f;
  }
  const float v = float(g_options.b[3]) / 10.0f * (float(g_options.b[4]) / 10.0f);  // 800B9D44
  set_music(v);
  return v;
}

// 8010CA18(0, &DAT_80408F7C, &DAT_80408F80): the attract demo. Its name "movies\" "pal\" + 801DEC2C[0 x 2]
// ("demointro") + ".h4m" into 803E04F0 (only the PAL movie is on the disc: Movies/PAL/demointro.h4m, HVQM4 1.5,
// 640 x 448); without NOSOUND the sounds stop (80044D20: the effect voices 80046090, voice 0's stream 800472C0,
// 800460C4; then 80044D4C); the mode clock to 0 (800B9928(DAT_801AA3C0 = 0.0, 803E04A8)); the movie played by
// 8004901C(2, name, 3, 4, 0, 7, 8010C920, 10, 0, 8, ...) (its per-frame callback 8010C920: the pads read (800A1BD4),
// after 0.2 s of the mode clock (DAT_801AA3A4) A on either pad ends it (DAT_8040B24C = 1; on the titles with
// DAT_80408FE0 0 that pad's mark 8040B02C / B02D = 1), the frame time copied, the mode clock ticked (800B9974));
// then two cleared frames (800A1C70(2)).
// 8010C920: the movie's per-frame callback. Both pads read (800A1BD4); from 0.2 s of the mode clock (DAT_801AA3A4) a
// press of 0x10 on pad 0 (803D9A60) or pad 1 (803D9ABC) skips it (DAT_8040B24C = 1; on the titles (world +0x198
// 0x7C) without the attract flag DAT_80408FE0, that pad's mark 8040B02C / 8040B02D = 1); the frame time copied
// (DAT_80408E9C = DAT_80408E98) and the mode clock ticked (800B9974).
int attract_skip() {
  GamePadUpdate(0), GamePadUpdate(1);  // 800A1BD4
  int r = 0;
  if (0.2f <= g_mode_time) {
    const LevelWorld* w = CurrentWorld();
    const bool titles = w && w->level == kLevelTitles;  // (DAT_80408FE0 is 0)
    bool hit = false;
    if (GamePadRecord(0).pressed & 0x10) {
      hit = true;
      if (titles) g_marks |= 1;
    } else if (GamePadRecord(1).pressed & 0x10) {
      hit = true;
      if (titles) g_marks |= 2;
    }
    if (hit) r = 1, g_skipped = 1;
  }
  g_mode_time += g_frame_dt;  // 800B9974(&803E04A8)
  g_mode_clock += g_frame_dt;
  while (1.0f <= g_mode_clock) g_mode_clock -= 1.0f;  // (DAT_801A19B8)
  ++g_mode_frames;
  return r;
}

void attract_demo() {  // 8010CA18
  g_skipped = 0;
  if (!BootNoSound()) {
    NuSfxStopAll();        // 80044D20: 80046090
    NuSoundStreamStop(0);  // 800472C0
    NuSfxKeepAlive();      // 800460C4
    SfxFrame();            // 80044D4C
  }
  g_mode_time = 0.0f, g_mode_clock = 0.0f, g_mode_frames = 0;  // 800B9928(0.0, 803E04A8)
  // 8004901C(2 name, 3, 4, 0, 7 8010C920, 10, 0, 8 the memory region, ..): the movie.
  if (!NuFmvPlay("movies\\pal\\demointro.h4m", attract_skip, GameFrameEnd)) return;
  GameBlankFrames(2);  // 800A1C70(2)
}

}  // namespace

void FrontEndDraw(MenuRecord* m) {  // 800B11B4
  if (g_menu_reset) return;
  const float f = float(g_menu_alpha) * g_frontend_fade;
  float fade;
  if (g_mode_time < 2.5f) fade = 0.0f;  // DAT_801A1478
  else if (g_mode_time < 3.0f) fade = sin16(std::int32_t((g_mode_time - 2.5f) * 16384.0f * 2.0f));
  else fade = 1.0f;
  m->item_y = -0.5f - m->half_h;  // DAT_804090E8
  const unsigned alpha = unsigned(int(f * fade)) & 0xFF;
  MenuItem(m, GameText(701), alpha);  // New Game
  MenuItem(m, GameText(757), alpha);  // Load Game
  MenuItem(m, GameText(712), alpha);  // Options
}

void FrontEndUpdate(MenuRecord* m) {  // 800B0DB8
  if (g_menu_reset) {  // a game was loaded (apisave 8007A448): start it on the map with its options
    g_menu_reset = 0;
    GameSetNextLevel(kLevelMap);  // DAT_804093B0 = 0x7B (DAT_80409014 = 2: not ported)
    CharUnlocksRebuild();  // 800AC384
    OptionsApply();  // DAT_8040AFC8 / AFCC, 800B9DC8, the music volume (800B9D44) ...
    music_now();     // ... or 0 on the titles with the music off
    StatusEpisodesCheck();  // 800CC8BC
    g_frontend_fade = 0.0f;  // DAT_8040B0BC
    return;
  }
  const float music = music_now();
  switch (g_state) {
    case 0:
      if (m->time < 30.0f) {  // DAT_804090EC
        if (g_mode_time >= 3.0f && ((m->held & 0x45FF) || (m->up | m->down | m->left | m->right)))
          g_marks |= 1;  // (per pad in the original: both pads read as one here)
        if (m->select) {
          m->sound = SfxFind("MenuSelect");
          switch (m->y) {
            case 0:  // New Game
              GameStateReset();  // 800B43F0
              GameSetNextLevel(kLevelMap);  // DAT_804093B0 = 0x7B
              SfxPlayName("StatusAward", nullptr);  // 8006DCD4
              MapIntroStart();  // DAT_80409118 = 1, DAT_8040911C = 0
              break;
            case 1: MenuSet(0x3F4, -1); break;  // Load Game
            case 2: MenuSet(4, -1); break;      // Options
            default: break;
          }
        }
      } else {
        g_state = 2;
      }
      break;
    case 2:
      if (g_wait <= 0.0f) {  // the fade out, the music with it
        g_frontend_fade -= g_frame_dt + g_frame_dt;
        if (g_frontend_fade <= 0.0f) g_frontend_fade = 0.0f, g_wait = 0.1f;  // (DAT_801A0168)
        set_music(music * g_frontend_fade);
      } else {
        set_music(0.0f);
        g_wait -= g_frame_dt;
        if (g_wait <= 0.0f) {
          if (!BootNoSound()) MusicStopAll();  // 8006E1EC
          attract_demo();  // 8010CA18
          g_mode_time = 0.0f, g_mode_clock = 0.0f, g_mode_frames = 0;  // 800B9928(0.0, 803E04A8)
          g_wait = 0.5f;  // DAT_801A0164
          m->time = 0.0f;
          g_frontend_fade = 0.0f;
          g_state = 1;
          // The titles' music again: 8006D1BC(the level entry's +0x3C, 1), with sound on (DAT_804086E8 / EC 0).
          const LevelWorld* w = CurrentWorld();
          if (!BootNoSound() && w && w->entry) MusicChange(std::int16_t(be16(w->entry->raw + 0x3C)), 1);
        }
      }
      break;
    case 1:
      if (g_wait > 0.0f) {
        g_wait -= g_frame_dt;
      } else if ((g_frontend_fade += g_frame_dt + g_frame_dt) >= 1.0f) {
        g_frontend_fade = 1.0f;
        g_state = 0;
      }
      break;
    default: break;
  }
}

void FrontEndStart() {  // 800CB8F0, titles
  g_marks = 0;
  g_state = 0;  // DAT_80408FE0 (the attract demo flag: 0)
  g_frontend_fade = 1.0f;
  FadeColoursReset();  // 800B9B6C
  GameStateReset();  // 800B43F0
  MenuSet(1, -1);  // (cursor 1 when DAT_80408230)
}

}  // namespace lsw
