# Stage 5, part 1: the first picture (2026-12-03)

`lsw.exe --scene <path.csc>` loads a level scene with the ported scene loader and draws its display list
through aurora every frame. Pictures (window frame captures, 1280x960):

- `img/negotiations_top.png`: Negotiations A (Trade Federation ship), the conference room from above.
- `img/negotiations.png`: the same scene, orbit camera.
- `img/rescue_a.png`: Rescue A (Theed).

```
lsw.exe --scene Levels/Episode_I/Chapter_01/Negotiations_a/negotiations_a.csc
set LSW_VIEW=30 75 1.3          (yaw, pitch in degrees, distance x scene radius; default: slow orbit)
set LSW_WINDOW_PNG=out.png      (with --frames N: the frame 10 before the end)
set LSW_SCENE_SURVEY=1          (load every .csc, measure every display list, exit)
```

## How the scene is drawn (original)
- `NuGScnLoad` (8002A4B0) loads `<name>.csc` at a 32-byte boundary + 0x10; `NuGScnRead` (80029EC8) walks its blocks:
  `LBTN` names, `0TST` textures (800294C8), `00SM` materials (800282E8), `0TSS` (80028DAC), `SDNB` bounds,
  `PSID` display scene (8002963C), `LBAI` (800286B4), `0SAT` (80028444), `TROP` (80028B88), `BILA` (80028860),
  `HNIB` / `0NIB`.
- Everything inside is self-relative offsets (field address + value; display-list command payloads are relative to
  the command). 8002963C fixes them up in place and compiles each MTL command's material (numtl_80024CD4 ->
  80032CB4).
- Display-list commands are 8 bytes `{op, kind, u16, offset}`. Names from the debug dump 80011EC4: 0x80 MTL,
  0x81 TXTRLOAD, 0x82 GEOMCALL, 0x83 MTXLOAD, 0x84 TERMINATE, 0x85 MTL_CLIP, 0x87 DUMMY, 0x88 DLIST,
  0x8B DYNAMIC_GEOMETRY, 0x8C TRANSFORM_REF, 0x8E END_ITEM, 0x8F FACEON, 0x90 FACEON_TRANSFORM, 0x93 GEOMCALL2D,
  0x94 LIGHTS, 0x9A CAMERA.
- Handler table 801B18DC (op - 0x80), run by 8002BFC0 (kind 0 next, 1 jump, 3 call, 4 stop): MTL 800316D4,
  GEOMCALL / FACEON 8002EC3C, MTXLOAD / TRANSFORM_REF 80030A64, GEOMCALL2D 80037364, LIGHTS 80033E94,
  CAMERA 80037B80.
- The file's own list is a template: its kinds are 0 / 1, so 8002BFC0 doesn't run it directly. nudlist 800119C8
  builds per-frame lists (kind 3) from the scene's instances. Not ported yet.

## Formats
- Texture header (0x3C, `0TST`): +0 flags, +4 width, +6 height, +8 GX format, +0xA mips, +0xC.. one offset per
  mip, +0x38 TLUT (RGB5A3). All 6,930 textures: CMPR 6,191, C8 515, C4 222, RGBA8 2. Ids = slot + 1 in the
  0x400-slot table 8021FCB0 (80033F30).
- Material (0x11C, `00SM`): bytes 0..0x9B are the compiled GX state (zero in the file); the converter's fields
  start at +0xB4 (see `port/src/nu2/ngc_mtl.hpp`). +0xF4 texture index, +0xB4 next material.
- Geometry (0x54, a GEOMCALL payload): +4 vertex flags, +0x10 position arrays (morph frames), +0x14 normals,
  +0x18 UVs, +0x1C colours, +0x24 / +0x28 a real GX display list. 8002EC3C turns the flags into the vertex
  descriptor (see `port/src/nu2/ngc_geom.cpp`): positions s16 frac 10 or f32, colours RGBA6 indexed, UVs s16
  frac 9 (14) or u8. Default normal table 801B1980 (252 s8 normals) when normals have no array.
- MTXLOAD payload + 4: a 3x4 matrix (world).
- Checked: every display list in all 171 scenes (80,434) parses to its last byte with that descriptor
  (`tools/gscn.py` and the C++ survey agree).

## Port (`decomp/port`)
- Disc data stays as it is: offsets are resolved when read (`Rel`, `CmdTarget` in `nu2/nugscn.hpp`), so nothing
  needs a 64-bit layout. That answers stage 4's open question for scenes; `.chg` characters may still need one.
- `nu2/nugscn.cpp`: NuGScnLoad / NuGScnRead and the 0TST / 00SM / LBTN / SDNB / PSID readers; the other blocks
  are named stubs. Destroy frees the scene's textures (8002A3A8, texture part).
- `nu2/ngc_tex.cpp`: the texture table (80033F30). `nu2/ngc_mtl.cpp`: the material compile 80032CB4 (textures, TLUT,
  wrap, mips, blend modes, z modes, alpha test, cull, colour) and bind 800316D4. `nu2/ngc_geom.cpp`: 8002EC3C
  (vertex format, arrays, two-pass alpha-tested draw) and 80030A64. The arrays and display lists go to aurora as
  they are (aurora reads big-endian arrays); each array's size comes from one walk of its display list.
- `platform/scene_view.cpp`: draws the file's command list in order (MTL, MTXLOAD, GEOMCALL), with a camera
  framing the scene's middle 80%.

## Stand-ins (to replace)
- Scene render pass: the file's list in file order (replaced in part 2; LSW_FILE_ORDER=1 keeps it).
- Camera: orbit / LSW_VIEW, right-handed look-at. Whether the picture is mirrored is not checked yet.
- TEV and lighting channel: one stage, texture x vertex colour x 2 (the colours use PS2's 0x80 = 1.0), colour
  channel from the vertex when the geometry has colours. The original picks TEV / channel setups from tables at
  80220CB0..80220F44 (filled at run time) by the material's lighting kind (+0xBF) and flags.
- Culling: none (part 2 culls by item and instance; the bind path with DAT_80407F20 = 0 also disables it, except "cull all"; not confirmed).
- Not done: special materials (+0x111 >= 0x81: video / environment textures), texture matrices (8002E53C: UV
  scroll, env maps), skinned geometry (PNMTXIDX), FACEON / LIGHTS / CAMERA commands, `0TSS` / `LBAI` / `0SAT` /
  `TROP` / `BILA` blocks.

## Next
- (Done in part 2: the scene render pass.)
- The TEV tables (80220CB0..) and lighting (LIGHTS command, 80033E94).
- Then main's level loop (level table 801D68E0 from config text) to load the first level by itself.

# Stage 5, part 2: the scene render pass (2026-12-03)

The scene is now drawn by a port of the display-list manager (nu3d/nudlist.c), the way the game's frame
draws it: culled items, instances, sort ranges. Pictures: `img/dl_negotiations_top.png`,
`img/dl_negotiations_close.png`, `img/dl_rescue_a.png`.

## The frame (original)
- NuGScnRender 8002933C -> NuGScnRenderDisplayScene 8002A5A0 -> NuDlSceneRender 80011864: items culled by
  80011214 (frustum 80023628 + distance LOD) into 2-bit record visibility and material bits, model-view
  matrices refreshed (8002C324: MTXLOAD payload +4 = view 80340404 x payload +0x34), then NuDlInstanceAdd
  800119C8 for every instance with flag +0xB8 & 2 (frustum + LOD; TRANSFORM_REF + GEOMCALL appended to the
  material's dynamic list, buffer 8002BF48).
- NuRndrFlushViewport 80027564 -> 80010C30 queues the sort ranges as a layer for the viewport.
- NuRndrEndScene 80025A70: 8001280C (80010120, 8002C2D8, 80012514 material kinds, 8001168C item kinds,
  8001260C dynamic lists into the block tails), 80012980 per viewport (runner 8002BFC0 on each range), 80012A1C,
  800128B0 (flips the double-buffered bits; 8000F8A8 clears the new ones).
- Runner 8002BFC0: command kind 0 next, 1 jump, 3 handler (table 801B18DC: 0x80 MTL 800316D4, 0x82/0x8F/0x98
  GEOMCALL 8002EC3C, 0x83/0x8C/0x90 MTXLOAD 80030A64, 0x93 80037364, 0x94 LIGHTS 80033E94, 0x9A 80037B80),
  4 stop. Every sort range ends in a TERMINATE (kind 4).
- 80023628: the box's 8 corners through the view 801B1638 (a Nu matrix, +z forward): z < near, z > far
  (the item's far distance, 0 = camera far), x / y outside +-z tan (8040AD3C tan_y, 8040AD40 tan_y / (h/w));
  0 outside, 1 inside, 2 crossing.

## PSID, the rest of the header
+0x10/+0x14 records (0xC: {count, -> material indices, -> command indices}), +0x18 u16 counts, +0x28 LOD
distances (0 ends an item's run), +0x2C far distances, +0x30/+0x34 record bitmaps (2 bits each), +0x44 =
SDNB bounds (0x20 per item; item count = bounds count in every scene), +0x48 item flags (bit 0: drawn as an
item; clear = instance prototype geometry), +0x4C/+0x54 material records (+0xC -> MTL_CLIP, +0x18 -> tail:
DYNGEOM jumping into the dynamic list and back to tail + 8), +0x58/+0x5C material bits, +0x60/+0x64 sort
ranges (0x24: key, list, +0x20 count, +0x22 first), +0x6C/+0x70 instances (0xD0: +0x40 Nu matrix,
+0x80/+0x90 bounds, +0xB0 LOD records, +0xB8 flags, +0xBC LOD distances, +0xC4 LBAI animated matrix index),
+0x74 flags (0x20000000 items, 0x40000000 instances, 0x08000000 snapshot).
Instances without flag 2 are special objects (light strips, shafts, pad lids): the game draws them itself
through NuSpecialDrawAt 80013070 (callers 8003E328, 80043328, 80043D8C, 80074374).

## Port
- `nu2/nudlist.cpp` / `.hpp`: register (80010EF8, sorted insert), render (80011864 with 80011214, 8002C324,
  800119C8), flush (80010C30), update (8001280C's 80012514 / 8001168C / 8001260C), run (80012980 / 8002BFC0),
  end of frame (800128B0 / 8000F8A8). Command kinds and matrices are written into the scene file in place, as
  on the console. `ngc_geom`'s matrix is now the model-view from the payload (+4), as 80030A64 loads it.
- `platform/scene_view.cpp` runs one game frame per window frame through it, with the stand-in camera.
- Checks: LSW_SCENE_SURVEY=1 also runs two manager frames per scene from above: all 171 scenes, 26,987 items and
  13,271 instances visible, 74,501 geometries drawn, 0 refused, no empty scene. LSW_DL_CHECK=1 recomputes each
  rejection of 80023628 through the GX view: 0 disagreements (3,208 rejections over all scenes; 752-1,498 per
  close view).
- Debug: LSW_FILE_ORDER=1 (part 1's file-order walk), LSW_DL_ITEMS_ALL=1 (also prototype items),
  LSW_DL_INSTANCES_ALL=1 (also the specials).
- Differences from part 1's picture, explained: the light strips / shafts in Negotiations are specials; Rescue A
  now has its sky dome (an instance); its bricks and far buildings are specials or beyond item far distances.

## Stand-ins (part 2)
- Camera: still the orbit / LSW_VIEW (8021F8A4.. viewport tables not filled by the game's camera).
- LBAI (+0xC4) animated instance matrices: the instance's own +0x40 is used (800286B4 not ported).
- 8002B978 (geometry copy for flag 0x8000 / morphs) draws the geometry as it is; FACEON / FACEON_TRANSFORM
  (8002C178), LIGHTS, CAMERA, GEOMCALL2D: not run.
- 8000F488 portal / occlusion input: none. 80010120 dynamic materials, material overrides 80407DB8/DBC: not ported.
- Specials (80013070): not drawn until their game callers run.

## Next
- The TEV tables (80220CB0..80220F44) and lighting (LIGHTS 80033E94, light state 8002D770): part 3.
- Then main's level loop (level table 801D68E0 from config text) to load the first level by itself.

# Stage 5, part 3: TEV tables and lighting (2026-12-03)

![Negotiations A, lit](img/lit_negotiations_top.png)
![Negotiations A, close](img/lit_negotiations_close.png)
![Rescue A, lit](img/lit_rescue_top.png)

Materials now draw with the game's own TEV stages and colour channels, and lit materials get the render
state's hardware lights through the display lists' LIGHTS commands.

## TEV tables and channels (original)
- 80030E3C fills 80220CB0..80220F13: entries of 9 words {a, b, c, d, op, bias, scale, clamp, out}. Alpha
  entries CB0 (KONST x RASA), CD4 (TEXA x RASA x2), CF8 (KONST x RASA x2), D1C (APREV x TEXA x2), D40;
  colour entries D64 (ONE), D88 (RASC), DAC, DD0, DF4 (RASA), E18 (RASC x2), E3C (TEXC x RASC x2), E60
  (TEXA x RASA x2), E84 / EA8 (CPREV x TEXC x2), ECC, EF0. DAT_80220E40 = TEXC (ONE with the debug switch
  80407F18, off). The clamp word is set by the bind (last stage only).
- 8003117C: channel records {lit, colour source, alpha source}: F14 {1, VTX, VTX}, F20 {1, REG, VTX},
  F2C {0, VTX, VTX}, F38 {0, REG, VTX}, F44 {0, REG, REG}.
- Compile 80032CB4: lighting kind +0xBF 0 / 1 / 3 = lit (flag 2, F14 with vertex colour else F20); 2 = unlit
  (+0xC0 == 1 -> F2C, else F38); specials 0x81 / 0x83 -> F44 (0x81..0x84 forced to kind 2). Stages:
  untextured 1 stage (D88, D64 for blend 4; alpha CF8); unlit textured 1 stage (E3C, E60 blend 6, D64 blend 4;
  alpha CD4; flag 0x200 with an alpha mode); lit textured 2 stages (lit colour D88 / E18, then x texture E84;
  alpha CB0, D1C). Texgen kinds 3 / 4 / 6 use two texgens.
- Bind 800316D4: texgens by kind (0 TEX0 identity; 1 / 2 normals through TEXMTX0; 5 TEX0 through TEXMTX0
  (scroll); 3 / 4 / 6 a second coordinate on TEXMTX1), subtract blend (flag 0x800) has its own 1- or
  3-stage setup; a lit record leaves COLOR0 to 80032768.
- 0xA5 (80032958): konst alpha from the instance alpha; a faded flag-0x200 material becomes two stages.
- UV scroll: 800339C0 advances the 80220FBC list (mode 2) by dt, wrapping 0..1.

## Lights (original)
- Render state 803127F0: ids (+0x1E alpha, +0x24 lights, +0x26 camera, +0x28 fog), +0x20 version, ambient
  +0x30, directions +0x3C.., colours +0x60.., alpha flag / value +0xD4 / +0xD8. Setters 8002D9E8, 8002DAD0,
  8002DBA8 bump the id and version.
- 8002D1F4 builds a 0x6C light record per state change: ambient, mask, three {colour x127 (over 2 = 255),
  position = view rotation (80340434) x direction x 100000}.
- 8002D770 per block: the block's cache (material record +8, reset every frame by 8000F8A8) against the state;
  appends LIGHTS (0x94) when the light id differs, 0xA5 when the alpha id differs (CAMERA / 0xA6 likewise).
- Instances (800119C8): 8002DBA8(1.0, 0), then 8002D770 with the global state; 8002DBA8(0) at the end. Items
  (8001260C): each scene's snapshot at render (8002DC74) for its entered blocks; a block's tail runs before
  its items, so its last LIGHTS lights them. 8002DBE4 resets the global ids afterwards.
- 80032768 (from GEOMCALL): when the current record changed since the bind: GXInitLightAttn(1,0,0,1,0,0),
  position, colour, LIGHT0..2; for a lit channel COLOR0 enabled, REG ambient, the record's mask, DF_CLAMP.
- Default lights 8013FB08 (801E1720): red-ish (1, .5, .5) from -X, green-ish (.5, 1, .5) from (0, 1, 1),
  blue-ish (.5, .5, 1) from -Z, ambient white. The game then sets an ambient sampled from the level's .rtl
  lights (8013FA74).

## Port
- `nu2/ngc_light.*`: render state, records, LIGHTS / 0xA5 handling, NuLightApply (80032768).
- `nu2/ngc_mtl.*`: tables (generated by `port/tools/gen_tev_init.py` from the decompiled 80030E3C into
  `ngc_tev_init.inc`), channel records, compile stages, bind, alpha command, texture matrices (kind 1 sphere
  map, kind 5 scroll), scroll update.
- `nu2/nudlist.cpp`: 8002D770 (state_cmds), the instance and item insertions, per-scene snapshots.
- `platform/scene_view.cpp`: 8013FB08's default lights every frame, scroll at 1/60 s.
- Checks: survey unchanged (171 scenes, 74,501 geometries drawn, 0 refused); boot checks 5/5.

## Platform difference: missing vertex colours
Most level walls are unlit materials with vertex colour and alpha (F2C) on geometry that has no colour
array. The console evidently reads white there (the walls show); aurora reads 0 (alpha 0, so alpha-tested
surfaces vanished and lit materials went black). `ngc_geom` emulates it per draw: the VTX source becomes the
register with 255 for that part (lit channels through NuLightChanSource), restored after the draw.

## Stand-ins (part 3)
- Lights: 8013FB08's defaults every frame; the .rtl ambient (8013FA74) and the game's own light setters
  are not run. dt for UV scroll = 1/60.
- Texture matrices of kinds 2 (light record environment matrix), 3 / 4 / 6 (projected): stubs; indirect
  stages for two-texgen materials: not set. Video texture specials 0x82 / 0x84 / 0x97: stub.
- CAMERA (0x9A) and fog (0xA6) state commands: their ids never change here (stub hits if they do).

## Next
- Main's level loop (level table 801D68E0) to load the first level by itself: done in stage 6 (`stage6.md`).
