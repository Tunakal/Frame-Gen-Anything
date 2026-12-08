// The same chain without dgVoodoo: a 32-bit D3D11 program. Usage: d3d11_test [seconds]
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
using Microsoft::WRL::ComPtr;
int main(int argc, char **argv)
{
	const int seconds = argc > 1 ? atoi(argv[1]) : 15;
	WNDCLASSA wc = {}; wc.lpfnWndProc = DefWindowProcA, wc.hInstance = GetModuleHandleA(nullptr), wc.lpszClassName = "d3d11_test"; RegisterClassA(&wc);
	HWND w = CreateWindowA("d3d11_test", "d3d11_test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 1296, 759, nullptr, nullptr, wc.hInstance, nullptr);
	ComPtr<IDXGIFactory2> fac; CreateDXGIFactory1(IID_PPV_ARGS(&fac));
	ComPtr<IDXGIAdapter> ad;
	for (UINT i = 0; fac->EnumAdapters(i, &ad) == S_OK; ++i) { DXGI_ADAPTER_DESC d; ad->GetDesc(&d); if (d.VendorId == 0x10DE) break; }
	ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> c0; ComPtr<ID3D11DeviceContext1> ctx;
	if (FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &c0)) || FAILED(c0.As(&ctx))) return puts("device failed"), 1;
	DXGI_SWAP_CHAIN_DESC1 sd = { 1280, 720, argc > 2 ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_DISCARD };
	ComPtr<IDXGISwapChain1> sc; if (FAILED(fac->CreateSwapChainForHwnd(dev.Get(), w, &sd, nullptr, nullptr, &sc))) return puts("swap chain failed"), 1;
	const ULONGLONG start = GetTickCount64(); int frames = 0;
	while (GetTickCount64() - start < ULONGLONG(seconds) * 1000)
	{
		for (MSG m; PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageA(&m);
		ComPtr<ID3D11Texture2D> bb; sc->GetBuffer(0, IID_PPV_ARGS(&bb));
		ComPtr<ID3D11RenderTargetView> rtv; dev->CreateRenderTargetView(bb.Get(), nullptr, &rtv);
		const float bg[4] = { .1f, .15f, .25f, 1 }, fg[4] = { 1, .8f, .2f, 1 };
		ctx->ClearRenderTargetView(rtv.Get(), bg);
		const LONG x = frames * 14 % 1180; const D3D11_RECT box = { x, 300, x + 100, 400 }; ctx->ClearView(rtv.Get(), fg, &box, 1);
		if (FAILED(sc->Present(1, 0))) return puts("present failed"), 2;
		++frames;
	}
	printf("%d frames, %.1f fps\n", frames, frames / double(seconds));
}
