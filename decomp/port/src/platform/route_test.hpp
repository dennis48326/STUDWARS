// Port test tooling (not in the original): LSW_ROUTE drives pad 1 through a list of steps, separated by ';':
//   <first read>;  then any of
//   <x>,<z>[,<radius>[,<give-up reads>]]  walk player 1 there (stick from the applied camera; radius 0.3, 900 reads)
//   @<BUTTONS>[:<reads>]                  hold buttons (A, B, X, Y, Z, START, L, R, UP ...; '+' joins) for reads (2)
//   w<reads>                              wait, stick at rest
//   s<x>,<y>:<reads>                      raw stick
//   L<level>                              wait for that level with player 1
// Each step's end is logged ("[route] ..."). LSW_ROUTE_FLIPX mirrors the stick's x.
#pragma once

#include <dolphin/pad.h>

namespace lsw {

bool RouteActive();
void RouteStep(long read, PADStatus& o);

}  // namespace lsw
