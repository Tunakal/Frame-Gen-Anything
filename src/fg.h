// Image-only frame interpolation on D3D11 compute. Knows nothing about ReShade or games.
#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>

class FrameGen
{
public:
	bool init(ID3D11Device *device, UINT width, UINT height, DXGI_FORMAT format);
	void push(ID3D11DeviceContext *ctx, ID3D11Texture2D *frame);   // give it the newest real frame
	ID3D11Texture2D *generate(ID3D11DeviceContext *ctx);           // frame between the last two, or null
	// parts-1 frames between the last two, evenly spaced (parts 2..4). Returns how many, then output(0..n-1).
	UINT generate(ID3D11DeviceContext *ctx, UINT parts);
	ID3D11Texture2D *output(UINT i) const { return out_[i].tex.Get(); }
	ID3D11Texture2D *newest() const { return color_[cur_].tex.Get(); }
	ID3D11Texture2D *previous() const { return color_[cur_ ^ 1].tex.Get(); }
	ID3D11Texture2D *cut_stats() const { return cut_.tex.Get(); }  // 1x1, for tests
	void reset() { count_ = 0; }

private:
	template <class T> using Com = Microsoft::WRL::ComPtr<T>;
	struct Tex { Com<ID3D11Texture2D> tex; Com<ID3D11ShaderResourceView> srv; Com<ID3D11UnorderedAccessView> uav; UINT w = 0, h = 0; };
	struct Level { Tex luma[2], flow[2][2]; /* flow[direction][raw, filtered] */ UINT gw = 0, gh = 0; };
	struct Saved;
	bool make(ID3D11Device *d, Tex &t, UINT w, UINT h, DXGI_FORMAT res, DXGI_FORMAT view, bool uav);
	void run(ID3D11DeviceContext *ctx, ID3D11ComputeShader *cs, std::initializer_list<ID3D11ShaderResourceView *> in, std::initializer_list<const Tex *> out, UINT x, UINT y, const Level *lv, UINT index, UINT dir = 0);

	static constexpr UINT kMaxParts = 4;
	UINT w_ = 0, h_ = 0, cur_ = 0, history_ = 0;
	float phase_ = 0.5f;
	uint64_t count_ = 0;
	Tex color_[2], out_[kMaxParts - 1], cut_, hist_[2], hud_[2], solid_, front_, rear_;
	std::vector<Level> levels_;
	Com<ID3D11ComputeShader> luma_, down_, flow_, median_, cutcs_, splat_, hudcs_, fill_, interp_;
	Com<ID3D11Buffer> cb_;
	Com<ID3D11SamplerState> smp_;
};
