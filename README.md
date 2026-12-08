# Frame Gen Anything

Frame generation for old games. It computes the motion between two frames and shows a new frame in between: 60 fps becomes 120.
It only looks at the image, so games need no support for it, and it runs on any GPU vendor.

**Early version.** Tried in one real game so far (Borderlands 2).

## How it works
`game -> dgVoodoo2 (old DirectX to D3D11) -> ReShade -> this add-on`

| Game | State |
|---|---|
| 32-bit DirectX 9 | works (Borderlands 2, test program) |
| 32-bit DirectX 8, 7, DirectDraw | works in test programs |
| 32-bit DirectX 11 | works in a test program |
| DirectX 10 / 12, Vulkan, OpenGL | not supported |

**Do not use it in games with anti-cheat or in multiplayer: it loads DLLs into the game and can get you banned.**
Interpolation also adds delay: about 10 ms at 60 fps, about 18 ms at 30 fps.

## Keys
| Key | Does |
|---|---|
| F9 | frame generation on/off |
| F8 | second image from a worker thread on/off |
| F10 | pacing marker. **Warning: flashes quickly** |
| F7 | save the previous, generated and newest image |
| F11 | record the timing of 600 frames |

## Build
Visual Studio 2022 with C++ and the Windows SDK, then `sh build.sh` in Git Bash. The add-on is `build/Release/dx9fg.addon32`.
Details, measurements and open problems: [NOTES.md](NOTES.md)

## Credits
[dgVoodoo2](https://github.com/dege-diosg/dgVoodoo2) by Dege and [ReShade](https://reshade.me) by crosire do the heavy lifting. Neither is
included here; `third_party/reshade` holds only ReShade's add-on headers, under their own license.
