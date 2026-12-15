# The port's stand-ins (part 515, 2026-12-10)

This survey covers the 53 lines in `port/src` marked STAND-IN or "stand-in": places where the port knowingly does
something other than the original. They fall into four groups. Group 1 can be fixed now, group 2 needs code
ported first, and groups 3 and 4 stay as they are.

## 1. Stale: the code they wait for is ported (fixed in part 516)

- **The rejoin timer DAT_804099B0** (`g_rejoin_t`, counted down in GamePlayersUpdate 8009F224, ported) is still
  read as 0 in three places whose comments say "8009F224: not ported":
  - aimove.cpp:1112 (the AI walk's tail);
  - aiscript.cpp:4063 (FollowPlayer's 0.01 radius);
  - creature.cpp:8750 (the node sphere test).
- **aiaware.cpp:339**: the players' screen test (within 0.85 both ways, or +0xF24 bit 3, or the rejoin timer run
  out) is replaced by "always out" for the same reason.
- **debris.cpp:441, MSL rand 80155684**: the comment says its state is shared with the rest of the game. The DOL
  has one caller (80064E08, in debris 80064DA4), so the port's own state from 1 is the original's. Only the label is
  wrong.

## 2. Unported original code behind them

- **The equivalent-object reader 8012A3F4** (PORTED in part 517; part 516: 800131B8 is "drawn", not "found": the reader is the fallback for a special whose instance is hidden; it sits behind the unported node specials). It is registered as the AI's missing-special callback (8012A6D0 ->
  8008F28C, DAT_80408D4C), called from 800875F8 (the AI's start, per node record) and 8008A914 (a path node's
  special). The port reads the equivalentobject groups but never looks them up (level.hpp:130). Reachability
  depends on whether any path node names a special missing from its scene: not checked yet.
- **CreatureGravity 800E6638's centre height** (PORTED in part 519: AI +0x738 is the hover height, cleared each
  frame by 800E6BF8; +0xC4 = the entry's top less its bottom, 800D4D64).
- **The floor-clamped centre of 800D3814** (PORTED in parts 519 / 520): SetLocator measures from +0x3A0; 800A696C's
  blend branch is dead (+0x270 is written only for anim records with flag 0x20, none on the disc), so +0x84 = +0x78.
- **creature_box called where the original doesn't** (PORTED in part 521): the spawn calls are gone (800A4E68 /
  8012C1C8 don't run 800D3814); the pad-less branch's call stands for 800A696C's and is never taken.
- **The sock obj= list** (DEAD, part 522): 8009C2A4 is ported (SockFrame) and doesn't read it; 80012D00's stub in
  socksys.cpp is never reached (no sock block on the disc has obj=) and nothing reads sock +0xFC / +0x100.
- **The AI record's set-up in AddCreature** (PORTED in part 523): AddCreature's zeroed record + 800A30A8. 800D197C's
  loops split in part 524 (800A696C pass, 80103D18, 800A76AC pass); the dead in both passes ported in part 525
  (+ the dying shrink, player-list-only steps, AI +0x7C4).
- **The pods' start animation** (CHECKED in part 526): already ported (pod_anim1, L = 147); the note was stale.
- **ConfigureLevel's earlier sections** (PORTED in part 527): one shared word across all sections; its start (stack
  data) ASSUMED 0, never read before a write on the disc.
- **The 2D dynamic list** (PORTED in part 528): the bars' own layer between the world's and the main frame's; the
  quads drawn by the layer's run instead of through the dynamic list (same place, same output).
- **The font material's TEV stages** (PORTED in part 529): the font's own material record, compiled and bound;
  same pixels as the stand-in.
- **The memory-card icon** (PORTED in part 530): loaded at NuInitHardware's end, after the boot arguments.
- **The player camera modes** (PORTED, part 531): every mode ported; game runs always use the game's camera, the
  orbit is the --scene viewer's only.
- **Menus not ported** (CHECKED in part 532): refused instead of opened; none can open (0, 3, 7-11, 1001, 1010,
  1011: flags with no store, slots that stay -1, no opener).
- **Unported script words** (CHECKED in part 532): only the pod-race scripts use any, and no creature gets them.

## 3. The original reads undefined memory

The original reads an uninitialised stack word, a dead stack slot, a null pointer or past a table. The port picks a
fixed value. None can be decoded, and the values are chosen so that nothing breaks:

- creature.cpp:3717, 4934, 8794: no block / hit animation listed: 0x1D;
- aiscript.cpp:4532: FollowTgt's target from a dead stack copy: the values as given;
- force.cpp:769, 1386: group / area index past the tables (no disc record does it): none;
- level_doors.cpp:200: a travel with no point: the word before the table, here the position kept;
- obstacles.cpp:838 (the "started" flags past index 62: 0), 1702 (speed= without digits: 1.0);
- turrets.cpp:421: a target with no velocity through a null pointer: the point itself;
- sfx_queue.cpp:52 and nusfx.cpp:50: a sound's position kept by pointer to a stack or freed actor: copied;
- character.cpp:755: the key pass's running float: 0;
- level.cpp (part 509): an empty obj= loops forever in the original; the port logs and ends the group.

## 4. Platform substitutes

The PC needs something else: the emulated heap (gcmem.hpp, gc_lib.hpp numem 80006F74), AX's polyphase resampler
(linear, nusfx.cpp:187), the GX logic-op AND for the shadow volumes (ngc_shadow.cpp: six DSTALPHA doublings, same
result below 17 volumes), the headless runs' "drawn" flag (creature.cpp:10086), the hub's streamed models without a
load buffer (level_cbs.cpp:3027), the test hook LSW_LEVEL_CHANGE (main.cpp:482), the no-terrain fallback
(creature.cpp:3341), and the --scene viewer's own orbit and file-order modes (scene_view.cpp/.hpp; game runs use the game's camera).

## What this means

Group 1 is a one-part fix. Group 2 is ported work still to do; the equivalent-object callback is the only one that
may change what the AI does on shipped levels, and its reachability is the first thing to check.

## Closed (part 532, 2026-12-10)

Groups 1 and 2 are done: every entry is ported (parts 516-531) or shown unreachable in the original (the sock obj=
list, the unported menus, the pod-race script words). What remains are groups 3 and 4, which stay by design. The
31 STAND-IN markers in port/src all belong to those groups or to the two unreachable fallbacks.
