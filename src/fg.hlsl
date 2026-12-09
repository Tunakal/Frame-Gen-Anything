// Image-only frame interpolation, cs_5_0.
// 1. Flow twice: anchored at the newest frame (where did this block come from?) and at the previous one (where did it go?).
//    Both store v in full resolution pixels, prev -> cur.
// 2. SPLAT both onto the frame at time phase (0.5 = the middle). Each middle cell keeps two candidates: the one that moves least like its
//    surroundings (a bar, a character, the HUD) and the one that moves most like them.
// 3. INTERP picks per pixel the candidate whose two ends match best in colour.
#define CUT_LIMIT 0.15
cbuffer CB : register(b0)
{
	float2 size, inv_size;   // full resolution
	float2 luma_size;        // this pyramid level
	uint2 grid;              // flow cells of this level
	float px;                // full resolution pixels per luma texel of this level
	uint coarsest, finest, has_history;
	float2 anchor;           // (1,0): block sits in cur, (0,1): in prev
	float phase;             // where the made frame sits between prev (0) and cur (1)
	float pad;
};
SamplerState smp : register(s0); // linear clamp
static const float kCell = 4;    // luma texels per flow cell

#if defined(LUMA)
Texture2D<float4> src : register(t0);
RWTexture2D<unorm float2> dst : register(u0);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	// luma, plus red-blue: things as bright as their background are invisible to luma alone
	const float3 c = src.SampleLevel(smp, (id.xy + 0.5) / luma_size, 0).rgb;
	dst[id.xy] = float2(dot(c, float3(0.299, 0.587, 0.114)), (c.r - c.b) * 0.5 + 0.5);
}

#elif defined(DOWN)
Texture2D<float2> src : register(t0);
RWTexture2D<unorm float2> dst : register(u0);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	dst[id.xy] = src.SampleLevel(smp, (id.xy + 0.5) / luma_size, 0);
}

#elif defined(FLOW)
Texture2D<float2> prev_l : register(t0);
Texture2D<float2> cur_l : register(t1);
Texture2D<float4> parent : register(t2);  // coarser level, xy = flow
Texture2D<float4> history : register(t3); // finest flow of the previous pair
RWTexture2D<float4> dst : register(u0);   // xy = flow, z = residual, w = residual of zero motion

float sad(float2 uv, float2 v)
{
	const float2 ha = v * anchor.x * inv_size, hb = v * anchor.y * inv_size, step = 1 / luma_size;
	float s = 0;
	[unroll] for (int y = -3; y <= 2; ++y)
		[unroll] for (int x = -3; x <= 2; ++x)
		{
			const float2 o = uv + (float2(x, y) + 0.5) * step, oa = o - ha, ob = o + hb;
			const float2 ca = prev_l.SampleLevel(smp, oa, 0), cb = cur_l.SampleLevel(smp, ob, 0);
			s += dot(abs(ca - cb), 1);
		}
	return s / 36;
}

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= grid)) return;
	const float2 uv = (id.xy + 0.5) * kCell / luma_size;
	const float lambda = 0.0006; // per luma texel away from the prediction
	const float zero = sad(uv, 0);
	float2 best = 0, pred = 0;
	float cost = zero;
	if (!coarsest) { uint2 qd; parent.GetDimensions(qd.x, qd.y); pred = parent[min(int2(uv * qd), int2(qd) - 1)].xy; }
	cost += length(pred) / px * lambda;
	if (coarsest)
	{
		[loop] for (int y = -4; y <= 4; ++y)
			[loop] for (int x = -4; x <= 4; ++x)
			{
				const float2 v = float2(x, y) * px;
				const float c = sad(uv, v) + length(float2(x, y)) * lambda;
				if (c < cost) cost = c, best = v;
			}
	}
	else
	{
		uint2 pd; parent.GetDimensions(pd.x, pd.y);
		const int2 pc = min(int2(uv * pd), int2(pd) - 1);
		static const int2 off[9] = { int2(0,0), int2(1,0), int2(-1,0), int2(0,1), int2(0,-1), int2(1,1), int2(-1,-1), int2(1,-1), int2(-1,1) };
		[loop] for (int i = 0; i < 9; ++i)
		{
			const float2 v = parent[clamp(pc + off[i], 0, int2(pd) - 1)].xy;
			const float c = sad(uv, v) + length(v - pred) / px * lambda;
			if (c < cost) cost = c, best = v;
		}
	}
	if (has_history)
	{
		const float2 v = history.SampleLevel(smp, uv, 0).xy;
		const float c = sad(uv, v) + length(v - pred) / px * lambda;
		if (c < cost) cost = c, best = v;
	}
	float step = px;
	[loop] for (uint r = 0; r < (finest ? 3u : 2u); ++r, step *= 0.5)
	{
		const float2 center = best;
		[loop] for (int k = 0; k < 9; ++k)
		{
			if (k == 4) continue;
			const float2 v = center + float2(int(uint(k) % 3) - 1, int(uint(k) / 3) - 1) * step;
			const float c = sad(uv, v) + length(v - pred) / px * lambda;
			if (c < cost) cost = c, best = v;
		}
	}
	dst[id.xy] = float4(best, sad(uv, best), zero);
}

#elif defined(MEDIAN)
Texture2D<float4> src : register(t0);
RWTexture2D<float4> dst : register(u0);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= grid)) return;
	float4 n[9];
	[unroll] for (int i = 0; i < 9; ++i)
		n[i] = src[clamp(int2(id.xy) + int2(int(uint(i) % 3) - 1, int(uint(i) / 3) - 1), 0, int2(grid) - 1)];
	float4 best = n[4];
	float low = 1e9;
	[unroll] for (int a = 0; a < 9; ++a)
	{
		float s = 0;
		[unroll] for (int b = 0; b < 9; ++b) s += length(n[a].xy - n[b].xy);
		if (a == 4) s *= 0.8;
		if (s < low) low = s, best = n[a];
	}
	dst[id.xy] = float4(best.xy, n[4].zw);
}

#elif defined(CUT)
Texture2D<float4> flow_c : register(t0);
Texture2D<float4> flow_p : register(t1);
RWTexture2D<float4> dst : register(u0); // x = share of blocks whose two flows disagree, y = mean residual, z = mean motion
[numthreads(1, 1, 1)] void main()
{
	float bad = 0, res = 0, motion = 0;
	[loop] for (int y = 0; y < 18; ++y)
		[loop] for (int x = 0; x < 32; ++x)
		{
			const float2 uv = (float2(x, y) + 0.5) / float2(32, 18);
			const float4 c = flow_c.SampleLevel(smp, uv, 0);
			const float2 back = uv - c.xy * inv_size;
			const float4 p = flow_p.SampleLevel(smp, back, 0);
			const bool inside = all(back > 0) && all(back < 1);
			if (inside && c.z > 0.008 && length(p.xy - c.xy) > 4 + 0.1 * length(c.xy)) bad += 1;
			res += c.z;
			motion += length(c.xy);
		}
	dst[uint2(0, 0)] = float4(bad, res, motion, 0) / 576;
}

#elif defined(SPLAT)
Texture2D<float4> flow_c : register(t0);
Texture2D<float4> flow_p : register(t1);
Texture2D<float4> regional : register(t2);
RWTexture2D<uint> front : register(u0); // max: priority << 18 | source << 17 | cell
RWTexture2D<uint> rear : register(u1);  // min
void put(uint2 id, float4 f, float side, uint source)
{
	const float2 uv = (id + 0.5) * kCell / luma_size;
	const float2 dev = f.xy - regional.SampleLevel(smp, uv, 0).xy;
	const uint pri = uint(min(length(dev), 63) * 16);
	const uint code = pri << 18 | source << 17 | (id.y * grid.x + id.x);
	// side -1: the block sits in cur and is (1 - phase) of its way back; side +1: it sits in prev and is phase of its way on
	const float2 m = (uv + side * f.xy * (side < 0 ? 1 - phase : phase) * inv_size) * luma_size / kCell - 0.5;
	const int2 base = int2(floor(m));
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const int2 q = base + int2(i & 1, i >> 1);
		if (any(q < 0) || any(q >= int2(grid))) continue;
		uint old;
		if (f.z < 0.06) InterlockedMax(front[q], code + 1, old);
		InterlockedMin(rear[q], code, old);
	}
}
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= grid)) return;
	put(id.xy, flow_c[id.xy], -1, 0);
	put(id.xy, flow_p[id.xy], 1, 1);
}

#elif defined(HUD)
// Persistent mask: detail that stays exactly in place for several frames while the scene moves is HUD.
Texture2D<float4> prev_c : register(t0);
Texture2D<float4> cur_c : register(t1);
Texture2D<float4> cut : register(t2);
Texture2D<float> old : register(t3);
RWTexture2D<unorm float> dst : register(u0);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= uint2(size))) return;
	const int2 p = id.xy, last = int2(size) - 1;
	float h = has_history ? old[p] : 0;
	const float3 c = cur_c[p].rgb, d = abs(prev_c[p].rgb - c);
	if (max(max(d.r, d.g), d.b) > 0.016) h = 0;
	else if (cut[uint2(0, 0)].z > 1.0)
	{
		const float3 e = max(max(abs(cur_c[min(p + int2(1, 0), last)].rgb - c), abs(cur_c[max(p - int2(1, 0), 0)].rgb - c)),
			max(abs(cur_c[min(p + int2(0, 1), last)].rgb - c), abs(cur_c[max(p - int2(0, 1), 0)].rgb - c)));
		if (max(max(e.r, e.g), e.b) > 0.06) h += 0.25; // flat areas stay undecided: they look still even when they move
	}
	dst[id.xy] = saturate(h);
}

#elif defined(FILL)
// HUD edges -> whole strokes: everything still within 4 px of one.
Texture2D<float4> prev_c : register(t0);
Texture2D<float4> cur_c : register(t1);
Texture2D<float> edge : register(t2);
RWTexture2D<unorm float> dst : register(u0);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= uint2(size))) return;
	float h = 0;
	if (all(abs(prev_c[id.xy].rgb - cur_c[id.xy].rgb) < 0.016))
		[unroll] for (int y = -4; y <= 4; ++y)
			[unroll] for (int x = -4; x <= 4; ++x)
				h = max(h, edge[clamp(int2(id.xy) + int2(x, y), 0, int2(size) - 1)]);
	dst[id.xy] = h > 0.7;
}

#elif defined(INTERP)
Texture2D<float4> prev_c : register(t0);
Texture2D<float4> cur_c : register(t1);
Texture2D<float4> flow_c : register(t2);
Texture2D<float4> flow_p : register(t3);
Texture2D<uint> front : register(t4);
Texture2D<uint> rear : register(t5);
Texture2D<float4> cut : register(t6);
Texture2D<float> hud : register(t7);
RWTexture2D<unorm float4> dst : register(u0);

float3 P(float2 p) { return prev_c.SampleLevel(smp, p * inv_size, 0).rgb; }
float3 C(float2 p) { return cur_c.SampleLevel(smp, p * inv_size, 0).rgb; }
// No scene to be found at p: off the screen, or under the HUD.
bool outside(float2 p) { return any(p < 0) || any(p > size) || hud.SampleLevel(smp, p * inv_size, 0) > 0.2; }
static const float2 kTap[5] = { float2(0,0), float2(1.5,0.5), float2(-0.5,1.5), float2(-1.5,-0.5), float2(0.5,-1.5) };
float err(float2 p, float2 v)
{
	const float2 a = p - v * phase, b = p + v * (1 - phase);
	const int hidden = int(outside(a)) + int(outside(b));
	if (hidden) return hidden * 0.03; // cannot be checked
	float s = 0;
	[unroll] for (int i = 0; i < 5; ++i) s += dot(abs(P(a + kTap[i]) - C(b + kTap[i])), 1);
	return s / 15;
}
float2 decode(uint code, uint gx)
{
	const uint n = code & 0x1FFFF;
	const uint2 q = uint2(n % gx, n / gx);
	return (code >> 17 & 1) ? flow_p[q].xy : flow_c[q].xy;
}

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= uint2(size))) return;
	const float2 p = id.xy + 0.5, u = p * inv_size;
	if (cut[uint2(0, 0)].x > CUT_LIMIT) { dst[id.xy] = float4(C(p), 1); return; } // do not mix two unrelated images

	if (hud[id.xy] > 0.5) { dst[id.xy] = float4(C(p), 1); return; }
	uint2 g; flow_c.GetDimensions(g.x, g.y);
	const int2 c = int2(p / 8);
	float2 best = flow_c.SampleLevel(smp, u, 0).xy, last = 1e6;
	float e = err(p, best), score = e + 0.002;
	[loop] for (uint i = 0; i < 18; ++i)
	{
		const int2 q = clamp(c + int2(int(i % 9 % 3) - 1, int(i % 9 / 3) - 1), 0, int2(g) - 1);
		uint code;
		if (i < 9) { code = front[q]; if (code == 0) continue; --code; }
		else { code = rear[q]; if (code == 0xFFFFFFFF) continue; }
		const float2 v = decode(code, g.x);
		if (all(abs(v - last) < 0.2) || all(abs(v - best) < 0.1)) continue;
		last = v;
		const float x = err(p, v);
		if (x < score) score = e = x, best = v;
	}
	const float2 a = p - best * phase, b = p + best * (1 - phase);
	// Where the two sides disagree something is being covered (only in prev) or uncovered (only in cur).
	const float2 d = 1.5 / float2(g);
	const float div = (flow_c.SampleLevel(smp, u + float2(d.x, 0), 0).x - flow_c.SampleLevel(smp, u - float2(d.x, 0), 0).x
		+ flow_c.SampleLevel(smp, u + float2(0, d.y), 0).y - flow_c.SampleLevel(smp, u - float2(0, d.y), 0).y);
	const float lean = smoothstep(0.02, 0.10, e) * clamp(div / 4, -1, 1); // towards cur (+) or prev (-)
	float t = phase + lean * (lean > 0 ? 1 - phase : phase);
	if (outside(a) && outside(b)) { dst[id.xy] = float4(C(p), 1); return; } // both ends hidden
	if (outside(a)) t = 1;
	else if (outside(b)) t = 0;
	dst[id.xy] = float4(lerp(P(a), C(b), t), 1);
}
#endif
