// See options.hpp.
#include "game/gamepad.hpp"
#include "nu2/nupad.hpp"
#include "game/options.hpp"
#include "game/sfx.hpp"

#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/level.hpp"
#include "game/level_music.hpp"
#include "game/music.hpp"
#include "lsw/port.hpp"

#include <cstdio>
#include <cstring>

namespace lsw {

GameOptions g_options, g_options_edit;
float g_sfx_volume = 1.0f, g_music_volume = 1.0f;

namespace {

int g_afc8 = 0, g_afcc = 0;  // DAT_8040AFC8 / AFCC (options +6 / +7: their readers are not ported)
int g_afd0 = 0, g_afd4 = 0;  // DAT_8040AFD0 / AFD4: eased toward them by 8009FAD8 (no other reader)
char g_line[0x80];           // 803E04F0

void sfx_volume(const GameOptions& o) {  // 800B9DC8 -> 8006DEB0
  g_sfx_volume = float(o.b[2]) / 10.0f * (float(o.b[4]) / 10.0f);
}
void music_volume(float v) {  // 8006DF68
  g_music_volume = v;
  MusicSetVolume(v);
}
void music_volume(const GameOptions& o) {  // 800B9D44
  music_volume(float(o.b[3]) / 10.0f * (float(o.b[4]) / 10.0f));
}

bool changed() { return std::memcmp(g_options_edit.b, g_options.b, sizeof g_options.b) != 0; }  // 80155C20

bool reverse_shown() {  // world +0x19C (the area) == 0xD
  const LevelWorld* w = CurrentWorld();
  return w && w->area == 0xD;
}

const char* text(int id) {
  const char* t = GameText(id);
  return t ? t : "";
}

void item(MenuRecord* m, const char* s) {
  MenuItemScale(m->u94);  // DAT_80408A98 = +0x94
  MenuItem(m, s, unsigned(g_menu_alpha));
}

void on_off(MenuRecord* m, int name, bool on, int yes, int no) {
  std::snprintf(g_line, sizeof g_line, "%s: %s", text(name), text(on ? yes : no));  // 80007B6C / 80007B2C, ": "
  item(m, g_line);
}

}  // namespace

// 8009FAD8: DAT_8040AFD0 / AFD4 a quarter of the way to DAT_8040AFC8 / AFCC (at least 1 step); true when either moved.
bool OptionsEaseOffsets() {
  bool moved = false;
  auto ease = [&](int& v, int target) {
    const int d = target - v;
    if (d == 0) return;
    const int q = d / 4;  // (d + 3 >> 2 for negatives: C division)
    if (q == 0) v += (v < target) ? 1 : -1;
    else v += q;
    moved = true;
  };
  ease(g_afd0, g_afc8);
  ease(g_afd4, g_afcc);
  return moved;
}

void OptionsDefaults() {  // 800B3D88 (its options part)
  GameOptions& o = g_options;
  o = GameOptions{};
  o.b[0] = 1;  // DAT_80409143
  o.b[1] = 0;
  o.b[2] = 10, o.b[3] = 10, o.b[4] = 10;
  o.b[5] = 1;
  o.b[6] = o.b[7] = 0;
  g_afc8 = g_afcc = 0;
  g_afd0 = g_afc8, g_afd4 = g_afcc;
  g_sfx_volume = 1.0f;                                          // 8006DEB0(1)
  music_volume(float(o.b[3]) / 10.0f * (float(o.b[4]) / 10.0f));  // 8006DF68
}

void OptionsApply() {  // 800A20AC
  g_afc8 = g_options.b[6];
  g_afcc = std::int8_t(g_options.b[7]);
  sfx_volume(g_options);
  music_volume(g_options);
}

void OptionsEnter(MenuRecord*) {  // 800B2F60
  const int below = MenuBelow();  // 800B2F10
  if (unsigned(below - 1) < 2u) g_options_edit = g_options;
}

void OptionsDraw(MenuRecord* m) {  // 800B08D8
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == kLevelTitles) {
    m->u94 = 0.9f;  // DAT_801A0120
    m->item_y = -0.5f - m->half_h * 0.9f;  // DAT_804090E8
  } else {
    m->u94 = 1.0f;
  }
  GameOptions& e = g_options_edit;
  on_off(m, 729, e.rumble() != 0, 722, 723);  // Rumble: On / Off
  std::snprintf(g_line, sizeof g_line, "%s: %i/%i", text(848), int(e.volume()), 10);  // FUN_801541B4 (sprintf)
  item(m, g_line);
  on_off(m, 734, e.music_on() != 0, 722, 723);  // Music: On / Off
  if (reverse_shown()) on_off(m, 54, e.reverse() != 0, 717, 721);  // Reverse up/down: Yes / No
  const bool diff = changed();
  if (m->cur_y == m->item) std::snprintf(g_line, sizeof g_line, "%s", text(diff ? 725 : 727));
  else if (!diff) std::snprintf(g_line, sizeof g_line, "%s", text(727));
  else if (MenuFlash()) g_line[0] = '\0';
  else std::snprintf(g_line, sizeof g_line, "%s", text(725));
  item(m, g_line);
}

void OptionsUpdate(MenuRecord* m) {  // 800B05CC
  GameOptions& e = g_options_edit;
  sfx_volume(e);
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == kLevelTitles && !e.music_on()) music_volume(0.0f);
  else music_volume(e);
  // (DAT_80409110 / 9114: a 1.5 s counter that wraps at 1: no effect.)
  const char* sound = nullptr;
  if (m->select) {
    const int y = m->y;
    if (y == 0) {
      e.rumble() = std::uint8_t(1 - e.rumble());
      NuPadRumbleEnable(e.rumble() != 0);  // 800451B4
      if (e.rumble()) NuSoundRumble(0.0f, 1.0f, GamePadRecord(0).pad);  // 80044F28(0, 0, 1 (DAT_801A010C), 803D9A58)
      sound = "MenuSelect";
    } else if (y == 1) {
      return;
    } else if (y == 2) {
      e.music_on() = std::uint8_t(1 - e.music_on());
      sound = "MenuSelect";
    } else if (y == 3 && reverse_shown()) {
      e.reverse() = std::uint8_t(1 - e.reverse());
      sound = "MenuSelect";
    } else if (y == (reverse_shown() ? 4 : 3)) {
      const int s = SfxFind(changed() ? "MenuSelect" : "MenuBack");  // 8006B244
      g_options = e;
      MenuPop();
      LevelMusicOptionChanged();  // 800E5C14
      m->sound = s;
      return;
    } else {
      return;
    }
  } else if (m->back) {
    MenuPop();
    sound = "MenuBack";
  } else {
    if (m->y == 1) {
      m->x = e.volume();
      if (m->left && e.volume() != 0) --e.volume();
      else if (m->right && e.volume() < 10) ++e.volume();
    }
    g_afcc = std::int8_t(e.b[7]);
    g_afc8 = e.b[6];
    return;
  }
  m->sound = SfxFind(sound);  // 8006B244
}

void OptionsExit(MenuRecord*) { OptionsApply(); }  // 800B2FB8

void OptionsLevelVolumes(int area, std::uint32_t entry_flags) {  // 800B4C28
  std::uint8_t& fx = g_options.b[2];
  std::uint8_t& mus = g_options.b[3];
  fx = 8, mus = 9;
  if (area == 9) {
    mus = 9, fx = 7;
  } else if (area < 10) {
    SfxSetRange(2.0f, 15.0f);  // DAT_801A1670 / 74
    if (area == 3) {
      mus = 5;
      SfxSetRange(10.0f, 50.0f);  // DAT_801A165C / 60
      fx = 8;
    }
  } else if (area == 10) {
    SfxSetRange(100.0f, 150.0f);  // DAT_801A1664 / 68
  } else if (area == 0xD) {
    mus = 10;
    SfxSetRange(100.0f, 250.0f);  // DAT_801A1664 / 6C
    fx = 8;
  } else {
    SfxSetRange(2.0f, 15.0f);
  }
  if (entry_flags & 0x4000) mus = 4;
  g_sfx_volume = float(fx) / 10.0f * (float(g_options.b[4]) / 10.0f);  // 8006DEB0
  music_volume(float(mus) / 10.0f * (float(g_options.b[4]) / 10.0f));  // 8006DF68
}

}  // namespace lsw
