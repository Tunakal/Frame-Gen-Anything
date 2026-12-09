// Offline quality and speed test: true frames vs. ours vs. the naive ways. Usage: quality [width height] [dump dir]
// FG_PARTS=3 or 4: test 3x/4x (every made frame against the truth at its own moment).
#include "../src/fg.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "scene.h"
using Microsoft::WRL::ComPtr;
static ComPtr<ID3D11Device> dev; static ComPtr<ID3D11DeviceContext> ctx;
static UINT W = 1920, H = 1200;
typedef std::vector<unsigned char> Image;

static Image read(ID3D11Texture2D *t)
{
	D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
	d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> s; dev->CreateTexture2D(&d, nullptr, &s);
	ctx->CopyResource(s.Get(), t);
	D3D11_MAPPED_SUBRESOURCE m; ctx->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m);
	Image o(W * H * 3);
	for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) for (int k = 0; k < 3; ++k) o[(y * W + x) * 3 + k] = static_cast<unsigned char *>(m.pData)[y * m.RowPitch + x * 4 + k];
	ctx->Unmap(s.Get(), 0);
	return o;
}
static double mse(const Image &a, const Image &b) { double s = 0; for (size_t i = 0; i < a.size(); ++i) { double d = double(a[i]) - b[i]; s += d * d; } return s / double(a.size()); }
static double psnr(double m) { return m < 1e-9 ? 99 : 10 * log10(65025 / m); }
static void save(const std::string &path, const Image &i) { FILE *f = nullptr; if (!fopen_s(&f, path.c_str(), "wb")) { fprintf(f, "P6\n%u %u\n255\n", W, H); fwrite(i.data(), 1, i.size(), f); fclose(f); } }

int main(int argc, char **argv)
{
	if (argc > 2) W = atoi(argv[1]), H = atoi(argv[2]);
	const std::string dump = argc > 3 ? argv[3] : "";
	const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
	ComPtr<IDXGIFactory1> fac; ComPtr<IDXGIAdapter> ad; CreateDXGIFactory1(IID_PPV_ARGS(&fac));
	for (UINT i = 0; fac->EnumAdapters(i, &ad) == S_OK; ++i) { DXGI_ADAPTER_DESC d; ad->GetDesc(&d); if (d.VendorId == (getenv("FG_AMD") ? 0x1002u : 0x10DEu)) break; }
	if (!ad || FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return puts("no device"), 1;
	DXGI_ADAPTER_DESC add; ad->GetDesc(&add); printf("%ls, %ux%u\n", add.Description, W, H);
	D3D11_TEXTURE2D_DESC td = { W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0 };
	ComPtr<ID3D11Texture2D> tex; ComPtr<ID3D11UnorderedAccessView> uav; ComPtr<ID3D11ComputeShader> cs; ComPtr<ID3D11Buffer> cb;
	dev->CreateTexture2D(&td, nullptr, &tex); dev->CreateUnorderedAccessView(tex.Get(), nullptr, &uav); dev->CreateComputeShader(g_scene, sizeof(g_scene), nullptr, &cs);
	D3D11_BUFFER_DESC bd = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 }; dev->CreateBuffer(&bd, nullptr, &cb);
	auto render = [&](UINT scene, float t) {
		struct { float w, h, t; UINT s; } k = { float(W), float(H), t, scene };
		ctx->UpdateSubresource(cb.Get(), 0, nullptr, &k, 0, 0);
		ctx->CSSetShader(cs.Get(), nullptr, 0); ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf()); ctx->CSSetUnorderedAccessViews(0, 1, uav.GetAddressOf(), nullptr);
		ctx->Dispatch((W + 7) / 8, (H + 7) / 8, 1);
		ID3D11UnorderedAccessView *n = nullptr; ctx->CSSetUnorderedAccessViews(0, 1, &n, nullptr);
	};
	ComPtr<ID3D11Query> dis, t0, t1; D3D11_QUERY_DESC q = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }; dev->CreateQuery(&q, &dis);
	q.Query = D3D11_QUERY_TIMESTAMP; dev->CreateQuery(&q, &t0); dev->CreateQuery(&q, &t1);
	const char *names[] = { "slow pan", "fast pan", "run forward", "strafe", "mix+obj+HUD", "cut", "moving objects", "very fast pan", "pan+HUD" };
	const UINT parts = getenv("FG_PARTS") ? UINT(atoi(getenv("FG_PARTS"))) : 2;
	printf("%ux frame generation\n", parts);
	FrameGen fg;
	if (!fg.init(dev.Get(), W, H, td.Format)) return puts("init failed"), 1;
	printf("%-15s %8s %8s %8s %8s\n", "scene", "ours dB", "blend", "repeat", "gpu ms");
	for (UINT s = 0; s < 9; ++s)
	{
		fg.reset();
		double mo = 0, mb = 0, mr = 0, gpu = 0; int n = 0, runs = 0;
		Image prev, cur, gt, ours;
		for (int f = 0; f < 8; ++f)
		{
			render(s, float(f + 3)); cur = read(tex.Get());
			ctx->Begin(dis.Get()); ctx->End(t0.Get());
			fg.push(ctx.Get(), tex.Get());
			const UINT made = fg.generate(ctx.Get(), parts);
			ctx->End(t1.Get()); ctx->End(dis.Get());
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 a, b;
			while (ctx->GetData(dis.Get(), &dj, sizeof dj, 0)) {} while (ctx->GetData(t0.Get(), &a, 8, 0)) {} while (ctx->GetData(t1.Get(), &b, 8, 0)) {}
			if (made && f >= 4)
			{
				for (UINT k = 0; k < made; ++k)
				{
					const double w = double(k + 1) / parts;
					ours = read(fg.output(k)); render(s, float(f + 2 + w)); gt = read(tex.Get());
					Image bl(cur.size()); for (size_t i = 0; i < bl.size(); ++i) bl[i] = (unsigned char)(prev[i] * (1 - w) + cur[i] * w + 0.5);
					mo += mse(ours, gt), mb += mse(bl, gt), mr += mse(w <= 0.5 ? prev : cur, gt), ++n;
					if (s == 5) { const double d = mse(ours, cur); if (d > 1) printf("  cut: mixed image shown (mse to newest %.1f)\n", d); }
				}
				gpu += double(b - a) * 1000 / double(dj.Frequency), ++runs; // all made frames together
			}
			prev = cur;
		}
		D3D11_TEXTURE2D_DESC cd; fg.cut_stats()->GetDesc(&cd); cd.Usage = D3D11_USAGE_STAGING, cd.BindFlags = 0, cd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		ComPtr<ID3D11Texture2D> cst; dev->CreateTexture2D(&cd, nullptr, &cst); ctx->CopyResource(cst.Get(), fg.cut_stats());
		D3D11_MAPPED_SUBRESOURCE cm; ctx->Map(cst.Get(), 0, D3D11_MAP_READ, 0, &cm);
		const auto half = [&](int i) { const int b = static_cast<unsigned short *>(cm.pData)[i]; return b ? ldexp(1.0 + (b & 1023) / 1024.0, (b >> 10 & 31) - 15) : 0.0; };
		printf("%-15s %8.2f %8.2f %8.2f %8.2f   cut %.3f res %.4f\n", names[s], psnr(mo / n), psnr(mb / n), psnr(mr / n), gpu / runs, half(0), half(1));
		if (!dump.empty()) save(dump + "/" + std::to_string(s) + "_ours.ppm", ours), save(dump + "/" + std::to_string(s) + "_true.ppm", gt);
	}
}
