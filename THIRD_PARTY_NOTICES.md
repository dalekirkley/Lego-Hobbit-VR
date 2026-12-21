# Third-party notices

Since Stage 0 this repository contains code from the Harry Potter mod, two parts of it adapted from F.E.A.R. VR (`src/core/exports.cpp`, `src/core/system_d3d9.cpp`). Since Stage 2 the 64-bit headset program (`lhobvr-host.exe`) is built from fear-vr's host at the pinned commit with the patches in `host/patches/` (Harry Potter's, renamed for The Hobbit; same MIT licence), against the OpenXR SDK; the mod uses fear-vr's shared-memory protocol header, and its bridge (`src/vr/xr_bridge.cpp`) is Harry Potter's, written against that protocol. MinHook, fear-vr and the OpenXR SDK are fetched into `third_party/` at the pinned versions and are not stored here. No game files are included or redistributed.

| Project | Licence | Use | Pinned version |
|---|---|---|---|
| F.E.A.R. VR (DR-89/fear-vr), Copyright (c) 2026 F.E.A.R. VR contributors | MIT | 64-bit OpenXR host and shared-memory protocol, with patches | commit `85b3af16` |
| LEGO Harry Potter: Years 1-4 VR (same author as this mod) | MIT | Graphics proxy, bridge, host patches, menus, tools, installer | 0.9.0 |
| MinHook, Copyright (C) 2009-2017 Tsuda Kageyu | BSD 2-Clause | Function hooks inside the game | v1.3.4 |
| OpenXR SDK (Khronos Group) | Apache 2.0 | OpenXR loader and headers for the host | release-1.1.65 |

When code is added, the full licence texts go with it, and the download must contain them.
