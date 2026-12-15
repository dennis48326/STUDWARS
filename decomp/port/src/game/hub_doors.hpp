// lego: the hub's doors and their signs (part of Map_E's update 800C8014 and its 2D callback 800C88E0).
//
// Map_E's start (800C7DB4) finds, by name (80108E6C), each area's two door obstacles (area record +0x20 / +0x24 ->
// +0x44 / +0x48: "e1_01" the chapter door, "control_e1_01" the control-room door) and the three episode doors
// "ep1" / "ep2" / "ep3" (803EAE44..4C). Every frame (800C8014):
// - a door opening (+0x18 bit 0x80: a player at it) closes (80106CD8) and locks (bit 8) the others of its group;
//   with none opening, the group's doors that may open are unlocked: an episode door when one of its areas is open
//   (800CC6FC), a chapter door when its area is open (803E03A8 + area x 8), a control-room door when the area has
//   minikits (803E03AC; area 0x14 the gold bricks 803E029A);
// - an episode door's sign (DAT_8040A6B0, fade DAT_8040A6B4) or a chapter door's (DAT_8040B170 / 8040B174, fade
//   DAT_8040A6B8; an episode sign or door also locks the chapter doors) fades in at 2 / s while a player is at it;
// - standing at a control-room door 2 s (DAT_80409374, DAT_8040B178) opens menu 0x17; its sign fades with
//   DAT_8040B17C.
#pragma once

namespace lsw {

struct LevelWorld;
struct NuSpline;

void HubDoorsStart(const LevelWorld& w);  // 800C7DB4's door part, 800CC6C4
void HubLocksStart(const LevelWorld& w);  // 800E1F88: doors held locked / unlocked, the lock specials shown
void HubDoorsUpdate(float dt);            // 800C8014's door / sign part
void HubDoorsDraw(const LevelWorld& w, int phase);  // 800C88E0's sign part (phase 0 specials, 1 text)
void HubSignsReset();                     // 800CC6C4
int HubSignArea();                        // DAT_8040B174 (800E2398's area; -1 none)
void HubSetSignArea(int area);            // (test hooks only)
// Area record +0x64 (801DC0D8 + area x 0x68): the minikit camera spline 800C7DB4 found by the record's +0x28 name
// (null without one).
const NuSpline* HubKitCamSpline(int area);
int HubControlArea();                     // DAT_8040B0A8: the control-room door's area (-1 none)
void HubSetControlArea(int area);         // (test hooks only)
// 800E2894's end: DAT_8040B0A8 = -1, DAT_8040B178 = DAT_8040B17C = 0 (DAT_801A5A28): the control room left.
void HubControlLeave();

}  // namespace lsw
