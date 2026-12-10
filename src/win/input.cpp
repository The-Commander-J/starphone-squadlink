#include "win/input.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

namespace WinInput
{
	namespace
	{
		using GetAsyncKeyState_t = SHORT(WINAPI*)(int);

		std::function<void(const std::string&)> g_log;
		void Log(const std::string& a) { if (g_log) g_log(a); }

		std::mutex                 g_lock;  // g_queue
		std::vector<Squad::Typed>  g_queue;
		std::atomic_bool           g_capture{ false };
		std::array<std::atomic_bool, 256> g_held{};      // down when capturing began: their presses are not ours
		std::array<std::atomic_bool, 256> g_suppress{};  // the phone sees them up until they are released
		std::atomic_bool           g_sawRaw{ false };    // keys come as raw input (WM_INPUT): WM_KEYDOWN is ignored

		GetAsyncKeyState_t g_realAsync = nullptr;  // user32's
		GetAsyncKeyState_t g_phoneAsync = nullptr; // what PhoneTest.dll called before the patch
		bool               g_patchTried = false, g_patched = false;
		HHOOK              g_hook = nullptr;
		DWORD              g_hookThread = 0;

		SHORT Real(int vk) { return g_realAsync ? g_realAsync(vk) : 0; }
		bool  Down(int vk) { return (Real(vk) & 0x8000) != 0; }

		// ---- the phone's key reading ----

		SHORT WINAPI PhoneAsyncKeyState(int vk)
		{
			const GetAsyncKeyState_t next = g_phoneAsync ? g_phoneAsync : g_realAsync;
			if (!next) return 0;
			if (g_capture.load()) return 0;
			auto& s = g_suppress[std::size_t(vk & 0xFF)];
			if (s.load()) {
				if (next(vk) & 0x8000) return 0;
				s = false;
			}
			return next(vk);
		}

		// replaces one imported function in a module's import table; false if it is not imported by name
		bool PatchImport(HMODULE a_module, const char* a_dll, const char* a_fn, void* a_new, void** a_old)
		{
			auto* base = reinterpret_cast<std::uint8_t*>(a_module);
			auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
			if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
			auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
			const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
			if (!dir.VirtualAddress) return false;
			for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
				if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), a_dll) != 0) continue;
				if (!imp->OriginalFirstThunk) continue;
				auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk);
				auto* addrs = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
				for (; names->u1.AddressOfData; ++names, ++addrs) {
					if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
					const auto* byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
					if (std::strcmp(reinterpret_cast<const char*>(byName->Name), a_fn) != 0) continue;
					DWORD old = 0;
					if (!VirtualProtect(&addrs->u1.Function, sizeof(addrs->u1.Function), PAGE_READWRITE, &old)) return false;
					*a_old = reinterpret_cast<void*>(addrs->u1.Function);
					addrs->u1.Function = reinterpret_cast<ULONG_PTR>(a_new);
					VirtualProtect(&addrs->u1.Function, sizeof(addrs->u1.Function), old, &old);
					return true;
				}
			}
			return false;
		}

		void PatchPhone()
		{
			if (g_patchTried) return;
			g_patchTried = true;
			const HMODULE phone = GetModuleHandleW(L"PhoneTest.dll");
			if (!phone) {
				Log("write mode: PhoneTest.dll not found; the phone's keys stay on");
				return;
			}
			void* old = nullptr;
			if (PatchImport(phone, "USER32.dll", "GetAsyncKeyState", reinterpret_cast<void*>(&PhoneAsyncKeyState), &old)) {
				g_phoneAsync = reinterpret_cast<GetAsyncKeyState_t>(old);
				g_patched = true;
				Log("write mode: the phone's key reading is switched off while typing");
			} else {
				Log("write mode: PhoneTest.dll does not import GetAsyncKeyState; the phone's keys stay on while typing");
			}
		}

		// ---- keys to characters ----

		void Push(Squad::Typed a_t)
		{
			std::lock_guard lk(g_lock);
			if (g_queue.size() < 512) g_queue.push_back(std::move(a_t));
		}

		void AppendUtf8(std::string& out, uint32_t cp)
		{
			if (cp < 0x80) out += char(cp);
			else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
			else if (cp < 0x10000) out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
			else
				out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)), out += char(0x80 | ((cp >> 6) & 0x3F)),
					out += char(0x80 | (cp & 0x3F));
		}

		// one key press (a virtual key and its scan code) as what it types
		void OnKeyDown(UINT a_vk, UINT a_scan)
		{
			const bool ctrl = Down(VK_CONTROL), alt = Down(VK_MENU), shift = Down(VK_SHIFT);
			Squad::Typed t;
			t.ctrl = ctrl && !alt;  // Ctrl + Alt is AltGr
			t.shift = shift;
			switch (a_vk) {
			case VK_BACK: t.kind = Squad::Typed::kBackspace; break;
			case VK_DELETE: t.kind = Squad::Typed::kDelete; break;
			case VK_LEFT: t.kind = Squad::Typed::kLeft; break;
			case VK_RIGHT: t.kind = Squad::Typed::kRight; break;
			case VK_UP: t.kind = Squad::Typed::kUp; break;
			case VK_DOWN: t.kind = Squad::Typed::kDown; break;
			case VK_HOME: t.kind = Squad::Typed::kHome; break;
			case VK_END: t.kind = Squad::Typed::kEnd; break;
			case VK_RETURN: t.kind = Squad::Typed::kEnter; break;
			case VK_TAB: t.kind = Squad::Typed::kTab; break;
			case VK_ESCAPE: t.kind = Squad::Typed::kEscape; break;
			default: {
				if (t.ctrl) return;  // Ctrl + letter: no character
				BYTE ks[256] = {};
				for (int vk : { VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU })
					if (Down(vk)) ks[vk] = 0x80;
				if (GetKeyState(VK_CAPITAL) & 1) ks[VK_CAPITAL] = 0x01;
				ks[a_vk & 0xFF] = 0x80;
				wchar_t buf[8] = {};
				// flag 4: the keyboard's dead-key state stays as it is (the game's own text input is not disturbed);
				// a dead key (^ ´ `) types itself
				const int n = ToUnicodeEx(a_vk, a_scan, ks, buf, 8, 0x4, GetKeyboardLayout(0));
				const int count = n < 0 ? 1 : n;
				std::string out;
				for (int i = 0; i < count && i < 8; ++i) {
					uint32_t c = buf[i];
					if (c >= 0xD800 && c <= 0xDBFF && i + 1 < count) {
						c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t(buf[i + 1]) - 0xDC00);
						++i;
					}
					if (c >= 0x20 && c != 0x7F) AppendUtf8(out, c);
				}
				if (out.empty()) return;
				t.kind = Squad::Typed::kChar;
				t.text = std::move(out);
				break;
			}
			}
			Push(std::move(t));
		}

		LRESULT CALLBACK GetMsgProc(int a_code, WPARAM a_remove, LPARAM a_msg)
		{
			if (a_code == HC_ACTION && a_remove == PM_REMOVE && g_capture.load()) {
				MSG* m = reinterpret_cast<MSG*>(a_msg);
				switch (m->message) {
				case WM_INPUT: {
					RAWINPUT ri{};
					UINT     size = sizeof(ri);
					if (GetRawInputData(reinterpret_cast<HRAWINPUT>(m->lParam), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
						ri.header.dwType == RIM_TYPEKEYBOARD) {
						const RAWKEYBOARD& k = ri.data.keyboard;
						const UINT         vk = k.VKey;
						if (vk == 0 || vk >= 0xFF) break;
						if (k.Flags & RI_KEY_BREAK) {
							g_held[vk] = false;  // releases go on to the game: no key stays down there
							break;
						}
						g_sawRaw = true;
						if (!g_held[vk].load()) OnKeyDown(vk, k.MakeCode);
						m->message = WM_NULL;  // the game does not see the press
					}
					break;
				}
				case WM_KEYDOWN: {
					const UINT vk = UINT(m->wParam) & 0xFF;
					if (!g_sawRaw.load() && !g_held[vk].load()) OnKeyDown(vk, (UINT(m->lParam) >> 16) & 0xFF);
					m->message = WM_NULL;
					break;
				}
				case WM_KEYUP: g_held[UINT(m->wParam) & 0xFF] = false; break;
				case WM_CHAR:
				case WM_DEADCHAR: m->message = WM_NULL; break;  // the characters come from OnKeyDown
				default: break;
				}
			}
			return CallNextHookEx(nullptr, a_code, a_remove, a_msg);
		}

		struct Found
		{
			HWND hwnd = nullptr;
			LONG area = 0;
		};

		BOOL CALLBACK OnWindow(HWND a_hwnd, LPARAM a_found)
		{
			DWORD pid = 0;
			GetWindowThreadProcessId(a_hwnd, &pid);
			if (pid != GetCurrentProcessId() || !IsWindowVisible(a_hwnd) || GetWindow(a_hwnd, GW_OWNER)) return TRUE;
			RECT r{};
			GetWindowRect(a_hwnd, &r);
			auto*      f = reinterpret_cast<Found*>(a_found);
			const LONG area = (r.right - r.left) * (r.bottom - r.top);
			if (area > f->area) f->hwnd = a_hwnd, f->area = area;
			return TRUE;
		}

		void InstallHook()
		{
			if (g_hook) return;
			Found f;
			EnumWindows(&OnWindow, reinterpret_cast<LPARAM>(&f));
			if (!f.hwnd) {
				Log("write mode: no game window found; typing is not possible");
				return;
			}
			g_hookThread = GetWindowThreadProcessId(f.hwnd, nullptr);
			g_hook = SetWindowsHookExW(WH_GETMESSAGE, &GetMsgProc, nullptr, g_hookThread);
			Log(g_hook ? "write mode: keyboard hook on the game window's thread" : "write mode: SetWindowsHookEx failed (" + std::to_string(GetLastError()) + ")");
		}

		// ---- XInput ----

		struct XState
		{
			DWORD packet;
			WORD  buttons;
			BYTE  lt, rt;
			SHORT lx, ly, rx, ry;
		};
		using XInputGetState_t = DWORD(WINAPI*)(DWORD, XState*);
		XInputGetState_t g_xinput = nullptr;
		bool             g_xinputTried = false;
	}

	void SetLog(std::function<void(const std::string&)> a_log) { g_log = std::move(a_log); }

	bool Capture(bool a_on)
	{
		if (!g_realAsync) {
			if (const HMODULE u = GetModuleHandleW(L"user32.dll"))
				g_realAsync = reinterpret_cast<GetAsyncKeyState_t>(GetProcAddress(u, "GetAsyncKeyState"));
		}
		if (a_on) {
			PatchPhone();
			InstallHook();
			for (int vk = 1; vk < 0xFF; ++vk) g_held[std::size_t(vk)] = Down(vk);
			{
				std::lock_guard lk(g_lock);
				g_queue.clear();
			}
			g_capture = true;
		} else if (g_capture.exchange(false)) {
			// keys still down (Ctrl + Enter) must not reach the phone when they come up
			for (int vk = 1; vk < 0xFF; ++vk)
				if (Down(vk)) g_suppress[std::size_t(vk)] = true;
		}
		return g_patched && g_hook;
	}

	bool Capturing() { return g_capture.load(); }

	std::vector<Squad::Typed> Take()
	{
		std::lock_guard lk(g_lock);
		std::vector<Squad::Typed> out;
		out.swap(g_queue);
		return out;
	}

	uint32_t PadButtons()
	{
		if (!g_xinputTried) {
			g_xinputTried = true;
			for (const wchar_t* dll : { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" }) {
				HMODULE m = GetModuleHandleW(dll);
				if (!m) m = LoadLibraryW(dll);
				if (m && (g_xinput = reinterpret_cast<XInputGetState_t>(GetProcAddress(m, "XInputGetState")))) break;
			}
		}
		if (!g_xinput) return 0;
		uint32_t buttons = 0;
		for (DWORD i = 0; i < 4; ++i) {
			XState s{};
			if (g_xinput(i, &s) == ERROR_SUCCESS) buttons |= s.buttons;
		}
		return buttons;
	}

	bool GermanWindows() { return (GetUserDefaultUILanguage() & 0x3FF) == LANG_GERMAN; }
}
