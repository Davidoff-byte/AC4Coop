// AC4Hotswap standalone overlay: its own Dear ImGui context, drawn from IDXGISwapChain::Present.
// Not compiled when the panel is merged into AC4Main (that build calls Hotswap_Key/Shown/Toggle/Panel from its own
// overlay, the way it does for the F9 combat panel).
//
// Differences from the gfx/co-op overlay pattern (D:\AC4-MAIN\src\gfx\overlay.cpp), on purpose:
//  - Present / ResizeBuffers are found from a throw-away D3D11 swap chain (vtable slots 8 / 13 of dxgi's swap chain
//    class, shared by every swap chain), not from the IAT slot 0x1E3A618. The gfx and co-op overlays only patch that
//    IAT slot if it still holds the real dxgi!CreateDXGIFactory1, so patching it here would switch them off. Patching
//    the shared vtable slot chains instead: whoever patches second calls the first one's hook.
//  - Input capture is the same: subclass the game window (queue messages for ImGui while open) and zero the game's
//    DirectInput reads (keyboard device vtable 9/10, shared by the mouse device) while open; DInput mouse deltas drive
//    a software cursor because this game may send no WM_MOUSEMOVE (co-op run finding).
#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi.h>
#include <dinput.h>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/backends/imgui_impl_dx11.h"
#include "hs_panel.h"
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "d3d11.lib")

namespace hs { void HsFileLog(const char*); }

namespace {

void Log(const char* fmt, ...) {
    char b[512]; va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    hs::HsFileLog(b);
}

bool PatchSlot(void** vt, int i, void* fn, void** orig) {
    DWORD old;
    if (!VirtualProtect(&vt[i], 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (orig) *orig = vt[i];
    vt[i] = fn; VirtualProtect(&vt[i], 4, old, &old); return true;
}

CRITICAL_SECTION g_cs;
volatile bool g_open = false;
bool g_ready = false, g_failed = false, g_keyWas = false;
IDXGISwapChain* volatile g_sc = nullptr;
HWND g_hwnd = nullptr;
WNDPROC g_origWndProc = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
struct QMsg { UINT m; WPARAM w; LPARAM l; };
QMsg g_q[256]; int g_qn = 0;
bool g_sawWmMouse = false;
int g_diDz = 0, g_diDx = 0, g_diDy = 0; BYTE g_diBtn[3] = {}; bool g_diBtnSeen = false;
float g_cx = 0, g_cy = 0;
LARGE_INTEGER g_qpf, g_last;

typedef HRESULT(STDMETHODCALLTYPE* Present_t)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* ResizeBuffers_t)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
Present_t o_Present; ResizeBuffers_t o_ResizeBuffers;

bool IsInputMsg(UINT m) {
    switch (m) {
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: case WM_MOUSEWHEEL: case WM_LBUTTONDBLCLK: case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR:
    case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_INPUT: return true;
    }
    return false;
}
LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_open && IsInputMsg(m)) {
        if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && (int)w == Hotswap_Key()) return 0;
        EnterCriticalSection(&g_cs);
        if (m == WM_MOUSEMOVE) g_sawWmMouse = true;
        if (m != WM_INPUT && g_qn < 256) g_q[g_qn++] = QMsg{m, w, l};
        LeaveCriticalSection(&g_cs);
        if (m == WM_INPUT) return DefWindowProcA(h, m, w, l);
        return 0;
    }
    return CallWindowProcA(g_origWndProc, h, m, w, l);
}

ImGuiKey VkToKey(WPARAM vk) {
    switch (vk) {
    case VK_BACK: return ImGuiKey_Backspace; case VK_RETURN: return ImGuiKey_Enter; case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow; case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow; case VK_DELETE: return ImGuiKey_Delete; case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End; case VK_TAB: return ImGuiKey_Tab; case 'A': return ImGuiKey_A; case 'C': return ImGuiKey_C;
    case 'V': return ImGuiKey_V; case 'X': return ImGuiKey_X;
    }
    return ImGuiKey_None;
}

void SetOpen(bool v) {
    if (v == g_open) return;
    EnterCriticalSection(&g_cs);
    g_open = v; g_qn = 0; g_diDx = g_diDy = 0; memset(g_diBtn, 0, 3); g_sawWmMouse = false;
    LeaveCriticalSection(&g_cs);
    Log("[overlay] panel %s", v ? "open" : "closed");
}

void OnPresent(IDXGISwapChain* sc) {
    if (g_failed) return;
    DXGI_SWAP_CHAIN_DESC d{}; if (FAILED(sc->GetDesc(&d))) return;
    if (!g_sc) {   // the first swap chain presented from this process's game window is the game's
        DWORD pid = 0; GetWindowThreadProcessId(d.OutputWindow, &pid);
        if (pid != GetCurrentProcessId() || !IsWindowVisible(d.OutputWindow)) return;
        g_sc = sc; g_hwnd = d.OutputWindow;
        Log("[overlay] game swap chain %p hwnd %p %ux%u", (void*)sc, (void*)g_hwnd, d.BufferDesc.Width, d.BufferDesc.Height);
    }
    if (sc != g_sc) return;
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool down = (GetAsyncKeyState(Hotswap_Key()) & 0x8000) && !ctrl && GetForegroundWindow() == g_hwnd;
    if (down && !g_keyWas) Hotswap_Toggle();
    g_keyWas = down;
    if (Hotswap_Shown() != g_open) SetOpen(Hotswap_Shown());
    if (!g_open) return;

    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev)) || !dev) { g_failed = true; Log("[overlay] GetDevice failed"); return; }
    dev->GetImmediateContext(&ctx);
    if (!g_ready) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; io.MouseDrawCursor = true;
        io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
        ImGui::StyleColorsDark();
        ImGui::GetStyle().WindowRounding = 6;
        if (!ImGui_ImplDX11_Init(dev, ctx)) { g_failed = true; Log("[overlay] ImGui DX11 init failed"); ctx->Release(); dev->Release(); return; }
        g_origWndProc = (WNDPROC)SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, (LONG_PTR)&WndProc);
        QueryPerformanceFrequency(&g_qpf); QueryPerformanceCounter(&g_last);
        g_cx = d.BufferDesc.Width * 0.5f; g_cy = d.BufferDesc.Height * 0.5f;
        g_ready = true;
        Log("[overlay] ready: %ux%u subclassed=%d", d.BufferDesc.Width, d.BufferDesc.Height, g_origWndProc != nullptr);
    }
    if (!g_rtv) {
        ID3D11Texture2D* bb = nullptr;
        if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) { dev->CreateRenderTargetView(bb, nullptr, &g_rtv); bb->Release(); }
    }

    ImGuiIO& io = ImGui::GetIO();
    const float W = (float)d.BufferDesc.Width, H = (float)d.BufferDesc.Height;
    io.DisplaySize = ImVec2(W, H);
    io.FontGlobalScale = (H >= 1400 ? 1.6f : H >= 1000 ? 1.3f : 1.0f);
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    io.DeltaTime = (float)(now.QuadPart - g_last.QuadPart) / (float)g_qpf.QuadPart; if (io.DeltaTime <= 0) io.DeltaTime = 1e-3f;
    g_last = now;

    QMsg q[256]; int qn, dx, dy, dz; BYTE btn[3]; bool btnSeen, sawWm;
    EnterCriticalSection(&g_cs);
    qn = g_qn; memcpy(q, g_q, qn * sizeof(QMsg)); g_qn = 0;
    dx = g_diDx; dy = g_diDy; dz = g_diDz; g_diDx = g_diDy = g_diDz = 0; memcpy(btn, g_diBtn, 3); btnSeen = g_diBtnSeen; sawWm = g_sawWmMouse;
    LeaveCriticalSection(&g_cs);
    RECT r{}; GetClientRect(g_hwnd, &r);
    const float cw = (float)(r.right > 0 ? r.right : 1), ch = (float)(r.bottom > 0 ? r.bottom : 1);
    for (int i = 0; i < qn; i++) {
        UINT m = q[i].m; WPARAM w = q[i].w; LPARAM l = q[i].l;
        if (m == WM_MOUSEMOVE) { g_cx = (short)LOWORD(l) * W / cw; g_cy = (short)HIWORD(l) * H / ch; io.AddMousePosEvent(g_cx, g_cy); }
        else if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) io.AddMouseButtonEvent(0, true);
        else if (m == WM_LBUTTONUP) io.AddMouseButtonEvent(0, false);
        else if (m == WM_RBUTTONDOWN) io.AddMouseButtonEvent(1, true);
        else if (m == WM_RBUTTONUP) io.AddMouseButtonEvent(1, false);
        else if (m == WM_MOUSEWHEEL) io.AddMouseWheelEvent(0, (float)GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA);
        else if (m == WM_CHAR) { if (w >= 32 && w < 0x10000) io.AddInputCharacter((unsigned)w); }
        else if (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) {
            ImGuiKey k = VkToKey(w); if (k != ImGuiKey_None) io.AddKeyEvent(k, m == WM_KEYDOWN || m == WM_SYSKEYDOWN);
        }
    }
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    if (!sawWm && (dx || dy || dz || btnSeen)) {
        g_cx += dx * W / cw; g_cy += dy * H / ch;
        if (g_cx < 0) g_cx = 0; if (g_cy < 0) g_cy = 0; if (g_cx > W - 1) g_cx = W - 1; if (g_cy > H - 1) g_cy = H - 1;
        io.AddMousePosEvent(g_cx, g_cy);
        if (dz) io.AddMouseWheelEvent(0, (float)dz / WHEEL_DELTA);
        static BYTE last[3];
        for (int b = 0; b < 2; b++) if ((btn[b] & 0x80) != (last[b] & 0x80)) io.AddMouseButtonEvent(b, (btn[b] & 0x80) != 0);
        memcpy(last, btn, 3);
    }

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    Hotswap_Panel();
    ImGui::Render();
    if (g_rtv) {
        ID3D11RenderTargetView* rtv[8] = {}; ID3D11DepthStencilView* dsv = nullptr;
        ctx->OMGetRenderTargets(8, rtv, &dsv);
        ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        ctx->OMSetRenderTargets(8, rtv, dsv);
        for (auto* p : rtv) if (p) p->Release();
        if (dsv) dsv->Release();
    }
    ctx->Release(); dev->Release();
}

volatile LONG g_inPresent = 0;
int SehFilter(unsigned code) { Log("[overlay] exception 0x%08X in the overlay - overlay disabled", code); return EXCEPTION_EXECUTE_HANDLER; }
void SafeOnPresent(IDXGISwapChain* sc) { __try { OnPresent(sc); } __except (SehFilter(GetExceptionCode())) { g_failed = true; g_open = false; } }
HRESULT STDMETHODCALLTYPE h_Present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (InterlockedIncrement(&g_inPresent) == 1) SafeOnPresent(sc);
    InterlockedDecrement(&g_inPresent);
    return o_Present(sc, sync, flags);
}
HRESULT STDMETHODCALLTYPE h_ResizeBuffers(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl) {
    if (sc == g_sc && g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    return o_ResizeBuffers(sc, n, w, h, f, fl);
}

// ---- DirectInput: the game sees no keyboard/mouse while the panel is open ----
struct DiOrig { void* state; void* data; };
DiOrig g_diA{}, g_diW{};
struct DevType { void* dev; BYTE type; } g_devs[16]; int g_ndev = 0;
BYTE DeviceType(IDirectInputDevice8A* d, bool wide) {
    for (int i = 0; i < g_ndev; i++) if (g_devs[i].dev == d) return g_devs[i].type;
    HRESULT hr; DWORD t = 0;
    if (wide) { DIDEVICEINSTANCEW di{}; di.dwSize = sizeof(di); hr = ((IDirectInputDevice8W*)d)->GetDeviceInfo(&di); t = di.dwDevType; }
    else { DIDEVICEINSTANCEA di{}; di.dwSize = sizeof(di); hr = d->GetDeviceInfo(&di); t = di.dwDevType; }
    BYTE b = SUCCEEDED(hr) ? (BYTE)(t & 0xFF) : 0;
    if (g_ndev < 16) g_devs[g_ndev++] = DevType{d, b};
    return b;
}
template <DiOrig* O> struct DiHooks {
    static HRESULT STDMETHODCALLTYPE GetState(IDirectInputDevice8A* d, DWORD n, LPVOID p) {
        HRESULT hr = ((HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPVOID))O->state)(d, n, p);
        if (g_open && SUCCEEDED(hr) && p) {
            if (DeviceType(d, O == &g_diW) == DI8DEVTYPE_MOUSE && n >= sizeof(DIMOUSESTATE)) {
                const DIMOUSESTATE* ms = (const DIMOUSESTATE*)p;
                EnterCriticalSection(&g_cs); g_diDx += ms->lX; g_diDy += ms->lY; g_diDz += ms->lZ; memcpy(g_diBtn, ms->rgbButtons, 3); g_diBtnSeen = true; LeaveCriticalSection(&g_cs);
            }
            memset(p, 0, n);
        }
        return hr;
    }
    static HRESULT STDMETHODCALLTYPE GetData(IDirectInputDevice8A* d, DWORD cb, LPDIDEVICEOBJECTDATA od, LPDWORD n, DWORD f) {
        HRESULT hr = ((HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD))O->data)(d, cb, od, n, f);
        if (g_open && SUCCEEDED(hr) && n && *n && od && !(f & DIGDD_PEEK)) {
            if (DeviceType(d, O == &g_diW) == DI8DEVTYPE_MOUSE && cb >= sizeof(DIDEVICEOBJECTDATA)) {
                EnterCriticalSection(&g_cs);
                for (DWORD i = 0; i < *n; i++) {
                    const DIDEVICEOBJECTDATA* e = (const DIDEVICEOBJECTDATA*)((const BYTE*)od + i * cb);
                    if (e->dwOfs == DIMOFS_Z) g_diDz += (int)e->dwData; else if (e->dwOfs == DIMOFS_X) g_diDx += (int)e->dwData; else if (e->dwOfs == DIMOFS_Y) g_diDy += (int)e->dwData;
                    else if (e->dwOfs >= DIMOFS_BUTTON0 && e->dwOfs <= DIMOFS_BUTTON2) { g_diBtn[e->dwOfs - DIMOFS_BUTTON0] = (BYTE)e->dwData; g_diBtnSeen = true; }
                }
                LeaveCriticalSection(&g_cs);
            }
            *n = 0;
        }
        return hr;
    }
};
typedef HRESULT(WINAPI* DirectInput8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
template <DiOrig* O> void HookDi(void** vt, const char* tag) {
    bool a = PatchSlot(vt, 9, (void*)&DiHooks<O>::GetState, &O->state);
    bool b = PatchSlot(vt, 10, (void*)&DiHooks<O>::GetData, &O->data);
    Log("[overlay] dinput %s device vt %p patched state=%d data=%d", tag, (void*)vt, a, b);
}
void HookDirectInput() {
    char p[MAX_PATH]; GetSystemDirectoryA(p, MAX_PATH); strcat_s(p, "\\dinput8.dll");
    HMODULE m = LoadLibraryA(p);
    auto create = m ? (DirectInput8Create_t)GetProcAddress(m, "DirectInput8Create") : nullptr;
    if (!create) { Log("[overlay] DirectInput8Create not found"); return; }
    HMODULE self = GetModuleHandleA(nullptr);
    IDirectInput8A* a = nullptr; IDirectInput8W* w = nullptr;
    if (SUCCEEDED(create(self, DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)&a, nullptr))) {
        IDirectInputDevice8A* k = nullptr;
        if (SUCCEEDED(a->CreateDevice(GUID_SysKeyboard, &k, nullptr))) { HookDi<&g_diA>(*(void***)k, "A"); k->Release(); }
        a->Release();
    }
    if (SUCCEEDED(create(self, DIRECTINPUT_VERSION, IID_IDirectInput8W, (void**)&w, nullptr))) {
        IDirectInputDevice8W* k = nullptr;
        if (SUCCEEDED(w->CreateDevice(GUID_SysKeyboard, &k, nullptr))) {
            void** vt = *(void***)k;
            if (g_diA.state && vt[9] == (void*)&DiHooks<&g_diA>::GetState) Log("[overlay] dinput W shares the A vtable");
            else HookDi<&g_diW>(vt, "W");
            k->Release();
        }
        w->Release();
    }
}

// Throw-away device + swap chain on a hidden window, only to read dxgi's swap chain vtable.
// 2026-12-13 (D:\AC4-MAIN, krys: F9/F10 stopped opening): AC4Gfx (inside AC4Main.asi) wraps the dxgi factory vtable slot
// 10 CreateSwapChain and takes the LAST swap chain made through it as the game's (bf-gfx overlay.cpp h_CreateSwapChain:
// g_sc / g_hwnd); its panels then draw and read keys only for that one. Our old dummy (D3D11CreateDeviceAndSwapChain,
// which goes through slot 10) became its "game" swap chain, a hidden 64x64 window. Now: a plain device, then
// IDXGIFactory2::CreateSwapChainForHwnd (slot 15, which AC4Gfx does not wrap), and while it runs a guard in slot 10
// refuses calls from this thread only, so no other mod's slot-10 wrapper can ever see our dummy.
using CreateSwapChain_t = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
CreateSwapChain_t g_prevCreate = nullptr;
volatile DWORD g_guardTid = 0;
volatile LONG g_guardHits = 0;
HRESULT STDMETHODCALLTYPE h_GuardCreateSwapChain(IDXGIFactory* f, IUnknown* d, DXGI_SWAP_CHAIN_DESC* sd, IDXGISwapChain** out) {
    if (GetCurrentThreadId() == g_guardTid) { InterlockedIncrement(&g_guardHits); if (out) *out = nullptr; return DXGI_ERROR_UNSUPPORTED; }
    return g_prevCreate(f, d, sd, out);
}

bool HookPresent() {
    WNDCLASSEXA wc{sizeof(wc)}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "AC4HotswapDummy";
    RegisterClassExA(&wc);
    HWND hw = CreateWindowExA(0, wc.lpszClassName, "", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hw) { Log("[overlay] dummy window failed"); return false; }
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    IDXGIDevice* dxdev = nullptr; IDXGIAdapter* ad = nullptr; IDXGIFactory2* fac = nullptr; IDXGISwapChain1* sc = nullptr;
    bool ok = false;
    if (SUCCEEDED(hr) && dev && SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxdev)) && SUCCEEDED(dxdev->GetAdapter(&ad)) &&
        SUCCEEDED(ad->GetParent(__uuidof(IDXGIFactory2), (void**)&fac))) {
        void** fvt = *(void***)fac;
        g_guardTid = GetCurrentThreadId();
        const bool guarded = PatchSlot(fvt, 10, (void*)&h_GuardCreateSwapChain, (void**)&g_prevCreate);
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = 64; d.Height = 64; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 1; d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = guarded ? fac->CreateSwapChainForHwnd(dev, hw, &d, nullptr, nullptr, &sc) : E_FAIL;
        if (guarded && fvt[10] == (void*)&h_GuardCreateSwapChain) PatchSlot(fvt, 10, (void*)g_prevCreate, nullptr);   // else someone patched after us: the guard stays, passing everything on
        g_guardTid = 0;
        if (SUCCEEDED(hr) && sc) {
            void** vt = *(void***)sc;
            ok = PatchSlot(vt, 8, (void*)&h_Present, (void**)&o_Present) && PatchSlot(vt, 13, (void*)&h_ResizeBuffers, (void**)&o_ResizeBuffers);
            Log("[overlay] swap chain vtable %p (CreateSwapChainForHwnd, slot-10 guard hits %ld): Present/ResizeBuffers patched=%d (previous Present %p)",
                (void*)vt, g_guardHits, ok, (void*)o_Present);
        } else Log("[overlay] dummy swap chain failed hr=%08X guarded=%d guard hits %ld - no panel (other mods untouched)", (unsigned)hr, guarded, g_guardHits);
    } else Log("[overlay] dummy device / factory2 failed hr=%08X - no panel", (unsigned)hr);
    if (sc) sc->Release(); if (fac) fac->Release(); if (ad) ad->Release(); if (dxdev) dxdev->Release();
    if (ctx) ctx->Release(); if (dev) dev->Release();
    DestroyWindow(hw); UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return ok;
}

DWORD WINAPI OverlayThread(LPVOID) {
    // Wait for the game's own D3D11 device so dxgi.dll / d3d11.dll are the game's and the renderer is up.
    for (int i = 0; i < 600 && !GetModuleHandleA("d3d11.dll"); ++i) Sleep(100);
    Sleep(2000);
    HookPresent();
    HookDirectInput();
    return 0;
}

}  // namespace

void Overlay_Start() {
    InitializeCriticalSection(&g_cs);
    CreateThread(nullptr, 0, OverlayThread, nullptr, 0, nullptr);
}
