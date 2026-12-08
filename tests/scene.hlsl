// Procedural 3D test scene. Same time -> same image, so the true middle frame is known.
cbuffer CB : register(b0) { float2 size; float time; uint scene; };
RWTexture2D<unorm float4> dst : register(u0);
float hash(float3 p) { p = frac(p * 0.3183099 + 0.1); p *= 17; return frac(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(float3 x)
{
	float3 i = floor(x), f = frac(x); f = f * f * (3 - 2 * f);
	return lerp(lerp(lerp(hash(i), hash(i + float3(1,0,0)), f.x), lerp(hash(i + float3(0,1,0)), hash(i + float3(1,1,0)), f.x), f.y),
		lerp(lerp(hash(i + float3(0,0,1)), hash(i + float3(1,0,1)), f.x), lerp(hash(i + float3(0,1,1)), hash(i + float3(1,1,1)), f.x), f.y), f.z);
}
float fbm(float3 p) { return noise(p) * 0.5 + noise(p * 2.1) * 0.3 + noise(p * 4.3) * 0.2; }
void box(float3 o, float3 d, float3 c, float3 h, float3 col, inout float t, inout float3 outc, inout float3 loc, inout float3 nrm)
{
	const float3 m = 1 / d, n = m * (o - c), k = abs(m) * h, t1 = -n - k, t2 = -n + k;
	const float a = max(max(t1.x, t1.y), t1.z), b = min(min(t2.x, t2.y), t2.z);
	if (a > b || a < 0.01 || a > t) return;
	t = a; outc = col; loc = o + d * a - c; nrm = -sign(d) * step(t1.yzx, t1.xyz) * step(t1.zxy, t1.xyz);
}
float3 shade(float2 q)
{
	float3 eye = float3(0, 1.6, -6);
	float yaw = 0, pitch = -0.05;
	// speeds are per frame
	if (scene == 0) yaw = time * 0.010;               // slow pan
	if (scene == 1) yaw = time * 0.050;               // fast pan
	if (scene == 2) eye.z += time * 0.15;             // run forward
	if (scene == 3) eye.x += time * 0.10;             // strafe: parallax
	if (scene == 4) yaw = time * 0.02, eye += float3(0.04, 0, 0.08) * time; // mix, with moving objects and HUD
	if (scene == 5) yaw = floor(time / 1.0 + 0.001) * 1.3;                  // a cut on every frame
	if (scene == 8) yaw = time * 0.04;                // pan with HUD
	if (scene == 7) yaw = time * 0.12;                // very fast pan
	float2 ndc = (q / size * 2 - 1) * float2(size.x / size.y, -1) * 0.65;
	float3 d = normalize(float3(ndc, 1));
	d = float3(d.x, d.y * cos(pitch) + d.z * sin(pitch), d.z * cos(pitch) - d.y * sin(pitch));
	d = float3(d.x * cos(yaw) + d.z * sin(yaw), d.y, d.z * cos(yaw) - d.x * sin(yaw));
	d += 1e-5;
	float t = 200; float3 col = 0, loc = 0, n = float3(0, 1, 0);
	if (d.y < 0) { float tf = -eye.y / d.y; if (tf < t) { t = tf; col = float3(0.5, 0.45, 0.4); loc = eye + d * tf; } }
	for (int i = 0; i < 14; ++i)
	{
		float a = i * 0.9 - 2; float r = 6 + (i * 7 % 5) * 2.2;
		box(eye, d, float3(sin(a) * r, 0.5 + i % 3, cos(a) * r), float3(0.3 + (i % 4) * 0.25, 0.5 + i % 3, 0.6), 0.35 + 0.6 * float3(hash(i), hash(i + 7.3), hash(i + 3.1)), t, col, loc, n);
	}
	for (int j = 0; j < 6; ++j) // thin bars
		box(eye, d, float3(-2 + j * 0.8, 1.2, 0), float3(0.03, 1.2, 0.03), float3(0.15, 0.15, 0.18), t, col, loc, n);
	if (scene == 4 || scene == 6) // moving objects
	{
		box(eye, d, float3(-2.5 + time * 0.12, 1.2, -1.5), float3(0.35, 0.8, 0.3), float3(0.9, 0.35, 0.2), t, col, loc, n);
		box(eye, d, float3(2.5 - time * 0.2, 1.9 + 0.3 * sin(time * 0.5), -2), 0.2, float3(0.2, 0.8, 0.9), t, col, loc, n);
	}
	float3 sky = lerp(float3(0.55, 0.65, 0.8), float3(0.25, 0.4, 0.7), saturate(d.y * 2)) + 0.12 * (fbm(d * 6) - 0.5);
	if (t >= 200) return sky;
	float fade = 1 / (1 + t * 0.06); // less fine detail far away, against aliasing
	col *= 0.55 + 0.6 * lerp(0.5, fbm(loc * 5), fade) + 0.3 * (noise(loc * 1.3) - 0.5);
	col *= 0.7 + 0.3 * dot(n, normalize(float3(0.4, 0.8, -0.5)));
	return lerp(sky, col, exp(-t * 0.03));
}
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	float3 c = 0;
	for (int s = 0; s < 4; ++s) c += shade(id.xy + float2((s * 2 + 1) / 8.0, ((s * 5 % 4) * 2 + 1) / 8.0));
	c /= 4;
	if (scene == 4 || scene == 8) // HUD: opaque glyphs, a translucent bar and a crosshair
	{
		float2 p = id.xy;
		if (p.x > 60 && p.x < 360 && p.y > size.y - 110 && p.y < size.y - 60) c = lerp(c, float3(0.1, 0.1, 0.1), 0.6);
		uint2 g = uint2(p) / 4;
		if (p.x > 70 && p.x < 350 && p.y > size.y - 100 && p.y < size.y - 72 && g.x % 5 != 0 && hash(float3(g, 1)) > 0.45) c = float3(1, 0.95, 0.7);
		float2 x = abs(p - floor(size / 2)); if ((x.x < 1.5 && x.y < 14) || (x.y < 1.5 && x.x < 14)) c = float3(0.2, 1, 0.3);
	}
	dst[id.xy] = float4(saturate(c), 1);
}
