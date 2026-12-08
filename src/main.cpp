// dx9-framegen: the ReShade add-on. Shows an interpolated frame before every real one, evenly spaced.
//
// The pacing idea:
//   reshade_present  (before the game's Present): save the real frame, WAIT FOR THE GPU, hold to the base fps slot.
//   game's Present   -> first image  (the interpolated frame)
//   finish_present   (after it): hand the real frame to a worker thread, which copies it back half a period later and
//                    presents it -> second image. The game meanwhile works on its next frame. See Job for the rules.
// Waiting for the GPU first matters: otherwise the first image reaches the screen late and the second on time.
#include <reshade.hpp>
#include <d3d11_4.h>
#include <dxgi1_5.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include "fg.h"
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace rs = reshade::api;

extern "C" __declspec(dllexport) const char *NAME = "DX9 FrameGen";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "Frame generation for DX9 games. F8: worker thread on/off, F9: on/off, F10: pacing marker, F11: record CSV, F7: save images.";

namespace {

// ---------------------------------------------------------------- time
double now_ms()
{
	static const double to_ms = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000.0 / double(f.QuadPart); }();
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return double(t.QuadPart) * to_ms;
}

void wait_until(double target)
{
	// Sleep while far away, spin for the rest: Sleep overshoots by up to a millisecond.
	static thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
	const double left = target - now_ms();
	if (left > 2.0 && timer != nullptr)
	{
		LARGE_INTEGER due;
		due.QuadPart = -static_cast<LONGLONG>((left - 1.5) * 10000.0);
		if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
			WaitForSingleObject(timer, 100);
	}
	while (now_ms() < target)
		YieldProcessor();
}

void log(reshade::log::level level, const char *fmt, ...)
{
	char text[512];
	va_list args;
	va_start(args, fmt);
	vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	reshade::log::message(level, text);
}
#define INFO(...) log(reshade::log::level::info, __VA_ARGS__)
#define FAIL(...) log(reshade::log::level::error, __VA_ARGS__)

// ---------------------------------------------------------------- settings (ReShade.ini, section [DX9FG])
bool g_async = true; // second image from a worker thread; 0 = the game waits for it
bool g_enabled = true, g_marker = false, g_interpolate = true; // Interpolate=0: just repeat frames
float g_base_fps = 60.0f; // 0 = do not cap
uint32_t g_buffers = 3, g_latency = 0; // 0 = leave the game's value
int g_auto_record = 0;    // 1 = record one CSV on its own, 300 frames after start (for tests)
HMODULE g_module = nullptr;
constexpr size_t kRecordFrames = 600;

struct Sample { double gpu_wait, first, second, due, start; }; // due: when the wait should end, start: when it did. // second = 0 when no extra frame was shown

// One second image, waiting for its time. Exactly one side takes it, by moving state from queued to taken:
//   worker: at due time, and only while it holds the D3D11 lock;
//   game:   before it touches the back buffer, where our copy would destroy its picture. Then it waits and presents itself.
// If neither did when the game calls Present, the image is dropped. That runs under ReShade's hold of the D3D11 lock, so
// waiting for the worker there would deadlock; holding the lock also proves that the worker is not in the middle of it.
struct Job
{
	enum { queued, taken };
	std::atomic<int> state = queued;
	IDXGISwapChain *swapchain = nullptr;
	ComPtr<ID3D11DeviceContext> context;
	ComPtr<ID3D11Multithread> lock;
	ComPtr<ID3D11Texture2D> image, white, black;
	UINT flags = 0;
	double first = 0, due = 0, start = 0, second = 0; // second = 0: not shown
	bool by_worker = false;
	HRESULT hr = S_OK;
	bool take() { int expected = queued; return state.compare_exchange_strong(expected, taken); }
};
std::mutex g_job_mutex;
std::shared_ptr<Job> g_job;
std::atomic<bool> g_waiting = false; // quick check: is there a job at all?
std::atomic<ID3D11Resource *> g_back = nullptr; // the back buffer, only for comparing
std::atomic<double> g_touch = 0; // when the game first touched it this frame
HANDLE g_wake = nullptr, g_thread = nullptr;
std::atomic<bool> g_stop = false;
struct Counts { int worker, game, dropped; double touch, frames; } g_counts = {};

struct State
{
	IDXGISwapChain *swapchain = nullptr; // not owned: an extra reference would break teardown
	FrameGen fg;
	ComPtr<ID3D11Texture2D> white, black;
	ComPtr<ID3D11Query> query;
	UINT width = 0, height = 0, present_flags = 0;
	bool ready = false, failed = false, pending = false, in_frame = false, has_sample = false;
	Sample sample = {};
	std::shared_ptr<Job> job;
	double gpu_wait = 0, first = 0, interval = 0;
	uint64_t frames = 0;
	bool recording = false;
	std::vector<Sample> window, record;
};
std::unordered_map<rs::swapchain *, State> g_states;
thread_local rs::swapchain *t_current = nullptr;

// ---------------------------------------------------------------- statistics
void print_stats(std::vector<Sample> &s)
{
	std::vector<double> a, b;
	for (size_t i = 0; i + 1 < s.size(); ++i)
		if (s[i].second != 0)
			a.push_back(s[i].second - s[i].first), b.push_back(s[i + 1].first - s[i].second);
	const double span = s.back().first - s.front().first;
	const double fps = span > 0 ? 1000.0 * double(s.size() - 1) / span : 0;
	double gpu = 0;
	for (const Sample &x : s) gpu += x.gpu_wait;
	gpu /= double(s.size());
	if (a.empty())
		INFO("base %.1f fps, frame gen off", fps);
	else
	{
		const auto pct = [](std::vector<double> &v, double p) { std::sort(v.begin(), v.end()); return v[size_t(p * double(v.size() - 1))]; };
		INFO("base %.1f fps | first->second median %.2f p99 %.2f ms | second->first median %.2f p99 %.2f ms | gpu wait %.2f ms",
			fps, pct(a, .5), pct(a, .99), pct(b, .5), pct(b, .99), gpu);
		if (g_counts.frames > 0)
			INFO("  second image: %d by worker, %d by game, %d dropped | game touches the back buffer after %.2f ms",
				g_counts.worker, g_counts.game, g_counts.dropped, g_counts.touch / g_counts.frames);
	}
	g_counts = {};
	s.clear();
}

void write_csv(std::vector<Sample> &s)
{
	wchar_t path[MAX_PATH];
	GetModuleFileNameW(g_module, path, MAX_PATH);
	std::wstring file(path);
	file = file.substr(0, file.find_last_of(L'\\') + 1) + L"dx9fg-" + std::to_wstring(GetTickCount64()) + L".csv";
	FILE *f = nullptr;
	if (_wfopen_s(&f, file.c_str(), L"w") == 0)
	{
		fprintf(f, "gpu_wait_ms,first_ms,second_ms,wait_overshoot_ms,second_present_ms\n");
		const double t0 = s.front().first;
		for (const Sample &x : s)
			fprintf(f, "%.4f,%.4f,%.4f,%.4f,%.4f\n", x.gpu_wait, x.first - t0, x.second != 0 ? x.second - t0 : -1.0, x.start - x.due, x.second - x.start);
		fclose(f);
		INFO("CSV written (%zu frames)", s.size());
	}
	else
		FAIL("could not write the CSV");
	s.clear();
}

// F7: previous, generated and newest image as .bmp, to look at artifacts calmly.
void dump_image(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *texture, const wchar_t *name)
{
	D3D11_TEXTURE2D_DESC d;
	texture->GetDesc(&d);
	const bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS, bgra = d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
	d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> copy;
	D3D11_MAPPED_SUBRESOURCE m;
	if ((!rgba && !bgra) || FAILED(device->CreateTexture2D(&d, nullptr, &copy)))
		return FAIL("cannot save this back buffer format");
	context->CopyResource(copy.Get(), texture);
	if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m)))
		return;
	std::vector<uint32_t> px(size_t(d.Width) * d.Height);
	for (UINT y = 0; y < d.Height; ++y)
		for (UINT x = 0; x < d.Width; ++x)
		{
			const uint32_t v = reinterpret_cast<const uint32_t *>(static_cast<const char *>(m.pData) + size_t(y) * m.RowPitch)[x];
			px[size_t(y) * d.Width + x] = 0xFF000000 | (rgba ? (v & 0xFF00) | (v & 0xFF) << 16 | (v >> 16 & 0xFF) : v & 0xFFFFFF);
		}
	context->Unmap(copy.Get(), 0);
	BITMAPINFOHEADER bi = { sizeof(bi), LONG(d.Width), -LONG(d.Height), 1, 32, BI_RGB };
	BITMAPFILEHEADER bf = { 0x4D42, DWORD(sizeof(bf) + sizeof(bi) + px.size() * 4), 0, 0, sizeof(bf) + sizeof(bi) };
	wchar_t path[MAX_PATH];
	GetModuleFileNameW(g_module, path, MAX_PATH);
	std::wstring file(path);
	file = file.substr(0, file.find_last_of(L'\\') + 1) + L"dx9fg-" + name + L".bmp";
	FILE *f = nullptr;
	if (_wfopen_s(&f, file.c_str(), L"wb") != 0)
		return FAIL("could not write the image");
	fwrite(&bf, sizeof(bf), 1, f), fwrite(&bi, sizeof(bi), 1, f), fwrite(px.data(), 4, px.size(), f);
	fclose(f);
}

void add_sample(State &st, const Sample &x)
{
	st.window.push_back(x);
	if (st.window.size() >= 300)
		print_stats(st.window);
	if (st.recording)
	{
		st.record.push_back(x);
		if (st.record.size() >= kRecordFrames)
			st.recording = false, write_csv(st.record);
	}
}

// ---------------------------------------------------------------- D3D11 resources
bool prepare(State &st, ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *back)
{
	if (st.ready)
		return true;
	D3D11_TEXTURE2D_DESC d;
	back->GetDesc(&d);
	if (d.SampleDesc.Count != 1)
	{
		FAIL("multisampled back buffer is not supported");
		return false;
	}
	st.ready = true;
	st.width = d.Width, st.height = d.Height;
	d.Usage = D3D11_USAGE_DEFAULT;
	d.CPUAccessFlags = d.MiscFlags = 0;
	const D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
	if (!st.fg.init(device, d.Width, d.Height, d.Format) || FAILED(device->CreateQuery(&qd, &st.query)))
	{
		FAIL("could not create D3D11 resources (%ux%u, format %d)", d.Width, d.Height, int(d.Format));
		return false;
	}
	// Marker squares; optional, so failures are ignored.
	d.Width = d.Height = 48;
	d.BindFlags = D3D11_BIND_RENDER_TARGET;
	const auto square = [&](ComPtr<ID3D11Texture2D> &tex, float v) {
		ComPtr<ID3D11RenderTargetView> rtv;
		const float c[4] = { v, v, v, 1 };
		if (SUCCEEDED(device->CreateTexture2D(&d, nullptr, &tex)) && SUCCEEDED(device->CreateRenderTargetView(tex.Get(), nullptr, &rtv)))
			context->ClearRenderTargetView(rtv.Get(), c);
		else
			tex.Reset();
	};
	square(st.white, 1), square(st.black, 0);

	ComPtr<IDXGIDevice1> dxgi;
	UINT latency = 0;
	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))))
	{
		dxgi->GetMaximumFrameLatency(&latency);
		if (g_latency != 0)
			dxgi->SetMaximumFrameLatency(g_latency);
	}
	INFO("frame latency was %u, config %u", latency, g_latency);
	DXGI_SWAP_CHAIN_DESC sd;
	st.swapchain->GetDesc(&sd);
	st.present_flags = (sd.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) ? DXGI_PRESENT_ALLOW_TEARING : 0;
	INFO("ready: %ux%u, format %d, swap effect %d, buffers %u, flags 0x%x, windowed %d", st.width, st.height,
		int(sd.BufferDesc.Format), int(sd.SwapEffect), sd.BufferCount, sd.Flags, sd.Windowed);
	return true;
}

// Left square is white in the first image, right square in the second. Even pacing = equally bright squares.
void draw_marker(ID3D11DeviceContext *context, ID3D11Texture2D *back, ID3D11Texture2D *left, ID3D11Texture2D *right)
{
	D3D11_TEXTURE2D_DESC d;
	back->GetDesc(&d);
	if (!g_marker || left == nullptr || right == nullptr || d.Width < 160 || d.Height < 80)
		return;
	context->CopySubresourceRegion(back, 0, 16, 16, 0, left, 0, nullptr);
	context->CopySubresourceRegion(back, 0, 80, 16, 0, right, 0, nullptr);
}

bool get_back(State &st, ComPtr<ID3D11Texture2D> &back, ComPtr<ID3D11Device> &device, ComPtr<ID3D11DeviceContext> &context)
{
	if (FAILED(st.swapchain->GetBuffer(0, IID_PPV_ARGS(&back))))
		return false;
	back->GetDevice(&device);
	device->GetImmediateContext(&context);
	return true;
}

// ---------------------------------------------------------------- the second image
void show(Job &job)
{
	job.start = now_ms();
	{
		ComPtr<ID3D11Texture2D> back;
		if (FAILED(job.hr = job.swapchain->GetBuffer(0, IID_PPV_ARGS(&back))))
			return;
		job.context->CopyResource(back.Get(), job.image.Get());
		draw_marker(job.context.Get(), back.Get(), job.black.Get(), job.white.Get());
	}
	// This is the original swap chain, so the call does not come back to ReShade or to us.
	job.hr = job.swapchain->Present(0, job.flags);
	job.second = now_ms();
}

std::shared_ptr<Job> current_job()
{
	const std::lock_guard<std::mutex> guard(g_job_mutex);
	return g_job;
}

DWORD WINAPI worker(void *)
{
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
	while (WaitForSingleObject(g_wake, INFINITE) == WAIT_OBJECT_0 && !g_stop)
	{
		const std::shared_ptr<Job> job = current_job();
		if (job == nullptr || job->state != Job::queued)
			continue;
		wait_until(job->due);
		job->lock->Enter();
		if (job->take())
		{
			job->by_worker = true;
			show(*job);
		}
		job->lock->Leave();
	}
	// We hold a reference on this DLL, so that ReShade cannot unload it under our feet.
	FreeLibraryAndExitThread(g_module, 0);
}

bool start_worker()
{
	if (g_thread != nullptr)
		return true;
	HMODULE self = nullptr;
	g_stop = false;
	if (g_wake == nullptr)
		g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	if (g_wake == nullptr || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &self))
		return false;
	g_thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
	if (g_thread == nullptr)
		FreeLibrary(self);
	return g_thread != nullptr;
}

void stop_worker()
{
	if (g_thread == nullptr)
		return;
	g_stop = true;
	SetEvent(g_wake);
	WaitForSingleObject(g_thread, 200); // not for ever: this may run while the process shuts down
	CloseHandle(g_thread);
	g_thread = nullptr;
}

// Game side: make sure the second image is on its way. Returns after it was shown, by whoever.
void settle(Job &job)
{
	if (job.take())
	{
		wait_until(job.due);
		show(job);
	}
	else
		job.lock->Enter(), job.lock->Leave(); // the worker is at it: wait until it lets go
	g_waiting = false;
}

// The game is about to use this resource. Back buffer? Then the second image has to go first.
bool touch(ID3D11Resource *resource)
{
	if (resource == nullptr || resource != g_back)
		return false;
	if (g_touch == 0)
		g_touch = now_ms();
	if (!g_waiting)
		return false;
	if (const std::shared_ptr<Job> job = current_job())
		settle(*job);
	return true;
}

bool touch_view(rs::resource_view view)
{
	if (view.handle == 0 || !g_async)
		return false;
	ComPtr<ID3D11Resource> resource;
	reinterpret_cast<ID3D11View *>(view.handle)->GetResource(&resource);
	return touch(resource.Get());
}

bool is_d3d11(rs::command_list *list) { return list->get_device()->get_api() == rs::device_api::d3d11; }

void on_bind_targets(rs::command_list *list, uint32_t count, const rs::resource_view *views, rs::resource_view depth)
{
	if (!is_d3d11(list))
		return;
	bool hit = false;
	for (uint32_t i = 0; i < count; ++i)
		hit |= touch_view(views[i]);
	if (hit) // this event comes after the call, and Present unbinds the back buffer: bind again
		list->bind_render_targets_and_depth_stencil(count, views, depth);
}

bool on_clear(rs::command_list *list, rs::resource_view view, const float[4], uint32_t, const rs::rect *)
{
	if (is_d3d11(list))
		touch_view(view);
	return false;
}

bool on_copy(rs::command_list *list, rs::resource, rs::resource dest)
{
	if (is_d3d11(list) && g_async)
		touch(reinterpret_cast<ID3D11Resource *>(dest.handle));
	return false;
}

bool on_copy_region(rs::command_list *list, rs::resource source, uint32_t, const rs::subresource_box *, rs::resource dest, uint32_t, const rs::subresource_box *, rs::filter_mode)
{
	return on_copy(list, source, dest);
}

bool on_resolve(rs::command_list *list, rs::resource source, uint32_t, const rs::subresource_box *, rs::resource dest, uint32_t, uint32_t, uint32_t, uint32_t, rs::format)
{
	return on_copy(list, source, dest);
}

// ---------------------------------------------------------------- events
bool on_create_swapchain(rs::device_api api, rs::swapchain_desc &desc, void *)
{
	if (api != rs::device_api::d3d11)
		return false;
	desc.sync_interval = 0; // vsync would pace every present to a vblank
	if (desc.present_mode == DXGI_SWAP_EFFECT_FLIP_DISCARD || desc.present_mode == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL)
	{
		desc.present_flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
		desc.back_buffer_count = (std::max)(desc.back_buffer_count, g_buffers);
	}
	return true;
}

void on_destroy_swapchain(rs::swapchain *swapchain, bool)
{
	const auto it = g_states.find(swapchain);
	if (it != g_states.end())
	{
		if (const std::shared_ptr<Job> job = it->second.job)
			if (!job->take())
				job->lock->Enter(), job->lock->Leave();
		{
			const std::lock_guard<std::mutex> guard(g_job_mutex);
			g_job.reset();
		}
		g_waiting = false;
		g_back = nullptr;
		stop_worker();
		g_states.erase(it);
	}
	if (t_current == swapchain)
		t_current = nullptr;
}

// Start of the game's Present, under ReShade's lock: nothing here may wait for the worker.
void on_present(rs::command_queue *, rs::swapchain *swapchain, const rs::rect *, const rs::rect *, uint32_t, const rs::rect *)
{
	t_current = swapchain->get_device()->get_api() == rs::device_api::d3d11 ? swapchain : nullptr;
	const auto it = g_states.find(swapchain);
	if (it == g_states.end())
		return;
	State &st = it->second;
	const std::shared_ptr<Job> job = std::move(st.job);
	st.job.reset();
	g_waiting = false;
	if (job != nullptr)
	{
		const bool dropped = job->take(); // the back buffer already holds the next frame: too late
		(dropped ? g_counts.dropped : job->by_worker ? g_counts.worker : g_counts.game) += 1;
		g_counts.frames += 1;
		g_counts.touch += (g_touch != 0 ? g_touch.load() : now_ms()) - job->first;
		st.sample.second = job->second, st.sample.due = job->due, st.sample.start = job->start;
		if (FAILED(job->hr))
		{
			st.failed = true;
			FAIL("extra Present failed with 0x%08lx, frame gen stopped", job->hr);
		}
	}
	if (st.has_sample)
		add_sample(st, st.sample);
	st.has_sample = false;
}

// Runs after ReShade effects and overlay, right before the game's Present.
void on_reshade_present(rs::effect_runtime *runtime)
{
	if (t_current == nullptr)
		return;
	State &st = g_states[t_current];
	if (st.swapchain == nullptr)
		st.swapchain = reinterpret_cast<IDXGISwapChain *>(t_current->get_native());

	if (runtime->is_key_pressed(VK_F9))
	{
		g_enabled = !g_enabled;
		st.window.clear();
		st.fg.reset();
		INFO("frame gen %s", g_enabled ? "on" : "off");
	}
	if (runtime->is_key_pressed(VK_F8))
	{
		g_async = !g_async;
		st.window.clear();
		g_counts = {};
		INFO("worker thread %s", g_async ? "on" : "off");
	}
	if (runtime->is_key_pressed(VK_F10))
		g_marker = !g_marker;
	if ((runtime->is_key_pressed(VK_F11) || (g_auto_record != 0 && st.frames == 300)) && !st.recording)
		st.record.clear(), st.record.reserve(kRecordFrames), st.recording = true;
	++st.frames;

	st.pending = false;
	st.gpu_wait = 0;
	st.in_frame = true;

	const double target = g_base_fps > 0 ? 1000.0 / double(g_base_fps) : 0;
	const HWND window = static_cast<HWND>(runtime->get_hwnd());
	ComPtr<ID3D11Texture2D> back;
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	if (g_enabled && !st.failed && !IsIconic(window) && get_back(st, back, device, context))
	{
		if (!prepare(st, device.Get(), context.Get(), back.Get()))
			st.failed = true;
		else
		{
			st.fg.push(context.Get(), back.Get());
			if (g_interpolate)
				if (ID3D11Texture2D *image = st.fg.generate(context.Get()))
				{
					if (runtime->is_key_pressed(VK_F7) || (g_auto_record != 0 && st.frames == 290))
					{
						dump_image(device.Get(), context.Get(), st.fg.previous(), L"1-previous");
						dump_image(device.Get(), context.Get(), image, L"2-generated");
						dump_image(device.Get(), context.Get(), st.fg.newest(), L"3-newest");
						INFO("images saved");
					}
					context->CopyResource(back.Get(), image);
				}
			draw_marker(context.Get(), back.Get(), st.white.Get(), st.black.Get());
			context->End(st.query.Get());
			const double start = now_ms();
			while (context->GetData(st.query.Get(), nullptr, 0, 0) == S_FALSE && now_ms() - start < 100.0)
				SwitchToThread();
			st.gpu_wait = now_ms() - start;
			st.pending = true;
		}
	}
	if (st.first != 0)
		wait_until((std::min)(st.first + target, now_ms() + 50.0));
}

// Runs after the game's Present. No ReShade lock is held here, so waiting is safe.
void on_finish_present(rs::command_queue *, rs::swapchain *swapchain)
{
	const auto it = g_states.find(swapchain);
	if (it == g_states.end() || !it->second.in_frame)
		return;
	State &st = it->second;
	st.in_frame = false;

	const double first = now_ms(), last = first - st.first;
	const double target = g_base_fps > 0 ? 1000.0 / double(g_base_fps) : 0;
	if (st.first != 0 && last < 100.0) // ignore loading hitches
		st.interval = st.interval == 0 ? last : st.interval * 0.9 + last * 0.1;
	else
		st.fg.reset();
	st.first = first;

	st.sample = { st.gpu_wait, first, 0, 0, 0 };
	st.has_sample = true;
	if (!st.pending)
		return;
	st.pending = false;

	ComPtr<ID3D11Texture2D> back;
	ComPtr<ID3D11Device> device;
	const auto job = std::make_shared<Job>();
	if (!get_back(st, back, device, job->context) || FAILED(job->context.As(&job->lock)))
		return;
	BOOL fullscreen = FALSE;
	st.swapchain->GetFullscreenState(&fullscreen, nullptr);
	job->swapchain = st.swapchain;
	job->image = st.fg.newest(), job->white = st.white, job->black = st.black;
	job->flags = fullscreen ? 0 : st.present_flags;
	job->first = first;
	job->due = first + (std::min)((std::max)(target, st.interval), 50.0) * 0.5;
	st.job = job;
	g_back = back.Get();
	g_touch = 0;
	if (!g_async || fullscreen || !start_worker())
	{
		settle(*job);
		return;
	}
	// ReShade restores this flag after its own work, so it has to be set out here.
	if (!job->lock->GetMultithreadProtected())
		job->lock->SetMultithreadProtected(TRUE);
	{
		const std::lock_guard<std::mutex> guard(g_job_mutex);
		g_job = job;
	}
	g_waiting = true;
	SetEvent(g_wake);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		if (!reshade::register_addon(module))
			return FALSE;
		g_module = module;
		reshade::get_config_value(nullptr, "DX9FG", "Enabled", g_enabled);
		reshade::get_config_value(nullptr, "DX9FG", "Async", g_async);
		reshade::get_config_value(nullptr, "DX9FG", "Marker", g_marker);
		reshade::get_config_value(nullptr, "DX9FG", "Interpolate", g_interpolate);
		reshade::get_config_value(nullptr, "DX9FG", "BaseFps", g_base_fps);
		reshade::get_config_value(nullptr, "DX9FG", "Buffers", g_buffers);
		reshade::get_config_value(nullptr, "DX9FG", "FrameLatency", g_latency);
		reshade::get_config_value(nullptr, "DX9FG", "AutoRecord", g_auto_record);
		reshade::register_event<reshade::addon_event::create_swapchain>(on_create_swapchain);
		reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(on_bind_targets);
		reshade::register_event<reshade::addon_event::clear_render_target_view>(on_clear);
		reshade::register_event<reshade::addon_event::copy_resource>(on_copy);
		reshade::register_event<reshade::addon_event::copy_texture_region>(on_copy_region);
		reshade::register_event<reshade::addon_event::resolve_texture_region>(on_resolve);
		reshade::register_event<reshade::addon_event::destroy_swapchain>(on_destroy_swapchain);
		reshade::register_event<reshade::addon_event::present>(on_present);
		reshade::register_event<reshade::addon_event::reshade_present>(on_reshade_present);
		reshade::register_event<reshade::addon_event::finish_present>(on_finish_present);
	}
	else if (reason == DLL_PROCESS_DETACH)
		reshade::unregister_addon(module);
	return TRUE;
}
