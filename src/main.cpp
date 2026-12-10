// dx9-framegen: the ReShade add-on. Shows 1-3 interpolated frames before every real one (2x-4x), evenly spaced.
//
// The pacing idea, for N = Multiplier:
//   reshade_present  (before the game's Present): save the real frame, make the N-1 in-between frames, WAIT FOR THE GPU,
//                    hold to the base fps slot.
//   game's Present   -> first image  (the first in-between frame)
//   finish_present   (after it): hand the rest to a worker thread, which shows them 1/N, 2/N ... of a period later,
//                    the real frame last. The game meanwhile works on its next frame. See Job for the rules.
// Waiting for the GPU first matters: otherwise the first image reaches the screen late and the second on time.
//
// Low latency (LowLatency=1): with a frame limit, the game would finish its frame early and then wait for its slot, so
// what it shows is already old. Instead the wait happens after Present, before the game starts its next frame: it starts
// as late as it can and still makes its slot (NVIDIA Reflex works on the same idea). How long a frame takes is learned.
#include <imgui.h> // only the header: ReShade has ImGui inside and lends us its functions
#include <reshade.hpp>
#include <d3d11_4.h>
#include <dxgi1_5.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include "fg.h"
#include "label.h"
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace rs = reshade::api;

extern "C" __declspec(dllexport) const char *NAME = "InBetween";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "InBetween: frame generation for old games, 2x to 4x. Settings in the InBetween tab. Keys (changeable in the launcher): F9 on/off, F8 multiplier, F10 pacing marker.";

namespace {

// ---------------------------------------------------------------- settings written back (ReShade saves the file)
template <class T> void save(const char *key, const T &value) { reshade::set_config_value(nullptr, "DX9FG", key, value); }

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
uint32_t g_parts = 2;     // Multiplier: frames on the screen per real frame, 2..4
double g_label_base = 0; // last known base fps, for the label
double g_age = 0;        // smoothed: game starts a frame -> its first image, for the menu
bool g_low_latency = true;
int g_overlay = 1;        // Overlay: the label in the game. 0 = never, 1 = for a few seconds at start and after the key, 2 = always
// Keys, as Windows virtual-key codes: KeyToggle, KeyMarker, KeyWorker, KeyRecord, KeyImages
// KeyWorker is for tests and has no key unless one is set.
uint32_t g_key_toggle = VK_F9, g_key_parts = VK_F8, g_key_marker = VK_F10, g_key_worker = 0, g_key_record = VK_F11, g_key_images = VK_F7;
bool g_menu = false; // ReShade lent us its ImGui: the InBetween tab exists
HMODULE g_module = nullptr;
constexpr size_t kRecordFrames = 600;

struct Sample { double gpu_wait, first, second, due, start, age; }; // second: when the real frame was shown (0 = not); due: when it should have been, start: when its wait ended; age: from the game starting the frame to its first image

// The images still to show after the game's Present, each waiting for its time: the other in-between frames, then the
// real one. Exactly one side takes each, by moving next from k to k+1:
//   worker: at its due time, and only while it holds the D3D11 lock;
//   game:   before it touches the back buffer, where our copy would destroy its picture. Then it waits and presents the
//           rest itself.
// What is left when the game calls Present is dropped. That runs under ReShade's hold of the D3D11 lock, so waiting for
// the worker there would deadlock; holding the lock also proves that the worker is not in the middle of an image.
struct Job
{
	static constexpr int kMax = 3;
	std::atomic<int> next = 0;
	int count = 0;
	IDXGISwapChain *swapchain = nullptr;
	ComPtr<ID3D11DeviceContext> context;
	ComPtr<ID3D11Multithread> lock;
	ComPtr<ID3D11Texture2D> image[kMax], white, black, label;
	double due[kMax] = {};
	UINT flags = 0;
	double first = 0, start = 0, second = 0; // of the real frame, the last image; second = 0: not shown
	double period = 0; // until the next real frame should come
	bool by_worker = false;
	HRESULT hr = S_OK;
	bool take(int k) { return next.compare_exchange_strong(k, k + 1); }
	int take_all() { return count - (std::min)(next.exchange(count), count); } // how many were left
};
std::mutex g_job_mutex;
std::shared_ptr<Job> g_job;
std::atomic<bool> g_waiting = false; // quick check: is there a job at all?
std::atomic<ID3D11Resource *> g_back = nullptr; // the back buffer, only for comparing
std::atomic<double> g_touch = 0; // when the game first touched it this frame
// How long the game works on after it got its back buffer back, until its next Present (smoothed).
std::atomic<double> g_settled = 0, g_work = 0;
std::atomic<double> g_blocked = 0; // time the game spent waiting for our images this frame: not its own work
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
	double resumed = 0, busy = 0, busy_dev = 0, back_off = 0; // when the game went on after Present; how long a frame takes it until its Present, and how much that varies
	UINT made = 0; // in-between frames made for this real one
	uint64_t frames = 0;
	bool recording = false;
	std::vector<Sample> window, record;
	ComPtr<ID3D11Texture2D> label; // null while hidden
	std::string label_text;
	double label_until = 0, label_made = 0;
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
	std::vector<double> age;
	for (const Sample &x : s)
	{
		gpu += x.gpu_wait;
		if (x.age > 0) age.push_back(x.age);
	}
	gpu /= double(s.size());
	const auto pct = [](std::vector<double> &v, double p) { std::sort(v.begin(), v.end()); return v.empty() ? 0.0 : v[size_t(p * double(v.size() - 1))]; };
	INFO("frame age (game starts the frame -> its first image) median %.2f p99 %.2f ms, low latency %s", pct(age, .5), pct(age, .99), g_low_latency ? "on" : "off");
	for (auto &x : g_states) if (g_low_latency) INFO("  low latency: frame takes %.2f +- %.2f ms, starts %.2f ms earlier after misses", x.second.busy, x.second.busy_dev, x.second.back_off);
	if (a.empty())
		INFO("base %.1f fps, frame gen off", fps);
	else
	{
		INFO("base %.1f fps | first->second median %.2f p99 %.2f ms | second->first median %.2f p99 %.2f ms | gpu wait %.2f ms",
			fps, pct(a, .5), pct(a, .99), pct(b, .5), pct(b, .99), gpu);
		if (g_counts.frames > 0)
			INFO("  last image: %d by worker, %d by game, %d dropped | game touches the back buffer after %.2f ms, works %.2f ms after it got it back",
				g_counts.worker, g_counts.game, g_counts.dropped, g_counts.touch / g_counts.frames, g_work.load());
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
		fprintf(f, "gpu_wait_ms,first_ms,second_ms,wait_overshoot_ms,second_present_ms,age_ms\n");
		const double t0 = s.front().first;
		for (const Sample &x : s)
			fprintf(f, "%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n", x.gpu_wait, x.first - t0, x.second != 0 ? x.second - t0 : -1.0, x.start - x.due, x.second - x.start, x.age);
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

// ---------------------------------------------------------------- the label
// Top right: top left is where ReShade says hello at start, and where the marker squares are.
void draw_label(ID3D11DeviceContext *context, ID3D11Texture2D *back, ID3D11Texture2D *box)
{
	if (box == nullptr)
		return;
	D3D11_TEXTURE2D_DESC b, l;
	back->GetDesc(&b), box->GetDesc(&l);
	if (l.Width + 32 <= b.Width)
		context->CopySubresourceRegion(back, 0, b.Width - l.Width - 16, 16, 0, box, 0, nullptr);
}

// Decides whether the label shows and what it says; makes a new texture when the text changes (at most twice a second).
void update_label(State &st, ID3D11Device *device, ID3D11Texture2D *back)
{
	const double now = now_ms();
	if (g_overlay == 0 || (g_overlay == 1 && now > st.label_until))
	{
		st.label.Reset(), st.label_text.clear();
		return;
	}
	if (st.label && now - st.label_made < 500)
		return;
	// A game may have more than one swap chain; the frame rate is the same for all of them.
	if (st.interval > 0)
		g_label_base = 1000.0 / st.interval;
	const double base = g_label_base;
	const bool on = g_enabled && !st.failed;
	const UINT parts = on ? (g_interpolate ? g_parts : 2) : 1;
	char numbers[64];
	if (base <= 0)
		numbers[0] = 0;
	else if (on)
		snprintf(numbers, sizeof(numbers), "  %ux  %.0f > %.0f FPS", parts, base, base * parts);
	else
		snprintf(numbers, sizeof(numbers), "  %.0f FPS", base);
	const std::string text = std::string(on ? "ON" : "OFF") + numbers;
	st.label_made = now;
	if (text == st.label_text && st.label)
		return;
	D3D11_TEXTURE2D_DESC d;
	back->GetDesc(&d);
	const UINT scale = (std::max)(2u, (d.Height + 239) / 360); // 1080p: 3, 720p: 2
	st.label = label::make(device, back, { { "INBETWEEN  ", 0xFFFFFF }, { on ? "ON" : "OFF", on ? 0x4CD98Au : 0xFF8A80u }, { numbers, 0xC9D2DE } }, scale);
	st.label_text = text;
}

bool get_back(State &st, ComPtr<ID3D11Texture2D> &back, ComPtr<ID3D11Device> &device, ComPtr<ID3D11DeviceContext> &context)
{
	if (FAILED(st.swapchain->GetBuffer(0, IID_PPV_ARGS(&back))))
		return false;
	back->GetDevice(&device);
	device->GetImmediateContext(&context);
	return true;
}

// ---------------------------------------------------------------- the images after the first
void show(Job &job, int k)
{
	const bool real = k == job.count - 1;
	if (real)
		job.start = now_ms();
	{
		ComPtr<ID3D11Texture2D> back;
		if (FAILED(job.hr = job.swapchain->GetBuffer(0, IID_PPV_ARGS(&back))))
			return;
		job.context->CopyResource(back.Get(), job.image[k].Get());
		draw_marker(job.context.Get(), back.Get(), job.black.Get(), real ? job.white.Get() : job.black.Get());
		draw_label(job.context.Get(), back.Get(), job.label.Get());
	}
	// This is the original swap chain, so the call does not come back to ReShade or to us.
	job.hr = job.swapchain->Present(0, job.flags);
	if (real)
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
		if (job == nullptr)
			continue;
		for (int k = job->next; k < job->count && !g_stop; ++k)
		{
			wait_until(job->due[k]);
			job->lock->Enter();
			const bool mine = job->take(k);
			if (mine)
				job->by_worker = true, show(*job, k);
			job->lock->Leave();
			if (!mine)
				break; // the game took over
		}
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

// Game side: make sure all images are on their way. Returns after they were shown, by whoever.
// hurry: the game wants its back buffer now. The game still needs g_work for the rest of its frame, so we must be done
// by the deadline, or the base fps drops. In-between frames due later are skipped, and the real frame comes at the
// deadline at the latest: fewer or unevenly spaced images, but the base fps holds. Without hurry (no worker) every
// image keeps its time.
void settle(Job &job, bool hurry)
{
	const double entered = now_ms();
	const double deadline = job.first + job.period + 0.5 - g_work;
	for (int k; (k = job.next) < job.count;)
		if (job.take(k))
		{
			job.by_worker = false;
			const int last = job.count - 1;
			if (hurry && k < last && job.due[k] > deadline)
			{
				job.take_all(); // the frames from k on are skipped
				job.due[last] = job.due[k];
				k = last;
			}
			if (hurry && k == last)
				job.due[k] = (std::min)(job.due[k], deadline);
			wait_until(job.due[k]);
			show(job, k);
		}
		else
			job.lock->Enter(), job.lock->Leave(); // the worker is at it: wait until it lets go
	g_waiting = false;
	if (hurry)
	{
		g_settled = now_ms();
		g_blocked = g_blocked + (g_settled - entered);
	}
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
		settle(*job, true);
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
		{
			job->take_all(); // then wait until the worker lets go of an image it may be showing
			job->lock->Enter(), job->lock->Leave();
		}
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
		const bool dropped = job->take_all() > 0; // the back buffer already holds the next frame: too late
		(dropped ? g_counts.dropped : job->by_worker ? g_counts.worker : g_counts.game) += 1;
		g_counts.frames += 1;
		g_counts.touch += (g_touch != 0 ? g_touch.load() : now_ms()) - job->first;
		st.sample.second = job->second, st.sample.due = job->due[job->count - 1], st.sample.start = job->start;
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

	if (const double settled = g_settled.exchange(0); settled != 0)
	{
		const double work = (std::min)(now_ms() - settled, 50.0);
		g_work = g_work == 0 ? work : g_work * 0.8 + work * 0.2;
	}

	const auto pressed = [&](uint32_t key) { return key != 0 && runtime->is_key_pressed(int(key)); };
	if (st.frames == 0)
		st.label_until = now_ms() + 6000; // say hello: the player sees that it is there
	if (pressed(g_key_toggle))
	{
		g_enabled = !g_enabled;
		save("Enabled", g_enabled);
		st.label_until = now_ms() + 3000;
		st.label_made = 0;
		st.window.clear();
		st.fg.reset();
		INFO("frame gen %s", g_enabled ? "on" : "off");
	}
	if (pressed(g_key_worker))
	{
		g_async = !g_async;
		st.window.clear();
		g_counts = {};
		INFO("worker thread %s", g_async ? "on" : "off");
	}
	if (pressed(g_key_parts))
	{
		g_parts = g_parts >= 4 ? 2 : g_parts + 1;
		save("Multiplier", g_parts);
		st.window.clear();
		st.label_until = now_ms() + 3000;
		st.label_made = 0;
		INFO("%ux frame generation", g_parts);
	}
	if (pressed(g_key_marker))
		g_marker = !g_marker;
	if ((pressed(g_key_record) || (g_auto_record != 0 && st.frames == 300)) && !st.recording)
		st.record.clear(), st.record.reserve(kRecordFrames), st.recording = true;
	++st.frames;

	st.pending = false;
	st.made = 0;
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
			st.made = g_interpolate ? st.fg.generate(context.Get(), g_parts) : 0;
			if (st.made > 0)
				if (ID3D11Texture2D *image = st.fg.output(0))
				{
					if (pressed(g_key_images) || (g_auto_record != 0 && st.frames == 290))
					{
						dump_image(device.Get(), context.Get(), st.fg.previous(), L"1-previous");
						dump_image(device.Get(), context.Get(), image, L"2-generated");
						dump_image(device.Get(), context.Get(), st.fg.newest(), L"3-newest");
						INFO("images saved");
					}
					context->CopyResource(back.Get(), image);
				}
			draw_marker(context.Get(), back.Get(), st.white.Get(), st.black.Get());
			update_label(st, device.Get(), back.Get());
			draw_label(context.Get(), back.Get(), st.label.Get());
			context->End(st.query.Get());
			const double start = now_ms();
			while (context->GetData(st.query.Get(), nullptr, 0, 0) == S_FALSE && now_ms() - start < 100.0)
				SwitchToThread();
			st.gpu_wait = now_ms() - start;
			st.pending = true;
		}
	}
	else if (!IsIconic(window) && get_back(st, back, device, context)) // frame gen off: the label still tells so
	{
		update_label(st, device.Get(), back.Get());
		draw_label(context.Get(), back.Get(), st.label.Get());
	}
	if (st.resumed != 0)
	{
		const double busy = (std::max)(now_ms() - st.resumed - g_blocked.exchange(0), 0.0);
		if (busy < 100.0) // not a loading hitch
		{
			st.busy_dev = st.busy == 0 ? busy * 0.25 : st.busy_dev * 0.9 + std::abs(busy - st.busy) * 0.1;
			st.busy = st.busy == 0 ? busy : st.busy * 0.9 + busy * 0.1;
		}
	}
	// Low latency learns from its misses: a frame that comes after its slot makes the next ones start a millisecond
	// earlier; frames on time win it back slowly. The guess from busy is only the starting point.
	if (g_low_latency && st.first != 0 && target > 0)
		st.back_off = now_ms() > st.first + target + 0.25 ? (std::min)(st.back_off + 1.0, target) : (std::max)(st.back_off - 0.05, 0.0);
	if (st.first != 0)
		wait_until((std::min)(st.first + target, now_ms() + 50.0));
}

// After the game's Present: the images that follow the first one.
void after_present(State &st)
{
	const double first = now_ms(), last = first - st.first;
	const double target = g_base_fps > 0 ? 1000.0 / double(g_base_fps) : 0;
	if (st.first != 0 && last < 100.0) // ignore loading hitches
		st.interval = st.interval == 0 ? last : st.interval * 0.9 + last * 0.1;
	else
		st.fg.reset();
	st.first = first;

	st.sample = { st.gpu_wait, first, 0, 0, 0, st.resumed != 0 ? first - st.resumed : 0 };
	if (st.sample.age > 0 && st.sample.age < 200)
		g_age = g_age == 0 ? st.sample.age : g_age * 0.95 + st.sample.age * 0.05;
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
	// With frame repeats only (Interpolate=0, or no frame before) the real frame is shown again, as in 2x.
	const int parts = st.made > 0 ? int(st.made) + 1 : 2;
	const double period = (std::min)((std::max)(target, st.interval), 50.0);
	for (int k = 1; k < parts; ++k)
		job->image[k - 1] = k + 1 < parts ? st.fg.output(UINT(k)) : st.fg.newest(), job->due[k - 1] = first + period * k / parts;
	job->count = parts - 1;
	job->white = st.white, job->black = st.black, job->label = st.label;
	job->flags = fullscreen ? 0 : st.present_flags;
	job->first = first;
	job->period = target > 0 ? target : period; // the next real frame is due at the base fps, not later
	st.job = job;
	g_back = back.Get();
	g_touch = 0;
	if (!g_async || fullscreen || !start_worker())
	{
		settle(*job, false);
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

// Runs after the game's Present. No ReShade lock is held here, so waiting is safe.
void on_finish_present(rs::command_queue *, rs::swapchain *swapchain)
{
	const auto it = g_states.find(swapchain);
	if (it == g_states.end() || !it->second.in_frame)
		return;
	State &st = it->second;
	st.in_frame = false;
	after_present(st);
	// Low latency: let the game start its next frame so late that it just makes its slot. A safety margin of twice the
	// usual variation plus a millisecond; if a frame still runs late it is merely as late as without this.
	const double target = g_base_fps > 0 ? 1000.0 / double(g_base_fps) : 0;
	if (g_low_latency && target > 0 && st.busy > 0)
		wait_until((std::min)(st.first + target - st.busy - 2 * st.busy_dev - 1.0 - st.back_off, now_ms() + target));
	st.resumed = now_ms();
}

// ---------------------------------------------------------------- the InBetween tab in ReShade's menu
int refresh_rate(HWND window)
{
	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	DEVMODEW dm = {};
	dm.dmSize = sizeof(dm);
	if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm))
		return dm.dmDisplayFrequency > 1 ? int(dm.dmDisplayFrequency) : 0;
	return 0;
}

std::string key_name(uint32_t vk)
{
	if (vk == 0) return "-";
	if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
	char name[64] = {};
	const LONG scan = LONG(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
	return GetKeyNameTextA(scan, name, sizeof(name)) > 0 ? name : "0x" + std::to_string(vk);
}

void restart_all()
{
	for (auto &s : g_states)
		s.second.fg.reset(), s.second.window.clear(), s.second.label_until = now_ms() + 3000, s.second.label_made = 0;
}

void draw_menu(rs::effect_runtime *runtime)
{
	static const bool tr = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH;
	const auto L = [](const char *en, const char *turkish) { return tr ? turkish : en; };
	const ImVec4 muted(0.62f, 0.67f, 0.74f, 1), warn(0.95f, 0.76f, 0.31f, 1), good(0.30f, 0.85f, 0.54f, 1);

	bool on = g_enabled;
	if (ImGui::Checkbox(L("Frame generation", "Kare üretimi"), &on))
		g_enabled = on, save("Enabled", on), restart_all();
	ImGui::SameLine();
	ImGui::TextColored(muted, L("(key %s)", "(tuş %s)"), key_name(g_key_toggle).c_str());

	ImGui::Text(L("Multiplier", "Çarpan"));
	for (int n = 2; n <= 4; ++n)
	{
		ImGui::SameLine();
		char label[8];
		snprintf(label, sizeof(label), "%dx", n);
		if (ImGui::RadioButton(label, int(g_parts) == n) && int(g_parts) != n)
			g_parts = uint32_t(n), save("Multiplier", g_parts), restart_all();
	}
	ImGui::SameLine();
	ImGui::TextColored(muted, L("(key %s)", "(tuş %s)"), key_name(g_key_parts).c_str());

	int fps = int(g_base_fps + 0.5f);
	if (ImGui::SliderInt(L("Base frame rate", "Taban kare hızı"), &fps, 0, 240, fps == 0 ? L("no limit", "sınırsız") : "%d fps", 0))
		g_base_fps = float(fps);
	if (ImGui::IsItemDeactivatedAfterEdit())
		save("BaseFps", fps);

	const int hz = refresh_rate(static_cast<HWND>(runtime->get_hwnd()));
	const UINT parts = g_interpolate ? g_parts : 2;
	if (fps > 0)
	{
		const bool over = hz > 0 && fps * int(parts) > hz + 1;
		ImGui::TextColored(over ? warn : muted, over ? L("%d fps on the screen: more than it shows (%d Hz)", "Ekrana %d fps: gösterebileceğinden fazla (%d Hz)")
			: L("%d fps on the screen (%d Hz)", "Ekrana %d fps (%d Hz)"), fps * int(parts), hz);
	}
	if (hz >= 50)
	{
		const int best = (std::max)(2, (std::min)(4, hz / 55)), rate = hz / best;
		if (best != int(g_parts) || rate != fps)
		{
			char label[96];
			snprintf(label, sizeof(label), L("Set for my screen (%dx, %d fps)", "Ekranıma göre ayarla (%dx, %d fps)"), best, rate);
			if (ImGui::Button(label, ImVec2(0, 0)))
				g_parts = uint32_t(best), g_base_fps = float(rate), save("Multiplier", g_parts), save("BaseFps", rate), restart_all();
		}
	}

	bool low = g_low_latency;
	if (ImGui::Checkbox(L("Low latency", "Düşük gecikme"), &low))
	{
		g_low_latency = low, save("LowLatency", low);
		for (auto &s : g_states) s.second.back_off = 0;
	}

	ImGui::Text(L("Label in the game", "Oyundaki gösterge"));
	const char *modes[3] = { L("never", "hiç"), L("a few seconds", "birkaç saniye"), L("always", "hep") };
	for (int m = 0; m < 3; ++m)
	{
		ImGui::SameLine();
		if (ImGui::RadioButton(modes[m], g_overlay == m) && g_overlay != m)
			g_overlay = m, save("Overlay", m), restart_all();
	}

	ImGui::SeparatorText(L("Now", "Şu an"));
	if (!g_enabled)
		ImGui::TextColored(muted, L("Off. %.0f fps.", "Kapalı. %.0f fps."), g_label_base);
	else if (g_label_base > 0)
	{
		ImGui::TextColored(good, L("%.0f fps -> %.0f fps on the screen", "%.0f fps -> ekrana %.0f fps"), g_label_base, g_label_base * parts);
		if (g_age > 0)
			ImGui::TextColored(muted, L("From the start of a frame to the screen: %.1f ms", "Karenin başından ekrana: %.1f ms"), g_age);
	}
	ImGui::TextColored(muted, L("Saved at once. Keys can be changed in the launcher.", "Hemen kaydedilir. Tuşlar launcher'dan değiştirilebilir."));
}

// Like reshade::register_addon, but the add-on also works if ReShade's ImGui does not match: then without the tab.
bool register_addon(HMODULE module)
{
	module = reshade::internal::get_current_module_handle(module); // the other ReShade calls find us by this handle
	const HMODULE reshade_module = reshade::internal::get_reshade_module_handle();
	if (reshade_module == nullptr)
		return false;
	const auto add = reinterpret_cast<bool (*)(void *, uint32_t)>(GetProcAddress(reshade_module, "ReShadeRegisterAddon"));
	if (add == nullptr || !add(module, RESHADE_API_VERSION))
		return false;
	const auto table = reinterpret_cast<const imgui_function_table *(*)(uint32_t)>(GetProcAddress(reshade_module, "ReShadeGetImGuiFunctionTable"));
	g_menu = table != nullptr && (imgui_function_table_instance() = table(IMGUI_VERSION_NUM)) != nullptr;
	return true;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		if (!register_addon(module))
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
		reshade::get_config_value(nullptr, "DX9FG", "Multiplier", g_parts);
		reshade::get_config_value(nullptr, "DX9FG", "Overlay", g_overlay);
		reshade::get_config_value(nullptr, "DX9FG", "LowLatency", g_low_latency);
		g_parts = (std::min)((std::max)(g_parts, 2u), 4u);
		reshade::get_config_value(nullptr, "DX9FG", "KeyToggle", g_key_toggle);
		reshade::get_config_value(nullptr, "DX9FG", "KeyMarker", g_key_marker);
		reshade::get_config_value(nullptr, "DX9FG", "KeyParts", g_key_parts);
		reshade::get_config_value(nullptr, "DX9FG", "KeyWorker", g_key_worker);
		reshade::get_config_value(nullptr, "DX9FG", "KeyRecord", g_key_record);
		reshade::get_config_value(nullptr, "DX9FG", "KeyImages", g_key_images);
		// A test key must not do something else as well: the player's keys win.
		for (uint32_t *k : { &g_key_worker, &g_key_record, &g_key_images })
			if (*k == g_key_toggle || *k == g_key_marker || *k == g_key_parts)
				*k = 0;
		INFO("%ux frame generation, keys: on/off %u, multiplier %u, marker %u%s", g_parts, g_key_toggle, g_key_parts, g_key_marker, g_menu ? "" : "; no menu tab (ReShade's ImGui differs)");
		if (g_menu)
			reshade::register_overlay("InBetween", draw_menu);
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
