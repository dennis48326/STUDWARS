// The level's sound users and its sound request bits. See level_sounds.hpp.
#include "game/level_sounds.hpp"
#include "game/level.hpp"
#include "game/sfx.hpp"
#include "game/character.hpp"
#include "nu2/nustring.hpp"
#include "lsw/port.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace lsw {

namespace {

std::uint16_t g_level_request[50] = {};  // DAT_802E1C74

bool trace() {  // Test hook (not in the original): LSW_TRACE_LEVEL_SOUNDS.
  static const bool t = std::getenv("LSW_TRACE_LEVEL_SOUNDS") != nullptr;
  return t;
}

// The 1024-entry stack list of 800E3DC4 (local_1018 / local_18).
struct IdList {
  int ids[0x400];
  int n = 0;
  void add(const char* name) {  // 8006B244(name), appended (a missing name appends -1)
    if (n < 0x3FF) ids[n++] = SfxFind(name);
    if (trace() && ids[n - 1] == -1) std::fprintf(stderr, "[level sounds] no sample \"%s\"\n", name);
  }
  void add(std::initializer_list<const char*> names) {
    for (const char* s : names) add(s);
  }
};

// 800E3A74(list, n, type): a character type's samples when its model is loaded (DAT_80408DF0 +0x1C[type] != -1).
void char_sounds(IdList& l, int type) {
  if (!CharModelLoaded(type)) return;
  switch (type) {
    case 0x3E: l.add({"SBD_ArmOut", "SBD_ArmUp", "SBDBlast"}); break;
    case 0x0F: l.add({"Yoda_IntoHover", "Yoda_OutHover", "Yoda_HoverLp"}); break;
    case 0x3F: l.add({"Drd_RRoger", "Drd_UhOh"}); break;
    case 0x43: l.add({"GeonWingsLp", "GeonHurt", "GeonDeath"}); break;
    case 0x5E: l.add({"TrainDroidMove", "TrainDroidBlast"}); break;
    case 0x4A: l.add({"GrievRollBack", "GrievJumpSlam", "GrievX2Slam", "Grv_GrievAngryJump", "GrievSpinBlock"}); break;
    case 0x4E: l.add("VaderBreatheLp"); break;
    case 0x71: l.add({"GrievSpinBlock", "Grv_GuardWeaponLp", "Grv_GuardImpact"}); break;
    case 0x48:
    case 99: l.add({"ChewyIdle", "ChewyHurt", "ChewyDeath", "ChewyBowc"}); break;
    default: break;
  }
}

// 800E3DC4's per-level part (switch on world +0x198).
void level_list(IdList& l, int level) {
  switch (level) {
    case 0x02: case 0x5E: l.add({"NegA_CoinMDoorUp", "NegA_CoinMDoorDn"}); break;
    case 0x03: l.add({"FField", "NegC_Crate"}); break;
    case 0x04: l.add({"NegC_MagnetCoil", "NegC_MagnetCoilH", "NegC_MagnetCoilS", "FField", "NegC_Crate"}); break;
    case 0x08: l.add({"GunA_TreeFall", "FS_CreaRun", "IkopiGrowl", "KaaduBark", "KaaduGrowl"}); break;
    case 0x13: l.add({"ResX_MarbColLp", "ResX_PoleLift_Rise", "ResX_PoleLift_Lower"}); break;
    case 0x25: l.add("ResX_MarbColLp"); break;
    case 0x26: l.add({"ResX_PortCulLp", "ResX_PortCulEnd", "Ep1_5_OutdoorPlatform"}); break;
    case 0x27: l.add({"Ep1_5_OutdoorPlatform", "ResX_PortCulLp", "ResX_PortCulEnd"}); break;
    case 0x2D: l.add({"Ep1_7_BDroidPlatf", "Ep1_7_SFPowerUp", "Ep1_7_SFHoverLp", "Ep1_7_SFTakeOff"}); break;
    case 0x2F: l.add({"Ep1_7_FloatPlatRise", "NegC_Crate"}); break;
    case 0x37:
      l.add({"Kam_DiscoFloorPanelOn", "Kam_DiscoFloorPanelDone", "Kam_SparkLp", "Kam_SparkLp", "Kam_ForceFieldLp",
             "Kam_ForceFieldOff"});
      break;
    case 0x39: l.add({"Kam_Slave1BlasterFire", "Kam_Slave1EngLp"}); break;
    case 0x42: l.add({"Fac_BonusCylUp", "Fac_BonusBeep"}); break;
    case 0x43: l.add({"Fac_BucketGearUD", "Fac_BucketAwayFB", "Fac_BucketLp", "Fac_BucketArriveLock", "Fac_BucketOpens"}); break;
    case 0x45: l.add("Fac_LaserGateLoop"); break;
    case 0x46: l.add("Fac_ObiRestraintLoop"); break;
    case 0x4D: case 0x70: l.add({"CountdownTimerTick", "CountdownTimerTock"}); break;
    case 0x51: l.add("Dooku_LightningLp"); break;
    case 0x56:
      l.add({"Ep3_1_StarDestEngLp", "Ep3_1_ProtoXWingMissile", "Ep3_1_ExplosionM", "Ep3_1_ExplosionXXL",
             "Dog_TurretFire", "Dog_CloneARC170Gun", "Dog_JediStFighterGun", "Dog_JediStFighterGun2",
             "Dog_JediStFighterGun3", "Dog_JediStFighterEngLp", "Dog_CloneARC170EngLp", "Dog_DroidFighterBlast",
             "Dog_TriFighterGuns", "Dog_TriFighterGuns2", "Dog_DroidFighterEngLp", "Dog_TriFighterEngLp",
             "Dog_DroidFighterHit", "Dog_TriFighterHit", "Dog_HugeBeamGunFire", "Dog_HugeBeamGunLp",
             "Dog_SepShieldPwrDown", "Dog_ShipBreakExplo", "Dog_ShipDoorOpen", "Dog_StDestTurretSpins",
             "Dog_TowerBreakExplo"});
      break;
    case 0x5B: l.add("Cru_HugeWallMoveLp"); break;
    case 0x67: l.add({"Kas_BoulderLoop", "Kas_BoulderExplo"}); break;
    case 0x7B: l.add({"Shop_BuyCheat", "Shop_NotEnufMuny", "Dex_WaitBotMoveLp"}); break;
    case 0x7D: l.add("StatusAward"); break;
    default: break;
  }
}

}  // namespace

void LevelSoundUsersReset(LevelWorld& w) {  // 800E64DC
  for (LevelWorld::SoundUser& u : w.sound_users) u.id = -1;
  w.sound_user_count = 0;
}

void LevelSoundUserAdd(LevelWorld& w, const float* pos, const char* name, int id) {  // 800E3928
  if (id == -1) {
    if (name) id = SfxFind(name);  // 8006B244
    if (id == -1) return;
  }
  const int n = w.sound_user_count;
  for (int i = 0; i < n; ++i) {
    LevelWorld::SoundUser& u = w.sound_users[i];
    if (u.id != std::int16_t(id)) continue;
    if (u.count != 0xFF) ++u.count;
    return;
  }
  if (0x40 <= n) return;
  LevelWorld::SoundUser& u = w.sound_users[n];
  for (int k = 0; k < 3; ++k) u.pos[k] = pos ? pos[k] : 0.0f;  // (DAT_801B0ECC..D4: 0)
  u.id = std::int16_t(id);
  u.count = 1;
  w.sound_user_count = n + 1;
  if (trace())
    std::fprintf(stderr, "[level sounds] user %d: sound %d at (%.2f %.2f %.2f)\n", n, id, u.pos[0], u.pos[1], u.pos[2]);
}

void LevelSfxRemoveConfigure(LevelWorld& w, const char* text) {  // 8011A678
  if (!text) return;
  for (std::uint16_t& m : w.sfx_mask) m = 0xFFFF;  // 8006DB64
  static const char kStart[] = "sfxremove_start", kEnd[] = "sfxremove_end";
  std::string buf(text);
  const char* p = buf.c_str();
  while (const char* s = NuStrIStr(p, kStart)) {
    const char* body = s + std::strlen(kStart);
    const char* next = NuStrIStr(body, kStart);
    char* end = const_cast<char*>(NuStrIStr(body, kEnd));
    if (!end || (next && next < end)) {
      p = body;
      continue;
    }
    const char saved = *end;
    *end = 0;
    const char* q = body;
    while (*q) {
      while (*q == '\t' || *q == '\n' || *q == '\r' || *q == ' ') ++q;
      char name[0x44];
      int n = 0;
      while (n <= 0x3E) {
        const unsigned c = static_cast<unsigned char>(*q);
        if (!(c - 'a' < 26 || c - 'A' < 26 || c - '0' < 10 || c == '_' || c == '-')) break;
        name[n++] = *q++;
      }
      name[n] = 0;
      const int id = SfxFind(name);
      if (id != -1) SfxMaskClear(w.sfx_mask, id);  // 8006DAC8
      if (trace()) std::fprintf(stderr, "[level sounds] sfxremove \"%s\" -> %d\n", name, id);
      if (n == 0 && *q) {  // (any other character: the original never moves on and loops for ever)
        stub_hit(0x8011A678, "sfxremove: a character that is neither a name nor a blank (the original hangs)");
        break;
      }
    }
    *end = saved;
    p = end + std::strlen(kEnd);
  }
}

void LevelSoundRequests(const LevelWorld& w) {  // 800E3DC4
  IdList l;
  for (int i = 0; i < w.sound_user_count && l.n < 0x3FF; ++i) l.ids[l.n++] = w.sound_users[i].id;
  if (!(w.flags & 0x4000)) {  // (level entry +4)
    switch (w.area) {  // (world +0x19C)
      case 3:
        l.add({"PodX_TuskenBlast", "Pod_TuskHit", "PodX_EngSebulba_Lp", "PodX_EngAnakin_Lp", "PodX_EngGeneric1_Lp",
               "PodX_EngGeneric2_Lp", "PodX_EngGeneric3_Lp", "PodX_EngStartup1", "PodX_EngStartup2", "Pod_Race_Go",
               "Pod_Race_Light", "PodX_Collide", "PodX_Crash", "PodX_Booster", "CountdownTimerTick",
               "CountdownTimerTock"});
        break;
      case 8:
        if (w.level == 0x42) l.add({"FacB_BeltLp", "Fac_StampHydros", "Fac_StampImpacts"});
        break;
      case 10: l.add({"GC_GunshipBlasterFire", "GC_GunshipEngineLp", "GC_GunshipDeath", "GC_LaserBeam", "Explode1"}); break;
      case 0x10: l.add({"Kas_Walker_Fire", "Kas_Walker_FS"}); break;
      default: break;
    }
    level_list(l, w.level);
  } else {
    l.add({"StatusAward", "Status_GoldBarDec", "Kam_TurretOn", "Kam_DiscoFFieldOff", "MK-Panel", "PodX_PurpCrysHit",
           "Ep1_5_WallLightOn", "LegoClicks", "Shop_BuyCheat", "Explode1", "Jp_Ana_Jump", "PickupCoin"});
    if (w.level == 0x7A) l.add("VaderBreathe5sF");
  }
  for (int type : {0x3F, 0x3E, 0x5E, 0x4E, 0x4A, 0x71, 0x48, 99, 0xF, 0x43}) char_sounds(l, type);  // 800E3A74
  l.ids[l.n] = -1;
  if (0 < l.n) SfxRequestList(l.ids);  // 8006DC1C(list, 8006DA58)
  SfxRequestGet(g_level_request);      // 8006DB8C
  for (int k = 0; k < 50; ++k) g_level_request[k] &= w.sfx_mask[k];  // 8006DB3C(.., world +0x1D9C)
  if (trace()) {
    int bits = 0;
    for (std::uint16_t v : g_level_request)
      for (int b = 0; b < 16; ++b) bits += (v >> b) & 1;
    int stop = 0;
    while (stop < l.n && l.ids[stop] != -1) ++stop;
    std::fprintf(stderr, "[level sounds] level %d area %d: %d ids (%d before the first -1), %d request bits\n", w.level,
                 w.area, l.n, stop, bits);
  }
}

void LevelSoundRequestsApply() { SfxRequestSet(g_level_request); }  // 800E6504 -> 8006DBB8

}  // namespace lsw
