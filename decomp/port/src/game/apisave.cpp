// See apisave.hpp.
#include "game/level_music.hpp"
#include "game/apisave.hpp"
#include "game/level.hpp"

#include "game/character.hpp"
#include "game/gamemenu.hpp"
#include "game/options.hpp"
#include "game/status.hpp"
#include "game/gcmem.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_saveload.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

ApiSave g_save;
std::uint8_t g_progress[0x210];

std::uint32_t ProgressStuds() { return be32(g_progress + 0x204); }
void ProgressStudsAdd(int n) {
  const std::uint32_t v = ProgressStuds() + std::uint32_t(n);
  g_progress[0x204] = std::uint8_t(v >> 24), g_progress[0x205] = std::uint8_t(v >> 16);
  g_progress[0x206] = std::uint8_t(v >> 8), g_progress[0x207] = std::uint8_t(v);
}

void GameStateReset() {  // 800B43F0
  std::uint8_t keep[12];
  std::memcpy(keep, g_progress + 4, sizeof keep);  // (803E029C / 802A0 / 802A4)
  std::memset(g_progress, 0, sizeof g_progress);
  std::memcpy(g_progress + 4, keep, sizeof keep);
  // 800E32F8(DAT_8040B100): DAT_8040B100 = DAT_8040B100 (the language kept as it is).
  g_progress[1] = 5;
  // 803E03A8 + DAT_801DC9C8 x 8 = 1: the first chapter of episode 1 (area byte 801DC9C8) open (its record's byte 0).
  if (gc::InitMemory()) g_progress[0x110 + std::int8_t(gc::load<std::uint8_t>(0x801DC9C8u)) * 8] = 1;
  g_progress[0x1D8 + 3] |= 0x18;  // DAT_803E0470 |= 0x18: types 3 (Qui-Gon) and 4 (Obi-Wan) unlocked
  CharUnlocksRebuild();           // 800AC384
  CharUnlockTestHook();           // (test hook, not in the original)
  g_area15_pick[0] = 3;           // DAT_80409074
  g_area15_pick[1] = 4;           // DAT_80409078
  CharPickTestHook();             // (test hook, not in the original)
  StatusAllDoneClear();  // DAT_804093E0 = 0
  // The ten extras' "on" bytes (801D5994 + k x 16 + 2, toggled by 800B0B64) off.
  if (gc::InitMemory())
    for (int k = 0; k < 10; ++k) gc::store<std::uint8_t>(0x801D5996u + std::uint32_t(k) * 16u, 0);
}

namespace {

std::vector<std::uint8_t> g_buf;  // DAT_80408C60 (size + 4)
std::uint8_t* g_dst = nullptr;    // DAT_80408C5C
int g_size = 0;                   // DAT_80408C64

std::uint32_t studs() { return be32(g_progress + 0x204); }  // 800BA734 (DAT_803E049C)

std::uint32_t word_sum(const std::uint8_t* p, int bytes) {
  std::uint32_t s = 0;
  for (int i = 0; i < bytes / 4; ++i) s += be32(p + i * 4);
  return s;
}

void count_down(float& a, float& b) {  // the pairs: the first runs out, then the second
  const float kStep = g_frame_dt;  // DAT_8019BB74 (per call, not per second; PC: the frame's step, 1/60 at 60 frames a second)
  if (a > 0.0f) a -= kStep;
  else if (b > 0.0f) b -= kStep;
}

// LSW_CARD_TEST_SAVE="<slot>[:<studs>]" (test hook; the game's save menus are not ported): once the card is
// ready, create the save file if there is none (apisave's create request), then save the progress block to
// the slot with that stud count (apisave's save request, the path the save menus use).
void test_save() {
  static int phase = -1, slot = 0;
  static std::uint32_t value = 0;
  if (phase == -1) {
    const char* e = std::getenv("LSW_CARD_TEST_SAVE");
    if (!e) {
      phase = 99;
      return;
    }
    slot = std::atoi(e);
    if (const char* c = std::strchr(e, ':')) value = std::uint32_t(std::strtoul(c + 1, nullptr, 10));
    phase = 0;
  }
  const bool ready = g_card.done == 1 && g_card.card == 2 && g_card.formatted;
  if (phase == 0 && ready && !g_save.create && !g_save.creating) {
    if (!g_card.file) {
      std::fprintf(stderr, "[save] test: creating the save file\n");
      g_save.create = 1;
      return;
    }
    phase = 1;
  }
  if (phase == 1 && ready && g_card.file && g_card.read) {
    g_progress[0x204] = std::uint8_t(value >> 24), g_progress[0x205] = std::uint8_t(value >> 16);
    g_progress[0x206] = std::uint8_t(value >> 8), g_progress[0x207] = std::uint8_t(value);
    g_save.slot = slot;
    g_save.save = 1;
    std::fprintf(stderr, "[save] test: saving slot %d (%u studs)\n", slot, unsigned(value));
    phase = 2;
  } else if (phase == 2 && !g_save.save && !g_save.saving && g_card.done == 1) {
    std::fprintf(stderr, "[save] test: save %s\n", g_save.save_failed ? "failed" : "done");
    phase = 99;
  }
}

}  // namespace

void ApiSaveInit() {
  // 800411EC(gamecode DAT_80408E94, "stuff\legoicon", comments 801BC8C4, 4).
  char comments[0x40] = {};
  std::strcpy(comments, "LEGO STAR WARS");
  std::strcpy(comments + 0x20, "SAVE GAME");
  CardInit("stuff\\legoicon", comments);
  // (The icon itself, 800410B8, is loaded at the end of NuInitHardware 80038A98, after this: see GameMain.)
  // 8007ABA0(3, 800BA734, &803E0298, 0x210, 1, 800D5580).
  g_save.slots = 3;
  g_dst = g_progress;
  g_size = 0x210;
  g_buf.assign(std::size_t(g_size + 4), 0);
  g_save.autosave_enabled = 1;
  // (800D5580, the saving icon drawn while the card is written: not ported.)
}

void ApiSaveTick() {  // 8007AC0C
  test_save();
  CardTick();  // 80042730
  if (g_card.changed) g_save.card_changed = 1;
  // 8007A448.
  ApiSave& s = g_save;
  const int done = g_card.done;
  count_down(s.t_load, s.t_load2);
  // (DAT_8019BB74 a call; PC: the frame's step, 1/60 at 60 frames a second.)
  if (s.t_save > 0.0f) s.t_save -= g_frame_dt;
  else {
    g_card.busy_write = 0;  // (DAT_80408238)
    if (s.t_save2 > 0.0f) s.t_save2 -= g_frame_dt;
  }
  if (s.t_auto > 0.0f) s.t_auto -= g_frame_dt;
  else if (s.t_auto2 > 0.0f && (s.t_auto2 -= g_frame_dt) <= 0.0f) s.autosave_icon = 0;
  count_down(s.t_format, s.t_format2);
  count_down(s.t_create, s.t_create2);
  count_down(s.t_delete, s.t_delete2);
  count_down(s.t_changed, s.t_changed2);
  if (g_card.card != 2) s.formatted = 0;
  // (DAT_8040823C, the card-removed reset of the autosave: never set by anything ported.)
  const bool ready = g_card.done == 1 && g_card.card == 2 && g_card.formatted;
  // Load.
  if (s.load == 0) {
    if (s.loading && g_card.done == 1) {
      s.loading = 0;
      if (g_card.failed) {
        s.load_failed = g_card.done;
        s.load = s.loading;
      } else if (word_sum(g_buf.data(), g_size) == be32(g_buf.data() + g_size)) {
        std::memcpy(g_dst, g_buf.data(), std::size_t(g_size));
        std::memcpy(g_options.b, g_progress + 4, sizeof g_options.b);  // (803E029C is +4 of the block)
        g_menu_reset = 1;  // DAT_80408A30: the front end starts the game
      } else {
        s.load_corrupt = 1;
        s.autosave_slot = -1;
      }
    }
  } else if (ready) {
    s.t_load = 1.5f;  // DAT_8019BB78
    if (g_buf.empty() || g_size == 0) {
      s.load = s.loading = 0;
      s.load_failed = done;
      return;
    }
    CardLoad(s.slot, g_buf.data(), g_size + 4);  // 80042E6C
    s.load = 0;
    s.load_corrupt = 0;
    if (g_card.done == 1) {  // (the request was refused)
      s.loading = 0;
      s.load_failed = g_card.done;
      s.load = s.loading;
    } else {
      s.loading = done;
      s.load_failed = 0;
    }
  }
  // Autosave / save.
  bool tail = true;  // (LAB_8007A888)
  if (s.autosave) {
    if (s.autosave_slot == -1) s.autosave = 0;
    else s.autosave_icon = 1, s.autosave = 0, s.t_auto = 1.5f, s.autosave_wait = 1;
  } else if (s.autosave_wait) {
    if (s.save) tail = false;
    else if (s.saving == 0 && s.t_auto <= 0.0f) s.save = 1, s.slot = s.autosave_slot;
  }
  bool start = !tail;
  if (tail) {
    if (s.save == 0) {
      if (s.saving && g_card.done == 1) {
        s.saving = 0;
        if (g_card.failed) s.save_failed = g_card.done;
        if (s.autosave_wait) s.autosave_wait = 0, s.t_auto2 = 1.5f;
      }
    } else {
      start = true;
    }
  }
  if (start && ready) {
    g_card.busy_write = 1;
    s.t_save = 1.5f;
    if (g_buf.empty() || g_size == 0) {
      s.save = s.saving = 0;
      s.save_failed = 1;
      return;
    }
    const std::uint32_t value = studs();  // DAT_80408C6C (800BA734)
    std::memcpy(g_progress + 4, g_options.b, sizeof g_options.b);  // (803E029C is +4 of the block)
    std::memcpy(g_buf.data(), g_dst, std::size_t(g_size));
    const std::uint32_t sum = word_sum(g_buf.data(), g_size);
    std::uint8_t* t = g_buf.data() + g_size;
    t[0] = std::uint8_t(sum >> 24), t[1] = std::uint8_t(sum >> 16), t[2] = std::uint8_t(sum >> 8), t[3] = std::uint8_t(sum);
    CardSave(s.slot, g_buf.data(), g_size + 4, value);  // 80042EE0
    s.save = 0;
    s.save_failed = g_card.done == 1 ? g_card.done : 0;
    s.saving = g_card.done != 1;
    s.formatted = 0;
  }
  // Delete.
  if (s.del == 0) {
    if (s.deleting && g_card.done == 1) s.deleting = s.del;
  } else if (ready) {
    CardDeleteFile();  // 80042F58
    s.del = 0;
    s.deleting = done;
    s.t_delete = 1.5f;
  }
  // Format.
  if (s.format == 0) {
    if (s.formatting && (g_card.done == 3 || g_card.done == 1)) {
      if (g_card.failed == 0) s.formatting = s.format, s.formatted = 1;
      else s.format_failed = 1, s.formatting = s.format;
    }
  } else if (g_card.done == 1 && g_card.card == 2) {
    CardFormat();  // 80042E28
    s.format_failed = 0;
    s.formatting = done;
    s.t_format = 1.5f;
    s.formatted = 0;
    s.format = 0;
  }
  // Create.
  if (s.create == 0) {
    if (s.creating && (g_card.done == 3 || g_card.done == 1)) {
      s.creating = s.create;
      if (g_card.failed) s.create_failed = 1;
    }
  } else if (g_card.done == 1 && g_card.card == 2) {
    CardCreateFile();  // 80042F8C
    s.creating = done;
    s.create_failed = 0;
    s.t_create = 1.5f;
    s.create = 0;
  }
}

int ApiSaveAuto() {  // 8007AC44
  if (g_save.autosave_enabled && g_save.notice && g_save.autosave_slot != -1) {
    g_save.autosave = 1;
    return 1;
  }
  return 0;
}

}  // namespace lsw
