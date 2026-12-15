// The levels' own callbacks (level entry +0x10..+0x2C, original addresses), for the levels ported so far:
// Dooku_C (+0x1C 800CE1EC, +0x20 800C4614, +0x2C 800CE280), Map_E (+0x18 800C7DB4, +0x1C 800CF1BC, +0x20 800C8014). The titles' are in titles.cpp.
#pragma once
#include <cstdint>

namespace lsw {

// The callback at addr run (true) or not ported (false).
bool LevelCallbacksRun(std::uint32_t addr);
// The frame's 2D pass phase (main.cpp pass_2d: 0 specials into the display lists, 1 text), for the +0x2C callbacks
// (the port runs them in both phases; the original once).
void LevelCallbacks2DPhase(int phase);
// 800CB8F0's 80155D54(&DAT_8040B060, 0, 8): the level end states (one byte per boss, 800BB3FC's param_3) cleared.
void LevelCallbacksWorldStart();
// 800B9E4C after a world start: DAT_8040B0C8 (the level end timer; also shop.cpp's reopen timer) = 0.0.
void LevelEndTimeClear();
// LSW_TRACE_LEVEL_CB (not in the original).
bool LevelCallbacksTrace();
// DAT_802DA6BD: Kamino_C's disco floor stage (800BF2CC: 0 waiting, 1 playing, 2 done).
int KaminoCDiscoStage();
// Minicut 0x45's start (8011E308): the special in the shared level slot 803EAD24 hidden (800130F4 / 80013200(.., 0)).
// The cut is Cruiser_A's intro (ep3_cruiser_intro), started after its world start (800CB8F0 -> 800CE2F8) put
// starfighter1 there; the port keeps that slot per level, so this hides Cruiser_A's.
void LevelSlotSpecialHide();

struct Creature;
// Dexter's Diner (Map_E, level 0x7B), for the script actions SetCounterLocator 80139278 (800C72D4), SetTableLocator
// 80139324 (800C71AC) and 80139388 (800C749C): locator indices, -1 none.
int DinerCounterLocator(bool dexter);
int DinerTableLocator();
// DAT_803ED3AC: the diner room player 1 is in (800C78EC; -1 none).
int DinerRoom();
void DinerServe(Creature& c);

// 800C03BC (Kamino_E, level 0x39): a bolt on a platform with no turret or Force record; Slave I's picks it a turret.
bool KaminoEBoltOnPlatform(int platform);

// Vader_A (level 0x70): 800C62A0 (the control room roof starts to fall) and its stage (DAT_802E0BC4: 0 not started).
void VaderARoofStart();
// DAT_80409330 (800C4A8C, Cruiser_D): 1 while the lift rises (read by 800D3054: a player's death restarts the mode).
bool CruiserDLiftChase();
int VaderARoofStage();
void KaminoAAreaStart();  // (800C9238)

struct LevelWorld;
// 800B4DF0's level switch (world +0x198), at every mode start after the AI's: per level, the obstacles / specials
// / minicuts it sets; returns the mode-start flag bits it adds (DAT_8040915C |= 0x40 for the pod races, Gunship_B).
std::uint32_t LevelModeSwitch(const LevelWorld& w);

// DAT_804093B8: the level to load ahead on the loader thread (800CC0F8: not ported, the port loads at once); set
// from the entry's +0x46 when a level starts (main 800A0844) and by the levels' +0x24 callbacks. -1 none.
extern int g_preload_level;

// DAT_8040B060[8]: the level end states (also set by minicut ends, 8011D78C).
std::uint8_t* LevelEndStates();
// Minicut 0x3B's start (8011E73C): Gunship_B's globe3 (803EAE20) hidden when it exists (800130F4 / 80013200(.., 0)),
// then the poop obstacle's plain parts hidden (80108A34(DAT_803EAE44, 0)).
void GunshipBMinicut3BStart();
// 8014E9B8 (800D64B0's end in area 3, level flags without 0x5000): the pod races' HUD fades (lap sign, time left,
// countdown).
void PodRaceHudTick(const LevelWorld& w, float dt);
// 8014F3EC (the script action CreatePod) once its arguments are read: a pod on a race spline (index = the type's
// place in the area's character list, CharScriptIndex). Returns 1.
int PodRaceCreatePod(int spline_id, int index, float start, float end, float time_factor, bool pacemaker, bool damaged);
// 8015022C (SetLapTime): only while the race block's limit +0xB00C is 0; each given value set ("maxlaptime=" +0xB010,
// "laptime=" +0xB00C, "nattempts_per_increment=" +0xB018, "increment=" +0xB014), then a most of 0 = the limit.
bool PodRaceLapTimeOpen();
void PodRaceSetLapTimes(const float* maxlap, const float* lap, const int* attempts, const float* inc);
// 8014EDCC (MushroomCollapse, PodRace_B's lap 2): on its first run while DAT_80409CFC is 0, each argument sets the
// second-race cut machine: "trigger_crash=" DAT_80409D00, "trigger_collapse=" D04, "max_time_available=" D0C,
// "time_available=" D08, "time_increment=" D14, "nattempts_per_increment=" DAT_8040A824 (key 0..5); D0C at least D08
// after each; then DAT_80409CFC = 1.
bool PodRaceMushroomArmed();
void PodRaceMushroomSet(int key, float v);
void PodRaceMushroomArm();
// The level music's pod-race moments (803E01C4 = the camera record's +0xAC, how far along; block +0xB004 the clock,
// +0xB00C the limit): 8015015C (PodRace_B (0x1B), lap 1: past 182 and clock < limit - 2.8 + (at - 182)), 801500F0
// (PodRace_C (0x1C), lap 3: the same past 195), 80150068 (PodRace_B, lap 2, clock past 1, DAT_80409CFC set, at within
// DAT_80409D00 - 15 .. + 5).
bool PodRaceMusicTusken();
bool PodRaceMusicSebulba();
bool PodRaceMusicExplode();
// 8014F86C (sebulba.scp's action, every frame; 0 = keeps running): the first time the special "mine" (DAT_802E9C28),
// AI +0x7E6 = 1, +0x351 = 1 (the rotational mover), +0xF04 = 1, +0xF24 |= 0x4400 (its own sock record tracked, the
// speed x +0xF04). Each frame the nearer player (x / z) is the target; the point 10 along its sock (800984DC); with a
// target +0xF04 eases by 0.01 toward ((target's sock distance - its own) + 25) / 10 + 1) x DAT_8040AFE8, within
// 0.5..1.3, the destination = the point + half way across between its and the target's sideways offsets; every
// second (timer = ctx +0x40) a mine lobbed at the target (80103BC8 at 20, gravity -10). 8008F45C(0, 0, ctx, dest, 0, 1).
struct Creature;
int PodRaceSebulba(Creature& c, float& timer, bool first);

// Kashyyyk_D's boulder parts, for 800B6BBC: the move callback 800C5640 marks one; a bolt's hit = 800C582C(p, 0).
struct Part;
bool PartIsKashyyykBoulder(const Part& p);
void KashyyykBoulderShot(Part& p);
// 803ED320..28: which of Kashyyyk_D's three ball parts p is, -1 none (800F4E8C keeps their gravity).
int KashyyykDBallIndex(const Part& p);
// 803ED320[i] (i < 3): Kashyyyk_D's ball i's part (null none).
Part* KashyyykDBallPart(int i);

// DAT_8040AFA4 = 0: the pod race's lead-marker pulse restarted (8009EC80, the pause opened).
void PodRacePulseReset();
// DAT_80409C90: the pod race's lead (pacemaker) pod, null none.
Creature* PodRaceLead();
// DAT_80409C98: the race clock ran out (set by 8014E468, read by 800D3054 for the death cut 0x1F instead of 0x1E).
bool PodRaceOutOfTime();

}  // namespace lsw
