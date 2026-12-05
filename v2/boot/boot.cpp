#include "boot.h"
#include "../core/config.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../engine/title.h"
#include "../core/paths.h"

#include <windows.h>
#include <process.h>
#include <cstdint>
#include <cstring>

namespace v2::boot {
namespace {

// The IAT slot of `func` imported by name from `dll` in the main module.
void** FindImportSlot(const char* dll, const char* func) {
    const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
    __try {   // pure reads of the PE headers (mem rule: reads only)
        auto* dos = (IMAGE_DOS_HEADER*)base;
        auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
        const IMAGE_DATA_DIRECTORY& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        for (auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + d.VirtualAddress); imp->Name; ++imp) {
            if (_stricmp((const char*)(base + imp->Name), dll) != 0) continue;
            auto* names = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
            auto* slots = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
            for (; names->u1.AddressOfData; ++names, ++slots) {
                if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
                auto* ibn = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
                if (strcmp((const char*)ibn->Name, func) == 0) return (void**)&slots->u1.Function;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

// ---- two copies on one PC: WinMain's single-instance mutex gets the pid appended (v1 dllmain.cpp InstallMultiInstance)
typedef HANDLE(WINAPI* CreateMutexW_t)(LPSECURITY_ATTRIBUTES, BOOL, LPCWSTR);
CreateMutexW_t g_createMutexW = nullptr;
HANDLE WINAPI MyCreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCWSTR name) {
    wchar_t buf[300];
    if (name) { wsprintfW(buf, L"%s_ac4coop_%u", name, GetCurrentProcessId()); name = buf; }
    return g_createMutexW(sa, owner, name);
}

// ---- windowed: replace the window style at the CreateWindowExA site (v1 windowed.cpp; 0x004065A0 add esi,0xCA0000)
uintptr_t g_styleResume = 0;
uint32_t  g_borderless = 0;
__declspec(naked) void StyleDetour() {
    __asm {
        cmp  g_borderless, 0
        jne  popup
        mov  esi, 0x00CA0000        // WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX
        jmp  done
    popup:
        mov  esi, 0x80000000        // WS_POPUP
    done:
        jmp  dword ptr [g_styleResume]
    }
}

// ---- keep simulating on focus loss: sub_4054D0(active) with active == 0 is the deactivate path (v1 InstallNoPauseHook)
typedef int(__cdecl* Deactivate_t)(char);
Deactivate_t g_deactivate = nullptr;
int __cdecl MyDeactivate(char active) { return active == 0 ? 0 : g_deactivate(active); }

// ---- skip the four boot videos: BinkOpen returns NULL for them (v1 video_hook.cpp; the caller handles NULL)
typedef void*(__stdcall* BinkOpen_t)(const char*, unsigned);
BinkOpen_t g_binkOpen = nullptr;
bool IsBootVideo(const char* name) {
    if (!name) return false;
    const char* leaf = strrchr(name, '\\'); leaf = leaf ? leaf + 1 : name;
    return _stricmp(leaf, "warning_disclaimer.bik") == 0 || _stricmp(leaf, "TWIMTBP.bik") == 0 ||
           _stricmp(leaf, "abstergo_logo.bik") == 0 || _stricmp(leaf, "ac4bf_logo.bik") == 0;
}
void* __stdcall MyBinkOpen(const char* name, unsigned flags) {
    if (IsBootVideo(name)) { LOGI("[Boot] skip video %s\n", name); return nullptr; }
    return g_binkOpen(name, flags);
}

// ---- auto-continue: the hook plumbing only; the title logic and its engine calls live in engine/title.cpp (R7).
typedef int(__thiscall* StartUpdate_t)(void*, int);
typedef char(__thiscall* SlotHover_t)(void*, uint32_t);
StartUpdate_t g_startUpdate = nullptr;
SlotHover_t   g_slotHover = nullptr;
int __fastcall MyStartUpdate(void* self, void*, int a2) {
    engine::title::TryPressStart(self);
    return g_startUpdate(self, a2);
}
char __fastcall MySlotHover(void* self, void*, uint32_t hovered) {
    const char r = g_slotHover(self, hovered);
    engine::title::TryContinue(self, hovered, Cfg().autoContinueSlot);
    return r;
}

// ---- auto-continue's missing step in builds without the DevTools pilot (S-release run 1, 2026-12-01: both Release copies
// stopped after "press start"): the title's single-player tile has no code callback (TitleMenuRoot's sub_19F4500 registers
// only news, DLC, multiplayer, shop and exit), so the game needs a confirm press there, which the pilot's boot gives with
// its virtual pad. XInputGetState (xinput1_3 ordinal 2, read from the main module's IAT by value, as dev/pilot.cpp does)
// answers pad 0 with A held 150 ms of every 1.5 s while "press start" has fired and no save has been chosen yet, for at
// most 120 s; every other call goes to the real function.
typedef DWORD(WINAPI* XGetState_t)(DWORD, void*);
XGetState_t g_realGetState = nullptr;
volatile LONG g_padT0 = 0, g_padServed = 0;
// The pad's window: from the first call after press start (any of the four answers starts the clock; S-release run 5: the
// focus answer waited for a clock only GetState started, and GetState is never called without the focus) to the save choice,
// at most 120 s.
// S-release run 6: still 0 polls: the pilot reports pad 0 connected from the process start; a pad that appears only after
// press start is not polled (the game decided at start-up). Connected = from the patch until the save choice (at most 300 s);
// the A pulses only after press start, for at most 120 s.
volatile LONG g_padOn = 0;   // GetTickCount of the patch
bool PadConnected() {
    const LONG on = g_padOn;   // one read: a real pad's takeover clears it on another thread
    if (engine::title::ContinueChosen() || !on) return false;
    return (LONG)GetTickCount() - on < 300000;
}
bool PadActive() {
    if (!PadConnected() || !engine::title::StartPressed()) return false;
    const LONG now = (LONG)GetTickCount();
    if (!g_padT0) InterlockedCompareExchange(&g_padT0, now ? now : 1, 0);
    return now - g_padT0 < 120000;
}
// review 2026-12-05 (E10): a real pad on index 0 owns the input. Amended after the S-release integration run (71eba1c,
// both copies "real pad took over 1" with 0 polls answered: this PC reports a pad 0 connected that nobody touches, so the
// boot pad stood down at once and the title was never confirmed). The real pad takes over the first time it shows input:
// a button, a trigger past XINPUT_GAMEPAD_TRIGGER_THRESHOLD (30) or a stick past its dead zone (7849 left, 8689 right).
// From then on the boot pad stands down for good and every call goes to the real function.
volatile LONG g_realPad = 0;
bool RealInput(const unsigned char* s) {   // XINPUT_STATE: wButtons +4, bLeftTrigger +6, bRightTrigger +7, sThumbLX..RY +8
    if (*(const WORD*)(s + 4)) return true;
    if (s[6] > 30 || s[7] > 30) return true;
    for (int i = 0; i < 4; ++i) {
        const int v = *(const short*)(s + 8 + 2 * i), dz = i < 2 ? 7849 : 8689;
        if (v > dz || v < -dz) return true;
    }
    return false;
}
void RealPadTakesOver() {
    InterlockedExchange(&g_realPad, 1);
    InterlockedExchange(&g_padOn, 0);
}
DWORD WINAPI BootGetState(DWORD idx, void* st) {
    if (idx == 0 && st && PadConnected()) {
        unsigned char real[16] = {};
        if (g_realGetState && g_realGetState(0, real) == ERROR_SUCCESS && RealInput(real)) {
            RealPadTakesOver();
            memcpy(st, real, 16);
            return ERROR_SUCCESS;
        }
        const bool pulse = PadActive();
        const LONG now = (LONG)GetTickCount(), t0 = g_padT0;
        {
            unsigned char* b = (unsigned char*)st;
            memset(b, 0, 16);
            *(DWORD*)b = (DWORD)(now / 100);                                  // packet number: changes as the state may
            if (pulse && (now - t0) % 1500 < 150) *(WORD*)(b + 4) = 0x1000;   // XINPUT_GAMEPAD_A
            InterlockedIncrement(&g_padServed);
            return ERROR_SUCCESS;
        }
    }
    return g_realGetState ? g_realGetState(idx, st) : ERROR_DEVICE_NOT_CONNECTED;
}
// XInputGetCapabilities (ordinal 4): pad 0 reads as a connected gamepad in the same window, as dev/pilot.cpp FakeGetCaps
// answers (S-release run 3: with GetState alone the pad was on, the game never confirmed the tile)
typedef DWORD(WINAPI* XGetCaps_t)(DWORD, DWORD, void*);
XGetCaps_t g_realGetCaps = nullptr;
DWORD WINAPI BootGetCaps(DWORD idx, DWORD flags, void* caps) {
    if (idx == 0 && caps && PadConnected()) {   // a real pad takes over through GetState only (caps show no input)
        unsigned char* c = (unsigned char*)caps;
        memset(c, 0, 20);
        c[0] = 1; c[1] = 1;                 // XINPUT_DEVTYPE_GAMEPAD, XINPUT_DEVSUBTYPE_GAMEPAD
        *(WORD*)(c + 4) = 0xF3FF;           // every button
        return ERROR_SUCCESS;
    }
    return g_realGetCaps ? g_realGetCaps(idx, flags, caps) : ERROR_DEVICE_NOT_CONNECTED;
}
// GetForegroundWindow / GetActiveWindow: the game polls XInput only while it believes it has the focus (S-release run 4: the
// pad answered 0 polls in two background windows; the pilot's working boot fakes both, KeepFocus). Inside the pad's window
// both name the game's own top-level window; outside it, the real functions.
typedef HWND(WINAPI* GetWnd_t)();
GetWnd_t g_realForeground = nullptr, g_realActive = nullptr;
HWND g_gameWnd = nullptr;
BOOL CALLBACK FindGameWnd(HWND w, LPARAM) {
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w) && !GetWindow(w, GW_OWNER)) { g_gameWnd = w; return FALSE; }
    return TRUE;
}
HWND GameWnd() { if (!g_gameWnd || !IsWindow(g_gameWnd)) { g_gameWnd = nullptr; EnumWindows(&FindGameWnd, 0); } return g_gameWnd; }
HWND WINAPI BootForeground() { if (PadConnected()) if (HWND w = GameWnd()) return w; return g_realForeground ? g_realForeground() : nullptr; }
HWND WINAPI BootActive()     { if (PadConnected()) if (HWND w = GameWnd()) return w; return g_realActive ? g_realActive() : nullptr; }
void** FindIatSlotByValue(void* value) {
    const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
    __try {   // pure reads of the PE headers
        auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
        const IMAGE_DATA_DIRECTORY& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        for (auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + d.VirtualAddress); d.VirtualAddress && imp->Name; ++imp)
            for (auto* t = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk); t->u1.Function; ++t)
                if ((void*)t->u1.Function == value) return (void**)&t->u1.Function;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}
unsigned __stdcall BootPadThread(void*) {
    for (int i = 0; i < 300; ++i, Sleep(200)) {   // xinput1_3 is loaded by the game after us: up to 60 s
        HMODULE xi = GetModuleHandleA("xinput1_3.dll");
        void* real = xi ? (void*)GetProcAddress(xi, MAKEINTRESOURCEA(2)) : nullptr;
        void** slot = real ? FindIatSlotByValue(real) : nullptr;
        if (!slot) continue;
        InterlockedExchange(&g_padOn, (LONG)GetTickCount() | 1);
        if (hooks::PointerSlot("boot", "BootPad XInputGetState", slot, (void*)&BootGetState, (void**)&g_realGetState, (uintptr_t)real))
            LOGI("[Boot] boot pad on: A pulses on pad 0 between press start and the save choice\n");
        void* realCaps = (void*)GetProcAddress(xi, MAKEINTRESOURCEA(4));
        if (void** cs = realCaps ? FindIatSlotByValue(realCaps) : nullptr)
            hooks::PointerSlot("boot", "BootPad XInputGetCapabilities", cs, (void*)&BootGetCaps, (void**)&g_realGetCaps, (uintptr_t)realCaps);
        if (HMODULE u = GetModuleHandleA("user32.dll")) {
            void* fg = (void*)GetProcAddress(u, "GetForegroundWindow");
            void* ac = (void*)GetProcAddress(u, "GetActiveWindow");
            if (void** s1 = fg ? FindIatSlotByValue(fg) : nullptr) hooks::PointerSlot("boot", "BootPad GetForegroundWindow", s1, (void*)&BootForeground, (void**)&g_realForeground, (uintptr_t)fg);
            if (void** s2 = ac ? FindIatSlotByValue(ac) : nullptr) hooks::PointerSlot("boot", "BootPad GetActiveWindow", s2, (void*)&BootActive, (void**)&g_realActive, (uintptr_t)ac);
        }
        // a report once the save is chosen or the window closed (how many polls the pad answered)
        for (int k = 0; k < 900 && !engine::title::ContinueChosen(); ++k) Sleep(200);
        LOGI("[Boot] boot pad: %ld polls answered, save chosen %d, real pad took over %ld\n", g_padServed,
             engine::title::ContinueChosen() ? 1 : 0, g_realPad);
        return 0;
    }
    LOGW("[Boot] boot pad: XInputGetState import not found in 60 s\n");
    return 0;
}

// The module that owns `p`, as a full path ("" if none). Pure kernel32 queries.
void ModuleOf(const void* p, wchar_t* path, DWORD cap) {
    HMODULE m = nullptr; path[0] = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)p, &m) && m)
        GetModuleFileNameW(m, path, cap);
}

// True if `path` is version.dll in the game's own folder: our proxy (proxy/version), which hooks the same CreateMutexW
// slot before any ASI loads and appends _mi<pid> itself (docs/evidence/single-instance-guard-2026-11-15.md, live 19:16).
bool IsOurVersionProxy(const wchar_t* path) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* ps = wcsrchr(path, L'\\'); const wchar_t* es = wcsrchr(exe, L'\\');
    if (!ps || !es || ps - path != es - exe) return false;
    return _wcsnicmp(path, exe, (size_t)(ps - path)) == 0 && _wcsicmp(ps + 1, L"version.dll") == 0;
}

void InstallMultiInstance() {
    void** slot = FindImportSlot("kernel32.dll", "CreateMutexW");
    if (!slot) { LOGE("[Boot] CreateMutexW import not found\n"); return; }
    uintptr_t expect = (uintptr_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateMutexW");
    void* cur = nullptr;
    if (mem::Read(slot, &cur, sizeof(cur)) && (uintptr_t)cur != expect) {
        wchar_t owner[MAX_PATH]; ModuleOf(cur, owner, MAX_PATH);
        if (IsOurVersionProxy(owner)) {
            // Chain: game -> ours (_ac4coop_<pid>) -> proxy (_mi<pid>) -> kernel32. Either rename alone defeats the guard.
            LOGI("[Boot] CreateMutexW slot already hooked by %ls (our proxy); chaining\n", owner);
            expect = (uintptr_t)cur;
        } else {
            LOGE("[Boot] CreateMutexW slot holds %p owned by '%ls', not kernel32 %p\n", cur, owner[0] ? owner : L"?", (void*)expect);
        }
    }
    hooks::PointerSlot("boot", "CreateMutexW", slot, (void*)&MyCreateMutexW, (void**)&g_createMutexW, expect);
}

}  // namespace

void InstallEarly() {
    const Config& c = Cfg();
    if (c.multiInstance) InstallMultiInstance();
    if (!c.fullscreen) {
        static const uint8_t kStyle[6] = { 0x81, 0xC6, 0x00, 0x00, 0xCA, 0x00 };   // add esi, 0xCA0000
        g_borderless = c.borderless ? 1u : 0u;
        hooks::JmpDetour("boot", "WindowStyle", 0x004065A0, kStyle, sizeof(kStyle), (void*)&StyleDetour, &g_styleResume);
    }
}

void InstallLate() {
    const Config& c = Cfg();
    if (c.noPause) {
        static const uint8_t kDeact[7] = { 0x55, 0x8B, 0xEC, 0x53, 0x8A, 0x5D, 0x08 };   // push ebp; mov ebp,esp; push ebx; mov bl,[ebp+8]
        hooks::FunctionHook("boot", "NoPause", 0x004054D0, kDeact, sizeof(kDeact), (void*)&MyDeactivate, (void**)&g_deactivate);
    }
    if (c.skipIntro) {
        // The slot must hold the resolved address before we swap it (else the loader could still overwrite it).
        HMODULE bink = GetModuleHandleW(L"bink2w32.dll");
        void* real = bink ? (void*)GetProcAddress(bink, "_BinkOpen@8") : nullptr;
        void** slot = FindImportSlot("bink2w32.dll", "_BinkOpen@8");
        for (int i = 0; i < 50 && slot && real && *slot != real; ++i) Sleep(20);
        if (slot && real) hooks::PointerSlot("boot", "BinkOpen", slot, (void*)&MyBinkOpen, (void**)&g_binkOpen, (uintptr_t)real);
        else LOGW("[Boot] BinkOpen import not resolvable - intro videos play\n");
    }
    if (c.autoContinue) {
        static const uint8_t kStart[6] = { 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x08 };   // push esi; mov esi,ecx; mov eax,[esi+8]
        static const uint8_t kHover[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x28 };   // push ebp; mov ebp,esp; sub esp,28h
        hooks::FunctionHook("boot", "TitleStartUpdate", 0x017B4840, kStart, sizeof(kStart), (void*)&MyStartUpdate, (void**)&g_startUpdate);
        hooks::FunctionHook("boot", "TitleSlotHover", 0x018E2390, kHover, sizeof(kHover), (void*)&MySlotHover, (void**)&g_slotHover);
        // the boot pad, unless the DevTools pilot owns XInput (it patches the same import and drives the boot itself);
        // a build without the pilot ignores [Pilot] Enabled (S-release run 2: S-boot's test ini sets it, the pad stood down)
#ifdef AC4COOP_DEVTOOLS
        const bool pilotOwnsPad = GetPrivateProfileIntA("Pilot", "Enabled", 0, Paths::Ini()) != 0;
#else
        const bool pilotOwnsPad = false;
#endif
        if (!pilotOwnsPad) {
            if (HANDLE th = (HANDLE)_beginthreadex(nullptr, 0, &BootPadThread, nullptr, 0, nullptr)) CloseHandle(th);
        }
    }
}

}  // namespace v2::boot
