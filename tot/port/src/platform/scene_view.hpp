// A level scene viewer (PC aid, not in the original): until the game's camera and mode loop are ported, the
// level's scene is drawn through the display-list manager from an orbit camera over its item bounds.
#pragma once

namespace tot {

struct NuGScn;

// One frame of the orbit view (frame = the frame count; the camera turns slowly). Prints the display-list
// statistics on the first frames.
void SceneViewFrame(NuGScn& s, long frame);

}  // namespace tot
