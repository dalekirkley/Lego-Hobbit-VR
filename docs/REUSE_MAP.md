# Reuse map: Harry Potter VR 0.9.0 to The Hobbit

Both games are 32-bit Direct3D 9 and from the same studio's engine family, so the structure carries over. Every Harry Potter address, camera count, shader number and texture fingerprint belongs to that build and must be found again.

**As is** = copy, rename, rebuild. **New hook points** = the code's idea stays, the places it attaches to must be found. **Rebuild** = new design likely.

| Part | Verdict | Why |
|---|---|---|
| Graphics proxy (our `d3d9.dll`, which the game loads and which passes calls on to Windows) | **As is** | The Hobbit also imports `Direct3DCreate9` from `d3d9.dll` by name |
| Version check, safe mode, log, crash log, config and live reload | **As is** | Independent of the game, apart from the new exe fingerprint. Addresses become "base + offset", because this game can load at a different place each time |
| Shared-memory bridge (how the 32-bit game hands pictures to the 64-bit program) | **As is**, one check | Depends on D3D9 and our own protocol. Check: the game may draw on a separate thread |
| 64-bit OpenXR host (the program that talks to the headset) and its 12 patches | **As is** | It never touches the game. App name and icon change |
| GPU-only picture sharing (D3D9Ex and the texture pools) | **As is**, test early | Same technique, but a newer and bigger game may create textures in ways Harry Potter did not, and memory is tighter |
| Stereo pairs (left and right eye on alternate game frames) | **New hook points** | The method stays. The game must reach 144 pictures a second for 72 Hz; The Hobbit is heavier, so this is measured in Stage 0 |
| Camera hook | **New hook points** | Find this build's "camera to view" function again. Easier: the program is readable and has class names |
| Table-top view | **New hook points** | The maths is ours. The character's position must be found |
| Motion blur, depth of field, vsync off | **As is**, test | `pcconfig.txt` has the same switches. New ones to judge: speed blur, lens filter, ring effect, ambient occlusion |
| HUD panel | **New hook points** | The panel is ours. Which draws are HUD must be learned again |
| Cutscene screen, 3D movie, fast-forward | **New hook points** | The screen and 3D maths are ours. Harry Potter recognised cutscenes by counting cameras; here the cutscene player has a name, so we can try asking the game directly. Video cutscenes cannot be 3D |
| VR Options in the pause menu | **New hook points, may be a rebuild** | Rows and settings are ours. The menu code looks class-based, so the way of adding an entry may differ |
| Virtual gamepad, hand swap, rumble | **As is** | Same XInput 1.3 functions. The button map needs a look: this game has an inventory wheel and instruction building (assumed) |
| Even game clock | **New hook points** | Same idea, but the game's timing must be checked with the render thread on |
| Shader pre-compile | **As is**, test | Also compiles at run time with `D3DCompile` |
| Target-ring depth, portraits, collision guard, loading cap | **Do not copy** | Fixes for Harry Potter's own quirks. Look for equivalents only if a test shows the problem |
| Two-player split screen | **Rebuild, later** | Harry Potter's mod never handled it. Solo first; co-op on the flat screen until designed |
| Test tools (fake headset, button scripts, frame grabs, dev run, save backup) | **As is**, new paths | Window title, folder and menu route change |
| Installer and uninstaller | **As is**, new names | New app number, exe fingerprint and settings folder. Keep "no answer means no" and restoring the player's settings |

## If it had been D3D11 or 64-bit
The second program is both. Using it would have meant rewriting the proxy, bridge, stereo, HUD capture and tests for D3D11, in exchange for running OpenXR inside the game without the helper program. It crashes here and its level data is not shipped, so that choice is closed (D-001).

## Biggest risks, in test order
1. **Speed:** can the D3D9 game draw 144 pictures a second at headset size? (Stage 0)
2. **Render thread:** camera and drawing may happen at different times, which would mix up the eyes. First answer: `AllowRenderThread 0`. (Stages 0-1)
3. **Memory:** 32-bit limit with headset-size pictures. (Stage 2)
4. **Cutscenes and camera take-overs:** more types than Harry Potter. (Stages 4 and 8)
