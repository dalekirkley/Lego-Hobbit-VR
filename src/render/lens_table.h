#pragma once
// The lens the game gave each of its camera records and the one we put in, so the
// game's own comes back. Every area brings new records and the old ones are never
// taken away: with 32 places and no reuse, the table was full after three or four
// areas, and from then on the scene's camera had no headset lens and the wheel's
// camera kept the wrong one (BUG-036).
namespace lhobvr::lens_table {

struct Slot {
    const float* rec;
    float gameFov, gameHw, ourFov, ourHw;
    unsigned used;  // the picture it was last asked for in
};

struct Table {
    static constexpr unsigned kSize = 64, kOld = 32;
    Slot slots[kSize] = {};
    unsigned count = 0;

    // reuse: the place asked for longest ago is given away once the table is full
    // (never one of this picture's or the one before). Off = as before BUG-036.
    Slot* Find(const float* rec, unsigned now, bool reuse) {
        for (unsigned i = 0; i < count; ++i)
            if (slots[i].rec == rec) return slots[i].used = now, &slots[i];
        const unsigned size = reuse ? kSize : kOld;
        unsigned at = count;
        if (count >= size) {
            if (!reuse) return nullptr;
            at = 0;
            for (unsigned i = 1; i < count; ++i)
                if (now - slots[i].used > now - slots[at].used) at = i;
            if (now - slots[at].used < 2) return nullptr;
        } else {
            ++count;
        }
        slots[at] = {rec, 0, 0, 0, 0, now};
        return &slots[at];
    }
};

// One value of a lens (field of view, or height/width) as found in a record that
// was copied from the scene's: the headset's value goes back to the game's.
inline float GameValue(float found, float headset, float game) {
    return headset > 0.0f && game > 0.0f && found == headset ? game : found;
}

}  // namespace lhobvr::lens_table
