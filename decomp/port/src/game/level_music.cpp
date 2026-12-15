#include "game/level_music.hpp"

#include "game/aiaware.hpp"
#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/level_cbs.hpp"
#include "game/minicut.hpp"
#include "game/music.hpp"
#include "game/options.hpp"
#include "game/socksys.hpp"
#include "lsw/port.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace lsw {

namespace {
// The players' sock times (creature +0x62C = the sock track's +0x2C; the original reads 801D5338 / 533C unguarded).
float dogfight_sock_time(int i) { return gc::load<float>(SockTrackOf(i).rec + 0x2C); }

// 80146CA4: MusicSetStart (8006E370) by the players' sock times: either past 435 (DAT_801AF6E8) -> 133.1 (DAT_801AF6EC),
// else either past 196 (DAT_801AF6F0) -> 59.45 (DAT_801AF6F4), else 0 (DAT_801AF6F8). The value goes to the stream's
// start request (80044668's tag 10), which ignores it, so it changes nothing heard.
void dogfight_start_by_socks() {
  const float t0 = dogfight_sock_time(0), t1 = dogfight_sock_time(1);
  float v = 0.0f;
  if (435.0f < t0 || 435.0f < t1) v = 133.1f;
  else if (196.0f < t0 || 196.0f < t1) v = 59.449684143066406f;
  MusicSetStart(v);
  if (std::getenv("LSW_TRACE_DOGFIGHT_MUSIC"))  // (not in the original)
    std::fprintf(stderr, "[music] 80146CA4: sock times %.2f %.2f -> start %.2f\n", t0, t1, v);
}

// 80146C74: MusicSetStart(Dogfight_A's block +0x6371C) (801451A4's speed: 131.1 / 59.2 / 0). (The original reads the
// block pointer unguarded; without the block here: 0.)
void dogfight_start_by_block() {
  const LevelWorld* w = CurrentWorld();
  const float v = (w && w->chris_block.on) ? const_cast<LevelWorld*>(w)->chris_block.f(0x6371C) : 0.0f;
  MusicSetStart(v);
  if (std::getenv("LSW_TRACE_DOGFIGHT_MUSIC"))  // (not in the original)
    std::fprintf(stderr, "[music] 80146C74: block +0x6371C -> start %.2f\n", v);
}
}  // namespace

namespace {

// 801DD10C: {Quiet, Action (s16), count (+4), count start times (+8: 8006E370's argument, which the stream never
// reads)} x 0x1C, ended by Quiet -1 (13 rows: Ep1_1 .. Ep4_Bonus).
constexpr std::uint32_t kRows = 0x801DD10Cu;
// 801DD294: {music, ambience} x 4, ended by music -1 (24 rows).
constexpr std::uint32_t kAmb = 0x801DD294u;
// 801DD2F8: the soundtracks that set the music after them: {soundtrack, Quiet, Action, ambience, 1 = Action first
// (s16), +0xC a flag word set to 1 when the cut ends} x 0x10, ended by -1.
constexpr std::uint32_t kCuts = 0x801DD2F8u;

std::int16_t s16(std::uint32_t a) { return gc::load<std::int16_t>(a); }
int quiet_of(int row) { return s16(kRows + std::uint32_t(row) * 0x1Cu); }
int action_of(int row) { return s16(kRows + std::uint32_t(row) * 0x1Cu + 2u); }
int count_of(int row) { return gc::load<std::int32_t>(kRows + std::uint32_t(row) * 0x1Cu + 4u); }
float time_of(int row, int i) { return gc::load<float>(kRows + std::uint32_t(row) * 0x1Cu + 8u + std::uint32_t(i) * 4u); }
int amb_music(int r) { return s16(kAmb + std::uint32_t(r) * 4u); }
int amb_track(int r) { return s16(kAmb + std::uint32_t(r) * 4u + 2u); }

// DAT_803E02A0 +1 = options +5: the music option ("Music: On / Off", 1 from 800B3D88). LSW_MUSIC_OPTION=0 / 1
// overrides it (test hook, not in the original).
int option() {
  static const char* e = std::getenv("LSW_MUSIC_OPTION");
  if (e) return std::atoi(e) != 0;
  return g_options.music_on() != 0;
}

int g_action = -1;      // DAT_8040B208 (the row's Action, or -1: the manager does nothing)
int g_area_count = 0;   // DAT_8040B20C (Kamino_A: frames out of the hangar, to 16)
int g_preloaded = 1;    // DAT_8040B210 (the Action is waiting on the other voice)
int g_want = 0;         // DAT_8040B214 (Action wanted)
int g_row = -1;         // DAT_8040B218 (801DD10C row)
int g_next_time = 1;    // DAT_8040B21C (the next start time's index)
int g_playing = 0;      // DAT_8040B220 (Action playing)
float g_hold = 0.0f;    // DAT_8040B224 (time before a change is allowed)
int g_cut_first = 1;    // DAT_8040B228 (the next soundtrack frame is its first)
int g_in_cut = 0;       // DAT_8040B22C (a soundtrack started since the level's music)
std::int32_t g_cut_entry = 0;  // DAT_8040B230 (801DD2F8 entry address, 0 none)
int g_force = 0;        // DAT_8040B234 (Action until a fight)
int g_midtro = 0;       // DAT_8040B204 (Kamino: Ep2_KaminoMidtro played: 801DD2F8 entry 0's flag word)
int g_disco = 0;        // DAT_804096F0 (Kamino_C: the disco)
int g_opt_start = 0;    // DAT_804096F4 (the option when the level's music started)
int g_amb_row = -1;     // DAT_804096F8 (801DD294 row)
int g_maul = 0;         // DAT_804096FC (Maul_D: the Action has played)
int g_bonus = 0;        // DAT_80409700 (the bonus level's Action has started it once)

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_MUSIC") != nullptr;
  return t;
}

const LevelWorld* world() { return CurrentWorld(); }
int level_id() { const LevelWorld* w = world(); return w ? w->level : -1; }
int area_id() { const LevelWorld* w = world(); return w ? w->area : -1; }

// 801D5338 / 801D533C fighting: an opponent (+0x304), or the nearest known one (+0x2F4) alive (+0x28F) and closer
// than `limit` (+0x2F8).
bool fighting(const Creature* p, float limit) {
  if (!p) return false;
  if (p->x304) return true;
  return p->x2f4 && p->x2f4->dead == 0 && p->x2f8 < limit;
}
int players_fighting(float limit) { return fighting(g_players[0], limit) || fighting(g_players[1], limit) ? 1 : 0; }

// Factory_B: a player (+0x20C 0x1000000) below -0.9 (+0x70).
bool player_low(const Creature* p, float y) { return p && (p->f20c & 0x1000000u) && p->pos[1] < y; }

// DAT_803E0198 +1: the sock the game camera follows (its record at 803E0118 +0x80), -1 none.
int trigger_area() { return GameCameraSock(); }

// 800CC5D8: Kamino_C (area 7, level 0x37) with the player in trigger area 0x15 (the disco).
bool kamino_disco() {
  if (area_id() != 7 || level_id() != 0x37) return false;
  return trigger_area() == 0x15;
}
// 800CC610: DAT_802DA6BD == 2 (800BF2CC: the disco floor done). Only reached in the disco.
bool kamino_dancing() { return KaminoCDiscoStage() == 2; }
// 800CC558: area 7: Kamino_A in a minicut (DAT_8040AFAC) or trigger area 5 / 6; Kamino_E outside a minicut and
// trigger area 0x1E.
bool kamino_inside() {
  if (area_id() != 7) return false;
  if (level_id() == 0x36) {
    if (MinicutActive()) return true;
    const int t = trigger_area();
    return t == 5 || t == 6;
  }
  if (level_id() != 0x39) return false;
  if (MinicutActive()) return false;
  return trigger_area() != 0x1E;
}

// The pod race's moments (level_cbs.cpp): 8015015C Tusken shots, 801500F0 Sebulba, 80150068 Anakin's pod.
bool pod_tusken() { return PodRaceMusicTusken(); }
bool pod_sebulba() { return PodRaceMusicSebulba(); }
bool pod_explode() { return PodRaceMusicExplode(); }

void next_time() {  // DAT_8040B21C = (DAT_8040B21C + 1) % count
  const int n = count_of(g_row);
  g_next_time = n ? (g_next_time + 1) % n : 0;
}

// 800E4DF4: the levels' own rules. 1: the update's fight test is skipped (and the soundtrack return).
int level_rules() {
  const int lv = level_id();
  switch (lv) {
    case 0x37: {  // Kamino_C
      if (!option()) return 0;
      if (!kamino_disco()) {
        if (g_disco != 0) {  // (out of the disco: back to the level's pair)
          g_want = players_fighting(3.0f);  // (801A6800)
          MusicClearNext();
          if (g_want == 0) {
            MusicChange(quiet_of(g_row), 1);
            MusicNext(action_of(g_row));
          } else {
            MusicSetStart(time_of(g_row, g_next_time));
            MusicChange(action_of(g_row), 1);
            MusicNext(quiet_of(g_row));
            next_time();
          }
          g_disco = 0;
          g_preloaded = 1;
          g_playing = g_want;
          g_hold = 1.0f;  // (801A6804)
        }
        return 0;
      }
      g_preloaded = 1;
      if (kamino_dancing() && g_disco != 0) {
        g_want = 1;
        return 1;
      }
      g_want = 0;
      if (MusicState() != 4) return 1;
      if (MusicCurrent() == 0x36 && g_disco == 0) {  // (Ep2_1_QuietB_E)
        MusicClearNext();
        MusicNext(0x3C);  // Ep2_1_StarWarsDisco
        g_disco = 1;
      }
      return 1;
    }
    case 0x2F:  // Maul_D
      if (g_action == -1) return 1;
      if (g_playing != 0) g_maul = 1;
      if (g_maul == 0) return 0;
      if (AIBaddieCount() < 2 && GameCameraCut() == 0) {  // (DAT_80408D04, DAT_8040AFA8)
        if (AIBaddieCount() == 1) {
          g_want = GameCameraCut();
          return 1;
        }
        return 0;
      }
      g_want = 1;
      return 1;
    case 0x1B: case 0x1C: case 0x1D: {  // the pod race: its stingers waiting on the other voice
      const int st = MusicState();
      if (st == 0xB || st == 0xC || st == 0xD) return 0;
      if (pod_tusken()) MusicNext(0x8A);           // Ep1_PodRace_Tusken
      else if (pod_sebulba()) MusicNext(0x88);     // Ep1_PodRace_Sebulba
      else if (!pod_explode()) MusicNext(0x8C);    // Ep1_AnakinPodExplode
      else MusicNext(0x8E);                        // Ep1_MawhonicCrash
      return 0;
    }
    case 0x30:  // Maul_E
      g_want = 0;
      return 1;
    case 0x36: {  // Kamino_A
      if (kamino_inside()) {
        g_area_count = 0;
      } else if (g_area_count < 0x10) {
        ++g_area_count;
      }
      int id;
      if (g_area_count == 0x10) {  // (outside: the A pair, 0x30 / 0x32 / 0x34)
        const int c = MusicCurrent();
        if (c == 0x30 || c == 0x34 || c == 0x32) return 0;
        if (option()) {
          MusicChange(0x30, 1);
          MusicNext(0x32);
          return 0;
        }
        id = 0x34;
      } else {  // (inside, after the midtro: the B pair, 0x36 / 0x38 / 0x3A)
        const int c = MusicCurrent();
        if (c == 0x36 || c == 0x3A || c == 0x38) return 0;
        if (g_midtro == 0) return 0;
        if (option()) {
          MusicChange(0x36, 1);
          MusicNext(0x38);
          return 0;
        }
        id = 0x3A;
      }
      MusicChange(id, 1);
      return 0;
    }
    case 0x4C: case 0x4D: {  // Gunship: its explosion waiting
      const int st = MusicState();
      if (st == 0xB || st == 0xC) return 0;
      MusicNext(0xBC);  // Ep2_GunshipExplode
      return 0;
    }
    case 0x42:  // Factory_B: a player down the shaft: Ep2_2_Action from then on
      if (g_action != -1) {
        if (!option()) return 0;
        if (!player_low(g_players[0], -0.9f) && !player_low(g_players[1], -0.9f)) return 0;  // (801A67F8)
        g_action = -1;
        MusicSetStart(0.0f);  // (801A67FC)
        MusicChange(0x40, 1);
      }
      return 1;
    case 0x58:  // Cruiser_A: the Action during camera cuts
      if (g_action == -1) return 1;
      if (GameCameraCut() != 0) {
        g_want = 1;
        return 1;
      }
      return 0;
    case 0x56: {  // Dogfight_A: its end waiting; after a soundtrack Ep3_1's Action / ambience
      const int st = MusicState();
      if (st != 0xB && st != 0xC) {
        MusicNext(0xCA);  // Ep3_DogfightDie
        return 0;
      }
      if (g_cut_first == 0) return 0;
      MusicClearNext();
      dogfight_start_by_socks();  // 80146CA4
      MusicNext(option() ? 0x52 : 0x54);
      return 0;
    }
    case 0x7B: {  // Dexter's Diner: room 4 (DAT_803ED3AC, 800CC6E4) outside
      int id;
      if (DinerRoom() != 4) {
        const int c = MusicCurrent();
        if (c == 4 || c == 6) return 0;
        if (!option()) {
          MusicChange(6, 1);
          return 0;
        }
        id = 4;
      } else {
        const int c = MusicCurrent();
        if (c == 8 || c == 10) return 0;
        id = option() ? 8 : 10;
      }
      MusicChange(id, 1);
      return 0;
    }
    default:
      return 0;
  }
}

// 800E5454: a soundtrack's end. 1 while one plays (the update stops there).
int cut_return() {
  const int st = MusicState();
  if (st == 0xB || st == 0xC) {
    if (g_cut_first == 0) return 1;
    g_in_cut = 1;
    g_cut_entry = 0;
    g_cut_first = 0;
    for (std::uint32_t e = kCuts; s16(e) != -1; e += 0x10u) {
      if (s16(e) != MusicPrevious()) continue;
      g_cut_entry = std::int32_t(e);
      MusicClearNext();  // (state 0xB: the music to come back to)
      if (!option()) MusicNext(s16(e + 6));
      else if (s16(e + 8) == 0) MusicNext(s16(e + 2));
      else MusicNext(s16(e + 4));
      const int q = s16(e + 2);
      if (q == -1) {
        g_action = -1;
        return 1;
      }
      int r = 0;
      while (quiet_of(r) != -1 && quiet_of(r) != q) ++r;
      if (quiet_of(r) != q) {
        g_action = -1;
        return 1;
      }
      g_action = action_of(r);
      g_preloaded = 1;
      g_want = s16(e + 8);
      g_row = r;
      g_next_time = 1;
      g_playing = s16(e + 8);
      g_hold = 5.0f;  // (801A6808)
      return 1;
    }
    return 1;
  }
  if (!option()) {
    if (g_cut_entry == 0) {
      g_cut_first = 1;
      g_in_cut = 0;
      return 0;
    }
  } else {
    if (g_cut_entry == 0) {
      if (g_in_cut != 0 && g_action != -1) {  // (back from a soundtrack with no entry: the other one of the pair)
        if (MusicCurrent() == quiet_of(g_row)) {
          g_playing = g_want = 0;
          g_hold = 1.0f;  // (801A680C)
          MusicClearNext();
          MusicNext(action_of(g_row));
        } else if (MusicCurrent() == action_of(g_row)) {
          g_playing = g_want = 1;
          g_hold = 1.0f;
          MusicClearNext();
          MusicNext(quiet_of(g_row));
        }
        g_preloaded = 1;
      }
      g_cut_first = 1;
      g_in_cut = 0;
      return 0;
    }
    const std::uint32_t e = std::uint32_t(g_cut_entry);
    if (s16(e + 8) == 1) {
      if (s16(e + 2) != -1) MusicNext(s16(e + 2));
    } else if (s16(e + 4) != -1) {
      MusicNext(s16(e + 4));
    }
  }
  const std::uint32_t e = std::uint32_t(g_cut_entry);
  const std::uint32_t flag = gc::load<std::uint32_t>(e + 0xCu);
  // The entry's +0xC: a pointer the original sets to 1 (*(int*)flag = 1). In the DOL's table (801DD2F8, never
  // written) only entry 0 (Ep2_KaminoMidtro) has one, DAT_8040B204, kept here as g_midtro; any other word goes to
  // the emulated memory as written.
  if (flag == 0x8040B204u) g_midtro = 1;
  else if (flag != 0) gc::store<std::uint32_t>(flag, 1u);
  g_cut_entry = 0;
  g_in_cut = 0;
  g_cut_first = 1;
  return 0;
}

}  // namespace

void LevelMusicStart(int id) {  // 800E595C
  if (id == 0x72) {  // (Ep4_Bonus_Action the first time, then its Quiet)
    if (g_bonus != 0) id = 0x70;
    if (id == 0x72) g_bonus = 1;
  }
  MusicClearNext();
  g_opt_start = option();
  const bool none = id == -1;
  int row = 0;
  while (quiet_of(row) != -1 && quiet_of(row) != id && action_of(row) != id) ++row;
  int ar = 0;
  while (amb_music(ar) != -1 && amb_music(ar) != id) ++ar;
  g_amb_row = -1;
  g_row = -1;
  const bool in_row = quiet_of(row) == id || action_of(row) == id;
  bool tail = false;
  if (amb_music(ar) != id || none || (g_amb_row = ar, option() != 0)) {
    g_cut_first = 1;
    const int st = MusicState();
    if (st != 0xB && st != 0xC && st != 0xD) {
      if (!none) MusicChange(id, 1);
      if (!in_row || none) {
        g_action = -1;
        if (trace()) std::fprintf(stderr, "[lmusic] start %d: no pair\n", id);
        return;
      }
      g_row = row;
      MusicClearNext();
      MusicSetStart(0.0f);  // (801A6820)
      if (quiet_of(row) == id) {
        g_force = 0;
        g_playing = 0;
        MusicNext(action_of(row));
      } else {
        g_playing = 1;
        g_force = 1;
        MusicNext(quiet_of(row));
      }
      tail = true;
    } else if (!none) {
      MusicNext(id);
    }
  } else {
    const int st = MusicState();
    if (st == 0xB || st == 0xC || st == 0xD) MusicNext(amb_track(ar));
    else MusicChange(amb_track(ar), 1);
  }
  if (!tail) {
    if (!in_row || none) {
      if (trace()) std::fprintf(stderr, "[lmusic] start %d: amb row %d\n", id, g_amb_row);
      return;
    }
    if (quiet_of(row) != id) {
      g_playing = 1;
      g_force = 1;
    } else {
      g_force = 0;
      g_playing = 0;
    }
    g_row = row;
  }
  g_in_cut = 0;
  g_hold = 1.0f;  // (801A681C)
  g_next_time = 1;
  g_preloaded = 1;
  g_action = action_of(row);
  if (trace())
    std::fprintf(stderr, "[lmusic] start %d: row %d (quiet %d action %d) amb %d\n", id, g_row, quiet_of(row),
                 g_action, g_amb_row);
}

void LevelMusicUpdate(float dt) {  // 800E5714
  if (level_rules() == 0) {
    if (cut_return() != 0) return;
    if (g_action == -1) return;
    g_want = players_fighting(3.0f);  // (801A6810)
  } else if (g_action < 0) {
    return;
  }
  if (g_want == 0 && g_force != 0) g_want = 1;
  else g_force = 0;
  if (g_opt_start == 0) return;
  if (0.0f < g_hold) {  // (801A6814)
    g_hold -= dt;
    return;
  }
  if (g_playing == g_want || MusicOpening()) {
    if (g_playing == 0 && MusicState() == 4 && !MusicOpening() && g_preloaded == 0) {  // (the Action again)
      g_preloaded = 1;
      MusicClearNext();
      MusicSetStart(time_of(g_row, g_next_time));
      MusicNext(g_action);
      next_time();
    }
  } else {
    if (trace()) std::fprintf(stderr, "[lmusic] %s\n", g_want ? "action" : "quiet");
    MusicSwap(g_want != 0 ? 3 : 2);
    g_playing = g_want;
    if (g_want != 0) {
      g_hold = 6.0f;  // (801A6818)
      g_preloaded = 0;
    }
  }
}

void LevelMusicOptionChanged() {  // 800E5C14
  if (g_opt_start == option()) return;
  bool kept = false;
  MusicClearNext();
  const int lv = level_id();
  auto level_pair = [&]() {  // (joined_r0x800e60f8)
    kept = true;
    if (g_want == 0) {
      MusicLevel(0.0f, quiet_of(g_row));
      MusicNext(action_of(g_row));
    } else {
      MusicLevel(0.0f, action_of(g_row));
      MusicNext(quiet_of(g_row));
    }
  };
  auto general_tail = [&]() {  // (800E60D0: the option, then the row)
    if (!option()) {
      MusicLevel(0.0f, amb_track(g_amb_row));
      return;
    }
    if (g_row != -1) return level_pair();
    MusicLevel(0.0f, amb_music(g_amb_row));
  };
  auto general = [&]() {  // (LAB_800e6000)
    if (g_amb_row == -1) return;
    g_want = players_fighting(3.0f);  // (801A6830)
    if (g_want == 0 && g_force != 0) g_want = 1;
    general_tail();
  };
  int id = -1;
  if (lv == 0x42) {
    // (Factory_B: Ep3_2's tracks, 0x56 / 0x58 / 0x5A, as written.)
    g_playing = 0;
    if (!option()) id = 0x5A;
    else if (player_low(g_players[0], -0.9f) || player_low(g_players[1], -0.9f)) id = 0x58;  // (801A6828)
    else id = 0x56;
  } else if (lv == 0x37) {
    if (!option()) {
      g_want = 0;
      MusicLevel(0.0f, amb_track(g_amb_row));
    } else if (kamino_disco()) {
      g_disco = 1;
      if (!kamino_dancing()) {
        g_want = 0;
        MusicLevel(0.0f, quiet_of(g_row));
        MusicNext(0x3C);
      } else {
        g_want = 1;
        MusicLevel(0.0f, 0x3C);
        MusicNext(quiet_of(g_row));
      }
    } else {
      g_want = players_fighting(3.0f);
      if (g_want == 0 && g_force != 0) g_want = 1;
      general_tail();
    }
  } else if (lv == 0x36) {
    g_want = 0;
    if (option()) {
      kept = true;
      if (!kamino_inside()) {
        MusicLevel(0.0f, 0x30);
        MusicNext(0x32);
      } else {
        MusicLevel(0.0f, 0x36);
        MusicNext(0x38);
      }
    } else {
      id = kamino_inside() ? 0x3A : 0x34;
    }
  } else if (lv == 0x56) {
    dogfight_start_by_block();  // 80146C74
    g_want = 0;
    MusicLevel(-1.0f, option() ? 0x52 : 0x54);  // (801A6824)
  } else if (lv == 0x7B) {
    g_want = 0;
    if (DinerRoom() != 4) id = option() ? 4 : 6;
    else id = option() ? 8 : 10;
  } else {
    general();
  }
  if (id != -1) MusicLevel(0.0f, id);  // (801A682C)
  if (!kept) MusicClearNext();
  g_in_cut = 0;
  g_hold = 1.0f;  // (801A6834)
  g_playing = g_want;
  g_next_time = 1;
  g_preloaded = 1;
  g_opt_start = option();
}

int LevelMusicOption() { return option(); }

void LevelMusicReset() {  // 800E6320
  g_bonus = 0;
  g_midtro = 0;
  g_area_count = 0;
  g_maul = 0;
}

}  // namespace lsw
