// The PC's frame boundary: where the original swaps buffers / waits for the retrace (80025A70),
// the frame goes to aurora and the window's events are read.
#pragma once

namespace lsw {

// Ends the current aurora frame, reads events, begins the next one. False when the game should stop
// (window closed). Headless: counts frames only.
bool PcFrameBoundary();
// (Port.) Frames ended so far (the --frames count; traces and captures).
long PcFrameCount();
// --headless: no window, no aurora (GX and PAD are not initialised).
bool PcHeadless();

}  // namespace lsw
