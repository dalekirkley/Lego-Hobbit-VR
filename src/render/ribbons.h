// render.chain_follows_eye (BUG-035): the chain of a character who hangs from a
// gold hook is a ribbon the game builds on the processor. It takes the points into
// the camera with the camera's view, widens them there, and brings them back with
// the camera's own place. In the headset the view is the eye's, so the way back has
// to be the eye's as well: otherwise the chain hangs beside the hand that holds it,
// and somewhere else for each eye.
#pragma once

namespace lhobvr::ribbons {

bool Install();  // after camera_hook::Install

}  // namespace lhobvr::ribbons
