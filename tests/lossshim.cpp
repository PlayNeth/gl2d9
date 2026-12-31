// lossshim.dll: stands before the system's Direct3D 9 and loses its devices, as Windows does at a mode
// change or Alt+Tab and Wine never does, for tests/glidetest.cpp. (dd2d9's tests/dfshim.cpp, what of it
// gl2d9 needs.) Copied as d3d9.dll beside the program, with d3d9=game in gl2d9.ini (and Wine's
// d3d9=n,b), it loads the system's d3d9.dll (or d3d9real.dll beside it) and gives out its objects behind its own. It
// writes a line to lossshim.txt beside it as it is loaded, and where a crash was.
//
// ShimLose(1) makes every device lost (TestCooperativeLevel and Present answer D3DERR_DEVICELOST),
// ShimLose(2) makes them ready for a reset (D3DERR_DEVICENOTRESET) until Reset, and Reset is refused with
// D3DERR_INVALIDCALL on any thread but the one that made the device, as Windows refuses it. A 9Ex device
// isn't lost so on Windows: either call has it hung (Present answers D3DERR_DEVICEHUNG, the rest goes on)
// until it is made anew. ShimGone(1) takes the adapter away, as a driver that restarts does: no Direct3D 9
// object makes a device, and one made before ShimGone(0) brings it back never will again. ShimCounts gives
// what happened since the last ShimLose(0).
//
// The SHIM environment variable makes it other systems (words separated by commas): "noex", a 9Ex that
// makes no device (d3d9ex=on goes on with Direct3D 9); "fifo", presents that queue for the refresh (60 a
// second, one waiting its turn at most) whatever the interval asked for, as DXVK's do on a display whose
// Vulkan driver has no immediate mode.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "shimcounts.h"

namespace {
char g_dir[MAX_PATH];
// The methods' places in the vtables: IDirect3D9's and IDirect3D9Ex's, IDirect3DDevice9's.
constexpr int kCreateDevice = 16, kCreateDeviceEx = 20;
constexpr int kTestCooperativeLevel = 3, kGetDirect3D = 6, kCreateAdditionalSwapChain = 13, kReset = 16, kPresent = 17;
constexpr int kSwapChainPresent = 3;
bool g_fifo, g_noEx;  // SHIM

using CreateDeviceFn = HRESULT(WINAPI*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                        IDirect3DDevice9**);
using CreateDeviceExFn = HRESULT(WINAPI*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                          D3DDISPLAYMODEEX*, IDirect3DDevice9Ex**);
CRITICAL_SECTION g_cs;

// Direct3D 9's objects are given out as these, which stand before them: each has a method table
// of its own, whose methods are the ones here, or pass the call on to the object. Nothing of
// the object itself is changed. Patching the table all objects of a class share failed on
// Windows (others patch it too, each time an object is made, and took ours for the real
// method: the two called each other until the stack ran out), and so did giving the object
// another table (Windows' Direct3D 9 then crashed).
struct Proxy {
    void** vtbl;
    void* real;
    Proxy* owner;  // a device's Direct3D 9 object; a swap chain's device
};
constexpr int kObjectSlots = 22, kDeviceSlots = 134, kSwapChainSlots = 13;  // (the 9Ex interfaces')

template <typename T>
T* RealOf(T* proxy) {
    return static_cast<T*>(reinterpret_cast<Proxy*>(proxy)->real);
}
// The object's own method, called with RealOf the proxy.
template <typename Fn>
Fn Real(void* proxy, int slot) {
    return reinterpret_cast<Fn>((*static_cast<void***>(RealOf(proxy)))[slot]);
}

// Code that calls the object's method `slot` in place of the proxy's, made once for all of them.
void* Forward(int slot) {
    static BYTE* const code = [] {
        BYTE* const m = static_cast<BYTE*>(
            VirtualAlloc(nullptr, kDeviceSlots * 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        for (int i = 0; m && i < kDeviceSlots; i++) {
            const BYTE op[] = {0x8B, 0x44, 0x24, 0x04,  // mov eax, [esp+4]  (the proxy)
                               0x8B, 0x40, 0x04,        // mov eax, [eax+4]  (real)
                               0x89, 0x44, 0x24, 0x04,  // mov [esp+4], eax
                               0x8B, 0x00,              // mov eax, [eax]
                               0xFF, 0xA0};             // jmp [eax + slot * 4]
            const DWORD at = DWORD(i) * 4;
            memcpy(m + i * 32, op, sizeof(op));
            memcpy(m + i * 32 + sizeof(op), &at, 4);
        }
        return m;
    }();
    return code + slot * 32;
}

struct Method {
    int slot;
    void* fn;
};
template <typename Fn>
Method Ours(int slot, Fn* fn) {
    return {slot, reinterpret_cast<void*>(fn)};
}

void Forget(IUnknown* o);  // (a device let go: below)
HRESULT WINAPI ProxyQueryInterface(IUnknown* o, REFIID iid, void** out) {
    const HRESULT hr = Real<HRESULT(WINAPI*)(void*, REFIID, void**)>(o, 0)(RealOf(o), iid, out);
    if (SUCCEEDED(hr) && out && *out == RealOf(o)) *out = o;
    return hr;
}
ULONG WINAPI ProxyRelease(IUnknown* o) {
    const ULONG left = Real<ULONG(WINAPI*)(void*)>(o, 2)(RealOf(o));
    if (!left) {
        Forget(o);
        delete[] reinterpret_cast<Proxy*>(o)->vtbl;
        delete reinterpret_cast<Proxy*>(o);
    }
    return left;
}

// *object replaced by a proxy of it, with these methods of ours.
template <typename T, size_t N>
void Stand(T** object, int slots, void* owner, const Method (&methods)[N]) {
    void** const vtbl = new void*[size_t(slots)];
    for (int i = 0; i < slots; i++) vtbl[i] = Forward(i);
    vtbl[0] = reinterpret_cast<void*>(ProxyQueryInterface);
    vtbl[2] = reinterpret_cast<void*>(ProxyRelease);
    for (const Method& m : methods)
        if (m.fn) vtbl[m.slot] = m.fn;
    *object = reinterpret_cast<T*>(new Proxy{vtbl, *object, static_cast<Proxy*>(owner)});
}

// ---- lost devices (see the top). The devices alive, each with the thread that made it and
// where it stands: 0 working, 1 lost, 2 to be reset.
struct Device {
    IDirect3DDevice9* dev;
    DWORD thread;
    int state;
    bool ex;
};
std::vector<Device> g_devices;
Counts g_counts;

using TestFn = HRESULT(WINAPI*)(IDirect3DDevice9*);
using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using PresentFn = HRESULT(WINAPI*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using CreateSwapFn = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*, IDirect3DSwapChain9**);
using SwapPresentFn = HRESULT(WINAPI*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

Device* Find(IDirect3DDevice9* d) {  // (g_cs held)
    for (Device& e : g_devices)
        if (e.dev == d) return &e;
    return nullptr;
}

int StateOf(IDirect3DDevice9* d) {
    EnterCriticalSection(&g_cs);
    Device* e = Find(d);
    const int state = e ? e->state : 0;
    LeaveCriticalSection(&g_cs);
    return state;
}

bool IsEx(IDirect3DDevice9* d) {
    EnterCriticalSection(&g_cs);
    const Device* e = Find(d);
    const bool ex = e && e->ex;
    LeaveCriticalSection(&g_cs);
    return ex;
}

// What Present answers on this device (S_OK: Direct3D 9's own answer).
HRESULT Presents(IDirect3DDevice9* d) { return !StateOf(d) ? S_OK : IsEx(d) ? D3DERR_DEVICEHUNG : D3DERR_DEVICELOST; }

HRESULT WINAPI TestCooperativeLevel(IDirect3DDevice9* d) {
    if (IsEx(d)) return Real<TestFn>(d, kTestCooperativeLevel)(RealOf(d));
    const int state = StateOf(d);
    return state == 1   ? D3DERR_DEVICELOST
           : state == 2 ? D3DERR_DEVICENOTRESET
                        : Real<TestFn>(d, kTestCooperativeLevel)(RealOf(d));
}

HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    EnterCriticalSection(&g_cs);
    Device* e = Find(d);
    const bool wrongThread = e && e->thread != GetCurrentThreadId();
    if (wrongThread) InterlockedIncrement(&g_counts.resetsRefused);
    LeaveCriticalSection(&g_cs);
    if (wrongThread) return D3DERR_INVALIDCALL;
    const HRESULT hr = Real<ResetFn>(d, kReset)(RealOf(d), pp);
    EnterCriticalSection(&g_cs);
    e = Find(d);
    if (SUCCEEDED(hr)) {
        g_counts.resets++;
        if (e) e->state = 0;
    } else {
        g_counts.resetsFailed++;
    }
    LeaveCriticalSection(&g_cs);
    return hr;
}

// fifo: each present takes the next refresh, and returns once only one is left waiting.
void Queue() {
    if (!g_fifo) return;
    static LONGLONG next;  // (gl2d9 presents under its device lock: one at a time)
    LARGE_INTEGER now, freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    const LONGLONG period = freq.QuadPart / 60;
    if (!next) next = now.QuadPart;
    const LONGLONG late = now.QuadPart > next + period ? (now.QuadPart - next - 1) / period : 0;
    next += period * (late + 1);
    while (now.QuadPart < next - period) {
        Sleep(1);
        QueryPerformanceCounter(&now);
    }
}

HRESULT WINAPI Present(IDirect3DDevice9* d, const RECT* src, const RECT* dst, HWND h, const RGNDATA* dirty) {
    Queue();
    const HRESULT hr = Presents(d);
    return FAILED(hr) ? hr : Real<PresentFn>(d, kPresent)(RealOf(d), src, dst, h, dirty);
}

HRESULT WINAPI SwapPresent(IDirect3DSwapChain9* s, const RECT* src, const RECT* dst, HWND h, const RGNDATA* dirty,
                           DWORD flags) {
    Queue();
    const HRESULT hr = Presents(reinterpret_cast<IDirect3DDevice9*>(reinterpret_cast<Proxy*>(s)->owner));
    return FAILED(hr) ? hr : Real<SwapPresentFn>(s, kSwapChainPresent)(RealOf(s), src, dst, h, dirty, flags);
}

void Forget(IUnknown* o) {
    EnterCriticalSection(&g_cs);
    if (Device* e = Find(reinterpret_cast<IDirect3DDevice9*>(o))) *e = Device{};
    LeaveCriticalSection(&g_cs);
}

HRESULT WINAPI DeviceGetDirect3D(IDirect3DDevice9* d, IDirect3D9** out) {
    if (!out) return D3DERR_INVALIDCALL;
    *out = reinterpret_cast<IDirect3D9*>(reinterpret_cast<Proxy*>(d)->owner);
    (*out)->AddRef();
    return D3D_OK;
}

HRESULT WINAPI CreateSwapChain(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp, IDirect3DSwapChain9** out) {
    const HRESULT hr = Real<CreateSwapFn>(d, kCreateAdditionalSwapChain)(RealOf(d), pp, out);
    if (SUCCEEDED(hr) && out && *out) Stand(out, kSwapChainSlots, d, {Ours(kSwapChainPresent, SwapPresent)});
    return hr;
}

// A device made: `made` its creation's result.
HRESULT NoteDevice(HRESULT made, void* d3d, IDirect3DDevice9** out, bool ex) {
    if (SUCCEEDED(made)) {
        Stand(out, kDeviceSlots, d3d,
              {Ours(kGetDirect3D, DeviceGetDirect3D), Ours(kTestCooperativeLevel, TestCooperativeLevel),
               Ours(kReset, Reset), Ours(kPresent, Present), Ours(kCreateAdditionalSwapChain, CreateSwapChain)});
        EnterCriticalSection(&g_cs);
        g_counts.devicesMade++;
        if (ex) g_counts.devicesEx++;
        Device* free = Find(nullptr);  // (a place of one let go)
        if (!free) free = &g_devices.emplace_back();
        *free = Device{*out, GetCurrentThreadId(), 0, ex};
        LeaveCriticalSection(&g_cs);
    }
    return made;
}

// The adapter gone (ShimGone): the last Direct3D 9 objects made (more than gl2d9 has at once),
// and whether they have seen it go.
struct Object {
    IDirect3D9* d3d;
    bool blind;
};
Object g_objects[16];
int g_nextObject;
bool g_gone;
void NoteObject(IDirect3D9* d) {
    EnterCriticalSection(&g_cs);
    for (Object& o : g_objects)
        if (o.d3d == d) o.d3d = nullptr;  // (one let go, its address used again)
    g_objects[g_nextObject++ % 16] = Object{d, g_gone};
    LeaveCriticalSection(&g_cs);
}

// A device is about to be made with `d`. false: the adapter is gone, for this object.
bool Making(IDirect3D9* d) {
    EnterCriticalSection(&g_cs);
    bool blind = false;
    for (const Object& o : g_objects) blind |= o.d3d == d && o.blind;
    if (blind) g_counts.devicesRefused++;
    LeaveCriticalSection(&g_cs);
    return !blind;
}

HRESULT WINAPI CreateDevice(IDirect3D9* d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                            D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    if (!Making(d)) return D3DERR_NOTAVAILABLE;
    return NoteDevice(Real<CreateDeviceFn>(d, kCreateDevice)(RealOf(d), adapter, type, focus, flags, pp, out), d, out,
                      false);
}

HRESULT WINAPI CreateDeviceEx(IDirect3D9Ex* d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                              D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* mode, IDirect3DDevice9Ex** out) {
    if (g_noEx) return D3DERR_NOTAVAILABLE;
    if (!Making(d)) return D3DERR_NOTAVAILABLE;
    return NoteDevice(Real<CreateDeviceExFn>(d, kCreateDeviceEx)(RealOf(d), adapter, type, focus, flags, pp, mode, out),
                      d, reinterpret_cast<IDirect3DDevice9**>(out), true);
}
}  // namespace

// Where a crash was, for a test run on a machine elsewhere: the exception, and what on the stack
// lies in a module's code (lossshim.txt, the first two only).
static void Where(FILE* f, const void* p) {
    HMODULE m = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(p), &m))
        GetModuleFileNameA(m, name, sizeof(name));
    const char* const slash = strrchr(name, '\\');
    fprintf(f, " %s+0x%lx", slash ? slash + 1 : name,
            DWORD(reinterpret_cast<ULONG_PTR>(p) - reinterpret_cast<ULONG_PTR>(m)));
}
static LONG CALLBACK Crashed(EXCEPTION_POINTERS* e) {
    static LONG told;
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || InterlockedIncrement(&told) > 2)
        return EXCEPTION_CONTINUE_SEARCH;
    char path[MAX_PATH + 16];
    snprintf(path, sizeof(path), "%slossshim.txt", g_dir);
    if (FILE* f = fopen(path, "a")) {
        fprintf(f, "access violation at");
        Where(f, e->ExceptionRecord->ExceptionAddress);
        fprintf(f, " (%s 0x%lx); on the stack:", e->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
                DWORD(e->ExceptionRecord->ExceptionInformation[1]));
        const auto* sp = reinterpret_cast<void* const*>(e->ContextRecord->Esp);
        MEMORY_BASIC_INFORMATION mi;
        if (VirtualQuery(sp, &mi, sizeof(mi))) {
            const auto* const end = reinterpret_cast<void* const*>(static_cast<BYTE*>(mi.BaseAddress) + mi.RegionSize);
            for (int n = 0; sp < end && n < 24; sp++) {
                MEMORY_BASIC_INFORMATION at;
                if (!VirtualQuery(*sp, &at, sizeof(at)) || at.Type != MEM_IMAGE ||
                    !(at.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
                    continue;
                Where(f, *sp);
                n++;
            }
        }
        fprintf(f, "\n");
        fclose(f);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&g_cs);
        AddVectoredExceptionHandler(1, Crashed);
        GetModuleFileNameA(inst, g_dir, MAX_PATH);
        if (char* slash = strrchr(g_dir, '\\')) slash[1] = 0;
        if (strchr(g_dir, '?')) g_dir[0] = 0;  // (not in this code page: the current folder, the run's)
        char mode[64] = "";
        GetEnvironmentVariableA("SHIM", mode, sizeof(mode));
        g_fifo = strstr(mode, "fifo") != nullptr;
        g_noEx = strstr(mode, "noex") != nullptr;
        char path[MAX_PATH + 16];
        snprintf(path, sizeof(path), "%slossshim.txt", g_dir);
        if (FILE* f = fopen(path, "a")) {
            fprintf(f, "lossshim.dll loaded%s%s\n", g_fifo ? " (fifo)" : "", g_noEx ? " (noex)" : "");
            fclose(f);
        }
    }
    return TRUE;
}

// stage 1: every device lost; 2: to be reset; 0: the counts start again (the devices stay as
// they are).
extern "C" __declspec(dllexport) void WINAPI ShimLose(int stage) {
    EnterCriticalSection(&g_cs);
    if (stage == 0) {
        g_counts = Counts{};
    } else {
        for (Device& e : g_devices)
            if (e.dev) e.state = stage;
    }
    LeaveCriticalSection(&g_cs);
}

// 1: the adapter gone, for every Direct3D 9 object there is; 0: back, for the ones made from now on.
extern "C" __declspec(dllexport) void WINAPI ShimGone(int gone) {
    EnterCriticalSection(&g_cs);
    g_gone = gone != 0;
    if (g_gone)
        for (Object& o : g_objects) o.blind = true;
    LeaveCriticalSection(&g_cs);
}

extern "C" __declspec(dllexport) void WINAPI ShimCounts(void* out) {
    EnterCriticalSection(&g_cs);
    memcpy(out, &g_counts, sizeof(g_counts));
    LeaveCriticalSection(&g_cs);
}

// The references to every device there is. (Each texture, surface, buffer, shader or state block
// of a device holds one: what is alive on the devices.)
extern "C" __declspec(dllexport) LONG WINAPI ShimLive() {
    LONG n = 0;
    EnterCriticalSection(&g_cs);
    for (Device& e : g_devices)
        if (e.dev) {
            e.dev->AddRef();
            n += LONG(e.dev->Release());
        }
    LeaveCriticalSection(&g_cs);
    return n;
}

// The `name` of the Direct3D 9 behind this one: d3d9real.dll beside it (DXVK's), else the system's. Null
// where that is this one again, or has none.
static FARPROC System(const char* name) {
    static const HMODULE sys = [] {
        char path[MAX_PATH + 16];
        snprintf(path, sizeof(path), "%sd3d9real.dll", g_dir);
        if (const HMODULE real = LoadLibraryA(path)) return real;
        const UINT n = GetSystemDirectoryA(path, MAX_PATH);
        if (!n || n >= MAX_PATH) return HMODULE(nullptr);
        strcat(path, "\\d3d9.dll");
        HMODULE self = nullptr;
        const HMODULE m = LoadLibraryA(path);
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&System), &self);
        return m != self ? m : HMODULE(nullptr);
    }();
    return sys ? GetProcAddress(sys, name) : nullptr;
}

template <typename T>
static void StandForObject(T** out) {
    Stand(out, kObjectSlots, nullptr, {Ours(kCreateDevice, CreateDevice), Ours(kCreateDeviceEx, CreateDeviceEx)});
    NoteObject(*out);
}

// (d3d9.h declares them without dllexport, which Clang warns of here: the same functions, exported.)
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdll-attribute-on-redeclaration"
#endif
extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
    static const auto create =
        reinterpret_cast<decltype(&Direct3DCreate9)>(reinterpret_cast<void*>(System("Direct3DCreate9")));
    IDirect3D9* d = create ? create(sdk) : nullptr;
    if (d) StandForObject(&d);
    return d;
}

extern "C" __declspec(dllexport) HRESULT WINAPI Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex** out) {
    static const auto create =
        reinterpret_cast<decltype(&Direct3DCreate9Ex)>(reinterpret_cast<void*>(System("Direct3DCreate9Ex")));
    const HRESULT hr = create ? create(sdk, out) : D3DERR_NOTAVAILABLE;
    if (FAILED(hr)) return hr;
    StandForObject(out);
    return hr;
}
#ifdef __clang__
#pragma clang diagnostic pop
#endif
