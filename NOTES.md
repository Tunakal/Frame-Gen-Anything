# InBetween: notes (project folder dx9-framegen)

Frame generation for old games. 32-bit, any GPU vendor, image only (no game data needed).
`game (D3D9) -> dgVoodoo -> D3D11 -> ReShade (dxgi.dll) -> dx9fg.addon32`

State on 2026-12-08: works in Borderlands 2 (first real game). Borderlands 2 (Epic), installed in
`D:\Borderlands2\Binaries\Win32`: D3D9.dll, dgVoodoo.conf, dxgi.dll, dx9fg.addon32, ReShade.ini and the folder dx9fg. Delete these to undo.
That D3D9.dll is our src/d3d9_switch.cpp; dgVoodoo's own is in dx9fg. Reason: the WPF launcher stayed invisible under dgVoodoo, so it gets Windows' d3d9.
dgVoodoo 2.87.6 (official GitHub release, SHA-256 checked) is in `run/dgvoodoo`.

## Build and test
- `sh build.sh` (Git Bash) -> `build/Release/dx9fg.addon32` and the tests
- `build/Release/quality.exe 1920 1200 run/q`: our middle frame vs. the true one (PSNR) and GPU time. Run it after every shader change.
- `py -3 tests/view.py run/q 4 out.png`: ours | truth | error for scene 4
- `run/`: local sandbox with dgVoodoo + ReShade (git-ignored, do not publish). Copy the new add-on in, start `d3d9_test.exe`.
- In `dgVoodoo.conf`: `PresentationModel = flip_discard`

## Settings: ReShade.ini, [DX9FG]
`Enabled`, `Interpolate` (0 = only repeat frames), `BaseFps` (60; 0 = no cap), `Multiplier` (2, 3 or 4), `LowLatency` (1 default: wait before the frame instead of after it), `Overlay` (label in the game: 0 never, 1 a few seconds at start and after the on/off key, 2 always), `Marker`, `Buffers` (3), `FrameLatency` (0 = leave), `AutoRecord` (tests)
Keys, as Windows virtual-key codes (decimal): `KeyToggle` (F9 = 120, on/off), `KeyMarker` (F10 = 121, pacing marker, flashes), `KeyParts` (F8 = 119, multiplier 2x/3x/4x), `KeyWorker` (no key unless set), `KeyRecord` (F11, record CSV), `KeyImages` (F7, save previous/generated/newest image). A test key equal to KeyToggle or KeyMarker is switched off. The launcher sets Multiplier, BaseFps, KeyToggle and KeyMarker.

## 3x and 4x (2026-12-09)
- The motion is found once per real frame; only SPLAT and INTERP run again for every in-between moment (`phase` in the constants). 2x gives the same picture as before, bit for bit in the quality test.
- `FG_PARTS=3 build/Release/quality.exe`: every made frame against the truth at its own moment. Per frame about as good as 2x (slow pan 50.2 / 49.4 dB at 3x / 4x, very fast pan 31.2 / 31.4). GPU: +0.6 ms per extra frame on the RTX 5070 Ti at 1920x1200.
- Job holds up to three images with their times; `next` says which is next, worker and game take them one by one.
- If the game wants its back buffer early, waiting for every image would cut the base fps (4x at 40 fps with 20 ms of CPU work fell to 23 fps). The game side now learns how long the game still works after it gets the buffer back (`g_work`) and must be done by `first + 1/BaseFps - g_work`: later in-between frames are skipped and the real frame may come earlier. Same case now 36.6 fps (2x: 39.9, frame gen off: 39.2). Light loads: 3x and 4x hold the base fps exactly, real frame at (N-1)/N of the period.
- Output above the screen refresh rate (165 Hz here) in a window makes Present wait: keep base x multiplier at or below it. The launcher warns.

## How the image is made (src/fg.hlsl)
1. Pyramid of luma + (red - blue). Luma alone misses things as bright as their background.
2. Block flow twice, anchored at the newest and at the previous frame. Coarse to fine, 8 px cells.
3. Splat both onto the middle frame; each pixel picks the candidate whose two ends match best.
4. Scene cut: if the two flows disagree in over 15% of blocks, show the newest frame.
5. HUD: detail that stays in place while the scene moves is kept, and never used as a source for the scene.

## Measured (RTX 5070 Ti Laptop, 1920x1200, synthetic scenes; dB, higher is better)
| Scene | Ours | 50/50 blend | Repeat |
|---|---|---|---|
| slow pan | 49.9 | 31.8 | 28.7 |
| fast pan | 38.4 | 24.8 | 23.1 |
| very fast pan | 30.8 | 25.1 | 22.4 |
| forward | 47.9 | 31.6 | 28.6 |
| strafe | 47.2 | 29.3 | 27.1 |
| mix + objects + HUD | 37.1 | 26.4 | 24.7 |
| moving objects | 40.4 | 36.0 | 33.2 |
| pan + HUD | 44.7 | 25.3 | 23.7 |

GPU cost 1.5 to 1.9 ms. The AMD 610M needs about 40 ms: the game must run on the NVIDIA GPU.
These scenes were also used for tuning, so expect less in real games.

## Tried, and what came of it
- Flow anchored at the middle frame: thin objects vanish. Replaced by two-way flow.
- "Object in front" score bonus: no effect. Removed.
- Ignoring off-screen samples: very fast pan +2.5 dB, fast pan -1.7 dB, slower. Not used.
- Colour-weighted blocks: mixed. Not used. Penalising all candidates equally: fast pan +1.2 dB. Used.

## Open problems
- **Pacing hitch:** in some runs the second Present blocks 1 to 5 ms, about every 6 frames. Buffers 2/3/4 and frame latency 1/8 do not
  explain it; it comes and goes between identical runs. Check in game with PresentMon, with browser and video closed.
- Present call times are measured, not display times.
- Translucent HUD over a moving scene still shows small errors. So do screen borders in very fast pans.

## Older APIs
| Game API | Route | State |
|---|---|---|
| D3D9 | dgVoodoo D3D9.dll | tested with a test program |
| D3D11, 32-bit | ReShade only | tested with a test program |
| D3D8, D3D7, DirectDraw 1 | dgVoodoo D3D8.dll / DDraw.dll + D3DImm.dll | tested with `old_test.exe`, no code change needed |
| D3D1-6 (3D), Glide | same DLLs / Glide*.dll | not tested |
| D3D10, OpenGL, D3D12, Vulkan | ReShade supports them, our add-on accepts only D3D11 | needs work |
| 64-bit D3D9 and D3D11 | `.addon64` + 64-bit ReShade (and dgVoodoo) | tested with test programs |

Exclusive fullscreen (DirectDraw 640x480x16): base drops to 33 fps with FG on. Borderless fixes it (59 fps). In dgVoodoo.conf:
`FullScreenMode = false`, `AppControlledScreenMode = false`, `WindowedAttributes = borderless, fullscreensize`.
`old_test` ends with 0x887601c2 (surface lost) when its window loses focus: the test does not restore surfaces.

DirectDraw 2D games are often 8-bit or fixed at 30 fps or lower, with sprites jumping: expect worse quality.
Publishing: check dgVoodoo's redistribution terms first; safest is that users download dgVoodoo and ReShade themselves.

## Borderlands 2, first session (2026-12-08)
Windowed, back buffer 1024x768, shown at 1280x960 (Windows 125% scaling, so blurry and composited). 120 fps NVIDIA recording, read with
`tests/video.py` and `tests/marker.py` (F10 marker tells generated and real frames apart):
- FG off: about 60 distinct frames/s. FG on: 100 to 110, best second 120 of 120 in perfect alternation.
- Some frames stay 3+ capture frames. Base was 56 to 57 fps while recording. 59.8 in other stretches.
- Generated frames hold up even at about 180 px per real frame. Seen: smeared translucent health bar, doubled "N" on the minimap.
- From 20:42 to 20:47 base was exactly 30.0, probably the intro video.
Next: borderless at native resolution, then compare the hitches.

## Worker thread for the second image (2026-12-08, evening)
Second session, 1920x1080: calm scenes 0 of 600 late, heavier ones 81 of 600, base 55 to 57. Cause: the game was held for half of every period.
Now a worker presents the second image (`Async=1`, F8 toggles; rules at `struct Job` in main.cpp). Test program, base fps by CPU work per frame:

| CPU ms | Old | New |
|---|---|---|
| 7 | 43.9 | 59.8 |
| 10 | 38.6 | 59.8 |
| 13 | 30.5 | 58.1 |

dgVoodoo D3D9 touches the swap chain's back buffer only near Present, so the worker gets its turn. A program that draws straight into it
(plain D3D11) falls back to the old way. Passed: 15 restarts, 200 s soak, resolution changes, D3D8/D3D7/DirectDraw/D3D11. Real game: not yet.

## Launcher (launcher/, C# WPF, .NET Framework 4.8)
Installed files are listed with hashes in `inbetween.txt` in the game's folder; that list is the only thing uninstall trusts.
Installs made before the rename have `frame-gen-anything.txt`: still read, replaced on reinstall, deleted on uninstall.
The project was called Frame Gen Anything until 0.2.0.5. The launcher's own folder moves from %LOCALAPPDATA%\FrameGenAnything
to %LOCALAPPDATA%\InBetween on its first start.
`--scan out.txt`, `--install game.exe Api out.txt`, `--uninstall game.exe out.txt` exist for tests.
Guessing the API: imports of the program, else of DLLs beside it, else names in the file. Only the first is reliable for 64-bit DirectX 9.

## Launcher window (redesign)

- Style.xaml = look of the controls; Look.cs = colours, launcher settings, history, covers; texts reach the XAML as `{DynamicResource t.key}`, colours by name, so theme and language change live. A style and a colour must not share a key: the window then crashes at start.
- Covers: Steam's are on the disk (appcache/librarycache, two layouts); Epic's addresses are in catcache.bin (base64 JSON), downloaded once to %LOCALAPPDATA%\InBetween\covers.
- A 64-bit program that imports only d3d9 but mentions d3d12 or vulkan-1 is not DirectX 9 (RDR2).

## Label, suggestion, updates (2026-12-10)
- src/label.h: a 5x7 pixel font drawn on the CPU into a small texture in the back buffer's format, copied into every image after it was made (top right), so it never enters the interpolation. New texture only when the text changes, at most twice a second.
- The launcher suggests multiplier and base fps from the main screen's refresh rate: parts = clamp(Hz / 55, 2, 4), base = floor(Hz / parts). A first install gets it on its own.
- Updates: GitHub API releases/latest; the .exe asset is checked against the release's sha256 digest, then the running exe is renamed to .old, the new one copied in and started. The .old goes at the next start (retried for 10 s while the old one closes).

## Low latency (2026-12-10)
- With a frame limit the game used to finish its frame early and then wait for its slot before Present, so the picture was old when shown. Now the wait is after Present (finish_present): the game starts as late as it can and still makes its slot. Same idea as NVIDIA Reflex (documented by NVIDIA; not taken from their code), works on any GPU.
- Start time = slot - busy - 2 x variation - 1 ms - back_off. busy = from the game going on to our reshade_present, minus the time it waited in settle for our images. back_off grows by 1 ms after every frame that missed its slot and shrinks by 0.05 ms per frame on time; without it 3x lost 5 fps when the game touches its back buffer early.
- Measured with tests/d3d9_test (frame age = game starts the frame -> its first image; base fps unchanged in all cases): frame gen off 60 fps 16.9 -> 4.5 ms; 2x 60 fps (10 ms CPU) 16.7 -> 13.1; 3x 50 fps 20.0 -> 14.6; 4x 40 fps 25.0 -> 20.5. The test program touches its back buffer at once, which limits 3x/4x; a game that does so near Present (dgVoodoo D3D9) gains more. Not yet measured in a real game.

## Menu in the game (2026-12-10)
- The InBetween tab in ReShade's menu (Home): on/off, multiplier, base fps, set for the screen, low latency, label, and the measured base fps and frame age. Changes act at once and are saved with reshade::set_config_value (ReShade writes ReShade.ini).
- ImGui comes from ReShade: third_party/imgui/imgui.h is Dear ImGui 1.92.5, docking branch (IMGUI_VERSION_NUM 19250, what ReShade 6.8.0 wants), MIT. Our own register_addon asks ReShade for the ImGui table separately, so with another ReShade version the add-on still loads, only without the tab.
- Synthetic mouse clicks did not reach ReShade's menu, so the tab was checked by drawing it in a window for one test build; the clicks themselves are untested.
