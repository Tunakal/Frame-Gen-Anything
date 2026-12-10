# InBetween

Frame generation for old games. It computes the motion between two frames and shows a new frame in between: 60 fps becomes 120.
It only looks at the image, so games need no support for it, and it runs on any GPU vendor.

**Early version.** Tried in one real game so far (Borderlands 2).

## Launcher
`InBetween.exe` lists your Steam, Epic and GOG games, sees which DirectX version they use, and installs or uninstalls with one click.
Any other game: **Add a game**, then pick its .exe.

- It downloads dgVoodoo2 and ReShade from their makers and checks them against a fixed SHA-256.
- It refuses games that look online or have anti-cheat. That check cannot know every game: stay in single player.
- It never overwrites or deletes files of other mods.

After installing, turn off vsync and the frame limit in the game's options.

## How it works
`game -> dgVoodoo2 (old DirectX to D3D11) -> ReShade -> this add-on`

| Game | State |
|---|---|
| DirectX 9, 32-bit | works (Borderlands 2, test program) |
| DirectX 9, 64-bit | works in a test program |
| DirectX 1-8, 32-bit | DirectX 8, 7 and DirectDraw work in test programs |
| DirectX 11, 32- and 64-bit | works in test programs |
| DirectX 10 / 12, Vulkan, OpenGL | not supported |

**Do not use it in games with anti-cheat or in multiplayer: it loads DLLs into the game and can get you banned.**
Frame generation can be 2x, 3x or 4x (one, two or three made frames per real one); choose it in the launcher. Keep base frame rate x multiplier at or below your screen's refresh rate.
Interpolation also adds delay: about 10 ms at 60 fps 2x, about 14 ms at 60 fps 4x, about 18 ms at 30 fps 2x.

## Low latency
With a frame limit, InBetween lets the game start each frame as late as it can and still make its slot, so what you see is fresher (the idea behind NVIDIA Reflex, on any GPU). On by default; off on the game's page in the launcher.

## In the game
A small label at the top right says whether frame generation is on, the multiplier and the frame rate. It shows for a few seconds at start and when you press the on/off key; the launcher can keep it on.

## Keys
F9 and F10 can be changed in the launcher (game page, "Keys in the game"); all of them in `ReShade.ini`, see NOTES.md.

| Key | Does |
|---|---|
| F9 | frame generation on/off |
| F8 | multiplier: 2x, 3x, 4x |
| Home | ReShade's menu; the InBetween tab changes the settings while you play |
| F10 | pacing marker. **Warning: flashes quickly** |
| F7 | save the previous, generated and newest image |
| F11 | record the timing of 600 frames |

## Build
Visual Studio 2022 with C++, the Windows SDK and the .NET SDK. In Git Bash:
```sh
sh build.sh
dotnet build launcher -c Release
```
The launcher is `launcher/bin/Release/net48/InBetween.exe`; the add-ons are inside it. Tests: `sh tests/launcher.sh`.
Details, measurements and open problems: [NOTES.md](NOTES.md)

## Credits
[dgVoodoo2](https://github.com/dege-diosg/dgVoodoo2) by Dege and [ReShade](https://reshade.me) by crosire do the heavy lifting. Neither is
included here; `third_party/reshade` holds only ReShade's add-on headers, under their own license.
