# The open stub sites (part 482, 2026-12-09)

This survey covers the 64 `stub_hit` calls in `port/src/game` whose text does not already say "none on the disc",
"unreachable", "never with a pad" or "none in the". `creature.cpp` has none left: part 481 closed its last site.

No deep sweep has reported a stub since part 474: random play (`LSW_MONKEY`, 15000 frames, 66 levels) reaches none
of these. So each site was classified by the data on the disc or by its callers in the original. There are three
kinds:

- **dead**: the original cannot reach it with the shipped data, so it stays a guard;
- **story**: the game reaches it in normal play, past where random play gets;
- **flow**: it is reached in the front end, loading or menus, which the sweeps skip (`--level`).

Hooks: `LSW_STUB_SURVEY=1` (with `LSW_LEVEL_SURVEY=1` for all 127 levels) prints the AI data behind the AI stubs, and
every unported script word that a parsed script uses, with its script and state.

## Dead (21 sites)

- (Part 489: the AI path sets were listed here as dead, 10 sites. That was wrong: the search looked for creature
  +0x408 / +0x40A, but the original writes them through the record, +0x168 (8008F57C) and +0x16A (8008B204,
  8008CF0C, 8008F660). They are ported; Negotiations_C's droidekas need them to reach the gate.)
- **Dogfight_A's groups, ship slots and character-model fighters** (level_cbs 800A8DAC, 8000ED80, 80144D64 x2,
  80145430, 80144FD8; 6 sites, part 491; listed as story before):
  - the chris block exists only on level 0x56 (80146018), where the reset (80143468) leaves the group script null, and
    groups are made only by that script (80144D64, called only from 80145430);
  - the ship slots' +0x42 is read by the draw and written nowhere;
  - fighters take their model from the spline id (80143828), and all 170 Dogfight_A splines have one of the five
    ids that map to world specials.
- **AI node specials** (8008A914): WRONG, corrected in part 516. This verdict counted the port's `has_special`, which is never set (the load-time lookup 80012D00 isn't ported). 224 path nodes on 25 levels name a scene special, all present; 24 of them (+0x2B bit 2, on moving platforms and lifts: Vader_C, Maul_D, Rescue_C, ...) are checked every frame. Not reached only because the port never looks them up: unported, not dead. Ported in part 517.
- **The AI tail's buffer** (aisys 8008F0C8, "LEGO" tail): +0x137C is 0 in all 61 AI files.
- **Old spawn records** (aisys 80086A04, version < 0xB): every AI file is v13 or v14.
- **Script words never used**: DERIVEFROMSCRIPT (8007CC34); a state referencing itself or nothing (8007E550).
- **Guards for impossible data**: debris generator / motion index past the tables (801BB3D8, 801BB40C), the loader
  posted before its init (8009D23C), sfxremove's hang (8011A678), cut characters' old-format anims (80019F08,
  80019F30; none on the disc, `LSW_CHAR_SURVEY`), .obj objects (80066524; never loaded), the level model list
  (800CA388; +0x10 none), the controller-removed line (800D8038; 800A1B50 is false in this build), camera modes
  3 / 4 / 8 (800AD4C4; never chosen).
- **Character .fpk animation packs** (80092230): only reported when such a file exists.
- **The pod-race scripts' words** (part 483; 10 of the script words below the script stubs): SetPlayType,
  SetControlSystem, FollowSpline, FinishedSpline, FollowSock, RaceOpponent, SockDistanceToOpponent,
  UseCurrentSpeed, SetZeroAcceleration, BehindCamera. They are used only by the scripts pod, podstart and crashpod,
  which the original never gives to a creature:
  - CreatePod (8014F3EC) spawns each pod with no script name (8012C1C8(type, pos, 0, 0, 0, 0, 1)), so it gets
    "default", and the race code drives it (mode 5, +0xF28 0x800);
  - scripts are assigned by name only from spawn records (800A4E68 / 800A53DC; no record on the disc names
    them), the Level / Level<n> scripts (8012C884), and script references or SetScriptState, which stay inside
    the creature's own script; nothing in the pod-race folders references them.

## Story (2 sites: the 2 script-stub sites, no live words behind them (29 used: 10 dead, 19 ported in parts 484-488), and no gameplay sites)

**Unported script words used by the shipped scripts** (`cond_stub` / `act_stub`). They take effect only when their
state runs, which random play doesn't reach:

| Where | Script / states | Words |
|---|---|---|
| (Pod races: dead, see above) | pod, podstart, crashpod | the 10 pod words |
| (Jango Fett: ported, part 484) | Kamino_E Jango, Jedi_B jango, Kamino_F jango | PressActionButton, PressTagButton, SetGravityHeight, SetHoverPhase, HoverPhase, SetLastSafePathPos |
| (Dooku: ported, part 485) | Dooku_C Stage3_StartYodaIntro, Stage4_CheckRange | TagCharacter, UsingForceLightning (SetScriptState: part 484) |
| (Grievous: ported, part 486) | Grievous_A Stage2 / 4 / 6_TakeHit | TakeDamage |
| (Vader_C: ported, part 487) | Level FightIntro, SetLevelPath2..4 | SetLevelPath (SetScriptState: part 484) |
| (Kamino_C, Kamino_E free play: ported, part 484) | JangoFett / Level / Jango FreePlay* | SetScriptState |
| (8 single words: ported, part 488) | Kashyyyk_D party / FreePlay BoulderSection; Temple_B TrainingBalls Active; Map_E party OutsideUpdate; Factory_E FreePlay Base / Idle; Rescue_A NonJedi / FreePlay BlastWayOut; Negotiations_A PKDroid Recycle; Negotiations_C droideka GoThroughGate; Maul_D Droideka Base | BoulderSection, SetCircleDirection, Side, OnSameObjectAsPlayer, CanShootObstructions, DumpCollectables, ResetDoorTrigger, ImmuneToKillTerrain |

The level shown for each word is where its script was parsed during `LSW_LEVEL_SURVEY`: the pod scripts are the
pod-race levels', and some lines may belong to the level loaded next.

**Gameplay sites the data can reach**: none left. The last 10 were ported in parts 491-500 (the counts in parts
495-499 lagged by one to two sites; corrected in part 500).

## Flow (2 sites)

- **Menus:**
  - menus whose code is not ported (gamemenu: the table's draw / update, 2 sites; part 505: 7-11 need "LEGO
    Options" (no writer), 1010 / 1011 unreachable; part 513: 0, 3 and 1001 unreachable, 1002 / 1003 ported).

## The Nu library (part 514: 37 sites, all dead)

The sites in `port/src/nu2` were outside this survey until part 514. None is reached in any run: the sweeps, the
deep sweeps, and a load of all 127 levels (`LSW_LEVEL_SURVEY=1`). Each was then checked against the disc's data or
the original's callers.

- **Cut scenes** (gcutscn, 9 sites):
  - the streamed cut, its next block and its block load (8003A244, 8003BA5C, 8003B5F8): no cut file has a
    negative header word 14 (119 files, part 511);
  - the trigger fix-up (80040568): the 96 minicut files have no triggers (`LSW_MINICUT_SURVEY`);
  - the camera blends and their slerp (8003C924 x 2): 8003F6E4 zeroes the blend count, and nothing raises it; bit
    2 of a camera's state byte is set only inside that walk;
  - the distance / view tests (8002406C, 80023628): no instruction stores 0x400000 or 0x800000 into an
    instance's flags (+0x88; DOL scan of oris / rlwimi before stw +0x88);
  - the blaster locator (8011EDD8): all 425 locators in the 96 cut files are debris (kind 1).
- **Animations** (nuanim, 3 sites):
  - ANI5 (8002163C): the disc's 626 animation files with a magic are all ANI4;
  - channel codes below 0x10 other than 6 (80020BC8, 80021010): the standalone ANI4s use only 6 and constants
    (99,645 channels). Cut-embedded ANI4s go through NuAnimCutAni4, which handles code 7.
- **Display lists** (nudlist, 10 sites):
  - FACEON / FACEON_TRANSFORM in a scene's own list (8002EC3C, 80030A64): the 931 face-on commands in the 108 level
    scenes are reached only through instance tables (add_instance handles them);
  - GEOMCALL2D, LIGHTS, the alpha command, fog, CAMERA (0x93, 0x94, 0xA5, 0xA6, 0x9A): no scene list contains one
    (opcode count over all 108 scenes: only 0x80-0x90);
  - the CAMERA state command (8002D770): the render state's camera id stays 0xFFFF (only ever set to it);
  - the snapshot scene (80010C30): its flag is cleared at creation (80010EF8);
  - a list without an end (8002BFC0): a guard.
- **Materials, geometry, shadows** (5 sites):
  - the four-texture material (flag 1, 800316D4) and a material without a channel record (80032CB4): none in the
    108 scenes' materials;
  - an indexed attribute without its array (8002EC3C) and PNMTXIDX geometry outside a skinned copy (8002E53C):
    guards for malformed geometry, never met in any run;
  - shadows without a material (800253A0): its only caller passes the material made at boot (DAT_8040AF7C).
- **Files** (nufile, 7 sites):
  - write modes (800035F0): every NuFileOpen call passes read mode. 8006F0BC's write branch has only callers
    passing 0, and the .dat open 80004F6C is called with 0;
  - the .dat pack sub-file seek / close (80005F5C, 80006010): this disc doesn't use the pack;
  - out of file records, handle ranges, block stack overflow (800035F0, 800040E0, 800039BC, 80004390): guards.
- **Others** (3 sites):
  - a special of a non-display scene (80027688) and a scene without a display scene (80012D00): every level scene
    has one;
  - an unknown stream voice state (800466E4): a guard; the state only takes the values handled.

## What this means

The sweeps can't see the story and flow stubs. No live script word is left unported. (The 10 pod-race words are
dead: part 483; Jango's 6 and SetScriptState are ported: part 484; Dooku's 2: part 485; Grievous's TakeDamage:
part 486; Vader_C's SetLevelPath: part 487; the last 8 single words: part 488.)
