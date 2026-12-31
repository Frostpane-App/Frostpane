#include <App/app.hpp>
#include <windows.h>
#include <cwchar>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    if (const wchar_t* pid = wcsstr(args, L"--guard ")) {
        FrostpaneGuard(wcstoul(pid + 8, nullptr, 10));
        return 0;
    }
    if (wcsstr(args, L"--quit")) {
        FrostpaneQuit();
        return 0;
    }
    return FrostpaneRun(wcsstr(args, L"--tray") != nullptr);
}
