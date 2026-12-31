// ===== NyxESP — overlay GDI transparente para FiveM / GTA V =====
#include <Windows.h>
#include <TlHelp32.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

// ================== MATH ==================
struct Vec3 { float x, y, z; };
struct Vec2 { float x, y; };

static inline float Len(const Vec3& v) { return std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z); }
static inline Vec3 Sub(const Vec3& a, const Vec3& b) { return { a.x-b.x, a.y-b.y, a.z-b.z }; }

struct ViewMatrix {
    float m[4][4];
    bool W2S(const Vec3& w, Vec2& out, int sw, int sh) const {
        float c[4];
        c[0] = w.x*m[0][0] + w.y*m[0][1] + w.z*m[0][2] + m[0][3];
        c[1] = w.x*m[1][0] + w.y*m[1][1] + w.z*m[1][2] + m[1][3];
        c[2] = w.x*m[2][0] + w.y*m[2][1] + w.z*m[2][2] + m[2][3];
        c[3] = w.x*m[3][0] + w.y*m[3][1] + w.z*m[3][2] + m[3][3];
        if (c[3] < 0.01f) return false;
        float inv = 1.f / c[3];
        out.x = (sw * 0.5f) + (sw * 0.5f) * (c[0] * inv);
        out.y = (sh * 0.5f) - (sh * 0.5f) * (c[1] * inv);
        return true;
    }
};

// ================== OFFSETS GTA V b3258 ==================
namespace Off {
    constexpr uintptr_t WorldPtr    = 0x0259B840;
    constexpr uintptr_t LocalPlayer = 0x0259B858;
    constexpr uintptr_t ViewMatrix  = 0x0259B8E0;
    constexpr uintptr_t Health      = 0x280;
    constexpr uintptr_t Armor       = 0x2E0;
    constexpr uintptr_t Pos         = 0x90;
}

// ================== MEM ==================
class Mem {
public:
    HANDLE hProc = nullptr;
    DWORD pid = 0;
    uintptr_t base = 0;

    bool EnableDebugPrivilege() {
        HANDLE hToken;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
            return false;
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &tp.Privileges[0].Luid);
        bool ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr) != 0;
        CloseHandle(hToken);
        return ok;
    }

    bool Attach() {
        EnableDebugPrivilege();
        const wchar_t* names[] = { L"FiveM_GTAProcess.exe", L"GTA5.exe", L"FiveM.exe" };
        for (auto n : names) if (AttachByName(n)) return true;
        return false;
    }

    bool AttachByName(const wchar_t* n) {
        HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (s == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W pe{ sizeof(pe) };
        bool found = false;
        if (Process32FirstW(s, &pe)) {
            do { if (_wcsicmp(pe.szExeFile, n) == 0) { pid = pe.th32ProcessID; found = true; break; } }
            while (Process32NextW(s, &pe));
        }
        CloseHandle(s);
        if (!found) return false;

        hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
        if (!hProc) return false;

        HANDLE ms = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        MODULEENTRY32W me{ sizeof(me) };
        if (Module32FirstW(ms, &me)) base = (uintptr_t)me.modBaseAddr;
        CloseHandle(ms);
        return base != 0;
    }

    template<typename T> T Read(uintptr_t a) {
        T v{}; ReadProcessMemory(hProc, (LPCVOID)a, &v, sizeof(T), nullptr); return v;
    }
};

static uintptr_t GetLocalPlayer(Mem& m) { return m.Read<uintptr_t>(m.base + Off::LocalPlayer); }
static uintptr_t GetWorld(Mem& m) { return m.Read<uintptr_t>(m.base + Off::WorldPtr); }

static std::vector<uintptr_t> GetPedList(Mem& m) {
    std::vector<uintptr_t> out;
    uintptr_t world = GetWorld(m);
    if (!world) return out;
    uintptr_t pedList = m.Read<uintptr_t>(world + 0x8);
    if (!pedList) return out;
    uintptr_t pedPtr = m.Read<uintptr_t>(pedList + 0x10);
    if (!pedPtr) return out;
    for (int i = 0; i < 128; ++i) {
        uintptr_t e = m.Read<uintptr_t>(pedPtr + i * 0x8);
        if (e) out.push_back(e);
    }
    return out;
}

// ================== GDI OVERLAY ==================
static bool g_running = true;
static HDC g_dc = nullptr;
static HDC g_memDC = nullptr;
static HBITMAP g_bmp = nullptr;
static int g_w = 0, g_h = 0;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_DESTROY) { PostQuitMessage(0); g_running = false; return 0; }
    return DefWindowProcW(h, m, w, l);
}

static void DrawESP(Mem& mem, HDC dc, int sw, int sh) {
    uintptr_t local = GetLocalPlayer(mem);
    if (!local) return;
    auto ents = GetPedList(mem);
    Vec3 lp = mem.Read<Vec3>(local + Off::Pos);
    ViewMatrix vm = mem.Read<ViewMatrix>(mem.base + Off::ViewMatrix);

    HPEN penBox = CreatePen(PS_SOLID, 1, RGB(0, 255, 0));
    HPEN penLine = CreatePen(PS_SOLID, 1, RGB(0, 180, 0));
    HBRUSH brushHp = CreateSolidBrush(RGB(0, 220, 0));
    HBRUSH brushBg = CreateSolidBrush(RGB(40, 40, 40));
    HGDIOBJ oldPen = SelectObject(dc, penBox);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 255, 0));

    for (auto e : ents) {
        if (!e || e == local) continue;
        float hp = (float)mem.Read<int>(e + Off::Health);
        if (hp <= 0.f) continue;

        Vec3 pos = mem.Read<Vec3>(e + Off::Pos);
        Vec2 headScr, feetScr;
        if (!vm.W2S({ pos.x, pos.y, pos.z + 0.9f }, headScr, sw, sh)) continue;
        if (!vm.W2S(pos, feetScr, sw, sh)) continue;

        float h = feetScr.y - headScr.y;
        float w = h * 0.5f;
        int x1 = (int)(headScr.x - w * 0.5f);
        int x2 = (int)(headScr.x + w * 0.5f);
        int y1 = (int)headScr.y;
        int y2 = (int)feetScr.y;

        // caixa
        SelectObject(dc, penBox);
        Rectangle(dc, x1, y1, x2, y2);

        // linha de vida
        int barX = x1 - 6;
        Rectangle(dc, barX, y1, barX + 4, y2);
        float filled = h * (hp / 200.f);
        RECT rf{ barX + 1, (LONG)(y2 - filled), barX + 3, y2 };
        FillRect(dc, &rf, brushHp);

        // linha do topo ate o centro (snapline)
        SelectObject(dc, penLine);
        MoveToEx(dc, sw / 2, sh, nullptr);
        LineTo(dc, (int)(headScr.x), y2);

        // distancia
        float d = Len(Sub(pos, lp));
        char buf[32]; snprintf(buf, sizeof(buf), "%.0fm", d);
        TextOutA(dc, x1, y2 + 2, buf, (int)strlen(buf));
    }

    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(penBox);
    DeleteObject(penLine);
    DeleteObject(brushHp);
    DeleteObject(brushBg);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    Mem mem;
    if (!mem.Attach()) {
        MessageBoxW(nullptr,
            L"FiveM_GTAProcess.exe / GTA5.exe nao encontrado.\n"
            L"Abra o FiveM, entre no servidor e rode o NyxESP como Administrador.",
            L"Nyx ESP - erro", MB_OK | MB_ICONERROR);
        return 1;
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = L"NyxEspClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    g_w = GetSystemMetrics(SM_CXSCREEN);
    g_h = GetSystemMetrics(SM_CYSCREEN);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        L"NyxEspClass", L"NyxESP", WS_POPUP,
        0, 0, g_w, g_h, nullptr, nullptr, hi, nullptr);
    if (!hwnd) return 1;

    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 0, LWA_COLORKEY);
    ShowWindow(hwnd, SW_SHOW);

    g_dc = GetDC(hwnd);
    g_memDC = CreateCompatibleDC(g_dc);
    g_bmp = CreateCompatibleBitmap(g_dc, g_w, g_h);
    SelectObject(g_memDC, g_bmp);

    MSG msg{};
    while (g_running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) g_running = false;
        }
        if (!g_running) break;
        if (GetAsyncKeyState(VK_END) & 1) break;

        // limpa o buffer com preto (que e a cor transparente)
        HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
        RECT full{ 0, 0, g_w, g_h };
        FillRect(g_memDC, &full, black);
        DeleteObject(black);

        DrawESP(mem, g_memDC, g_w, g_h);

        BitBlt(g_dc, 0, 0, g_w, g_h, g_memDC, 0, 0, SRCCOPY);
        Sleep(16);
    }

    if (g_bmp) DeleteObject(g_bmp);
    if (g_memDC) DeleteDC(g_memDC);
    if (g_dc) ReleaseDC(hwnd, g_dc);
    if (hwnd) DestroyWindow(hwnd);
    if (mem.hProc) CloseHandle(mem.hProc);
    return 0;
}
