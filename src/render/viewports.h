#pragma once

// The area of the back buffer the game draws its 3D picture into, as seen in
// the last frame: the most-set viewport that spans the full width but not the
// full height (the game letterboxes: 3840x1620 at y=270 on 3840x2160), else
// the whole back buffer. False before the first frame.
namespace lhobvr::viewports {

bool Picture(unsigned& x, unsigned& y, unsigned& w, unsigned& h);
// The back buffer size seen at the last frame. False before the first frame.
bool BackBuffer(unsigned& w, unsigned& h);

}  // namespace lhobvr::viewports
