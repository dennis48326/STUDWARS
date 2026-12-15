// lego main.c: main (800A0844), port in progress.
//
// The original is one blocking function: start-up, then a level loop ("NewLevel"), inside it a mode
// loop ("NewMode"), inside that the frame loop. Each frame ends in fn_80025A70 (the swap / retrace wait);
// on the PC that is where the frame goes to aurora (PcFrameBoundary), which also says when to stop.
// Unported calls are LSW_STUB(address) in the original's order.
//
// Level change: the frame loop runs until a new level (DAT_804093B0) or mode (DAT_8040913C) is asked for.
// The game code that asks (the title menu, level ends, ...) is not ported: LSW_LEVEL_CHANGE="<frames>:<name>
// [,<frames>:<name>...]" stands in for it (after that many frames in the level, the named level is asked for).
#include "game/credits.hpp"
#include "game/sway.hpp"
#include "game/trails.hpp"
#include "game/sfx_queue.hpp"
#include "game/fade_specials.hpp"
#include "game/burnout.hpp"
#include "game/pathcnx.hpp"
#include "game/turrets.hpp"
#include "game/blasts.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/main.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/gcutscn.hpp"
#include "game/obj_effects.hpp"
#include "game/terrain.hpp"
#include "game/force.hpp"
#include "game/aisys.hpp"
#include "game/aiscript.hpp"
#include "game/obstacles.hpp"
#include "game/pushers.hpp"
#include "game/rtl.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/numath.hpp"
#include "nu2/ngc_saveload.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_reset.hpp"
#include "nu2/ngc_saveload.hpp"
#include "game/screen_mtls.hpp"
#include "game/frame_end.hpp"
#include "game/letterbox.hpp"
#include "nu2/ngc_shadow.hpp"

#include "game/camera.hpp"
#include "game/apisave.hpp"
#include "game/frontend.hpp"
#include "game/gamemenu.hpp"
#include "game/gamepad.hpp"
#include "platform/overlay.hpp"
#include "platform/pc_gfx.hpp"
#include "game/gcmem.hpp"
#include "game/gametext.hpp"
#include "game/hints.hpp"
#include "game/hud.hpp"
#include "game/parts.hpp"
#include "game/pickups.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/level.hpp"
#include "game/level_sounds.hpp"
#include "game/minicut.hpp"
#include "game/music.hpp"
#include "game/sfx.hpp"
#include "game/level_music.hpp"
#include "nu2/nusound.hpp"
#include "nu2/nusfx.hpp"
#include "nu2/ngc_logo.hpp"
#include "game/freeplay_menu.hpp"
#include "game/loader.hpp"
#include "nu2/nurndr.hpp"
#include "nu2/nustream.hpp"
#include "nu2/nutexanm.hpp"
#include "game/level_doors.hpp"
#include "game/crawl.hpp"
#include "platform/scene_view.hpp"
#include "game/level_cbs.hpp"
#include "game/effects.hpp"
#include "game/options.hpp"
#include "game/status.hpp"
#include "game/shop.hpp"
#include "lsw/port.hpp"
#include "nu2/nupad.hpp"
#include "platform/pc_frame.hpp"
#include "platform/scene_view.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {
// 80109720: the hurting particles near the eye (80063A58(50.0, 803E01F4)), then each player (801D5338) alive,
// out of its hit pause (+0x1044 <= 0), not ignoring hits (+0x102C <= 0) and without +0xF28 0x10 takes a hit
// (800D407C(0, p, 1)) for a trail sphere and again for a ring holding its centre (+0x90; radius +0xBC,
// y scale +0x1030).
void PlayersDebrisHits() {
  const int near = DebrisHazardsGather(50.0f, GameCamera().mtx[3]);
  static int s_near = 0;  // (not in the original: LSW_TRACE_HAZARDS)
  if (near != s_near && std::getenv("LSW_TRACE_HAZARDS")) std::fprintf(stderr, "[hazards] %d near the eye\n", near);
  s_near = near;
  // LSW_HAZARD_TEST=<effect>[:frames] (not in the original): after that many calls, the effect runs at player 1's feet.
  if (const char* t = std::getenv("LSW_HAZARD_TEST")) {
    static int calls = 0, id = -1;
    const char* colon = std::strchr(t, ':');
    const int at = colon ? std::atoi(colon + 1) : 600;
    if (++calls == at && g_players[0]) {
      const std::string name(t, colon ? std::size_t(colon - t) : std::strlen(t));
      const int fx = DebrisFindEffect(name.c_str());
      const float* p = g_players[0]->pos;
      std::fprintf(stderr, "[hazards] test: %s (effect %d) at %g %g %g\n", name.c_str(), fx, p[0], p[1], p[2]);
      if (fx >= 0) DebrisInstStart(p, id, fx);
    }
  }
  for (Creature* c : g_players) {
    if (!c || c->dead != 0 || !(c->x1044 <= 0.0f)) continue;
    if (!(c->x102c <= 0.0f) || (c->f28 & 0x10)) continue;
    if (DebrisHazardTrailAt(c->radius, c->yscale, c->mid) != -1) {
      if (std::getenv("LSW_TRACE_HAZARDS")) std::fprintf(stderr, "[hazards] player hit by a particle trail\n");  // (not in the original)
      CreatureTakeHit(nullptr, *c, 1);
    }
    if (DebrisHazardRingAt(c->radius, c->yscale, c->mid) != -1) {
      if (std::getenv("LSW_TRACE_HAZARDS")) std::fprintf(stderr, "[hazards] player hit by a particle ring\n");  // (not in the original)
      CreatureTakeHit(nullptr, *c, 1);
    }
  }
}

long g_frames_left = -1;  // --frames, over the whole run
bool g_stop = false;

long g_boundaries = 0;  // (frames passed: for traces)
bool frame_boundary() {  // 80025A70 + the run's frame limit
  ++g_boundaries;
  NuRndrSwap();          // 80025A70: the frame records walked, DAT_80407DE4 = 0
  NuStreamSwap();       // 8002CEF4 (after 80037188 / 8001280C)
  NuVideoFrameCopy();   // 80036858 (an asked-for frame copy)
  NuResetFadeDraw();    // 80036858 -> 80035A24 (the reset's black quad)
  if (!NuResetTick(1, g_card.busy_mount, g_card.busy_write)) g_stop = true;  // 80036858's end: 80038210
  // 80047404 (the music thread: one tick a retrace), 800455A4 (the AX frame callback: here once a retrace). PC: the
  // retraces the frame stood for (pc_gfx.hpp; always 1 at 60 frames a second).
  for (int r = 0; r < PcRetraces(); ++r) NuSoundStreamTick(), NuSfxTick();
  if (!PcFrameBoundary()) g_stop = true;
  if (g_frames_left > 0 && --g_frames_left == 0) g_stop = true;
  return !g_stop;
}

// The blank frames main draws between start-up steps (two each time): nurndr begin (800274BC), clear
// (8002765C, colour 0xB00 flags), end (80027564), swap (80025A70). (DAT_80408ED0 set: 8009E6FC instead.)
// (colour: NuInitHardware's own five pass 0x80808080.)
bool blank_frames(int n, std::uint32_t colour = 0) {
  for (int i = 0; i < n; ++i) {
    NuRndrBegin();  // 800274BC
    NuRndrClear(0xB00, colour);  // 8002765C
    NuRndrEnd();  // 80027564
    if (!frame_boundary()) return false;
  }
  return true;
}

// The front-end starfield (800BA0EC / 800BA1AC / 800B4A88). 800BA0EC (from 800CA018 after stuff\things.gsc):
// DAT_80408F64 = NuGScnLoad("stuff\starfield.gsc"), the 4 specials 803E8660 (0xC each) cleared (80155D54(.., 0,
// 0x30)) and found as "ball1".."ball4" (80012D00(.., 1)). Like stuff\things.gsc it is kept for the whole run (the
// port never frees it: a static owner would free it after the geometry's teardown).
NuGScn* g_starfield = nullptr;  // DAT_80408F64
NuSpecial g_balls[4];                 // 803E8660
void starfield_load() {  // 800BA0EC
  g_starfield = NuGScnLoad("stuff\\starfield.gsc").release();
  for (NuSpecial& b : g_balls) b = NuSpecial{};
  static const char* const kBall[4] = {"ball1", "ball2", "ball3", "ball4"};  // 801A1630..48
  for (int i = 0; i < 4; ++i) NuSpecialFind(g_starfield, &g_balls[i], kBall[i], 1);
  if (std::getenv("LSW_TRACE_STARFIELD"))  // (not in the original)
    std::fprintf(stderr, "[starfield] stuff\\starfield.gsc %s, balls %d %d %d %d\n", g_starfield ? "loaded" : "missing",
                 int(NuSpecialExists(&g_balls[0])), int(NuSpecialExists(&g_balls[1])), int(NuSpecialExists(&g_balls[2])),
                 int(NuSpecialExists(&g_balls[3])));
  if (std::getenv("LSW_TRACE_STARFIELD") && g_starfield)  // (not in the original)
    for (const NuInstAnim& r : g_starfield->inst_anims)
      std::fprintf(stderr, "[starfield] inst %d anim %d rate %.3f flags 0x%08X extra %.1f\n", r.inst, r.anim, r.rate,
                   r.flags, r.extra);
}

}  // namespace

// 800BA1AC: with the scene, its instance animations advanced by dt x 60 frames (80029050(dt x DAT_801A1A04 60)).
void StarfieldUpdate(float dt) {
  if (g_starfield) NuGScnUpdate(*g_starfield, dt * 60.0f);  // 80029050
}

// 800B4A88(level): the fade's draw = the starfield's balls at alpha `level`, only with the scene (DAT_80408F64).
// The alpha: on the titles (world +0x198 0x7C) x the front end's fade (DAT_8040B0BC); on the credits (0x7D) with
// DAT_8040B060 3, x DAT_8040B0E4; else on the status screen (menu 0x1B) whose record (801DCF5C) has byte +0x30[+0x4E]
// 13: 0 from +0x44 >= 0.5 (DAT_801A1650), else 1 - 2 x +0x44. Above 0 (DAT_801A1658): each ball that exists drawn
// with its matrix (800133FC, copied) by 800272A0.
void FadeDraw(float a) {  // 800B4A88
  if (!g_starfield) return;
  const LevelWorld* w = CurrentWorld();
  const int lvl = w ? w->level : -1;  // PTR_DAT_80409410 +0x198
  if (lvl == kLevelTitles) a *= g_frontend_fade;  // DAT_8040B0BC
  else if (lvl == kLevelCredits) {
    if (LevelEndStates()[0] == 3) a *= Credits().fade;  // (DAT_8040B060 3: x DAT_8040B0E4)
  }
  else if (MenuCurrent() == 0x1B) StatusExitFade(a);  // (801DCF5C: its exit step)
  if (!(0.0f < a)) return;
  for (NuSpecial& b : g_balls) {
    if (!NuSpecialExists(&b)) continue;  // 800130F4
    float m[4][4];
    NuSpecialMatrix(b, m);  // 800133FC (its 0x40 bytes copied)
    NuSpecialDrawAlpha(a, b, m);  // 800272A0
  }
}

namespace {

// 800CA018 (8014C20C queues it on the loader thread, 8009D000 -> 8009D550, at the legal screen's 0.6 s; the port's
// loader runs it at once in that frame).
void boot_loads() {
  PartsInit(0x20);   // (800CA018: 80071E9C, DAT_80408888 = 32)
  SwayReset();       // 80043F1C, 80043050 (800CA018)
  TrailsInit();      // 8010B140(&DAT_80408F6C, .., "stuff\streak.pnt") (800CA018)
  DebrisBootLoad();  // (800CA018: stuff\general.ptl, stuff\char.ptl, the global table DAT_80408F74)
  EffectsBootLoad();  // (800CA018: 801409B4, the effect pool DAT_804098D8 of 0x40)
  NuShadowBootLoad();  // (800CA018: the shadow material DAT_8040AF7C, "stuff\gradient")
  NuTexAnimInit();         // (800CA018: 80015BD0)
  NuTexAnimAssembleAll();  // (800CA018: 800A1FF0, the .ats programs)
  ThingsLoad();  // (800CA018: stuff\things.gsc, DAT_80408F60)
  starfield_load();  // (800CA018: 800BA0EC, after 8006647C)
  EmittersBootLoad();  // (800CA018: stuff\general.par with the things scene: empty on the disc)
  FadeMaterialsInit();  // (800CA018: 8009D9D8)
  AIScriptsLoadGlobal();  // (800CA018's end: 8007E3CC("scripts"))
}

// 8009D000: post 8009D550 (DAT_80408E84++, 800CA018) with the done 8009D540 (DAT_80408E84--).
void post_boot_loads() {
  LoaderPost([](LoaderJob&) { LoaderBusyAdd(1); boot_loads(); }, LoaderDoneBusy, nullptr, 0);
}
}  // namespace

void BootLoadsNow() { boot_loads(); }

namespace {

// 8009D0AC: post 8009D57C (DAT_80408E84++; DAT_80408E88 = 800092F0("chars\charstxt.fpk", the top 1 MB of the arena
// DAT_80408F8C, 4)) with the done 8009D540. The file is not on the disc: 800092F0 returns 0, DAT_80408E88 stays 0
// (its readers, the character texts, are not ported).
void post_charstxt() {
  LoaderPost([](LoaderJob&) { LoaderBusyAdd(1); }, LoaderDoneBusy, nullptr, 0);
}

// The legal screen (8014BFEC): stuff\legal_CUBE_<language>.gsc's "legal" special and its matrix.
std::unique_ptr<NuGScn> g_legal;
NuSpecial g_legal_sp;
float g_legal_mtx[4][4] = {};
float g_legal_alpha = 0.0f;

void legal_load() {  // 8014BFEC
  // DAT_8040B100 (the language) -> the file; the attract demo (DAT_80408FE0) would take "legal" (not ported). For
  // French / English DAT_80409C70 = the language (read by nothing ported).
  static const char* const names[8] = {"legal_CUBE_US", "legal_CUBE_french", "legal_CUBE_english",
                                       "legal_CUBE_italian", "legal_CUBE_spanish", "legal_CUBE_danish",
                                       "legal_CUBE_dutch", "legal_CUBE_jap"};
  const char* n = unsigned(g_language) < 8u ? names[g_language] : names[0];
  const std::string path = std::string("stuff\\") + n + ".gsc";
  g_legal = NuGScnLoad(path.c_str());  // (in the top 4 MB below DAT_80408F8C)
  g_legal_sp = NuSpecial{};
  if (g_legal) {
    NuSpecialFind(g_legal.get(), &g_legal_sp, "legal", 1);  // 80012D00
    if (NuSpecialExists(&g_legal_sp)) NuSpecialMatrix(g_legal_sp, g_legal_mtx);  // 800130F4, 800133FC
  }
  static const bool trace = std::getenv("LSW_TRACE_LOGOS") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[logos] %s: scene %s, special %s\n", path.c_str(), g_legal ? "loaded" : "missing",
                 NuSpecialExists(&g_legal_sp) ? "found" : "missing");
}

void legal_draw() {
  if (NuSpecialExists(&g_legal_sp)) NuSpecialDrawAlpha(g_legal_alpha, g_legal_sp, g_legal_mtx);  // 800272A0
}

// 8014C20C, from main after the blank frames. The font (800E3300) and the default camera (801B0F08's identity
// matrix, 80023D5C); dt = DAT_80408E98; DAT_80408C50 = 3 blocks, DAT_80408C54 = 0, DAT_80409128 = 0 (read by nothing
// ported); the current world (PTR_DAT_80409410) is cleared over the loop (none at boot here). Each frame: the pads
// (800A1BD4), the card driver (8007AC0C), the camera (80023D5C), then by state:
//   0: the texts (800E2944) (DAT_80408E64, never set: stuff\lego.ico and its size in blocks), -> 1 (the attract demo,
//      DAT_80408FE0: -> 2 at once, not ported);
//   1: once the card driver's first status is in (DAT_80408210 1): menu 1018 (0x3FA); when the menus are gone
//      (DAT_80408A24 0): the legal scene (8014BFEC) and -> 2; while a menu is up, the menu input (800B203C);
//   2: the legal screen's clock t: alpha 2t before 0.5 s; passing 0.6 s the boot loads are queued (8009D000) and t
//      jumps to max(0.6, 6 - 0.6 - 3) = 2.4; alpha 1 to 5.5 (DAT_80409C5C 6 - 0.5), 1 - 2(t - 5.5) to 6, 0 to 6.1;
//      then, once the loader is idle (8009D414), the scene is freed (8002A3A8) and -> 3;
//   3: 1.8 s (DAT_801AFB14) -> 4, the end.
// The flash clock (800B9974 / DAT_8040AF10) and the sounds (80044D4C unless DAT_804086E8). Draw: clear
// (8002765C(1, 0xB00)), 2D mode (8007BF24), in 2 the special with its alpha (800272A0) when above 0, in 1 the menu
// (80076B94(0)); in 3 / 4 8014BEB0 draws the texture 803DEE58 (nothing writes it: returns). Afterwards 8009D0AC
// queues chars\charstxt.fpk (not on the disc, see CharConfigLoad) and waits for the loader, drawing 8014BEB0 (nothing).
// Test hook (not in the original): headless runs skip the screens (8 s of frames) unless LSW_LOGOS=1; the font,
// texts and boot loads still happen.
bool boot_logos() {
  GameFontLoad("stuff\\lego_font_06");  // 800E3300
  const float ident[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  GameCameraSetMatrix(ident);  // (801B0F08 -> DAT_8040AF5C)
  g_save.file_blocks = 3;  // DAT_80408C50
  g_save.need_blocks = 0;  // DAT_80408C54
  static const bool play = !PcHeadless() || std::getenv("LSW_LOGOS") != nullptr;
  static const bool trace = std::getenv("LSW_TRACE_LOGOS") != nullptr;  // (not in the original)
  if (!play) {
    GameTextLoad();  // 800E2944
    post_boot_loads();  // (the headless path: the boot loads queued at once)
    post_charstxt();
    return true;
  }
  float dt = g_frame_dt;  // DAT_80408E9C = DAT_80408E98 (PC: the frame's step, re-read each frame: 1/60 at the original's rate, pc_gfx.hpp)
  int state = 0;
  bool card_menu = false;  // DAT_80409C58
  float t = 0.0f;
  g_legal_alpha = 0.0f;  // dVar16
  long frames = 0;
  while (state != 4) {
    dt = g_frame_dt;
    NuPadRead();  // 800340E0 (the frame's hardware update)
    GamePadUpdate(0), GamePadUpdate(1);  // 800A1BD4
    ApiSaveTick();  // 8007AC0C
    GameCameraApply(GameCamera());  // 80023D5C
    const int was = state;
    if (state == 0) {
      GameTextLoad();  // 800E2944
      state = 1;
    } else if (state == 1) {
      if (!card_menu) {
        if (g_card.done == 1) {
          card_menu = true;
          MenuSet(0x3FA, 0);  // 80075D00(0x3FA, 0, -1)
        }
      } else if (MenuCurrent() == -1) {  // (DAT_80408A24 == 0)
        state = 2;
        legal_load();  // 8014BFEC
        t = 0.0f;
      } else {
        MenuInput();  // 800B203C
      }
    } else if (state == 2) {
      float n = t + dt;
      if (n < 0.5f) {
        g_legal_alpha = n + n;
      } else if (n < 6.0f - 0.5f) {
        if (t < 0.6f && 0.6f <= n) {
          post_boot_loads();  // 8009D000 (8009D550 -> 800CA018 on the loader thread)
          n = std::max(6.0f - 0.6f - 3.0f, 0.6f);
        }
        g_legal_alpha = 1.0f;
      } else if (n < 6.0f) {
        g_legal_alpha = 1.0f - 2.0f * (n - (6.0f - 0.5f));
      } else if (n < 6.0f + 0.1f) {
        g_legal_alpha = 0.0f;
      } else if (LoaderBusy() == 0) {  // 8009D414 (the port's jobs end at their post: always idle here)
        g_legal.reset();  // 8002A3A8
        g_legal_sp = NuSpecial{};
        state = 3;
        n = 0.0f;
      }
      t = n;
    } else if (state == 3) {
      t += dt;
      if (1.8f <= t) state = 4;
    }
    if (trace && state != was) std::fprintf(stderr, "[logos] frame %ld: state %d -> %d\n", frames, was, state);
    // 800B9974 / 8000B2C4: the flash clock (MenuInput keeps it here).
    if (!BootNoSound()) SfxFrame();  // 80044D4C (DAT_804086E8)
    NuRndrBegin();  // 800274BC
    NuRndrClear(0xB00, 0);  // 8002765C (then 2D mode 8007BF24)
    if (state == 2 && 0.0f < g_legal_alpha) SceneViewDrawLists(legal_draw);
    GameTextMode();  // 8007BF24
    if (state == 1) MenuDraw(0);  // 80076B94(0)
    // (3 / 4: 8014BEB0(min(1, 2t) x 128): 803DEE58 is 0, nothing drawn.)
    NuRndrEnd();  // 80027564 (the port ran the lists in SceneViewDrawLists)
    ++frames;
    if (!frame_boundary()) {  // 80025A70; 8009D238(0x78) (empty)
      g_legal.reset();  // (the run stopped here: freed while the geometry cache is still up)
      g_legal_sp = NuSpecial{};
      return false;
    }
  }
  if (trace) std::fprintf(stderr, "[logos] %ld frames\n", frames);
  post_charstxt();  // 8009D0AC (chars\charstxt.fpk on the loader thread), then 8009D414 waited for
  return true;
}

// 8009D5D0(seconds, what, out): the loading fade. a goes 0 -> 1 (out 0) or 1 -> 0 (out 1) by dt / |seconds| (0.1 s
// for 0; 8000ED40 = fabs) a frame (not while DAT_80408EE8, never set), the frame drawn after each step, until a
// arrives. Each frame: nurndr begin (800274BC), clear (8002765C(1, 0xB00)), the frame camera again (80023C70 ->
// 80023D5C), 2D mode (8007BF24), then by what:
//   "icons": the two players' icons (800D6968 with DAT_804094EC: specials by name in things.gsc) at scale 0.4 and
//     alpha a: type DAT_80409074 (3) on back 0xC9 at (-x, 0.16625), type DAT_80409078 (4) on back 200 (0xC8) at
//     (x, -0.16625) (DAT_80408EE0), x = DAT_80408EDC (0.1425), fading in sliding from x + 0.25 (sin(a x 90 deg));
//   "crawl" with an area: the area's crawl texts (800E2BA4) at the left, smaller (no caller on the disc passes it);
//   803DEE58 (0, never written): 8014BEB0; another string: it as text, colour a x (0, 191, 255) (unused).
//   none (null): nothing.
float g_fade_a = 0.0f;   // dVar13
float g_fade_x = 0.0f;   // fVar2
void loading_icons_draw() {
  HudIconThings(-g_fade_x, 0.16625f, 0.0f, 0.4f, g_fade_a, g_fade_a, 3, 0xC9, true);   // (DAT_80409074)
  HudIconThings(g_fade_x, -0.16625f, 0.0f, 0.4f, g_fade_a, g_fade_a, 4, 200, true);    // (DAT_80409078)
}
int g_area = -1;        // DAT_804093C8
bool loading_fade(float seconds, const char* what, int out) {
  float a = out ? 1.0f : 0.0f;
  const float to = out ? 0.0f : 1.0f;
  if (seconds == 0.0f) seconds = 0.1f;  // DAT_8019E7F0
  float step = g_frame_dt / std::fabs(seconds);  // DAT_80408E98 / 8000ED40 (PC: the frame's step, re-read each frame: 1/60 at the original's rate, pc_gfx.hpp)
  static const bool trace = std::getenv("LSW_TRACE_LOADING") != nullptr;  // (not in the original)
  long frames = 0;
  if (trace)
    std::fprintf(stderr, "[loading] fade %s starts at frame %ld (camera near %.3f far %.1f fov %.3f, at %.2f %.2f %.2f)\n",
                 what ? what : "(none)", g_boundaries, GameCamera().near_z, GameCamera().far_z, GameCamera().fov,
                 GameCamera().mtx[3][0], GameCamera().mtx[3][1], GameCamera().mtx[3][2]);
  while (a != to) {
    step = g_frame_dt / std::fabs(seconds);
    if (a > to) {
      a -= step;
      if (a < to) a = to;
    } else {
      a += step;
      if (a > to) a = to;
    }
    NuRndrBegin();  // 800274BC
    NuRndrClear(0xB00, 0);  // 8002765C
    GameCameraApply(GameCamera());  // 80023C70 + 80023D5C (the frame camera)
    // 8007BF24 (2D mode) comes here; the port runs the display lists first (the original runs them at 80027564,
    // after everything: the port's 2D mode would change their projection).
    if (what && std::strcmp(what, "icons") == 0) {
      g_fade_x = 0.1425f;  // DAT_80408EDC
      if (!out) {
        const float from = 0.1425f + 0.25f;  // + DAT_8019E7F4
        g_fade_x = (0.1425f - from) * NuSin(std::uint32_t(int(a * 16384.0f))) + from;  // 8000B080
      }
      g_fade_a = a;
      SceneViewDrawLists(loading_icons_draw);
    }
    GameTextMode();  // 8007BF24
    if (what && std::strcmp(what, "icons") != 0) {
      if (std::strcmp(what, "crawl") == 0 && g_area != -1) {
        // The area's texts at the left: the four title lines (scale 0.5, from y 0.75 down 0.15 a drawn line, colour
        // (0, 191, 255)), then the five paragraphs (8007B298 at x -0.85, width 1.7, at most 3 lines, flags 3,
        // down 0.4 each).
        CrawlTexts t;
        CrawlTextsOf(g_area, t);  // 800E2BA4(DAT_804093C8, ..)
        float y = 0.75f;          // DAT_8019E7FC
        for (const char* s : t.text) {
          if (!s) continue;
          GameTextDraw(0.0f, y, 1.0f, 0.5f, 0.5f, s, 0, 0, 0xBF, 0xFF, 0x80);  // 8007BE20
          y -= 0.15f;  // DAT_8019E804
        }
        for (int i = 0; i < 5; ++i, ++t.index) {
          const char* s = GameText(t.index);
          if (!s) continue;
          GameTextDrawLines(-0.85f, y, 1.0f, 0.5f, 0.5f, 1.7f, s, 3, 0, 0xBF, 0xFF, 3, 0x80);  // 8007B298
          y -= 0.4f;  // DAT_8019E810
        }
      } else {
        // Another string ("crawl" too with area -1; 803DEE58's texture is the null case above): it centred, colour
        // a x (0, 191, 255).
        GameTextDraw(0.0f, 0.0f, 1.0f, 1.0f, 1.0f, what, 0, unsigned(int(a * 0.0f)) & 0xFF,
                     unsigned(int(a * 191.0f)) & 0xFF, unsigned(int(a * 255.0f)) & 0xFF, 0x80);  // 8007BE20
      }
    }
    NuRndrEnd();  // 80027564 (the port ran the lists in SceneViewDrawLists)
    ++frames;
    if (!frame_boundary()) return false;  // 80025A70
  }
  if (trace) std::fprintf(stderr, "[loading] fade %s %s: %ld frames\n", what ? what : "(none)", out ? "out" : "in", frames);
  return true;
}

int g_level = -1;       // DAT_804093AC
int g_prev_level = -1;  // DAT_804093B4
int g_next_level = -1;  // DAT_804093B0
int g_prev_area = -1;   // DAT_8040AF98
int g_mode_next = -1;   // DAT_8040913C
int g_mode = 0;         // DAT_8040AFF4 (the mode played: 0 at each level, then the one asked for)
bool g_free_play = false;  // DAT_804091F8 (set by the free-play select 800DFC04, cleared by the chapter menu's story)

// LSW_LEVEL_CHANGE (stand-in for the game code that sets DAT_804093B0).
struct Change {
  long frames;
  std::string name;
};
std::vector<Change> g_changes;
void parse_changes() {
  const char* v = std::getenv("LSW_LEVEL_CHANGE");
  for (const char* p = v; p && *p;) {
    const char* end = std::strchr(p, ',');
    const std::string item(p, end ? end : p + std::strlen(p));
    const std::size_t colon = item.find(':');
    if (colon != std::string::npos) g_changes.push_back({std::atol(item.c_str()), item.substr(colon + 1)});
    p = end ? end + 1 : nullptr;
  }
}

std::uint8_t area_byte(int area, int off);  // (below)
LevelWorld* g_world_next = nullptr;  // PTR_DAT_80409414 (the world the next level goes into)
int g_load_level = -1;    // DAT_8040AF64: the level being loaded (-1: none)
int g_load_target = -1;   // DAT_8040AF60: the level the loader job loads
int g_other_loaded = 0;   // DAT_804093BC: the next world holds a level loaded ahead (8009CF30)
int g_load_abort = 0;     // DAT_8040AFF0: a load given up (set by 800CC0F8; read by 800CAEC0's tests: not ported)
float g_load_clock = 0;   // DAT_8040B01C: the load's time (the "Loading ..." line; ticked while DAT_8040AF64 != -1)

// 8009CF30 (on the loader thread; main waits with empty frames until DAT_8040AF64 = -1): when the next world is the
// current one, the other (unless the area (DAT_804093C8) has flag 8 at 801DC0A6, which keeps it: only an area -1 or
// a record without the flag reaches the swap); 800CAC5C(next, DAT_8040AF60) and, when that loads, DAT_8040AF64 =
// the level and 800CAEC0; DAT_8040AF64 = -1; DAT_804093BC = 1 when the next world holds a level (+0x190). Here it
// runs at once, in the posting frame (the port's loader has no thread).
void load_job(LoaderJob&) {
  LevelWorld* cur = CurrentWorld();  // PTR_DAT_80409410
  if (g_world_next == cur) {
    const bool swap = g_area == -1 || !(area_byte(g_area, 0x32) & 8);  // (801DC0A6 = 801DC074 + 0x32)
    if (swap) g_world_next = (g_world_next == &World(0)) ? &World(1) : &World(0);
  }
  if (!g_world_next) g_world_next = &World(0);  // (no current world before the first level: 803DB158)
  LevelWorld* next = g_world_next;
  // (The port's per-level globals follow the world slot: the original keeps them in the world record. A load ahead
  // runs while the current world plays, so its states are switched back after.)
  WorldStatesSwitch(WorldSlot(cur), WorldSlot(next));
  if (WorldSetLevel(*next, g_load_target)) {
    g_load_level = g_load_target;
    WorldStatesReset();
    WorldLoad(*next);
  }
  if (cur && cur != next) WorldStatesSwitch(WorldSlot(next), WorldSlot(cur));
  g_load_level = -1;
  if (next->loaded) g_other_loaded = 1;
}

// 800CAC5C(world, -1) at a level end. (The port's states of the world's slot are switched in around it when it is
// not the current one.)
void free_world(LevelWorld& w) {
  LevelWorld* cur = CurrentWorld();
  if (cur && cur != &w) WorldStatesSwitch(WorldSlot(cur), WorldSlot(&w));
  WorldSetLevel(w, -1);
  if (cur && cur != &w) WorldStatesSwitch(WorldSlot(&w), WorldSlot(cur));
}

// main 800A0844 at a new level: unless a level was loaded ahead (DAT_804093BC), DAT_8040AFF0 = 0, DAT_8040AF60 = the
// level, 8009D160(8009CF30) and empty frames until DAT_8040AF64 = -1 (here the job ends in the post); then
// DAT_804093BC = 0 and the next world becomes the current one.
LevelWorld* load_level(int level) {
  if (!g_other_loaded) {
    g_load_abort = 0;
    g_load_target = level;
    LoaderPost(load_job, nullptr, nullptr, 0);  // 8009D160(8009CF30, 0, 0, 0)
  } else if (std::getenv("LSW_TRACE_PRELOAD")) {  // (not in the original)
    std::fprintf(stderr, "[preload] level %d: the world loaded ahead (level %d) used\n", level, g_world_next->level);
  }
  g_other_loaded = 0;
  // (In the original the world's states stay in its record; here they follow the switch to the new world.)
  if (CurrentWorld() && CurrentWorld() != g_world_next) {
    WorldStatesSwitch(WorldSlot(CurrentWorld()), WorldSlot(g_world_next));
  }
  return g_world_next;
}

// The level entry's callback at +off, if any: the ported ones run, the others are reported.
void level_callback(const LevelWorld& w, int off, const char* what) {
  if (const std::uint32_t cb = w.entry ? w.entry->callback(off) : 0)
    if (!RunLevelCallback(cb)) stub_hit(cb, what);
}

// 800D8038, the 2D pass after the world (from the frame 800A02A0 / 800A0474, before the render end 80027564).
// The port runs it in two phases with the same decisions: phase 0 at the end of the level draw, for what goes
// into the display lists before their flush (list 4's particles; the HUD's 3D items when ported), and phase 1
// after the lists have run, for the text, which the port's QFont draws at once.
void pass_2d(const LevelWorld& w, int phase) {
  const bool text = phase == 1;
  const int id = MenuCurrent();  // 800B2ED4
  if (text) GameTextMode();      // 8007BF24
  // The main loop sets the default lights (8013FB08) before the clear and the world draw (8009E7DC), which leaves
  // them for this pass: the 2D items (the HUD's icons, the status screen's models) are lit by them. The port
  // draws the creatures (each with its own lights, 8013F548) inside its world draw, so they are set again here.
  if (!text) SceneViewDefaultLights();
  // Not during a minicut (DAT_8040AFAC): 800D5EC8 (the HUD markers projected to the screen, the 64 records 803FD4E0).
  // At the pass's start, so in phase 0, before any flyer's special is drawn there: run in phase 1 it left a flyer
  // added this frame (+0x48 unprojected) drawn at its slot's stale screen point for one frame (the player marker's
  // icon away from its ring at each blink, part 551).
  if (!text && !MinicutActive()) HudFlyersProject();  // 800D5EC8
  // The menu flag: DAT_8040912C; with DAT_80408EB4, DAT_8040AF78 (no writer). With DAT_80408FCC, menu 0 and level
  // flag 2 the pass ends here (DAT_80408FCC: not set by the port).
  const int menu = PauseActive() ? 1 : 0;
  const std::uint32_t flags = w.entry ? w.entry->flags() : 0;
  // DAT_8040AF64 != -1: the "Loading ..." / "Aborting ..." line and, with DAT_8040AF90, the end (-1 here).
  // The controller-removed lines (text 750 / 818, 803DF940 / 803DFA50) for a pad-controlled player (+0x20C
  // 0x1000000) when 800A1B50(p, 1) (the game pad's +0x24, the Nu pad's +0x6C bit 0x20000000, no attract demo,
  // menu 1 / 0x1A) and no menu of ids 0x3E9 / 0x3EF / 0x3F1 / 0x3F6 / 0x3F7 (80078FA4) (level flag 0x1000:
  // none). 800A1B50 is false in this build (the Nu pads' +0x6C bit is never cleared), so no line and the HUD runs.
  for (int i = 0; i < 2; ++i)
    if (text && g_players[i] && (g_players[i]->f20c & 0x1000000u) && GamePadRemoved(i, 1) && !(flags & 0x1000))
      stub_hit(0x800D8038, "2D pass: the controller-removed line (80078FA4, text 750 / 818)");
  const int prompt = -1;
  bool skip = false;
  if (prompt == -1) {
    if (text /* && !DAT_80408EA8 */) MenuDraw(menu);  // 80076B94
    // (The status screen's draw 800DD1C8 in phase 0: its specials, the kit / bricks models (see StatusDraw3D).)
    if (!text && id == 27) StatusDraw3D(w);
    if (!text && id == 22) ShopMenuDraw3D(w);  // 800B359C's icons (the shop)
    if (!text && id == 23) ControlMenuDraw3D(w);  // 800B2ADC's icons (the control room)
    if (!text && id == 24) ChapterMenuDraw3D(w);  // 800DF8A8's icons / bar (the chapter menu)
    if (!text && id == 25) FreePlayMenuDraw3D(w);  // 800E0790's icons and grid (the free-play select)
    if (w.level == 0x7E || (flags & 0x4000)) {
      HudFlyersDraw(w, phase);         // 800D6028: the HUD's fly-to items
      if (!text) DebrisDrawList4();    // 80060F58(menu, 4)
      skip = true;
    } else if (1u < unsigned(id - 0x18)) {
      if (1u < unsigned(id - 0x16)) HudPlayersDraw(w, menu, phase);  // 800D756C: icons, hearts, studs
      // Area 0x15 with level flags 0x4002 and no wipe (DAT_80408F00 at DAT_801A5490): 800D6F58.
      if (w.area == 0x15 && WipeValue() == -0.1f && (flags & 0x4002)) HudHubStudsDraw(w, phase);
    }
  }
  if (!skip && id != 0x18 /* && !DAT_8040AFE0 */ && (flags & 2)) {
    // (DAT_80408FD0: the "fps = %d" line, a debug switch: off.)
    if (!text) DebrisDrawList4();  // 80060F58(menu, 4)
    // (The port calls it in both phases, the phase readable by the callback: its specials in 0, its text in 1.)
    LevelCallbacks2DPhase(phase);
    if (text) level_callback(w, 0x2C, "level 2D callback (+0x2C)");
    else if (const std::uint32_t cb = w.entry ? w.entry->callback(0x2C) : 0) LevelCallbacksRun(cb);
    if (menu == 0) HintDraw(w, phase);  // 800D8B70 (the hint panel: phase 0 its special, 1 its text)
    if (menu == 0) HudFlyersDraw(w, phase);  // 800D6028 (phase 0 its specials, 1 its texts)
  }
  // The end (also where DAT_8040AF90 skips the HUD, LAB_800D85CC): DAT_8040AF5C = the camera record's +0x40 matrix,
  // set again as the frame's camera (80023D5C). (The port's display lists, the letterbox's layer among them, ran
  // before this text phase.)
  if (text) GameCameraRestoreFrame();
}

// 800A02A0: the frame with nothing to draw, which the main loop takes instead of GameDraw (800A0474) when the screen
// level is 0 or below (and the screen is not frozen). The frame camera = 801B0F08's identity matrix (the 16 words to
// DAT_8040AF5C) set (80023D5C). Then, in nurndr (800274BC(-1): always): the clear 8002765C(1.0, 0xF00, DAT_8040A62C)
// with the two colours DAT_8040A628 / A62C equal, else 80027668 (which passes the same registers on: the clear with
// DAT_8040A628), and with the level not 1 (DAT_8019EB24) the fade 800B4A88(1 - level); nurndr's end (80027564).
void blank_frame() {  // 800A02A0
  const float ident[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  GameCameraSetMatrix(ident);  // 801B0F08 -> DAT_8040AF5C
  GameCameraApply(GameCamera());  // 80023D5C
  NuRndrBegin();  // 800274BC(-1)
  NuRndrClear(0xF00, FrameClearColour());  // 8002765C / 80027668 (DAT_8040A628)
  if (ScreenLevel() != 1.0f) FadeDraw(1.0f - ScreenLevel());  // 800B4A88
  NuRndrEnd();  // 80027564
}

const LevelWorld* g_draw_world = nullptr;
void blank_lists() {  // (800A02A0's frame: 8011EC88's layer; 800D8038's display-list part follows in the main frame)
  LetterboxLayer();
}
// 800A039C (the level draw's first call): the level's fog into the render state (8002823C). On with a world whose
// entry has flag 0x40000 (config "use_fog", 8011AFCC) but not 0x4000, an area (DAT_804093C8), and no minicut
// (DAT_8040AFAC) whose record has +0x3C bit 0x40: entry +0x50 / +0x54 (fog near / far) and the colour word
// +0x5B << 24 | +0x5A << 16 | +0x59 << 8 | +0x58. Else off (0.0, 0.0, 0: DAT_8019EB28). Nothing in this build
// passes the result to GX (see NuFogUse).
void level_fog(const LevelWorld* w) {
  if (w && w->entry) {
    const std::uint8_t* e = w->entry->raw;
    const std::uint32_t f = be32(e + 4);
    const MinicutDef* cut = MinicutActiveDef();
    if (!(f & 0x4000) && w->area != -1 && (f & 0x44000) == 0x40000 && (!cut || !(cut->flags & 0x40))) {
      const std::uint32_t col = std::uint32_t(e[0x5B]) << 24 | std::uint32_t(e[0x5A]) << 16 |
                                std::uint32_t(e[0x59]) << 8 | e[0x58];
      NuRndrFog(bef32(e + 0x50), bef32(e + 0x54), col);
      static const bool trace = std::getenv("LSW_TRACE_FOG") != nullptr;  // (not in the original)
      static int traced = 0;
      if (trace && traced++ < 1)
        std::fprintf(stderr, "[fog] level %d: near %g far %g colour %08X\n", w->level, bef32(e + 0x50), bef32(e + 0x54),
                     col);
      return;
    }
  }
  NuRndrFog(0.0f, 0.0f, 0);
}

void level_draw() {  // 800A0474: creatures (800A8FF4 before render, 800ABDAC after it), then 800CC9CC
  level_fog(g_draw_world);  // 800A039C
  // 800A0474's own render: begin (800274BC(-1)) and clear (0xF00, the entry's colour DAT_8040A628) here; its end 80027564 and the
  // second begin / end (800274BC / 800275E0) are in the debris draw (DebrisDraw).
  NuRndrBegin();  // 800274BC
  NuRndrClear(0xF00, FrameClearColour());  // 8002765C(0xF00, A62C) / 80027668(0xF00: A628 in r4): the entry's colour
  // 800A0474 (after 800282E0): on the titles, a level with flag 0x4000 or the credits, the fade's draw 800B4A88(1.0).
  if (g_draw_world && (g_draw_world->level == kLevelTitles || g_draw_world->level == kLevelCredits ||
                       (g_draw_world->entry && (g_draw_world->entry->flags() & 0x4000))))
    FadeDraw(1.0f);
  // (The characters set their own lights at draw: 8013F548 in CreatureDraw. LSW_NO_RTL=1 (not in the original)
  // keeps the default set (8013FB08) for them.)
  if (std::getenv("LSW_NO_RTL")) SceneViewDefaultLights();
  // DAT_8040AFE0 (a flag-2 minicut active): the creatures and the world's block are not drawn, only the cut's
  // actors (8011E1EC) and, with draw_world, the level scene.
  const bool cut2 = MinicutFlag2();
  if (!cut2) {
    CreatureUpdateMatrices();  // 800A8FF4
    PartsDraw(PauseActive());  // 80074374(DAT_8040912C; after 801259EC)
    // 800ABDAC: the far clip (803132BC) narrowed to 20 (50 with 8040AFB8) around the draw: not modelled.
    CreatureDraw();            // 800AA92C
  }
  static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;
  if (!no_rtl) RtlSampleAmbient();  // 8013FA74 (800ABDAC's end: the level's lights again)
  if (!cut2) {
    CreatureLocatorShadowProbe();  // 800A2498
    CreatureShots(g_frame_dt);  // 800F9374 (the shots asked for this frame)
    CreatureLocatorShadows();      // 800A2A9C
    if (g_draw_world) LevelPortals(*g_draw_world);  // 8009EB80 (its walk; the scene itself drew before this here)
    if (g_draw_world) level_callback(*g_draw_world, 0x28, "level draw callback (+0x28)");
    if (g_draw_world) FadeSpecialsDraw(*g_draw_world);  // 800CBD6C
    ForceDrawBParts();  // 80126C6C
    TrailsDraw();  // 8010ACC0
    BlastsDraw();  // 800B7F70
    if (g_draw_world) PickupsDraw(*g_draw_world);  // 8013EA90 on the pick-up lists (see PickupsDraw)
    // (80121724, 80027C54: not ported.)
  } else if (g_draw_world && MinicutDrawWorld()) {
    LevelPortals(*g_draw_world);  // (800AD4C4's walk with a draw_world cut's camera)
  }
  MinicutsDraw(PauseActive() ? 1 : 0);  // 8011E1EC(DAT_8040912C)
  NuShadowsDraw(NuShadowMaterial());  // 800253A0(DAT_8040AF7C): the shadows queued this frame
  DebrisDraw();  // 80060F58 x 2 (+ pass 2), 8005D8BC / 8005D6E4, the viewport flushes
  LetterboxLayer();  // 8011EC88's layer (the main loop, after 800A0474)
  // (800D8038's display-list part runs in the main frame, after its depth clear: see the frame loop.)
}

// 800CA388: the models for the new level: the level's own list (+0x10: none in this build) without an
// area, none when the area is unchanged, else the area's (8040B048 for the hub; 803E82B4 in free play).
void load_character_models() {
  const std::uint8_t* list = nullptr;
  if (g_area == -1) {
    if (be32(Level(g_level).raw + 0x10)) stub_hit(0x800CA388, "level model list (+0x10)");
  } else if (g_area != g_prev_area) {
    list = g_area == kAreaMap ? g_area15_models : (g_free_play ? g_free_list : AreaModels(g_area));
  }
  if (g_area != -1 && g_area != g_prev_area)  // DAT_804093EC: the area's own list (not the free-play one)
    CharSetScriptList(g_area == kAreaMap ? g_area15_models : AreaModels(g_area));
  if (!list) return;
  CharSetLevelModelList(list);  // DAT_804093E8
  const bool pods = g_area == 3;  // the pod race: its models at render plane 10 (numtl_80024D58)
  if (pods) NuMtlSetCurrentRenderPlane(10);
  GameLoadCharacterModels(list, 0);
  if (pods) NuMtlSetCurrentRenderPlane(0);
}

// 8009D160(800CA388, 0, 0, 0): the models on the loader thread (no done function); 800CA388 ends with
// DAT_804093E4 = 1.
extern int g_models_loaded;
void post_character_models() {
  LoaderPost([](LoaderJob&) { load_character_models(); g_models_loaded = 1; }, nullptr, nullptr, 0);
}

// The loading screen's state.
float g_pause_fade = 0.0f;  // DAT_80408F9C (0 at a level start, DAT_8019EB74; no reader)
int g_area_flag1 = 0;      // DAT_8040AFB8: the new area's record has flag 1 (+0x32; areas 3, 10, 13)
int g_end_icons = 0;       // DAT_80408F30: 8009E620's "the next level opens with the icons" (-> DAT_80408ED0)
int g_end_no_frames = 0;   // DAT_80408ED4: 8009E620: no closing frames after the level
int g_frozen_frame = 0;    // DAT_80408ED0: the closing frames show the frozen frame (8009E6FC)
int g_icons_loading = 0;   // DAT_80408ED8: the "icons" loading screen was run (one reader, not ported)
int g_models_loaded = 0;   // DAT_804093E4: 800CA388 done (the loader thread's job)
int g_crawl_seen = 0;      // DAT_804093FC (also written by 800DF0D0 / 800DF360 / 800DFC04: not ported)
int g_after_loading = 0;   // DAT_8040B194 (0 again in the hub's 800CB8F0; read by the crawl 800E2D08)
int g_restart = 0;  // DAT_804090E0 (see GameRestartSet)
constexpr bool kAttract = false;    // DAT_80408FE0 (the attract demo: 0)
constexpr bool kThreadBusy = false; // DAT_80408FD4 (no writer: 0)
int g_loader_thread = 1;   // DAT_80408FD8 (1 in .sdata; debug menu 800B14B8 item 10 toggles it)

// A byte of the area record table (801DC074 + area x 0x68), as the original indexes it (area -1 too).
std::uint8_t area_byte(int area, int off) {
  return gc::InitMemory() ? gc::load<std::uint8_t>(std::uint32_t(0x801DC074 + area * 0x68 + off)) : 0;
}
// A level entry's flags (+0x04; 801D68E0 + level x 0xA8), level -1 read before the table as the original does.
std::uint32_t level_flags(int level) {
  if (0 <= level && level < kLevelCount) return Level(level).flags();
  return gc::InitMemory() ? gc::load<std::uint32_t>(std::uint32_t(0x801D68E4 + level * 0xA8)) : 0;
}

// 800CA4AC: the loading screen, before a level's load (main 800A0844 at a new level).
//   DAT_8040AFB8 = the new area's record flag 1; DAT_80408ED8 = DAT_804093E4 = 0.
//   The long screen (the area's opening crawl) when the area is new (not the previous one, area record without flag
//   4) and either: the loader thread is on (DAT_80408FD8, not DAT_80408FD4), and the last area was 0x15 (the hub)
//   or, in the attract demo, the last level was 0x7C / 0x7E (one world, or attract from 0x7E); or the last level
//   has entry flag 0x4000 (a status screen) and the new area is not 0x15. Else the short one.
//   Short (LAB_800CA638): 800CA388 on the loader thread, blank frames until it is done, the screen level = 1; then on
//   the map (0x7B) after a status screen, the credits / titles or with two worlds: the frame camera = the default
//   record (801B0F08, 80023D5C) and the "icons" loading screen 8009D5D0(0.3, "icons", 0), DAT_80408ED8 = 1.
//   Long (LAB_800CA764): see below.
// The port runs 800CA388 at once (no loader thread): the job is done before the first frame of either screen.
void loading_screen() {
  g_area_flag1 = (g_area != -1 && (area_byte(g_area, 0x32) & 1)) ? 1 : 0;
  g_icons_loading = 0;
  g_models_loaded = 0;
  bool crawl = false;
  bool decided = false;
  if (!kThreadBusy && g_loader_thread && g_area != -1 && g_area != g_prev_area) {
    if (area_byte(g_area, 0x32) & 4) {
      decided = true;  // (-> the short screen)
    } else if ((!g_restart || (kAttract && g_prev_level == kLevelStatus)) &&
               (g_prev_area == 0x15 || (kAttract && (g_prev_level == kLevelTitles || g_prev_level == kLevelStatus)))) {
      crawl = decided = true;
    }
  }
  if (!decided && !(area_byte(g_area, 0x32) & 4) && g_prev_level != -1 && (level_flags(g_prev_level) & 0x4000) &&
      g_area != -1 && g_area != 0x15)
    crawl = true;
  static const bool trace = std::getenv("LSW_TRACE_LOADING") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[loading] level %d area %d (last %d / %d): area flag1 %d, %s screen\n", g_level, g_area,
                 g_prev_level, g_prev_area, g_area_flag1, crawl ? "the crawl" : "the short");
  if (!crawl) {
    post_character_models();  // 8009D160(800CA388): the job sets DAT_804093E4 = 1
    // (while !DAT_804093E4: nurndr begin / end and 80025A70: no frame waits here, the job is done)
    ScreenLevelSet(1.0f, ScreenLevelTargetValue());  // DAT_8040AF74 = 1
    if (g_level == kLevelMap && ((level_flags(g_prev_level) & 0x4000) || g_prev_level == kLevelCredits ||
                                 g_prev_level == kLevelTitles || g_restart)) {
      // The frame camera = the 0x40-byte default at 801B0F08 (80023D5C): the port's game camera is set each frame.
      loading_fade(0.3f, "icons", 0);  // 8009D5D0(DAT_801A4EA4 0.3, "icons", 0)
      g_icons_loading = 1;
    }
    return;
  }
  // The long screen: the frame camera = the default record (801B0F08, 80023D5C); dt = the base step (DAT_80408E98);
  // 800E3278(1) (the crawl's matrix 802E18B4 and its timer); the letterbox full; the music volume from the
  // options (800B9D44: +3 / 10 x +4 / 10); without DAT_804093FC the fade colours reset (800B9B6C); with
  // DAT_80409400 (1, no writer), the music option and sound: the crawl music (8006D1BC(DAT_801DBA7C, 1), 80044D4C).
  float t_blink = 0.0f;                           // dVar12
  float fade = 1.0f;                              // DAT_8040A654 (DAT_804093F0 = 1)
  float timer = 0.0f;                             // DAT_8040A650
  float dt = g_frame_dt;                          // DAT_80408E9C = DAT_80408E98 (PC: the frame's step, re-read each frame: 1/60 at the original's rate, pc_gfx.hpp)
  CrawlMatrixSet(true);                           // 800E3278(1)
  LetterboxSet(1.0f);                             // DAT_8040993C = 1
  const float vol = float(g_options.b[3]) / 10.0f * (float(g_options.b[4]) / 10.0f);  // 800B9D44 (DAT_801A19E8 10)
  MusicSetVolume(vol);
  if (!g_crawl_seen) FadeColoursReset();  // 800B9B6C
  if (LevelMusicOption() && !BootNoSound()) {
    MusicChange(gc::InitMemory() ? gc::load<std::int16_t>(0x801DBA7Cu) : -1, 1);  // 8006D1BC(DAT_801DBA7C, 1)
  }
  post_character_models();  // 8009D160(800CA388)
  bool skipped = false;  // bVar2
  int frames = 0;
  while (!g_models_loaded || 0.0f < fade) {
    dt = g_frame_dt;
    bool prompt = false;  // bVar3
    // 80023D5C(the default camera); DAT_80408FA0 = 1 around 800A1BD4: both pads read (8009ED84 x 2) whatever the
    // level's players (it clears the flag). The hardware read (800340E0) is the last frame's swap's (80025A70).
    NuPadRead();
    GamePadReadAllSet(true);
    GamePadUpdate(0), GamePadUpdate(1);
    GamePadReadAllSet(false);
    // The prompt once loaded, at full fade, before 25 s (DAT_804093F8), not skipped, the music not playing
    // (80044D84: always 0) or past 15 s (DAT_804093F4): button 0x4000 on either pad skips, else the prompt shows.
    if (g_models_loaded && fade == 1.0f && timer < 25.0f && !skipped) {
      if (!(GamePadRecord(0).pressed & 0x4000) && !(GamePadRecord(1).pressed & 0x4000)) prompt = true;
      else skipped = true;
      t_blink += dt;
    }
    timer += dt;
    if (g_models_loaded && 0.0f < fade && (25.0f <= timer || skipped)) {
      fade -= dt;
      if (fade < 0.0f) fade = 0.0f;
    }
    MusicSetVolume(vol * (fade / 1.0f));  // 8006DF68
    if (g_models_loaded) StarfieldUpdate(dt * fade);  // 800BA1AC; 800B5948 (empty);
    // 80044D4C unless no sound.
    // The draw (nurndr begin): the clear 80027668(1, 0xF00, the fade colours DAT_80409178.. / 84..), the fade
    // 800B4A88(1, or 2 x timer before 0.5 s without DAT_804093FC), the crawl 800E2D08(dt, a, area, 0) while
    // a = (fade - 0.1) / 0.9 (1 before the load, 0 under 0.1) is above 0, and with the prompt shown and
    // fmod(t_blink, 0.6) < 0.4 the text DAT_803DF930 at (DAT_80409404, DAT_80409408) (8007BF24 / 8007BE20).
    static const float ident[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    GameCameraSetMatrix(ident);  // (the default frame camera 801B0F08, set before the loop)
    GameCameraApply(GameCamera());  // 80023D5C
    NuRndrBegin();  // 800274BC(-1)
    NuRndrClear(0xF00, 0x80000000u);  // 80027668(1.0, 0xF00, the fade colours (0) | 0x80000000, ..)
    FadeDraw(!g_crawl_seen && timer < 0.5f ? 2.0f * timer : 1.0f);  // 800B4A88
    // The port runs the display lists (the starfield) first and draws the text on them at once (the original's text
    // goes into the font material's list, run at 80027564).
    SceneViewDrawLists(nullptr);
    const float a = !g_models_loaded ? 1.0f : (0.1f <= fade ? (fade - 0.1f) / (1.0f - 0.1f) : 0.0f);
    if (0.0f < a) CrawlDraw(dt, a, g_area, false);  // 800E2D08(DAT_80408E9C, a, DAT_804093C8, 0)
    if (prompt && std::fmod(t_blink, 0.6f) < 0.4f) {
      GameTextMode();  // 8007BF24
      GameTextDraw(0.0f, 0.745f, 1.0f, 0.4f, 0.4f, GameText(0x2EA), 0, 0xFF, 0xFF, 0xFF, 0x80);  // 8007BE20 (803DF930)
    }
    NuRndrEnd();  // 80027564
    if (g_models_loaded && fade < 0.1f) NuVideoRequestFrameCopy(), ScreenDimSet(0.0f);  // 800A1CEC (DAT_8040A63C = DAT_8019EB94)
    ++frames;
    if (!frame_boundary()) break;  // 80025A70; 8009D238(0x78) (empty)
  }
  if (trace) std::fprintf(stderr, "[loading] the crawl: %d frames, %.2f s, %s (window frame %ld)\n", frames, timer, skipped ? "skipped" : "to the end", PcFrameCount());
  // DAT_80408ED0 = 1, the screen level 1, 800A1C70(2): two frames of the frozen frame (8009E6FC), DAT_80408ED0 = 0.
  ScreenLevelSet(1.0f, ScreenLevelTargetValue());
  for (int i = 0; i < 2 && !g_stop; ++i) {
    FrozenFrameDraw();  // 8009E6FC
    frame_boundary();
  }
  g_crawl_seen = 0;    // DAT_804093FC
  LetterboxSet(0.0f);  // DAT_8040993C
  g_after_loading = 1; // DAT_8040B194
  FrameWipeFlagSet(true);  // DAT_80408F14
  MusicStopAll();  // 8006E1EC
  MusicSetVolume(vol);  // 8006DF68(the options' volume)
}


// 800CC0F8: the next level loaded ahead. Not on the map (0x7B), with the loader thread on (DAT_80408FD4 0,
// DAT_80408FD8), an area record (world +0x1AC: none here) without flag 8 at +0x32, and no level asked for
// (DAT_804093B0):
// - (DAT_8040AFF8: a quit asked from the pause, DAT_804093B8 = DAT_804093B0: only set with a level asked, so not
//   here);
// - nothing loading (DAT_8040AF64 -1, 8009D158 idle) and a level picked (DAT_804093B8, by the +0x24 callbacks) that
//   the other world (803DCF70, or 803DB158 when that is the current one) does not hold (+0x190 loaded, +0x198) and that
//   is in the current world's area (801D6924 = world +0x19C): DAT_8040AF60 = AF64 = it, DAT_8040B01C = 0.0
//   (DAT_801A4EB8), DAT_8040AFF0 = 0 (8009D158's result), 8009D160(8009CF30, 0, 0, 0);
// - else, loading another level of the area than the one picked now: DAT_8040AFF0 = 1 (the load given up).
void preload_update(const LevelWorld& w) {
  if (w.level == kLevelMap || kThreadBusy || !g_loader_thread || g_next_level != -1) return;
  const int pick = g_preload_level;  // DAT_804093B8
  const bool idle = LoaderCurrent() == nullptr;  // 8009D158
  if (g_load_level == -1 && idle && pick != -1) {
    const LevelWorld& other = (&w == &World(0)) ? World(1) : World(0);
    const int held = other.loaded ? other.level : -1;
    if (pick != held && Level(pick).area() == w.area) {
      g_load_target = pick;
      g_load_clock = 0.0f;  // DAT_801A4EB8
      g_load_level = pick;
      g_load_abort = 0;
      if (std::getenv("LSW_TRACE_PRELOAD"))  // (not in the original)
        std::fprintf(stderr, "[preload] level %d (%s) loaded ahead from level %d\n", pick, Level(pick).name, w.level);
      LoaderPost(load_job, nullptr, nullptr, 0);  // 8009D160(8009CF30, 0, 0, 0)
      return;
    }
  }
  if (g_load_level != -1 && !idle && pick != -1 && pick != g_load_level && Level(pick).area() == w.area)
    g_load_abort = 1;  // (never here: the job ends in its post)
}

// 8009FB78's part without the pause (DAT_8040912C 0): the frame's play update. True when the game set the frame's
// camera (800AD4C4).
bool play_update(const LevelWorld& w) {
  // (local_30: the 8 players' +0x90 centres, for 800434C8 / 80043128.)
  // 80027D2C(0): DAT_80407D74 = 0 (no reader ported).
  NuTexAnimSignals(MinicutTexAnimSwitches());  // 80015D40(DAT_80408EFC)
  NuTexAnimUpdate();                           // 80015EFC
  MinicutsRequests();  // 8011EA74
  MinicutsUpdate(0);   // 8011D78C(DAT_8040912C)
  // DAT_8040AFAC (a minicut active): the Force, creatures, obstacles, level update, blasts, parts, hints and pick-ups
  // wait.
  const bool cut = MinicutActive();
  TerrainFrameBegin();  // 8004D4D0 (with level flag 8)
  if (!cut) ForceUpdate(g_frame_dt);  // 8012228C (the Force records)
  TurretsUpdate(w, g_frame_dt);  // 8013FCA0(DAT_80408E9C) when world +0x578
  if (AiSys* s = AISys()) {
    PathCnxUpdate(s->cnx.get(), s);  // 8012BF24(world +0x570) when world +0x570
    ObjCtrlUpdate(s->objctrl.get());  // 8010859C(world +0x574) when world +0x574
  }
  if (w.scene) NuGScnUpdate(*w.scene, g_frame_dt * 60.0f);  // 80029050(DAT_80408E9C x DAT_8019EB14) (world +0x1C0)
  ObjUpdate(1.0f);       // 80066524(DAT_8019EB18): the .obj objects
  AnmUpdate(1.0f);       // 80064E6C(DAT_8019EB18)
  {
    const float* centres[8] = {};  // local_30
    for (int i = 0; i < 8; ++i) centres[i] = g_players[i] ? g_players[i]->mid : nullptr;
    SwayUpdate(centres);  // 800434C8(local_30), 80043128(local_30): tables never filled (sway.hpp)
  }
  RtlUpdate(g_frame_dt, w.rtl.get());  // 80071848(DAT_80408E9C, world +0x760)
  TerrainFrameEnd();  // 8004D600 (with level flag 8)
  if (!cut) {
    AISysSpawnUpdate(g_frame_dt);                               // 800D0964 (its first part)
    CreatureUpdate(g_frame_dt);                                 // (800D197C: players' controls, anims)
  } else {
    // During a minicut (DAT_8040AFAC): each of the 8 players (801D5338) with +0x20C 0x1000000 and a Nu pad on its
    // pad record ages that record's rumble record (800ABD50) instead of 800D197C.
    for (Creature* p : g_players)
      if (p && (p->f20c & 0x1000000u) && p->ai.pad && p->ai.pad->pad) GamePadRumbleAge(*p->ai.pad, g_frame_dt);
  }
  PushersClear();                                             // 8010438C
  if (!cut) {
    ObstaclesUpdateDoors(w, g_frame_dt);                      // 801070BC
    ObstaclesUpdateDoorTriggers(w, g_frame_dt);               // 80107828
    ObstaclesPushers(w);                                      // 8010682C (fills the pusher list)
    TubesUpdate();                                            // 80109314
    ZipupsUpdate();                                           // 8010443C
    // Test hook (not in the original): LSW_PUSHER=<instance> registers that display-scene
    // instance as a pusher, with the terrain platform built on it.
    if (static const char* ph = std::getenv("LSW_PUSHER"); ph && w.scene && w.scene->disp) {
      const int n = std::atoi(ph);
      if (0 <= n && n < static_cast<int>(be32(w.scene->disp + 0x6C))) {
        NuSpecial sp;
        sp.scene = w.scene.get();
        sp.inst = const_cast<std::uint8_t*>(Rel(w.scene->disp + 0x70)) + n * 0xD0;
        PushersAdd(sp, TerrainPlatformOfInstance(n));
      }
    }
    level_callback(w, 0x20, "level update callback (+0x20)");  // 800CC994
    ObstaclesUpdateGadgets(w, g_frame_dt);                    // 80107DA4
    ObstaclesUpdateChains(w);                                 // 801052F0
    BlastsUpdate(g_frame_dt);                                 // 800B7870
    PartsUpdate(g_frame_dt);                                  // 8007373C (DAT_80408E9C)
    PickupsCooldownsTick(g_frame_dt);                         // DAT_80409A28 / 2C
    CreatureSparksTick(g_frame_dt);                           // DAT_80409734
    ExplosionsUpdate();                                       // 800BA390
    CreatureSwapTrails(g_frame_dt);                           // 800EC2F4
    HintUpdate(w);                                            // 800D88B8
    SfxQueueUpdate(g_frame_dt);                               // 800E346C
  }
  // The entry's +0x24 (minicut or not): the levels choose DAT_804093B8.
  level_callback(w, 0x24, "level preload callback (+0x24)");
  MenuInput();             // 800B203C(803D9A58)
  DebrisUpdate(false);     // 80062FF8(0)
  if (!cut) PlayersDebrisHits();  // 80109720
  EffectsUpdate();         // 80140ACC(DAT_804098D8)
  NuMtlUpdate(g_frame_dt);  // numtl_80024BB8(DAT_80408E9C, 0xFFFF) -> 800339C0
  const bool cam = GameCameraUpdate(w, g_frame_dt);  // 800AD4C4(803E0118, the player creature)
  if (cam) GameCameraApply(GameCamera());  // 80023D5C (DAT_80407C5C = +0x7C, set by 800AD4C4)
  CreatureCameraDistances(GameCamera().mtx[3]);  // 800D5264 (803E01F4)
  {
    // 800AFDC0 (after 800D5264): the environment light direction: (0.75, 0.9, 0.25) (DAT_801A0030), all
    // -0.7071 (801A003C) for level 0x7E or table flag 0x4000, else the world's +0x768 (the .rtl light with
    // id 1: its +0xC direction, 800CB6E8). (The rest of 800AFDC0 builds a matrix for 80027BEC, which is empty.)
    float dir[3] = {0.75f, 0.9f, 0.25f};
    if (w.level == 0x7E || (w.entry->flags() & 0x4000)) dir[0] = dir[1] = dir[2] = -0.70710683f;
    else if (w.rtl_main) dir[0] = w.rtl_main[0], dir[1] = w.rtl_main[1], dir[2] = w.rtl_main[2];
    NuLightEnvUpdate(GameCamera().mtx, dir, nullptr);
  }
  if (!cut) {
    TrailsUpdate(g_frame_dt);  // 8010AB90(DAT_80408E9C): the blade trails' timers
    PickupsUpdate(w, g_frame_dt);  // 8013E4DC on the pick-up lists
    ForceMinikitBeacons();         // 801275D4(world)
  }
  // On the map / titles (0x7B / 0x7C), a level with flag 0x4000 or the credits: the starfield's animation
  // 800BA1AC(DAT_80408E9C).
  if (unsigned(w.level - kLevelMap) <= 1u || (w.entry && (w.entry->flags() & 0x4000)) || w.level == kLevelCredits)
    StarfieldUpdate(g_frame_dt);  // 800BA1AC
  return cam;
}

// 8009FB78, the game update: the pause (DAT_8040912C) keeps only the menus, the players' studs scale and the debris
// (see play_update for the rest); the clocks below stop with it.
// True when the game set the frame's camera (800AD4C4).
bool game_update(const LevelWorld& w) {
  // 80027BF8(DAT_80408FC4): DAT_80407D7C = 1 (no reader ported); 800E631C: empty.
  if (!PauseActive()) AISysUpdate(g_frame_dt);  // 80129CCC(world +0x2E8) (not while paused)
  PickupsThrownShareReset();  // DAT_8040AFD8 / AFDC = 0.0 (DAT_8019EB10)
  {
    const int pads[2] = {GamePadUpdate(0), GamePadUpdate(1)};  // 8009ED84 (both records, from 8009F224)
    CreaturePlayersJoin(pads, g_frame_dt);                       // 8009F224 (the players part)
  }
  if (!BootNoSound()) {  // DAT_804086E8
    // 8004504C(the options' sound byte, or 803E04B9 in the pause with menu 4 on top, 0): empty.
    SfxFrame();  // 80044D4C (the looped effects not played again since the last frame stop)
    LevelSoundRequestsApply();  // 800E6504
    // The rumble switches: the options' vibration (803E029C byte 0) off stops both pads; else each pad may rumble
    // while its player (801D5338 / 533C) is a player creature (+0x20C 0x1000000).
    if (!g_options.rumble()) {
      NuPadRumbleEnable(false);  // 800451B4(0)
      NuPadRumblePads(false, false);  // 80044F6C(0, 0)
    } else {
      auto pad_of = [](const Creature* c) {
        return c && (c->f20c & 0x1000000u) && c->ai.pad && c->ai.pad->pad;
      };
      NuPadRumblePads(pad_of(g_players[0]), pad_of(g_players[1]));  // 80044F6C(their Nu pads or 0)
      NuPadRumbleEnable(true);  // 800451B4(1)
    }
    // 80045000(DAT_80408E9C): empty.
    MusicUpdate(g_frame_dt);  // 8006D69C(DAT_80408E9C)
    LevelMusicUpdate(g_frame_dt);  // 800E5714
  }
  bool cam = true;
  if (!PauseActive()) {
    cam = play_update(w);
  } else {
    // The pause: 80027D2C(1) (DAT_80407D74 = 1, no reader ported); the camera's matrix from 803E0158 (its record
    // 803E0118 +0x40) to DAT_8040AF5C and applied (80023D5C); 800B203C(803D9A58) (the menus); 8013EFD8 for each player;
    // 80062FF8(1) (the debris paused).
    GameCameraRestoreFrame();
    MenuInput();
    for (Creature* p : g_players)
      if (p && (p->f20c & 0x1000000u)) PickupsCountScale(*p, g_frame_dt);
    DebrisUpdate(true);
  }
  preload_update(w);  // 800CC0F8
  BurnoutUpdate(w.entry, PauseActive(), g_frame_dt);  // 8010B464(world +0x1A8, DAT_8040912C)
  LetterboxUpdate(&w, g_frame_dt);  // 8011E134
  // DAT_80408F9C (no reader): toward 0 by 2 dt without the pause, toward 1 (DAT_8019EB18) with it.
  if (!PauseActive()) {
    g_pause_fade -= g_frame_dt + g_frame_dt;
    if (g_pause_fade < 0.0f) g_pause_fade = 0.0f;
  } else {
    g_pause_fade += g_frame_dt + g_frame_dt;
    if (1.0f < g_pause_fade) g_pause_fade = 1.0f;
  }
  // 80030A0C: DAT_80408E9C / (1/60) (DAT_8019EB1C); 0 in the pause (DAT_8040912C && !DAT_80408EA8); then 80030A20.
  NuMtlSetTimeRate(PauseActive() ? 0.0f : g_frame_dt / (1.0f / 60.0f));
  NuMtlTimeTick();
  NuGeomWaveClock(g_frame_dt, PauseActive());  // 80030A0C + 80030A20 (the water's wave clock)
  // 800B3980: without the pause the mode / world / area / creature clocks; with it only the pause clock 803E0108
  // (read by nothing else: not kept).
  if (!PauseActive()) {
    g_mode_time += g_frame_dt;  // 803E04A8
    g_mode_clock += g_frame_dt;  // 803E04B0 (kept in 0..1)
    if (1.0f <= g_mode_clock) g_mode_clock -= 1.0f;
    ++g_mode_frames;  // 803E04B4
    ClockTick(g_world_clock, g_frame_dt);  // (803EAB60)
    ClockTick(g_area_clock, g_frame_dt);   // (803EAB70)
    if (!MinicutActive()) ClockTick(g_creature_clock, g_frame_dt);  // (803E8420 unless DAT_8040AFAC)
  }
  ClockTick(g_save_icon_clock, g_frame_dt);  // (800B3980: 803E8650)
  HudTick(w, g_frame_dt);     // (800B3980: the HUD clocks, 800D64B0)
  ScreenLevelTick(g_frame_dt);  // (800B3980: DAT_8040AF74 toward DAT_8040AF88)
  OptionsEaseOffsets();  // 8009FAD8 (its result goes to the main loop's local_3c, which only clears it)
  WipeClock(g_frame_dt);  // 8009DC18
  GameCameraEntryPlanes(w);  // 800B594C(&DAT_8040A628): the near / far planes,
  FrameSetClearColours(w);   // then the clear colours
  // A mode or level change asked for (DAT_8040913C / DAT_804093B0) with no wipe running (DAT_80408F00 == -0.1,
  // DAT_8019EB20): 8009DAE8 starts the wipe.
  if ((g_mode_next != -1 || g_next_level != -1) && WipeValue() == -0.1f) WipeStart(g_level, g_next_level, g_mode_next, g_area);
  return cam;
}

}  // namespace

void LoadingIconsOut() {  // 800CAEC0's part
  if (!g_icons_loading) return;
  if (!loading_fade(0.3f, "icons", 1)) return;  // 8009D5D0(0.3, "icons", 1)
  blank_frames(2);  // DAT_80408ED0 = 0, 800A1C70(2)
}

// 8015A938: calls the function table at 8018CB00 from the last entry to the first. Word 0 is the count, or -1 to
// count up to a zero word. On the disc the table is {-1, 0}: no entries, so nothing runs.
static void static_init_table() {
  static void (*const table[])() = {nullptr};  // 8018CB04.. (empty)
  int n = 0;
  while (table[n]) ++n;
  for (int i = n; i > 0; --i) table[i - 1]();
}

// 8015A9C8: runs 8015A938 once (DAT_802F3AD0).
void StaticInitOnce() {
  static int done = 0;  // DAT_802F3AD0
  if (done == 0) {
    done = 1;
    static_init_table();
  }
}

// 8009E620 (after each level's frame loop): what follows the level. F30 = 0. With the current level's flag 0x4000
// (status / titles ...), a next level other than the map (0x7B) and that level's area (entry +0x44: -1, or its record
// 801DC074 + area x 0x68 without +0x32 bit 4): F18 = ED4 = 1. Else, with no mode asked for (DAT_8040913C) and a
// next level: F30 = 1 when the current level has 0x4000 (unless the next is the map), or when the next level's area
// is the current area (DAT_804093C8). The next level's entry is read even when it is -1 (the bytes before the
// table: 801D687C = 0x41).
void LevelEndFlags() {
  g_end_icons = 0;
  const int next = g_next_level;
  int area;
  if (0 <= next && next < kLevelCount) area = Level(next).area();
  else area = gc::InitMemory() ? int(gc::load<std::int8_t>(0x801D6924u + std::uint32_t(next) * 0xA8u)) : -1;
  const bool status = (Level(g_level).flags() & 0x4000) != 0;
  if (status && next != kLevelMap &&
      (area == -1 || !(gc::load<std::uint8_t>(0x801DC0A6u + std::uint32_t(area) * 0x68u) & 4))) {
    WipeSnapSet(true);  // DAT_80408F18
    g_end_no_frames = 1;
    return;
  }
  if (g_mode_next != -1 || next == -1) return;
  if (status) {
    if (next == kLevelMap) return;
  } else if (area == -1 || area != g_area) {
    return;
  }
  g_end_icons = 1;
}

// 8009CFF8(n, ...): a timer query left empty in this build: always 0.
int FrameTimer(int) { return 0; }
// 8009D238(n): empty in this build (its callers pass 0x78 or the main loop's frame budget).
void FrameTimerReport(int) {}

int AreaFlag1() { return g_area_flag1; }  // DAT_8040AFB8

int CurrentLevelId() { return g_level; }  // DAT_804093AC
int CurrentAreaId() { return g_area; }    // DAT_804093C8
int PreviousAreaId() { return g_prev_area; }  // DAT_8040AF98

void GameSetNextLevel(int level) { g_next_level = level; }
void GameRestartSet() { g_restart = 1; }
bool GameRestart() { return g_restart != 0; }
int GameNextLevel() { return g_next_level; }
int GamePrevArea() { return g_prev_area; }
int GamePrevLevel() { return g_prev_level; }  // DAT_804093B4
int GameAfterLoading() { return g_after_loading; }  // DAT_8040B194
bool GameBlankFrames(int n) { return blank_frames(n); }  // 800A1C70(n)
bool GameFrameEnd() { return frame_boundary(); }
void GameAfterLoadingClear() { g_after_loading = 0; }
int GameNextMode() { return g_mode_next; }
int GameMode() { return g_mode; }
bool GameFreePlay() { return g_free_play; }
void GameSetFreePlay(bool on) { g_free_play = on; }
void GameSetNextMode(int mode) { g_mode_next = mode; }  // 800B9D2C (DAT_804093C0 = mode == -1: unread here)

namespace {
std::uint32_t g_mode_flags_added = 0;  // DAT_8040915C (the bits set before the mode start; cleared by it)
}
void GameModeFlagsAdd(unsigned bits) { g_mode_flags_added |= bits; }
bool g_world_start_request = false;  // DAT_80409158 = 1 from 800D3054 (the port's mode loop keeps its own copy)
void GameWorldStartRequest() { g_world_start_request = true; }
unsigned GameModeFlagsPending() { return g_mode_flags_added; }

int GameMain(const GameMainOptions& opt) {
  g_frames_left = opt.frames;
  parse_changes();
  // --- start-up (800A0844 .. 800A0A40) ---
  StaticInitOnce();      // 8015A9C8
  NuSoundStreamInit();   // (the sound start-up: 80047078 / 80048348, the stream voices idle)
  // 8009CC00(argc, argv): 800055EC (the file system, PTR_DAT_80408E58) and 80038628(0x4000, ..) (the memory arena
  // DAT_80408F68 .. DAT_80408F8C) are the platform's; then 800B3D88 (the next four calls).
  OptionsDefaults();     // (8009CC00 -> 800B3D88: the options part)
  ApiSaveInit();         // (800B3D88: the card driver 800411EC and the save block 8007ABA0)
  AreaAssignLevels();    // (800B3D88: each level's area)
  CharInfoInit();        // (800B3D88 -> 800A2100: the character info records)
  {
    // 8009CC00 after 800B3D88: DAT_80407E08 = 1 (read by nurndr 80028138, not ported), DAT_804093AC (g_level) = -1,
    // then every argument after argv[0] through 8011A83C. The port's argv: "LEVEL <--level>", then the words of
    // LSW_BOOT_ARGS (not in the original).
    g_level = -1;
    if (std::getenv("LSW_FREEPLAY")) g_free_play = true;  // (test hook, not in the original: free play from boot)
    std::vector<std::string> words = {"lsw"};
    if (opt.level) words.push_back("LEVEL"), words.push_back(opt.level);
    if (const char* e = std::getenv("LSW_BOOT_ARGS")) {
      std::string w;
      for (const char* c = e;; ++c) {
        if (*c && *c != ' ') { w += *c; continue; }
        if (!w.empty()) words.push_back(w), w.clear();
        if (!*c) break;
      }
    }
    std::vector<const char*> argv;
    for (const auto& w : words) argv.push_back(w.c_str());
    int argc = int(argv.size());
    const char* const* p = argv.data();
    for (;;) {
      --argc, ++p;  // local_1c = argc - 1, local_18 = argv + 4
      if (argc < 1) break;
      BootArgument(argc, p);
    }
    // DAT_80408E68 = 0 (nurndr / fmv state, not ported); NuInitHardware (pads, video: the platform's; its 8002746C ->
    // 8002CFF8: the render stream buffer, 0x100000 a half by default, no tag in the game's call); the camera
    // record (80023CD0: g_cam); 800D9784 (the HUD's screen scale: constants in hud.cpp).
    NuStreamInit(0x100000);  // (NuInitHardware 80038A98 -> 8002746C -> 8002CFF8)
    // NuInitHardware's end: five cleared frames (800274BC, 8002765C(1.0, 0xB00, 0x80808080), 80027564, 80025A70).
    // The clear quad (800365E8) takes each channel's low 7 bits doubled: 0x80808080 is black (alpha 0x3F).
    if (!blank_frames(5, 0x80808080u)) return 0;
    // Then the card icon 800410B8 from the name 800B3D88 gave the card driver (800411EC, ApiSaveInit above):
    // "stuff\legoicon.ctx", its image (+0x0C) and palette (+0x38) kept.
    CardLoadIcon();
    ScreenMaterialsInit();  // 8009E174
    CutActorsRegister();   // 8011E864
    if (CurrentWorld()) MinicutsFree(*CurrentWorld());  // 8011EB70(the first world slot): none at boot
    // 80027348 (retrace rate != 50: NTSC): DAT_80408E9C (dt) = 1/60, DAT_80408EA0 = 60 (PAL: 0.02, 50);
    // DAT_80408E98 = dt; DAT_8040835C = 1.1 (the movie material 80048B04, not ported).
    g_frame_dt = 1.0f / 60.0f;
  }
  LoaderInit();  // 8009D23C
  // 80071E0C(&DAT_80408F68, &DAT_80408F8C, 0x10): the dynamic lights' pool, 16 records of 0x8C taken from the
  // game's memory arena (the pointer DAT_80408F68 moves up toward the end DAT_80408F8C: 80040B4C, aligned 0x10; too
  // small -> 80009948's "Buffer not big enough for %d dynamic lights"). DAT_804087E0 = 0, DAT_804087DC = 16.
  RtlDynInit(0x10);
  // 800A0890: for the two Nu pad records (803D9A58 / 803D9AB4 +0: 80289420 / 802894B4, when set) clear word +0x6C's
  // bit 0x10000000 and set the bytes +0x71 = 0x60, +0x72 = 0x38. Nothing in the game code reads them (the pad module
  // 80033000-8003B000 neither; the code to 8018C1FC scanned): not kept.
  GameStateReset();  // 800B43F0
  // (800A08EC: DAT_80408F6C / 80408F70 = the arena's pointer and end now, the level arena's base: no arena here.)
  MusicSetTable();       // 8006DF1C(801DD388): the music table ("Audio\_Music\Titles_L" ...)
  NuLogoSetFrame(frame_boundary);  // (port: the logo's frames end as the game's)
  SfxLoadConfig();       // 8006C748(.., "Audio\Audio.cfg"): the sound effects (the music entries: MusicSetTable)
  APICharacterSysInit();  // 80091FC0(..., 0x85, 0x20, 0x60, 0x380, 801D2DD0, 8013F548)
  AIMessagesInit();  // 8008EE48(.., 0x40): the script messages (DAT_80408F58)
  const int first = LevelFirst();  // 800C9E44 -> DAT_8040AF80
  if (!blank_frames(2)) return 0;
  if (!boot_logos()) return 0;  // 8014C20C (the font, the texts, the card check, the legal screen, the boot loads)
  // 800CC970 = 80116FEC(1): the characters' .txt files. chars\charstxt.fpk (DAT_80408E88, else 800092F0) is not
  // on the disc, so each file is read by its path.
  CharConfigLoad();
  if (!loading_fade(0.3f, nullptr, 1)) return 0;  // 8009D5D0(DAT_8019EB70 0.3, 803DEE58 (0), 1): 18 cleared frames
  if (std::getenv("LSW_CHAR_SURVEY")) return CharSurvey();  // (test hook, not in the original)
  if (std::getenv("LSW_MINICUT_SURVEY")) return MinicutSurvey();  // (test hook, not in the original)
  if (!blank_frames(2)) return 0;
  // (DAT_80408FE0, the attract demo: 8010CA18 plays movies\demointro: not ported.)
  g_level = first == -1 ? kLevelTitles : first;
  g_prev_area = -1;
  // Test hook (not in the original): LSW_PREV_LEVEL=<n> as if the run came from level n (the loading screen's choice).
  if (const char* e = std::getenv("LSW_PREV_LEVEL")) g_prev_level = std::atoi(e);
  g_area = Level(g_level).area();
  if (g_area == kAreaMap) CharArea15Lists();  // 800AB9F4 (free play: 800BA87C, not ported)
  {
    // 800ABE30: the joint shadows' parameters. Vector (0, -(25.0 (DAT_80409054) x 0.25), 0), sizes 50 / 50
    // (8019FEBC), colour = the byte DAT_8040905B (0x17; nothing writes either global) << 24.
    const float v[3] = {0.0f, -(25.0f * 0.25f), 0.0f};
    NuJointShadowSet(50.0f, 50.0f, v, 0x17u << 24);
  }
  if (opt.scene) SceneViewOpen(opt.scene);  // (viewer: drawn instead of the level's scene)

  while (!g_stop) {
    // --- "NewLevel" (main.c line 0x18DE) ---
    std::fprintf(stderr, "[main] NewLevel %d %s (%s)\n", g_level, Level(g_level).name, Level(g_level).dir);
    // The script messages are cleared when the area changes (8008F968; or with DAT_804093CC: not ported).
    if (g_area != -1 && g_area != g_prev_area) AIMessagesClear();
    if (g_area != g_prev_area) {  // (800A0E78: 800C9238 when the area changes)
      HudAreaStart();
      KaminoAAreaStart();  // (DAT_8040A684)
      LevelDoorsAreaChange(g_area);
      LevelMusicReset();  // 800E6320 (800C9238's end)
      // 800C9238: the snap kept only from level 0x7A into the credits (0x7D).
      if (g_prev_level != 0x7A || g_level != 0x7D) WipeSnapSet(false);  // DAT_80408F18 = 0
    }
    // PTR_DAT_804093A8 = the entry; DAT_804093C4 = the area record (none).
    // Memory: the level arena is cleared when the area changes (FUN_80155D54 over DAT_80408F78..).
    loading_screen();  // 800CA4AC (with 800CA388, the models)
    LevelWorld* w = load_level(g_level);  // 8009CF30 unless loaded ahead (DAT_804093BC = 0)
    SetCurrentWorld(w);  // PTR_DAT_80409410 = PTR_DAT_80409414
    WorldStart(*w);      // 800CB8F0
    // main 800A0844 at a new level (DAT_804093C0): DAT_804093B8 = the entry's +0x46 (DAT_8040AF64 = -1 ...).
    g_preload_level = std::int16_t(be16(w->entry->raw + 0x46));
    g_load_level = -1;  // DAT_8040AF64
    bool world_started = true;  // DAT_80409158 (set by 800CB8F0, cleared by NewMode)
    // 800C9238 (after 800CB8F0, when the area changed): DAT_8040915C |= 0x40 with DAT_8040AFB8.
    bool area_flag40 = AreaFlag1() && g_area != -1 && g_area != g_prev_area;
    DebrisHazeStart();     // 80063BCC
    g_restart = 0;         // DAT_804090E0
    NuSoundSetReverb(0);   // 80045004
    g_mode = 0;  // DAT_8040AFF4
    // 800C9238 runs here in the original (after the models, 800CA4AC, and 800CB8F0); the port runs the rest of it
    // before the load (LevelDoorsAreaChange). Its area-3 part needs the loaded models: DAT_8040975C = the length of
    // anim 1 of type 0x22's model.
    if (g_area != g_prev_area && g_area == 3) CreaturePodsAreaStart();
    // The level's music (800E595C(entry +0x3C)), with sound on (DAT_804086E8 / DAT_804086EC 0), but not the credits
    // with the music option off.
    if (g_level != kLevelCredits || LevelMusicOption())
      LevelMusicStart(std::int16_t(std::uint16_t(Level(g_level).raw[0x3C] << 8 | Level(g_level).raw[0x3D])));
    CharAnimRootOffsets();  // 800A2370
    if (!opt.scene) SceneViewUse(w->scene.get(), w->base.c_str());
    for (;;) {
      // --- "NewMode" (main.c line 0x196E) ---
      if (g_world_start_request) {  // DAT_80409158 set again before this mode (800D3054)
        world_started = true;
        g_world_start_request = false;
      }
      DebrisNewMode(*w);  // 8010B5F0
      CreaturePlaytypeModeStart(w->playtype);  // DAT_8040B004 = entry +0x43 (800A0844, after 8010B5F0)
      g_default_move_range = 0.0f;  // DAT_8040900C = 0.0 (DAT_8019EB74)
      // 800A0FD4: the switches cleared, passed (all bits that were on go off), one step, passed again.
      MinicutTexAnimSwitchesClear();  // DAT_80408EFC = 0
      NuTexAnimSignals(0);            // 80015D40
      NuTexAnimUpdate();              // 80015EFC
      NuTexAnimSignals(MinicutTexAnimSwitches());  // 80015D40(DAT_80408EFC)
      MinicutsNewMode(world_started);  // 8011D4F8
      // 800B9E4C(0). After a world start (DAT_80409158; or argument 1, which no caller passes): DAT_8040B128 = 1,
      // DAT_8040B12C = 0.0 (both written only here), DAT_8040B0C8 = 0.0, 8013DB18 and the force reset. Then always
      // DAT_8040B130 = 0, B134 = 0.0, B138 / B13C / B140 = 0 (written only here: no reader in the DOL), 8010BB08,
      // 800BA444, 80074840, 800BA2AC.
      if (world_started) {
        LevelEndTimeClear();  // DAT_8040B0C8 = 0.0
        ShopReopenClear();    // (the same word)
        PickupsModeStart(*w);  // 8013DB18
        ForceReset(*w);  // 8011FCCC
      }
      TrailsClear();         // 8010BB08 (800B9E4C's)
      BlastsClear();         // 800BA444 (800B9E4C's)
      PartsClear();          // 80074840 (800B9E4C's)
      ExplosionsClear();     // 800BA2AC (800B9E4C's)
      // 800B44EC.
      g_mode_time = 0.0f;  // DAT_803E04A8 (its clock record: 803E04AC / B0 / B4)
      g_mode_clock = 0.0f, g_mode_frames = 0;
      ClockSet(g_creature_clock, 0.0f);  // 803E8420
      // 803E0108 (the pause clock: ticked only while paused, read by nothing else), DAT_80409138 (a frame count
      // nothing reads): zeroed, not kept.
      HudBlinkReset();  // DAT_8040AFA0 = 0
      // DAT_80409148 (a menu asked for the next mode: no writer but this function's own -1) is -1, so: with the level
      // entry's flag 2, 80075D00(-1, -1, -1), no menu.
      if (w->entry && (w->entry->flags() & 2)) MenuSet(-1, -1);
      CreaturePlacePlayers(*w);  // 800A39A8(c, 1, 0, 1) per player (801D5338 x 8)
      CreaturesModeStartPlayers();  // 80103D18, 800ABCC8
      HudReset();  // 800D97BC
      HudKitsModeStart(*w);  // DAT_8040B104
      g_mode_next = -1, g_next_level = -1;  // DAT_8040913C / DAT_804093B0
      HintModeStart();  // 800D875C(-1, 0) (and 800D98B4, after 80103F64 in the original)
      CreatureClearForceBack();  // 80103F64
      CreatureSwapModeStart();  // 8010403C
      ClockSet(g_save_icon_clock, 0.0f);  // 803E8650
      CreaturePodsModeStart();  // 800E82B8
      HudModeStart();  // the players' stud icons (DAT_80409134 draws, 801E1608 table)
      SfxQueueClear();  // 800E6338
      CreaturesModeStartFlags();  // +0xF28 |= 0x100000
      level_callback(*w, 0x1C, "level mode callback (+0x1C)");
      PauseFlagSet(false);  // DAT_8040912C = 0
      g_pause_fade = 0.0f;  // DAT_80408F9C
      NuPadRumbleStopAll();  // 80044FD4
      GameCameraReset(*w);  // 800AFF58(803E0118)
      HudFlyersClear();  // 800D97F8
      HudReset();  // 800D97BC
      WipeModeStart(g_end_icons != 0, MinicutActive());  // the screen wipe's set-up (DAT_80408F18 / F00 / F04)
      ScreenLevelSet(1.0f, 1.0f);  // DAT_8040AF74 = DAT_8040AF88 = 1 (DAT_8019EB6C)
      g_creature_frames = 0;  // DAT_8040AFC4 (800A1088)
      // 800B4DF0. DAT_8040915C: bit 0 set by 800CB8F0 (a world start), 0x40 by the level switch below; 0x67 / 0x77 by
      // 800D3054's mode restart when a player dies in a vehicle area (0x67) or in area 0x12 / on level 0x5B (0x77),
      // 0x40 also from 800C9238 with DAT_8040AFB8 (a vehicle area), 8 from 800C9648 (not read here).
      std::uint32_t mode_flags = world_started ? 1u : 0u;
      if (area_flag40) mode_flags |= 0x40u;  // 800C9238
      area_flag40 = false;
      mode_flags |= g_mode_flags_added;
      g_mode_flags_added = 0;
      // Bit 0: 801403BC, 800AB85C, 8012C884 (the AI's mode start), 8007E97C (the scripts linked), the players' scripts
      // ... Of it 8012C884, 8007E97C and the scripts are ported.
      if (mode_flags & 1) {
        TurretsModeStart(*w);  // 801403BC
        // 800AB85C: every creature in use made from a spawn record or a script (+0x208 0x400) taken out (800D05E0),
        // before 8012C884 makes the records' again (a mode restart: those of the mode before).
        for (int i = 0; i < CreatureCount(); ++i)
          if (Creature* c = CreatureAt(i); c && (c->f20c & 0x80000000u) && (c->f208 & 0x400u)) CreatureRemove(*c);
        AISysModeStart();
        if (AiSys* s = AISys()) {
          AIScriptsLink(*s);
          AISysPlayerScripts(*s);
        }
      }
      world_started = false;
      // 800B4DF0 on the map level (0x7B) with the hub's arrival camera (mode 2): the scripted camera 800B01C4(start 0,
      // end 3, blend in 0, blend out 1 (DAT_801A1768 / 176C / 1768 / 1770), eye 803E83FC, target 803E8408 (the
      // last door's cam_spline points), no follow, no borders): held at the door's view for 3 s, then a 1 s blend
      // back. Then the arrival mode ends (DAT_80409094 = 0).
      if (w->level == kLevelMap && LevelDoorTravelState().cam_mode == 2) {
        const LevelDoorTravel& t = LevelDoorTravelState();
        GameCameraScripted(0.0f, 3.0f, 0.0f, 1.0f, t.cam[0], t.cam[1], nullptr, 0);
        LevelDoorTravelEdit().cam_mode = 0;
      }
      // Bit 2: every player slot's AI +0x7D7 (the hearts) = 4; bit 4: the players' (+0x20C 0x1000000) +0x102C =
      // DAT_80409440 (2.5 s with hits ignored).
      if (mode_flags & 2)
        for (Creature* c : g_players)
          if (c) c->ai.x7d7 = 4;
      if (mode_flags & 4)
        for (Creature* c : g_players)
          if (c && (c->f20c & 0x1000000u)) c->x102c = 2.5f;  // DAT_80409440
      // The level switch (world +0x198; the map's case is above).
      mode_flags |= LevelModeSwitch(*w);
      if (mode_flags & 0x20) {
        ObstaclesLevelStart(*w);  // 80105884
        ForceReset(*w);           // 8011FCCC
        ObstaclesResetAll(*w);    // 80109458
      }
      if (mode_flags & 0x10) CreaturePlacePlayers(*w);  // 800A39A8(player, 1, 0, 0)
      if (mode_flags & 0x40) {
        ForceReset(*w);   // 8011FCCC
        BlowupsShow(*w);  // 801209A4
      }
      // Gunship_A (0x4C) with DAT_8040B110 (its checkpoint, 800CC3FC): power_a1 / power_b1 broken (80120EF8(rec, 0, -1))
      // and 80105500(world, 0, 2, 1). Dooku_B (0x50): chains 0 and 1 still at step 0 (80108DA8) go to link 1.
      if (w->level == 0x4C && LevelCheckpointDoor()) {
        ForceBreak(ForceFind("power_a1"), false, -1);  // 8012724C, 80120EF8
        ForceBreak(ForceFind("power_b1"), false, -1);
        ObstacleChainSet(*w, 0, 2);
      } else if (w->level == 0x50) {
        if (ObstacleChainState().step[0] == 0) ObstacleChainSet(*w, 0, 1);
        if (ObstacleChainState().step[1] == 0) ObstacleChainSet(*w, 1, 1);
      }
      OptionsLevelVolumes(w->area, w->flags);  // 800B4C28
      // 800B0120(0, 2, 0, 1, world +0x1960, 0) when the level's state record is not visited (+0x1D0 >= 0): never
      // after 800CB8F0, which sets that bit before.
      // DAT_8040915C = 0. Retake_F (DAT_804093AC 0x28): its platter / goblet / shutter set-up.
      if (CurrentLevelId() == 0x28) ForceRetakeFSetup();
      PushersClear();  // 8010438C
      NuStreamSwap();  // 8002CEF4
      // Two empty frames.
      for (int i = 0; i < 2 && frame_boundary(); ++i) {
        NuRndrBegin();  // 800274BC
        NuRndrEnd();  // 80027564
      }
      long frame = 0;
      std::size_t change = 0;
      // The loop runs while nothing is asked for, or the wipe is not yet 1 or holds (DAT_80408F08); (a load under
      // way, DAT_8040AF64 with 804093C0 / 8040AFF0, and DAT_8040907C: not ported).
      while (!g_stop && ((g_mode_next == -1 && g_next_level == -1) || WipeValue() < 1.0f || WipeHold())) {
        const int t0 = FrameTimer(1);  // 8009CFF8(1): the frame's start
        NuPadRead();  // 800340E0 (from the frame's hardware update)
        CutStreamService();  // 8011EB18
        NuGCutFlushPending();  // 8003F12C (cutscenes made during the update)
        DebrisSetFrameTime(g_frame_dt);  // 800649FC (DAT_80408E9C)
        if (CurrentWorld() && CurrentWorld()->entry) BurnoutSetTarget(CurrentWorld()->entry);  // 8010BC08(world +0x1A8)
        // 8009FB78. (Its result: whether 800AD4C4 set the frame's camera. When it didn't, the original draws from the
        // record as it stands: so does the port, the game's view in every level run; the orbit is only --scene's.)
        // PC: held while the F1 overlay is open (overlay.hpp: the frame is drawn as it stands).
        if (!PcOverlayOpen()) game_update(*w);  // 8009FB78
        // 800A0844: unless the screen is frozen (DAT_80408F20, read before the frame end below changes it), GameDraw
        // (800A0474) when the screen level (DAT_8040AF74) is above 0 (DAT_8019EB74), else 800A02A0. Frozen: neither.
        const bool frozen = FrameFrozen();
        const bool game_draw = !frozen && 0.0f < ScreenLevel();
        if (!frozen && !game_draw) blank_frame();  // 800A02A0
        if (std::getenv("LSW_TRACE_GAME_DRAW") && !game_draw)  // (not in the original)
          std::fprintf(stderr, "[main] frame %ld: %s (level %.3f)\n", frame, frozen ? "frozen, no draw" : "800A02A0", ScreenLevel());
        // 801258B4 (in the level draw 800A0474 after 8009EB80): which Force records are drawn. Here every
        // frame, drawn or not (the headless runs draw nothing), and nothing between changes them.
        if (game_draw) ForceMarkDrawn();
        LetterboxDraw(w);  // 8011EC88(world)
        FrameEnd();  // 8009E8B4
        // 800274BC, 8007BF24, 8013FB08, 8002765C(0xE00): the begin, the 2D mode and the clear are placed after the
        // level draw below (the port draws the level inside this frame's view; the original's 800A0474 ran before,
        // and the 2D mode's projection would change the world draw's).
        SceneViewDefaultLights();  // 8013FB08 (NuLightSetDefault: before the clear and the world draw)
        ScreenDim(PauseActive(), g_frame_dt);  // 8009E7DC: the pause's dim (DAT_8040912C)
        g_draw_world = w;
        // A flag-2 minicut without draw_world hides the level scene (8009EB80 skipped, 8011E1EC draws it only with
        // draw_world).
        SceneViewSkipScene(MinicutFlag2() && !MinicutDrawWorld());
        if (!game_draw) {
          // 800D8038 runs every frame: its display-list part (otherwise at level_draw's end) with the lists flushed.
          SceneViewDrawLists(blank_lists, false);
        } else if (SceneViewActive() || (!PcHeadless() && !opt.scene)) SceneViewDraw(frame, !opt.scene, level_draw, false);
        else {  // (not in the original: headless, the creatures' poses and locators still made)
          CreatureUpdateMatrices();
          CreatureDraw(false);
          CreatureLocatorShadowProbe();  // 800A2498
          CreatureShots(g_frame_dt);  // 800F9374
          LevelPortals(*w);  // 8009EB80's walk (the rooms seen: pick-ups, debris)
        }
        NuRndrBegin();  // 800274BC (the main frame's own render)
        // The main frame's record: the depth clear, then 800D8038, whose display-list items its end (80027564)
        // flushes into the record's layer, run after the clear by the walk. PORT: the lists built this frame are
        // still open: the clear is held for that layer (NuRndrDeferClears), the 2D items are queued (pass_2d
        // phase 0), the record ends with their layer, and then every layer runs; the text (phase 1, QFont's
        // immediate draws) after them.
        const bool lists = SceneViewListsOpen();
        NuRndrDeferClears(lists);
        NuRndrClear(0xE00, 0);  // 8002765C
        if (lists) {
          if (g_draw_world) pass_2d(*g_draw_world, 0);  // 800D8038's display-list part
          NuRndrEnd(NuDlFlushViewport());  // 80027564
          NuRndrDeferClears(false);
          SceneViewRunLists();
        }
        // 8007BF24 (before the clear in the original, which runs its layers later with their own cameras; here after
        // the layers, which draw with the frame's camera; 800D8038 sets it again in pass_2d's text part)
        GameTextMode();
        FrameEndDraw();    // (8009E8B4's frozen frame / slide: the immediate stream, first in call order)
        ScreenDimFlush();  // (8009E7DC's quad: the immediate stream, run after every layer by 80012A1C)
        pass_2d(*w, 1);  // 800D8038: the 2D pass (its text part)
        WipeFrameDraw();  // (F1C, else 8009DCE8 with no F14 and a wipe value above -0.1)
        if (!lists) NuRndrEnd();  // 80027564
        ++g_creature_frames;  // DAT_8040AFC4 (800A14A0)
        MinicutsFrameEnd();  // 8011E968
        {
          // 8009CFF8(1) again: the time taken (wrapped to 16 bits), 0xFF minus it, at least 0x14, to 8009D238.
          int d = FrameTimer(1) - t0;
          if (d < 0) d += 0x10000;
          FrameTimerReport(std::max(0x14, 0xFF - d));
        }
        frame_boundary();  // 80025A70
        ++frame;
        for (; change < g_changes.size() && frame >= g_changes[change].frames; ++change) {
          g_next_level = LevelFind(g_changes[change].name.c_str());
          std::fprintf(stderr, "[main] LSW_LEVEL_CHANGE: %s -> level %d\n", g_changes[change].name.c_str(), g_next_level);
          g_changes.erase(g_changes.begin(), g_changes.begin() + std::ptrdiff_t(change + 1));
          change = 0;
          break;
        }
      }
      PauseFlagSet(false);  // DAT_8040912C = 0
      FreeCameraSet(0, nullptr);  // 800AFEEC(0, 0)
      LevelEndFlags();  // 8009E620
      if (std::getenv("LSW_TRACE_LEVEL_END"))  // (not in the original)
        std::fprintf(stderr, "[main] level end at frame %ld: next %d, mode %d: F30 %d, F18 %d, ED4 %d\n", g_boundaries,
                     g_next_level, g_mode_next, g_end_icons, int(WipeSnap()), g_end_no_frames);
      if (g_mode_next == -1) {
        if (g_end_icons) g_frozen_frame = 1;  // DAT_80408ED0
        if (!g_end_no_frames && !g_stop) {
          // Two frames: the frozen frame (8009E6FC) with ED0, else cleared; then ED0 = 0.
          for (int i = 0; i < 2 && !g_stop; ++i) {
            if (g_frozen_frame) FrozenFrameDraw();  // 8009E6FC
            else {
              NuRndrBegin();  // 800274BC
              NuRndrClear(0xB00, 0);  // 8002765C
              NuRndrEnd();  // 80027564
            }
            frame_boundary();
          }
          g_frozen_frame = 0;
        }
      }
      g_end_no_frames = 0;  // DAT_80408ED4
      if (g_mode_next == -1) break;
      g_mode = g_mode_next;  // (DAT_8040AFF4 = DAT_8040913C: a mode change, e.g. a door into this level)
      g_mode_next = -1;
    }
    if (g_stop) break;
    // --- level change ---
    if (g_restart) ProgressRestoreArea(w->area);  // 800C910C(world +0x19C, 1)
    // 800CCAFC(world): the level's state into its record (world +0x1B4), read back when the level is entered again.
    AISysStoreState(*w);       // 800AB8C8: the record creatures gone
    PickupsStore(*w);          // 8013DE58
    ObstaclesStoreState(*w);   // 80105C74
    ForceStoreState(*w);       // 801205AC
    TurretsStore(*w);          // 8014093C
    // Into level 0x7E or a status level (flag 0x4000): 800D9BB8(the area left (DAT_8040AF98), 0), the status
    // screen's set-up (before the port's CreaturesClear: it reads the players).
    if (g_next_level >= 0 && (g_next_level == kLevelStatus || (Level(g_next_level).flags() & 0x4000)))
      StatusSetup(g_area, 0);
    // The players carried into the next level (800A45BC and DAT_80409014; before the port's CreaturesClear: it reads
    // the players). A new area (or none): into the hub (0x15) from another level than 0x7C with 2 players, the pair
    // (800A45BC(2), mode 1); else the pad bits (mode 2 with players; DAT_80409094 = 0). The same area: the pair (mode 1),
    // or after a restart (DAT_804090E0) the pad bits (mode 2).
    {
      const int na = g_next_level >= 0 ? Level(g_next_level).area() : -1;
      if (na == -1 || na != g_area) {
        if (na == kAreaMap && g_level != 0x7C && g_player_count == 2) {
          CreatureCarryPlayers(2);
          CreatureSetCarryMode(1);
        } else {
          if (0 < g_player_count) CreatureSetCarryMode(2);
          CreatureCarryPlayers(8);
        }
      } else if (!g_restart) {
        CreatureCarryPlayers(8);
        CreatureSetCarryMode(1);
      } else {
        CreatureCarryPlayers(8);
        CreatureSetCarryMode(2);
      }
      // (Same area otherwise, not the hub: 800AB2B0(level) (the hub pair from the level entry's +0x10 / +0x11 when
      // unlocked): not ported. Free play's 800BA87C: not ported.)
      // Leaving level 0x7E, a status level (flag 0x4000) or 0x7D with the status record active (801DCF5C): the
      // record's two players are carried (mode 1 into the hub unless from 0x7C, else 2).
      int st_type[2];
      std::uint8_t st_human[2];
      if ((g_level == kLevelStatus || (g_level >= 0 && (Level(g_level).flags() & 0x4000)) || g_level == 0x7D) &&
          StatusCarry(st_type, st_human)) {
        CreatureCarryFromStatus(st_type, st_human);
        CreatureSetCarryMode((na == kAreaMap && g_level != 0x7C) ? 1 : 2);
      }
    }
    CreaturesClear();      // (the world's creature array is refilled by the next level)
    g_prev_level = g_level;
    g_level = g_next_level;
    g_next_level = -1;
    g_prev_area = g_area;
    g_area = Level(g_level).area();
    if (g_area == kAreaMap) CharArea15Lists();  // 800AB9F4
    NuPadRumbleStopAll();  // 80044FD4
    MenuReset();  // 80078E40
    // Leaving titles / a status screen, a restart (DAT_804090E0), a new area or with the loader thread off
    // (DAT_80408FD8 0): both worlds are emptied (800CAC5C(world, -1); the second unless the area left has flag 8)
    // and DAT_804093BC = 0. Otherwise a level loaded ahead in the other world stays for the next NewLevel. (With
    // DAT_804090E0 into another area and free play (DAT_804091FC): the players' +0x1074 = -1 and 800BA87C: not
    // ported.)
    if (g_prev_level == kLevelTitles || g_restart || (Level(g_prev_level).flags() & 0x4000) || g_area != g_prev_area ||
        !g_loader_thread) {
      free_world(World(0));
      if (g_prev_area == -1 || !(area_byte(g_prev_area, 0x32) & 8)) free_world(World(1));
      g_other_loaded = 0;
    }
  }
  SceneViewUse(nullptr, nullptr);
  // (PC: the worlds' scenes go before the static geometry tables they unregister from.)
  WorldSetLevel(World(0), -1);
  WorldSetLevel(World(1), -1);
  CreaturesClear();
  CharModelsFree();
  return 0;
}

}  // namespace lsw
