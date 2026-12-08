// A tiny 32-bit D3D9 "game" to test the chain without a real one. Usage: d3d9_test [seconds] [clears per frame] [cpu ms per frame]
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv)
{
	const int seconds = argc > 1 ? atoi(argv[1]) : 20, load = argc > 2 ? atoi(argv[2]) : 0;
	const double cpu_ms = argc > 3 ? atof(argv[3]) : 0; // game logic per frame, spread over the draws
	LARGE_INTEGER fq; QueryPerformanceFrequency(&fq);
	WNDCLASSA wc = {};
	wc.lpfnWndProc = DefWindowProcA, wc.hInstance = GetModuleHandleA(nullptr), wc.lpszClassName = "d3d9_test";
	RegisterClassA(&wc);
	RECT r = { 0, 0, 1280, 720 };
	AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
	HWND w = CreateWindowA("d3d9_test", "d3d9_test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
	IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS pp = {};
	pp.BackBufferWidth = 1280, pp.BackBufferHeight = 720, pp.BackBufferFormat = D3DFMT_X8R8G8B8, pp.BackBufferCount = 1;
	pp.SwapEffect = D3DSWAPEFFECT_DISCARD, pp.hDeviceWindow = w, pp.Windowed = TRUE, pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
	IDirect3DDevice9 *dev = nullptr;
	HRESULT hr = d3d ? d3d->CreateDevice(0, D3DDEVTYPE_HAL, w, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev) : E_FAIL;
	if (FAILED(hr)) { printf("CreateDevice failed 0x%08lx\n", hr); return 1; }
	const ULONGLONG start = GetTickCount64();
	int frames = 0;
	while (GetTickCount64() - start < ULONGLONG(seconds) * 1000)
	{
		for (MSG m; PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageA(&m);
		if (frames == 120 || frames == 240) // resolution change, like a game's options menu
		{
			pp.BackBufferWidth = frames == 120 ? 1024 : 1280, pp.BackBufferHeight = frames == 120 ? 768 : 720;
			hr = dev->Reset(&pp);
			if (FAILED(hr)) { printf("Reset failed 0x%08lx\n", hr); return 3; }
		}
		for (int i = 0; i <= load; ++i) dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(30, 40, 60 + i % 8), 1, 0);
		srand(7); // a mosaic that scrolls 14 px per frame, and a HUD that does not
		for (int i = 0; i < 400; ++i)
		{
			LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
			do QueryPerformanceCounter(&b); while (double(b.QuadPart - a.QuadPart) * 1000 / double(fq.QuadPart) < cpu_ms / 400);
			const LONG px = (rand() % 1280 + frames * 14) % 1380 - 100, py = rand() % 720, pw = 10 + rand() % 60, ph = 10 + rand() % 60;
			const D3DRECT r2 = { px < 0 ? 0 : px, py, px + pw < 1 ? 1 : px + pw, py + ph };
			dev->Clear(1, &r2, D3DCLEAR_TARGET, D3DCOLOR_XRGB(rand() % 256, rand() % 256, rand() % 256), 1, 0);
		}
		for (int i = 0; i < 12; ++i)
		{
			const D3DRECT hud = { 40 + i * 16, 650, 48 + i * 16, 650 + 6 + (i * 5) % 20 };
			dev->Clear(1, &hud, D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 255, 255), 1, 0);
		}
		hr = dev->Present(nullptr, nullptr, nullptr, nullptr);
		if (FAILED(hr)) { printf("Present failed 0x%08lx\n", hr); return 2; }
		++frames;
	}
	printf("%d frames, %.1f fps\n", frames, frames / double(seconds));
	dev->Release(), d3d->Release();
	return 0;
}
