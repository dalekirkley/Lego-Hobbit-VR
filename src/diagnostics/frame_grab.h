#pragma once
// Developer screenshot without screen access: drop the trigger file
// `lhobvr_shot` in the game folder and the next presented frame's back buffer
// is written to `lhobvr_shot.bmp` (32-bit BMP). Used for no-headset checks of
// what each eye was drawn with. Read-only for the game: one GPU->CPU copy.
struct IDirect3DDevice9;

namespace lhobvr::frame_grab {

// Call before the real Present, once before the mod draws its marker and once
// after (trigger file `lhobvr_shot_marked`: the picture as the player sees it).
void OnPresent(IDirect3DDevice9* device, bool marked = false);

// Snapshot button (left grip + left stick click, input.snapshot_button; from
// Harry Potter): the next two pictures (one of each eye) go to
// lhobvr-logs\\snap-HHMMSS-NN-eye1/2.bmp. Returns the snapshot's number. Any thread.
int Snapshot();

// dev.burst_capture: trigger file `lhobvr_burst` records the next 240 presented
// pictures (small, grey) with the clock and camera of each to `lhobvr_burst.raw`,
// to measure whether the picture itself moves evenly (BUG-015). Call every Present.
void Burst(IDirect3DDevice9* device);

// Writes a BGRA/BGRX surface (rows `pitch` bytes apart) as a top-down BMP.
bool WriteBmp(const wchar_t* path, const void* pixels, int width, int height, int pitch);

}  // namespace lhobvr::frame_grab
