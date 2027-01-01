// Uninstall.exe: removes Frostpane from the folder it lies in.
// Statically linked, because the DLLs next to it are being deleted.
//
// It starts as the normal user and asks. Only the part in Program Files runs elevated ("/remove"), so the user's own
// files are never deleted with administrator rights. "/quiet" asks nothing and keeps the user's plugins.
#include <Core/core.hpp>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <cwchar>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using fp::trw;
namespace {
constexpr const wchar_t* kKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Frostpane";
constexpr const wchar_t* kFiles[] = {L"Frostpane.exe",   L"Frostpane.dll",      L"Frostpane.Core.dll", L"lua55.dll",
                                     L"libstdc++-6.dll", L"libgcc_s_seh-1.dll", L"libwinpthread-1.dll"};
constexpr UINT kQuitApp = WM_APP + 6;  // WM_QUIT_APP in App/widget.hpp

fs::path self() {
    wchar_t p[32768];
    GetModuleFileNameW(nullptr, p, 32768);
    return p;
}
bool registered(const fs::path& dir) {
    wchar_t p[32768];
    DWORD size = sizeof p;
    return RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"InstallLocation", RRF_RT_REG_SZ, nullptr, p, &size) ==
               ERROR_SUCCESS &&
           _wcsicmp(p, dir.c_str()) == 0;
}
bool writable(const fs::path& dir) {
    HANDLE h = CreateFileW((dir / L".write-test").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
/// Closes the Frostpane that runs from this folder; another copy is left alone.
/// `mainOne`: the one with the window. The others only wait for it, to return the taskbar.
void stopApp(const fs::path& exe, bool mainOne) {
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(all, &e); ok; ok = Process32NextW(all, &e)) {
        if (_wcsicmp(e.szExeFile, L"Frostpane.exe") != 0) continue;
        DWORD owner = 0;
        HWND w = FindWindowW(L"FrostpaneStore", nullptr);
        if (w) GetWindowThreadProcessId(w, &owner);
        if ((owner == e.th32ProcessID) != mainOne) continue;
        HANDLE p =
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, e.th32ProcessID);
        if (!p) continue;
        wchar_t path[32768];
        DWORD n = 32768;
        if (QueryFullProcessImageNameW(p, 0, path, &n) && _wcsicmp(path, exe.c_str()) == 0) {
            if (mainOne) PostMessageW(w, kQuitApp, 0, 0);
            if (WaitForSingleObject(p, 3000) != WAIT_OBJECT_0) {
                TerminateProcess(p, 0);
                WaitForSingleObject(p, 3000);
            }
        }
        CloseHandle(p);
    }
    CloseHandle(all);
}
/// A running .exe cannot delete itself: cmd waits for it to end, then deletes it and the folder if that is empty.
void deleteSelfLater(const fs::path& me) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmd = std::wstring(sys) + L"\\cmd.exe", exe = L"\"" + me.wstring() + L"\"";
    // cmd drops the outermost pair of quotes after /c and keeps the inner ones
    std::wstring line = L"\"" + cmd + L"\" /d /c \"(for /l %i in (1,1,300) do @if exist " + exe + L" (del /f /q " +
                        exe + L" >nul 2>&1 & " + sys + L"\\ping.exe -n 2 127.0.0.1 >nul))";
    line += L" & rmdir \"" + me.parent_path().wstring() + L"\"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmd.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sys, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
/// Deletes only what the installer put there. Returns 0 when everything is gone.
int removeProgram() {
    const fs::path me = self(), dir = me.parent_path();
    const bool ours = registered(dir);
    for (bool mainOne : {true, false}) stopApp(dir / L"Frostpane.exe", mainOne);
    int failed = 0;
    std::error_code ec;
    for (auto f : kFiles) {
        fs::remove(dir / f, ec);
        failed += (bool)ec;
    }
    for (auto d : {L"plugins", L"themes", L"lang"}) {
        fs::remove_all(dir / d, ec);
        failed += (bool)ec;
    }
    if (failed) return 1;  // stays listed in Windows, so it can be tried again
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Frostpane");
    if (ours) RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kKey, KEY_WOW64_64KEY, 0);
    deleteSelfLater(me);
    return 0;
}
int removeElevated() {
    const std::wstring me = self().wstring();
    SHELLEXECUTEINFOW e{};
    e.cbSize = sizeof e;
    e.fMask = SEE_MASK_NOCLOSEPROCESS;
    e.lpVerb = L"runas";
    e.lpFile = me.c_str();
    e.lpParameters = L"/remove";
    if (!ShellExecuteExW(&e) || !e.hProcess) return GetLastError() == ERROR_CANCELLED ? 2 : 1;
    WaitForSingleObject(e.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(e.hProcess, &code);
    CloseHandle(e.hProcess);
    return (int)code;
}
fs::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    fs::path r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}
bool ask(bool& data) {
    const std::wstring yes = trw("Uninstall"), no = trw("Cancel"), title = trw("Uninstall Frostpane?"),
                       text = trw("The program and its widgets will be removed from this computer."),
                       check = trw("Also delete my installed plugins and settings");
    TASKDIALOG_BUTTON buttons[] = {{IDOK, yes.c_str()}, {IDCANCEL, no.c_str()}};
    TASKDIALOGCONFIG c{};
    c.cbSize = sizeof c;
    c.hInstance = GetModuleHandleW(nullptr);
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    c.pszWindowTitle = L"Frostpane";
    c.pszMainIcon = MAKEINTRESOURCEW(1);
    c.pszMainInstruction = title.c_str();
    c.pszContent = text.c_str();
    c.pszVerificationText = check.c_str();
    c.cButtons = 2;
    c.pButtons = buttons;
    c.nDefaultButton = IDCANCEL;
    int pressed = 0;
    BOOL checked = FALSE;
    if (FAILED(TaskDialogIndirect(&c, &pressed, nullptr, &checked))) return false;
    data = checked;
    return pressed == IDOK;
}
void tell(const std::wstring& title, const std::wstring& text, PCWSTR icon) {
    TaskDialog(nullptr, GetModuleHandleW(nullptr), L"Frostpane", title.c_str(), text.c_str(), TDCBF_CLOSE_BUTTON, icon,
               nullptr);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    if (wcscmp(args, L"/remove") == 0) return removeProgram();
    const bool quiet = _wcsicmp(args, L"/quiet") == 0;
    const fs::path dir = self().parent_path();
    try {
        fp::useLanguage(dir / L"lang");  // now, before it is deleted
    } catch (const std::exception&) {    // damaged: English is enough here
    }
    if (!fs::exists(dir / L"Frostpane.Core.dll") && !registered(dir)) {
        if (!quiet)
            tell(trw("Frostpane is not here"), trw("Uninstall.exe must be in the folder of the program."),
                 TD_ERROR_ICON);
        return 1;
    }
    bool data = false;
    if (!quiet && !ask(data)) return 2;
    const bool ours = registered(dir);
    const int code = writable(dir) ? removeProgram() : removeElevated();
    if (code != 0) {
        if (!quiet && code != 2)
            tell(trw("The uninstallation did not finish"), trw("Some files could not be deleted. Please try again."),
                 TD_ERROR_ICON);
        return code;
    }
    std::error_code ec;
    if (ours) fs::remove(knownFolder(FOLDERID_Programs) / L"Frostpane.lnk", ec);
    if (auto local = knownFolder(FOLDERID_LocalAppData); data && !local.empty())
        fs::remove_all(local / L"Frostpane", ec);
    if (!quiet)
        tell(trw("Frostpane has been uninstalled"),
             data ? trw("The plugins and settings are deleted too.") : trw("Your plugins and settings were kept."),
             TD_INFORMATION_ICON);
    return 0;
}
