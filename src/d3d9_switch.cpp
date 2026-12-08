// d3d9.dll placed next to the game. Launchers drawn with WPF or XNA also load it, and break under dgVoodoo.
// So: a launcher gets Windows' own d3d9.dll, the game gets dx9fg\D3D9.dll (dgVoodoo).
#include <windows.h>
#include <cwchar>

static HMODULE target()
{
	// Loaded on the first call, not in DllMain, where loading other DLLs is not safe.
	static const HMODULE module = [] {
		wchar_t exe[MAX_PATH] = {}, path[MAX_PATH + 32] = {};
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		wchar_t *name = wcsrchr(exe, 0x5C); // last backslash
		const bool launcher = name != nullptr && _wcsnicmp(name + 1, L"Launcher", 8) == 0;
		HMODULE m = nullptr;
		if (!launcher && name != nullptr)
		{
			name[1] = 0;
			swprintf_s(path, L"%sdx9fg%cD3D9.dll", exe, 0x5C);
			m = LoadLibraryW(path);
		}
		if (m == nullptr)
		{
			GetSystemDirectoryW(path, MAX_PATH); // SysWOW64 for a 32-bit process
			wcscat_s(path, L"/d3d9.dll");
			m = LoadLibraryW(path);
		}
		return m;
	}();
	return module;
}

// Jump straight to the real function: no need to know its arguments.
extern "C" FARPROC __cdecl find(const char *name) { return GetProcAddress(target(), name); }
#define FORWARD(NAME) \
	static const char s_##NAME[] = #NAME; \
	extern "C" __declspec(naked) void x_##NAME() { __asm { push offset s_##NAME } __asm { call find } __asm { add esp, 4 } __asm { jmp eax } }
FORWARD(Direct3DCreate9)
FORWARD(Direct3DCreate9Ex)
FORWARD(D3DPERF_BeginEvent)
FORWARD(D3DPERF_EndEvent)
FORWARD(D3DPERF_SetMarker)
FORWARD(D3DPERF_SetRegion)
FORWARD(D3DPERF_QueryRepeatFrame)
FORWARD(D3DPERF_SetOptions)
FORWARD(D3DPERF_GetStatus)
