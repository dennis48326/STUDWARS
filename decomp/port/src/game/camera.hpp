// lego: the game camera (port, the parts used so far). Original: 800AD4C4 (the 10 KB camera update on the
// camera record 803E0118, modes in +0x174), nucamera.c 80023CD0 (the 0x68-byte Nu camera record that
// DAT_8040AF5C points at) and 80023D5C -> 8001C20C (the record set as the frame's camera: view, projection,
// culling planes).
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct NuSpline;
struct NuSpecial;

// 80023CD0's record: +0x00 Nu matrix (camera to world, row vectors, looking down +z), +0x40 vertical field
// of view (radians), +0x44 aspect (height / width), +0x48 near, +0x4C far.
struct NuCamera {
  float mtx[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  float fov = 0.75f, aspect = 0.75f, near_z = 0.15f, far_z = 10000.0f;  // DAT_80190E2C..
};

// 800AFF58(803E0118): the camera record reset at mode start (modes -1, no sock, no blend, no shake; the
// ease speeds from the level entry +0x74 / +0x78).
// 800AFEEC(mode, pad): the free camera (801D5744): needs player 1; mode 0 off (pad cleared), else the pad and
// player 1's +0x90 kept. 800AFF3C = FreeCameraMode.
void FreeCameraSet(int mode, const void* pad);
int FreeCameraMode();
void GameCameraReset(const LevelWorld& w);
// 800B00B8(length, delay, 803E0118): a blend from the current view over length seconds, after delay (+0x140).
void GameCameraBlend(float length, float delay);
// 800AFFD8(a, 803E0118, axis, at): a jolt of |a| seconds (negative: the other way first) about the view's x (0), y (1)
// or z (2), unless a longer one runs; with a point, weaker with its distance from the camera (none from 10 on).
void GameCameraShake(float a, int axis, const float* at);
// 800B02E0(amount, time, speed, 803E0118): the timed noise shake (+0x148 / +0x14C / +0x150).
void GameCameraShakeTimed(float amount, float time, float speed);
// 800AD4C4 for this frame (dt = DAT_80408E9C). Ported: mode 3 (the titles level, and the two-player
// status screen, with the world's "point_cam" spline: eye = point 0, looking at point 1); mode 1 (the
// player camera: the socks place the eye and the target (8009AFE0), then the blends and the easing). Returns false when the frame's camera is a mode not
// ported (the caller keeps its own).
bool GameCameraUpdate(const LevelWorld& w, float dt);
// 800B594C's first part (each game update, at its end): the camera record's near / far planes from the level entry
// (+0x48 / +0x4C), applied by the next 80023D5C.
void GameCameraEntryPlanes(const LevelWorld& w);
// DAT_8040AFA8, set by 800AD4C4 each frame: 0, or the arrival / scripted camera's cut: 1 blending in, 2 held, 3
// blending out. Players' input stops at 2; players take no hits and free play doesn't switch while non-zero.
int GameCameraCut();
// 800B01C4: the scripted camera (CameraCut 80134EA8; the record DAT_8040B06C = 803E8414 {2, 0xC, -> 803E83E4}).
// start / end: the cut's window on its own clock (DAT_8040B07C / 8040B074; the clock DAT_8040B070 starts at 0),
// blend_in / blend_out the blends into and out of camera mode 2 (DAT_8040B088 / 8040B078). campos / tgt (null =
// kept) the eye (803E83E4) and the target (803E83F0). follow: the target re-read each frame from there
// (DAT_80409088; null none). borders (DAT_8040B08C): the letterbox while in mode 2. With start 0 and no blend in, the
// letterbox is set at once (DAT_8040993C = 1) when borders; with no start and no blend in, the record's mode
// (+0x174) is set to -1 and its blend finished (+0x138 = +0x13C): the camera switches without a blend.
void GameCameraScripted(float start, float end, float blend_in, float blend_out, const float* campos,
                        const float* tgt, const float* follow, int borders);
// 800B0120(start, end, blend in, blend out, spline, borders): the same scripted camera, but DAT_8040B06C = the spline
// itself (no copy into 803E8414 / 803E83E4): mode 2 reads the eye at its point 0 and the target at point 1 (record
// +8, +8 + stride +2). A null spline does nothing. The clock 0 (DAT_801A0060), no follow (DAT_80409088 0); letterbox /
// record mode as 800B01C4.
void GameCameraSpline(float start, float end, float blend_in, float blend_out, const NuSpline* spline, int borders);
// 80106128's other call, 800B01C4(start, end, blend in, blend out, spline +8 (point 0), 80013380(part), 1, 1): the eye
// at the spline's point 0, the target the part's position (80013380's pointer, re-read every frame: DAT_80409088).
void GameCameraScriptedSpecial(float start, float end, float blend_in, float blend_out, const NuSpline* spline,
                               const NuSpecial* part, int borders);
// The record's mode (803E0118 +0x174 = 803E028C; -1 none) and the scripted camera's borders (DAT_8040B08C).
int GameCameraMode();
int GameCameraBorders();
// The sock the camera follows: byte 1 of its sock record (803E0198 = 803E0118 +0x80, filled by 8009AFE0 in mode 1);
// -1 none. Kamino_A / Kamino_E (800CC558, 800C10CC, 800CD8E8) and the music (800CC5D8) test it.
int GameCameraSock();
// The camera record's yaw (803E0118 +0x160, its low half 803E027A: what the player's stick turns by).
std::uint16_t GameCameraYaw();
// 800ACCC8's view planes (each a centre and a unit normal, 6 floats), from the camera's four corner rays
// (+-0.85 x the screen's half size at depth 1, 0.333 before the eye .. 5 after it):
// 0 near (803E82F8), 1 (803E8310) / 2 (803E8328) the two x sides, 3 (803E8340) / 4 (803E8358) the two y sides,
// 5 far (803E8370).
const float* CameraViewPlane(int i);
// 803E8388: the rail camera's forward (mode 6 on level 0x4C: (0, 0, 1) turned about y by sock 0's spline yaw at the
// eye's place); 800A616C turns it to push the players back into view. Zero until mode 6 runs.
const float* CameraRailDir();
// The record aimed from eye at a point as mode 3 does it (pitch, yaw, no roll; the yaw kept for the stick).
// (The --scene viewer's orbit uses it too.)
void GameCameraLookAt(const float eye[3], const float at[3]);
// The record's matrix (8014C20C copies 801B0F08's identity in).
void GameCameraSetMatrix(const float m[4][4]);
// The record's vertical field of view (radians) and near / far planes.
void GameCameraSetLens(float fov, float near_z, float far_z);
// The camera record as 800AD4C4 left it (DAT_8040AF5C).
const NuCamera& GameCamera();
// 80023D5C(cam) -> 8001C20C(cam, 0): the record as the frame's camera (nudlist culling, GX projection and view).
// The projection's far plane is less DAT_80407C5C: 0.1 at start, then the level entry's +0x7C, which 800AD4C4 stores
// at its very start every frame (whatever mode it then runs).
void GameCameraApply(const NuCamera& cam);
// 80023D8C: the frame camera's record (80313268), the one GameCameraApply last set.
const NuCamera& GameCameraApplied();
// 800D8038's end (the 2D pass): DAT_8040AF5C = the camera record's +0x40 matrix (the 0x40 bytes at DAT_8040AFE4 + 0x40,
// DAT_8040AFE4 = 803E0118), set again as the frame's camera (80023D5C), for the display lists flushed after it.
void GameCameraRestoreFrame();
// 803E0158: the game camera record's (803E0118) +0x40 matrix.
void GameCameraRecordMatrix(float m[4][4]);
// 80023E9C(out, p, 1, 0): a point through the frame camera's view x projection (801B1778 = 801B1638 x
// 801B17B8, 8001C20C) and the divide by w (8000C634): x / y in -1..1 at the screen's edges, z = (f + n) / (f - n)
// - 2fn / ((f - n) z) (n / f the planes GameCameraApply set). The camera last applied.
void GameCameraProject(const float p[3], float out[3]);
// The hub's intro (DAT_80409118 / its clock DAT_8040911C): New Game (800B0DB8) sets it; 800AD4C4 then runs camera mode
// 13 along the level's map_cam / map_look splines for 10 s (DAT_804090BC), the pads read nothing (8009ED84) and
// Map_E's 2D callback (800C88E0) shows its text.
bool MapIntroActive();
float MapIntroTime();
void MapIntroStart();

}  // namespace lsw
