// Pre-D3D9 test programs. Usage: old_test d3d8|d3d7|ddraw|ddraw16 [seconds]
// ddraw: DirectDraw 1 windowed blits. ddraw16: DirectDraw 1 fullscreen 640x480, 16 bit, page flipping, like a mid-90s game.
#define INITGUID
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static HWND w;
static int frames;
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { printf("%s failed 0x%08lx after %d frames\n", what, hr, frames); fflush(stdout); ExitProcess(2); } }
static ULONGLONG end_time;
static bool running() { for (MSG m; PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageA(&m); ++frames; return GetTickCount64() < end_time; }
struct Box { LONG x, y, r, b; DWORD color; };
// The same scrolling mosaic and fixed HUD for every API.
template <class F> static void picture(LONG W, LONG H, F draw)
{
	draw(Box{ 0, 0, W, H, 0x1E283C });
	srand(7);
	for (int i = 0; i < 200; ++i)
	{
		const LONG x = (rand() % W + frames * 8) % (W + 100) - 100, y = rand() % (H - 60), bw = 10 + rand() % 60, bh = 10 + rand() % 50;
		const DWORD c = (rand() & 255) << 16 | (rand() & 255) << 8 | (rand() & 255);
		if (x + bw > 0 && x < W) draw(Box{ max(x, 0L), y, min(x + bw, W), y + bh, c });
	}
	for (int i = 0; i < 8; ++i) draw(Box{ 40 + i * 16, H - 60, 48 + i * 16, H - 50 + i % 4 * 5, 0xFFFFFF });
}

// No d3d8.h in the Windows SDK, so call the few methods we need by vtable index.
template <class... A> static HRESULT call(void *obj, int index, A... args) { return (*reinterpret_cast<HRESULT(__stdcall ***)(void *, A...)>(obj))[index](obj, args...); }
static void d3d8()
{
	const auto create = reinterpret_cast<void *(__stdcall *)(UINT)>(GetProcAddress(LoadLibraryA("d3d8.dll"), "Direct3DCreate8"));
	void *d3d = create ? create(220) : nullptr, *dev = nullptr;
	check(d3d ? S_OK : E_FAIL, "Direct3DCreate8");
	struct { UINT w, h, format, count, msaa, swap; HWND wnd; BOOL windowed, depth; UINT depth_format; DWORD flags; UINT hz, interval; } pp = { 1280, 720, 22, 1, 0, 1, w, TRUE, FALSE, 0, 0, 0, 0 };
	check(call(d3d, 15, 0u, 1u, w, 0x20ul, static_cast<void *>(&pp), &dev), "CreateDevice"); // software vertex processing
	while (running())
	{
		picture(1280, 720, [&](Box b) { LONG r[4] = { b.x, b.y, b.r, b.b }; check(call(dev, 36, 1ul, static_cast<void *>(r), 1ul, b.color | 0xFF000000, 1.0f, 0ul), "Clear"); });
		check(call(dev, 15, (void *)0, (void *)0, (void *)0, (void *)0), "Present");
	}
}

static void d3d7()
{
	IDirectDraw7 *dd; IDirect3D7 *d3d; IDirect3DDevice7 *dev; IDirectDrawSurface7 *prim, *back; IDirectDrawClipper *clip;
	check(DirectDrawCreateEx(nullptr, reinterpret_cast<void **>(&dd), IID_IDirectDraw7, nullptr), "DirectDrawCreateEx");
	check(dd->SetCooperativeLevel(w, DDSCL_NORMAL), "SetCooperativeLevel");
	DDSURFACEDESC2 d = { sizeof(d) }; d.dwFlags = DDSD_CAPS, d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
	check(dd->CreateSurface(&d, &prim, nullptr), "primary");
	check(dd->CreateClipper(0, &clip, nullptr), "clipper"); clip->SetHWnd(0, w); prim->SetClipper(clip);
	d = { sizeof(d) }; d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT, d.dwWidth = 1280, d.dwHeight = 720, d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE;
	check(dd->CreateSurface(&d, &back, nullptr), "back buffer");
	check(dd->QueryInterface(IID_IDirect3D7, reinterpret_cast<void **>(&d3d)), "IDirect3D7");
	check(d3d->CreateDevice(IID_IDirect3DHALDevice, back, &dev), "CreateDevice");
	D3DVIEWPORT7 vp = { 0, 0, 1280, 720, 0, 1 }; check(dev->SetViewport(&vp), "SetViewport");
	while (running())
	{
		struct V { float x, y, z, rhw; DWORD c; };
		check(dev->BeginScene(), "BeginScene");
		dev->SetRenderState(D3DRENDERSTATE_ZENABLE, FALSE); dev->SetRenderState(D3DRENDERSTATE_CULLMODE, D3DCULL_NONE); dev->SetRenderState(D3DRENDERSTATE_LIGHTING, FALSE);
		picture(1280, 720, [&](Box b) {
			const float x = float(b.x), y = float(b.y), r = float(b.r), t = float(b.b); const DWORD c = b.color | 0xFF000000;
			V v[4] = { { x, y, 0, 1, c }, { r, y, 0, 1, c }, { x, t, 0, 1, c }, { r, t, 0, 1, c } };
			check(dev->DrawPrimitive(D3DPT_TRIANGLESTRIP, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, v, 4, 0), "DrawPrimitive");
		});
		check(dev->EndScene(), "EndScene");
		RECT rc; GetClientRect(w, &rc); MapWindowPoints(w, nullptr, reinterpret_cast<POINT *>(&rc), 2);
		check(prim->Blt(&rc, back, nullptr, DDBLT_WAIT, nullptr), "Blt");
	}
}

static DWORD to565(DWORD c) { return (c >> 8 & 0xF800) | (c >> 5 & 0x7E0) | (c >> 3 & 0x1F); }
static void ddraw(bool full)
{
	IDirectDraw *dd; IDirectDrawSurface *prim, *back; IDirectDrawClipper *clip;
	const LONG W = full ? 640 : 1280, H = full ? 480 : 720;
	check(DirectDrawCreate(nullptr, &dd, nullptr), "DirectDrawCreate");
	check(dd->SetCooperativeLevel(w, full ? DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN : DDSCL_NORMAL), "SetCooperativeLevel");
	if (full) check(dd->SetDisplayMode(W, H, 16), "SetDisplayMode");
	DDSURFACEDESC d = { sizeof(d) }; d.dwFlags = DDSD_CAPS, d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
	if (full) d.dwFlags |= DDSD_BACKBUFFERCOUNT, d.ddsCaps.dwCaps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX, d.dwBackBufferCount = 1;
	check(dd->CreateSurface(&d, &prim, nullptr), "primary");
	if (full) { DDSCAPS caps = { DDSCAPS_BACKBUFFER }; check(prim->GetAttachedSurface(&caps, &back), "GetAttachedSurface"); }
	else
	{
		check(dd->CreateClipper(0, &clip, nullptr), "clipper"); clip->SetHWnd(0, w); prim->SetClipper(clip);
		d = { sizeof(d) }; d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT, d.dwWidth = W, d.dwHeight = H, d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
		check(dd->CreateSurface(&d, &back, nullptr), "back buffer");
	}
	while (running())
	{
		picture(W, H, [&](Box b) {
			RECT r = { b.x, b.y, b.r, min(b.b, H) }; DDBLTFX fx = { sizeof(fx) }; fx.dwFillColor = full ? to565(b.color) : b.color;
			check(back->Blt(&r, nullptr, nullptr, DDBLT_COLORFILL | DDBLT_WAIT, &fx), "fill");
		});
		if (full) check(prim->Flip(nullptr, DDFLIP_WAIT), "Flip");
		else { RECT rc; GetClientRect(w, &rc); MapWindowPoints(w, nullptr, reinterpret_cast<POINT *>(&rc), 2); check(prim->Blt(&rc, back, nullptr, DDBLT_WAIT, nullptr), "Blt"); }
	}
	if (full) dd->RestoreDisplayMode();
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "d3d8"; const int seconds = argc > 2 ? atoi(argv[2]) : 12;
	SetProcessDPIAware();
	WNDCLASSA wc = {}; wc.lpfnWndProc = DefWindowProcA, wc.hInstance = GetModuleHandleA(nullptr), wc.lpszClassName = "old_test"; RegisterClassA(&wc);
	RECT r = { 0, 0, 1280, 720 }; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
	w = CreateWindowA("old_test", mode, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
	end_time = GetTickCount64() + seconds * 1000;
	if (!strcmp(mode, "d3d8")) d3d8(); else if (!strcmp(mode, "d3d7")) d3d7(); else ddraw(!strcmp(mode, "ddraw16"));
	printf("%s: %d frames, %.1f fps\n", mode, frames, frames / double(seconds)); fflush(stdout);
	ExitProcess(0);
}
