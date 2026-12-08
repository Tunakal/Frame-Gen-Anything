#!/bin/sh
# Installs into fake games with the launcher, plays them, uninstalls. Run from Git Bash after build.sh and dotnet build.
cd "$(dirname "$0")/.." || exit 1
L="$PWD/launcher/bin/Release/net48/FrameGenAnything.exe"; W="$(pwd -W)/run/lt"; rm -rf run/lt; mkdir -p run/lt
i() { "$L" --install "$W/$1" $2 run/o.txt; echo "  install rc=$? $(cat run/o.txt)"; }
u() { "$L" --uninstall "$W/$1" run/o.txt; echo "  uninstall rc=$? $(cat run/o.txt)"; }
game() { # folder program arguments api
  mkdir -p run/lt/$1; cp $2 run/lt/$1/g.exe; echo "== $1 ($4)"; i $1/g.exe $4
  (cd run/lt/$1; echo "  files: $(find . -type f | tr '\n' ' ')"; echo "  $(timeout 40 ./g.exe $3) exit $?"; grep -hE "ERROR|base " ReShade.log | tail -1 | cut -c43-170)
  u $1/g.exe; echo "  left: $(find run/lt/$1 -type f | tr '\n' ' ')"
}
game d9_32 build/Release/d3d9_test.exe "11 0 8" D3D9
game d9_64 build64/Release/d3d9_test.exe "11 0 8" D3D9
game d11_32 build/Release/d3d11_test.exe 8 D3D11
game d11_64 build64/Release/d3d11_test.exe 8 D3D11
game d8 build/Release/old_test.exe "d3d8 9" D3D8
game d7 build/Release/old_test.exe "d3d7 9" DirectDraw
echo "== must refuse: other mod, anti-cheat, 64-bit DX8"
mkdir -p run/lt/mod run/lt/eac/EasyAntiCheat run/lt/up; cp build/Release/d3d9_test.exe run/lt/mod/g.exe; echo other >run/lt/mod/dxgi.dll; i mod/g.exe D3D9; echo "  left: $(ls run/lt/mod | tr '\n' ' ')"
cp build/Release/d3d9_test.exe run/lt/eac/g.exe; touch run/lt/eac/EasyAntiCheat/x.txt; i eac/g.exe D3D9
cp build64/Release/d3d9_test.exe run/lt/up/g.exe; i up/g.exe D3D8
echo "== change API twice"; cp build/Release/d3d9_test.exe run/lt/up/g.exe; i up/g.exe D3D9; i up/g.exe D3D11; echo "  files: $(ls run/lt/up | tr '\n' ' ')"; i up/g.exe D3D9
echo "== must refuse: running"; (cd run/lt/up; exec ./g.exe 6 >/dev/null) & sleep 3; u up/g.exe; wait
echo "== must keep a file someone changed"; echo x >>run/lt/up/D3D9.dll; i up/g.exe D3D9; u up/g.exe; echo "  left: $(ls run/lt/up | tr '\n' ' ')"
