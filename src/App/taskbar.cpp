#include <App/app.hpp>
#include <App/taskbar.hpp>
#include <string>

namespace {
constexpr const wchar_t* kMark = L"FrostpaneHidden";  // stays on the taskbar's window as long as that window exists

HWND taskbar() { return FindWindowW(L"Shell_TrayWnd", nullptr); }
void hide() {
    if (HWND h = taskbar()) {
        SetPropW(h, kMark, (HANDLE)1);
        ShowWindow(h, SW_HIDE);
    }
}
/// Windows shows it again on its own, for example with the Start menu.
void CALLBACK shown(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG, DWORD, DWORD) {
    if (object == OBJID_WINDOW && h == taskbar() && GetPropW(h, kMark)) ShowWindow(h, SW_HIDE);
}
void startGuard() {
    static bool started = false;
    if (started) return;
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(exe) + L"\" --guard " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    started = true;
}
}  // namespace

void restoreTaskbar() {
    if (HWND h = taskbar(); h && RemovePropW(h, kMark)) ShowWindow(h, SW_SHOWNA);
}
HiddenTaskbar::HiddenTaskbar() {
    startGuard();
    DWORD pid = 0;
    const DWORD thread = GetWindowThreadProcessId(taskbar(), &pid);
    hide();
    if (thread)
        hook_ =
            SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, shown, pid, thread, WINEVENT_OUTOFCONTEXT);
}
HiddenTaskbar::~HiddenTaskbar() {
    if (hook_) UnhookWinEvent(hook_);
    restoreTaskbar();
}

void FrostpaneGuard(unsigned long pid) {
    if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        WaitForSingleObject(p, INFINITE);
        CloseHandle(p);
    }
    restoreTaskbar();
}
void FrostpaneQuit() {
    HWND h = FindWindowW(L"FrostpaneStore", nullptr);
    if (!h) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(h, WM_APP + 6 /* WM_QUIT_APP */, 0, 0);
    if (p) {
        WaitForSingleObject(p, 5000);
        CloseHandle(p);
    }
}
