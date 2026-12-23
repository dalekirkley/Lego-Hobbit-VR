// A per-frame count that only counts once it has held for `need` frames.
// camera.settle_cameras_alone (BUG-023): the camera count settles by itself. It
// used to wait for the draw and object counts too, and in Bilbo's hall those
// change nearly every frame, so the count stayed at the loading screen's 17.
#pragma once

namespace lhobvr {

struct Settle {
    unsigned candidate = ~0u, frames = 0;
    // True once v has been the same for `need` frames (and on every one after).
    bool Frame(unsigned v, unsigned need) {
        if (v != candidate) {
            candidate = v;
            frames = 0;
            return false;
        }
        if (frames < need) ++frames;
        return frames >= need;
    }
};

}  // namespace lhobvr
