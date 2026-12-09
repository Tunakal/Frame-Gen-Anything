#include "fg.h"
#include <algorithm>
#include <cstring>
#include "luma.h"
#include "down.h"
#include "flow.h"
#include "median.h"
#include "cut.h"
#include "splat.h"
#include "hud.h"
#include "fill.h"
#include "interp.h"

namespace {
struct Constants { float size[2], inv[2], luma[2]; UINT grid[2]; float px; UINT coarsest, finest, history; float anchor[2], phase, pad; };
static_assert(sizeof(Constants) % 16 == 0);
constexpr UINT kCell = 4;
}

// The game's compute state, put back when we are done.
struct FrameGen::Saved
{
	ID3D11DeviceContext *c;
	ID3D11ComputeShader *cs = nullptr;
	ID3D11ClassInstance *ci[256]; UINT nci = 256;
	ID3D11ShaderResourceView *srv[8] = {};
	ID3D11UnorderedAccessView *uav[2] = {};
	ID3D11Buffer *cb = nullptr;
	ID3D11SamplerState *smp = nullptr;
	explicit Saved(ID3D11DeviceContext *ctx) : c(ctx)
	{
		c->CSGetShader(&cs, ci, &nci); c->CSGetShaderResources(0, 8, srv); c->CSGetUnorderedAccessViews(0, 2, uav);
		c->CSGetConstantBuffers(0, 1, &cb); c->CSGetSamplers(0, 1, &smp);
	}
	~Saved()
	{
		const UINT keep[2] = { UINT(-1), UINT(-1) };
		c->CSSetUnorderedAccessViews(0, 2, uav, keep); c->CSSetShaderResources(0, 8, srv);
		c->CSSetConstantBuffers(0, 1, &cb); c->CSSetSamplers(0, 1, &smp); c->CSSetShader(cs, ci, nci);
		for (auto *s : srv) if (s) s->Release();
		for (UINT i = 0; i < nci; ++i) if (ci[i]) ci[i]->Release();
		if (cs) cs->Release(); for (auto *u : uav) if (u) u->Release(); if (cb) cb->Release(); if (smp) smp->Release();
	}
};

bool FrameGen::make(ID3D11Device *d, Tex &t, UINT w, UINT h, DXGI_FORMAT res, DXGI_FORMAT view, bool uav)
{
	t.w = w, t.h = h;
	const D3D11_TEXTURE2D_DESC desc = { w, h, 1, 1, res, { 1, 0 }, D3D11_USAGE_DEFAULT, UINT(D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0)), 0, 0 };
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = view, sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, sd.Texture2D.MipLevels = 1;
	D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
	ud.Format = view, ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
	return SUCCEEDED(d->CreateTexture2D(&desc, nullptr, &t.tex)) && SUCCEEDED(d->CreateShaderResourceView(t.tex.Get(), &sd, &t.srv)) &&
		(!uav || SUCCEEDED(d->CreateUnorderedAccessView(t.tex.Get(), &ud, &t.uav)));
}

bool FrameGen::init(ID3D11Device *d, UINT w, UINT h, DXGI_FORMAT format)
{
	DXGI_FORMAT res, view; // work on gamma-encoded values, so sRGB formats get a plain view
	switch (format)
	{
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: res = DXGI_FORMAT_R8G8B8A8_TYPELESS, view = DXGI_FORMAT_R8G8B8A8_UNORM; break;
	case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: res = DXGI_FORMAT_B8G8R8A8_TYPELESS, view = DXGI_FORMAT_B8G8R8A8_UNORM; break;
	case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: res = DXGI_FORMAT_R10G10B10A2_TYPELESS, view = DXGI_FORMAT_R10G10B10A2_UNORM; break;
	default: return false;
	}
	w_ = w, h_ = h, count_ = 0;
	for (Tex &t : color_) if (!make(d, t, w, h, res, view, false)) return false;
	for (Tex &t : out_) if (!make(d, t, w, h, res, view, true)) return false;
	const DXGI_FORMAT f4 = DXGI_FORMAT_R16G16B16A16_FLOAT, f1 = DXGI_FORMAT_R8G8_UNORM;
	if (!make(d, cut_, 1, 1, f4, f4, true)) return false;
	levels_.clear();
	for (UINT lw = (w + 1) / 2, lh = (h + 1) / 2; (std::min)(lw, lh) >= 16 && levels_.size() < 7; lw /= 2, lh /= 2)
	{
		Level l;
		l.gw = (lw + kCell - 1) / kCell, l.gh = (lh + kCell - 1) / kCell;
		for (int i = 0; i < 2; ++i)
			if (!make(d, l.luma[i], lw, lh, f1, f1, true) || !make(d, l.flow[i][0], l.gw, l.gh, f4, f4, true) || !make(d, l.flow[i][1], l.gw, l.gh, f4, f4, true)) return false;
		levels_.push_back(l);
	}
	if (levels_.size() < 4) return false;
	const UINT gw = levels_[0].gw, gh = levels_[0].gh;
	for (Tex &t : hud_) if (!make(d, t, w, h, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, true)) return false;
	if (!make(d, solid_, w, h, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, true)) return false;
	const DXGI_FORMAT u1 = DXGI_FORMAT_R32_UINT;
	if (gw * gh >= 1 << 17 || !make(d, front_, gw, gh, u1, u1, true) || !make(d, rear_, gw, gh, u1, u1, true)) return false;
	for (Tex &t : hist_) if (!make(d, t, gw, gh, f4, f4, false)) return false;
	const D3D11_BUFFER_DESC bd = { sizeof(Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
	D3D11_SAMPLER_DESC s = {};
	s.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT, s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP, s.MaxLOD = D3D11_FLOAT32_MAX;
	return SUCCEEDED(d->CreateBuffer(&bd, nullptr, &cb_)) && SUCCEEDED(d->CreateSamplerState(&s, &smp_)) &&
		SUCCEEDED(d->CreateComputeShader(g_luma, sizeof(g_luma), nullptr, &luma_)) && SUCCEEDED(d->CreateComputeShader(g_down, sizeof(g_down), nullptr, &down_)) &&
		SUCCEEDED(d->CreateComputeShader(g_flow, sizeof(g_flow), nullptr, &flow_)) && SUCCEEDED(d->CreateComputeShader(g_median, sizeof(g_median), nullptr, &median_)) &&
		SUCCEEDED(d->CreateComputeShader(g_cut, sizeof(g_cut), nullptr, &cutcs_)) && SUCCEEDED(d->CreateComputeShader(g_splat, sizeof(g_splat), nullptr, &splat_)) && SUCCEEDED(d->CreateComputeShader(g_hud, sizeof(g_hud), nullptr, &hudcs_)) && SUCCEEDED(d->CreateComputeShader(g_fill, sizeof(g_fill), nullptr, &fill_)) && SUCCEEDED(d->CreateComputeShader(g_interp, sizeof(g_interp), nullptr, &interp_));
}

void FrameGen::run(ID3D11DeviceContext *c, ID3D11ComputeShader *cs, std::initializer_list<ID3D11ShaderResourceView *> in, std::initializer_list<const Tex *> out, UINT x, UINT y, const Level *lv, UINT index, UINT dir)
{
	D3D11_MAPPED_SUBRESOURCE m;
	if (FAILED(c->Map(cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
	Constants k = { { float(w_), float(h_) }, { 1.f / w_, 1.f / h_ } };
	if (lv)
	{
		k.luma[0] = float(lv->luma[0].w), k.luma[1] = float(lv->luma[0].h), k.grid[0] = lv->gw, k.grid[1] = lv->gh;
		k.px = float(w_) / float(lv->luma[0].w), k.coarsest = index + 1 == levels_.size(), k.finest = index == 0, k.history = history_;
	}
	k.anchor[dir] = 1;
	k.phase = phase_;
	memcpy(m.pData, &k, sizeof(k));
	c->Unmap(cb_.Get(), 0);
	ID3D11UnorderedAccessView *none[2] = {}, *uav[2] = {};
	ID3D11ShaderResourceView *srv[8] = {}, *clear[8] = {};
	std::copy(in.begin(), in.end(), srv);
	std::transform(out.begin(), out.end(), uav, [](const Tex *t) { return t->uav.Get(); });
	c->CSSetUnorderedAccessViews(0, 2, none, nullptr); // unbind first: it may be an input now
	c->CSSetShaderResources(0, 8, srv);
	c->CSSetUnorderedAccessViews(0, 2, uav, nullptr);
	c->CSSetShader(cs, nullptr, 0);
	c->CSSetConstantBuffers(0, 1, cb_.GetAddressOf());
	c->CSSetSamplers(0, 1, smp_.GetAddressOf());
	c->Dispatch(x, y, 1);
	c->CSSetUnorderedAccessViews(0, 2, none, nullptr);
	c->CSSetShaderResources(0, 8, clear);
}

static UINT groups(UINT n) { return (n + 7) / 8; }

void FrameGen::push(ID3D11DeviceContext *c, ID3D11Texture2D *frame)
{
	Saved saved(c);
	cur_ ^= 1;
	c->CopyResource(color_[cur_].tex.Get(), frame);
	for (UINT i = 0; i < levels_.size(); ++i)
	{
		const Tex &t = levels_[i].luma[cur_];
		run(c, i ? down_.Get() : luma_.Get(), { i ? levels_[i - 1].luma[cur_].srv.Get() : color_[cur_].srv.Get() }, { &t }, groups(t.w), groups(t.h), &levels_[i], i);
	}
	++count_;
}

ID3D11Texture2D *FrameGen::generate(ID3D11DeviceContext *c) { return generate(c, 2) ? out_[0].tex.Get() : nullptr; }

UINT FrameGen::generate(ID3D11DeviceContext *c, UINT parts)
{
	parts = (std::min)((std::max)(parts, 2u), kMaxParts);
	if (count_ < 2) return 0;
	Saved saved(c);
	const UINT p = cur_ ^ 1;
	history_ = count_ > 2;
	const UINT n = UINT(levels_.size());
	for (UINT dir = 0; dir < 2; ++dir)
	{
		for (UINT i = n; i-- > 0;)
		{
			Level &l = levels_[i];
			ID3D11ShaderResourceView *parent = i + 1 < n ? levels_[i + 1].flow[dir][1].srv.Get() : nullptr;
			run(c, flow_.Get(), { l.luma[p].srv.Get(), l.luma[cur_].srv.Get(), parent, hist_[dir].srv.Get() }, { &l.flow[dir][0] }, groups(l.gw), groups(l.gh), &l, i, dir);
			run(c, median_.Get(), { l.flow[dir][0].srv.Get() }, { &l.flow[dir][1] }, groups(l.gw), groups(l.gh), &l, i, dir);
		}
		c->CopyResource(hist_[dir].tex.Get(), levels_[0].flow[dir][1].tex.Get());
	}
	Level &l = levels_[0];
	ID3D11ShaderResourceView *fc = l.flow[0][1].srv.Get(), *fp = l.flow[1][1].srv.Get(), *regional = levels_[3].flow[0][1].srv.Get();
	run(c, cutcs_.Get(), { fc, fp }, { &cut_ }, 1, 1, &l, 0);
	run(c, hudcs_.Get(), { color_[p].srv.Get(), color_[cur_].srv.Get(), cut_.srv.Get(), hud_[p].srv.Get() }, { &hud_[cur_] }, groups(w_), groups(h_), &l, 0);
	run(c, fill_.Get(), { color_[p].srv.Get(), color_[cur_].srv.Get(), hud_[cur_].srv.Get() }, { &solid_ }, groups(w_), groups(h_), nullptr, 0);
	// The motion is found once; only placing the blocks and picking the pixels depend on the moment.
	for (UINT k = 1; k < parts; ++k)
	{
		phase_ = float(k) / float(parts);
		const UINT lo[4] = {}, hi[4] = { ~0u, ~0u, ~0u, ~0u };
		c->ClearUnorderedAccessViewUint(front_.uav.Get(), lo);
		c->ClearUnorderedAccessViewUint(rear_.uav.Get(), hi);
		run(c, splat_.Get(), { fc, fp, regional }, { &front_, &rear_ }, groups(l.gw), groups(l.gh), &l, 0);
		run(c, interp_.Get(), { color_[p].srv.Get(), color_[cur_].srv.Get(), fc, fp, front_.srv.Get(), rear_.srv.Get(), cut_.srv.Get(), solid_.srv.Get() }, { &out_[k - 1] }, groups(w_), groups(h_), nullptr, 0);
	}
	phase_ = 0.5f;
	return parts - 1;
}
