// Scene view (PC side): the level scene's render pass through the display-list manager. See scene_view.cpp.
#pragma once

namespace lsw {

struct NuGScn;

bool SceneViewOpen(const char* path);  // NuGScnLoad + bounds (the viewer's own scene)
// Draw this scene (a level world's; null = nothing), with its bounds for the --scene viewer's orbit.
void SceneViewUse(NuGScn* scene, const char* label);
bool SceneViewActive();
// The level scene left out of the next draws (a flag-2 minicut without draw_world).
void SceneViewSkipScene(bool skip);
// 8013FB08: the default lights.
void SceneViewDefaultLights();
// The display list with the current GX frame. game_camera: the frame's camera, projection and viewport
// were set by the game (GameCameraApply; every game run), else the --scene viewer's orbit sets them. after_render: run between the
// scene's render and the viewport flush (where the game draws its special objects, 800A0474).
// run = false: the lists are left built (more layers may be filed) until SceneViewRunLists.
void SceneViewDraw(long frame, bool game_camera = false, void (*after_render)() = nullptr, bool run = true);
// The display lists without a scene (the boot logos' special): the lights as boot left them (the defaults),
// draw(), then the flush (80027564), update, run and frame end. Nothing in a headless run.
void SceneViewDrawLists(void (*draw)(), bool run = true);
// The lists built by a SceneViewDraw / SceneViewDrawLists with run = false: update, run every layer, frame end.
void SceneViewRunLists();
bool SceneViewListsOpen();
// LSW_SCENE_SURVEY=1: every .csc on the disc loaded and each display list measured. 0 when all parse.
int SceneSurvey();

}  // namespace lsw
