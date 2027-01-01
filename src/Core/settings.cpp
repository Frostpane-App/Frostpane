#include <Core/core.hpp>
#include <Core/settings.hpp>
#include <windows.h>
#include <powrprof.h>
#include <shlobj.h>
#include <algorithm>
#include <thread>

namespace fp {
namespace {
constexpr const wchar_t* kColors = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr const wchar_t* kVersion = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
constexpr const wchar_t* kProcessor = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";

DWORD number(HKEY root, const wchar_t* key, const wchar_t* name, DWORD fallback) {
    DWORD value = 0, size = sizeof value;
    return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS ? value : fallback;
}
std::string words(const wchar_t* key, const wchar_t* name) {
    wchar_t value[256];
    DWORD size = sizeof value;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return "";
    std::string s = utf8(value);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}
/// On its own thread: a program that does not respond would hold us up.
void announce(WPARAM what, const wchar_t* area) {
    std::thread([=] {
        DWORD_PTR answer = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, what, (LPARAM)area, SMTO_ABORTIFHUNG, 200, &answer);
    }).detach();
}
// Switches that are one number in the registry of the user
constexpr const wchar_t* kExplorer = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
constexpr const wchar_t* kBar = L"Software\\Microsoft\\GameBar";
struct Switch {
    const char* name;
    const wchar_t *key, *value;
    DWORD on, off;
    bool usual;           // without the value
    const wchar_t* area;  // who has to be told
};
constexpr Switch kSwitches[] = {
    {"dark_apps", kColors, L"AppsUseLightTheme", 0, 1, false, L"ImmersiveColorSet"},
    {"dark_windows", kColors, L"SystemUsesLightTheme", 0, 1, false, L"ImmersiveColorSet"},
    {"transparency", kColors, L"EnableTransparency", 1, 0, true, L"ImmersiveColorSet"},
    {"accent_windows", kColors, L"ColorPrevalence", 1, 0, false, L"ImmersiveColorSet"},
    {"accent_titles", L"Software\\Microsoft\\Windows\\DWM", L"ColorPrevalence", 1, 0, false, L"ImmersiveColorSet"},
    {"clipboard_history", L"Software\\Microsoft\\Clipboard", L"EnableClipboardHistory", 1, 0, false, nullptr},
    {"extensions", kExplorer, L"HideFileExt", 0, 1, false, L"Explorer"},
    {"hidden_files", kExplorer, L"Hidden", 1, 2, false, L"Explorer"},
    {"snap_suggestions", kExplorer, L"SnapAssist", 1, 0, true, nullptr},
    {"notifications", L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications", L"ToastEnabled", 1, 0, true,
     nullptr},
    {"game_mode", kBar, L"AutoGameModeEnabled", 1, 0, true, nullptr},
    {"game_button", kBar, L"UseNexusForGameBarEnabled", 1, 0, true, nullptr},
    {"captures", L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", 1, 0, true, nullptr},
    {"capture_always", L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"HistoricalCaptureEnabled", 1, 0,
     false, nullptr},
    {"storage_sense", L"Software\\Microsoft\\Windows\\CurrentVersion\\StorageSense\\Parameters\\StoragePolicy", L"01",
     1, 0, false, nullptr},
    {"advertising", L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", 1, 0, true, nullptr},
    {"tailored", L"Software\\Microsoft\\Windows\\CurrentVersion\\Privacy",
     L"TailoredExperiencesWithDiagnosticDataEnabled", 1, 0, true, nullptr},
    {"start_tracking", kExplorer, L"Start_TrackProgs", 1, 0, true, nullptr},
};
// Switches and numbers that Windows has functions for
struct Parameter {
    const char* name;
    UINT get, set;
    int least, most;
    bool inPointer;  // where the new value goes: in the pointer itself, or in the number before it
};
constexpr Parameter kParameters[] = {
    {"animations", SPI_GETCLIENTAREAANIMATION, SPI_SETCLIENTAREAANIMATION, 0, 1, true},
    {"mouse", SPI_GETMOUSESPEED, SPI_SETMOUSESPEED, 1, 20, true},
    {"wheel", SPI_GETWHEELSCROLLLINES, SPI_SETWHEELSCROLLLINES, 1, 20, false},
    {"pointer_shadow", SPI_GETCURSORSHADOW, SPI_SETCURSORSHADOW, 0, 1, true},
    {"pointer_hide", SPI_GETMOUSEVANISH, SPI_SETMOUSEVANISH, 0, 1, true},
    {"pointer_find", SPI_GETMOUSESONAR, SPI_SETMOUSESONAR, 0, 1, true},
    {"snap", SPI_GETWINARRANGING, SPI_SETWINARRANGING, 0, 1, true},
    {"key_delay", SPI_GETKEYBOARDDELAY, SPI_SETKEYBOARDDELAY, 0, 3, false},
    {"key_speed", SPI_GETKEYBOARDSPEED, SPI_SETKEYBOARDSPEED, 0, 31, false},
    {"drag_windows", SPI_GETDRAGFULLWINDOWS, SPI_SETDRAGFULLWINDOWS, 0, 1, false},
    {"message_time", SPI_GETMESSAGEDURATION, SPI_SETMESSAGEDURATION, 5, 300, true},
};
// Minutes until the screen turns off and the computer sleeps, when plugged in; 0 never
constexpr GUID kVideo = {0x7516b95f, 0xf776, 0x4464, {0x8c, 0x53, 0x06, 0x16, 0x7f, 0x40, 0xcc, 0x99}};
constexpr GUID kVideoIdle = {0x3c0bc021, 0xc8a8, 0x4e07, {0xa9, 0x73, 0x6b, 0x14, 0xcb, 0xcb, 0x2b, 0x7e}};
constexpr GUID kSleep = {0x238c9fa8, 0x0aad, 0x41ed, {0x83, 0xf4, 0x97, 0xbe, 0x24, 0x2c, 0x8f, 0x20}};
constexpr GUID kSleepIdle = {0x29f6c1db, 0x86da, 0x48c5, {0x9f, 0xdb, 0xf2, 0xb6, 0x7b, 0x1f, 0x44, 0xda}};
/// wanted < 0: only reads it.
int idleTime(const GUID& group, const GUID& what, int wanted) {
    GUID* plan = nullptr;
    DWORD seconds = 0;
    if (PowerGetActiveScheme(nullptr, &plan)) return -1;
    bool ok;
    if (wanted < 0)
        ok = !PowerReadACValueIndex(nullptr, plan, &group, &what, &seconds);
    else
        ok = !PowerWriteACValueIndex(nullptr, plan, &group, &what, (DWORD)wanted * 60) &&
             !PowerSetActiveScheme(nullptr, plan);
    LocalFree(plan);
    return !ok ? -1 : wanted < 0 ? (int)(seconds / 60) : wanted;
}
std::string windowsName() {
    const std::string build = words(kVersion, L"CurrentBuildNumber");
    // Windows 11 still calls itself Windows 10 here.
    const std::string name = atoi(build.c_str()) >= 22000 ? "Windows 11" : "Windows 10";
    return name + " " + words(kVersion, L"DisplayVersion") + " (" + build + "." +
           std::to_string(number(HKEY_LOCAL_MACHINE, kVersion, L"UBR", 0)) + ")";
}
std::string graphicsName() {
    DISPLAY_DEVICEW d{};
    d.cb = sizeof d;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); i++)
        if (d.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) return utf8(d.DeviceString);
    return "";
}
}  // namespace

Settings settings() {
    static const std::string windows = windowsName(), processor = words(kProcessor, L"ProcessorNameString"),
                             board = words(L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"BaseBoardProduct"),
                             graphics = graphicsName();
    Settings s;
    for (auto& w : kSwitches)
        s.values[w.name] = number(HKEY_CURRENT_USER, w.key, w.value, w.usual ? w.on : w.off) == w.on;
    for (auto& p : kParameters) {
        int value = 0;
        if (SystemParametersInfoW(p.get, 0, &value, 0)) s.values[p.name] = value;
    }
    int mouse[3]{};
    STICKYKEYS sticky{sizeof sticky, 0};
    TOGGLEKEYS sounds{sizeof sounds, 0};
    SystemParametersInfoW(SPI_GETMOUSE, 0, mouse, 0);
    SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof sticky, &sticky, 0);
    SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof sounds, &sounds, 0);
    s.values["pointer_precision"] = mouse[2] != 0;
    s.values["sticky_keys"] = (sticky.dwFlags & SKF_STICKYKEYSON) != 0;
    s.values["toggle_sounds"] = (sounds.dwFlags & TKF_TOGGLEKEYSON) != 0;
    s.values["left_handed"] = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    s.values["double_click"] = (int)GetDoubleClickTime();
    s.values["screen_off"] = idleTime(kVideo, kVideoIdle, -1);
    s.values["sleep"] = idleTime(kSleep, kSleepIdle, -1);
    wchar_t name[256];
    DWORD size = 256;
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, name, &size)) s.texts["computer"] = utf8(name);
    size = 256;
    if (GetUserNameW(name, &size)) s.texts["user"] = utf8(name);
    s.texts["windows"] = windows;
    s.texts["processor"] = processor;
    s.texts["board"] = board;
    s.texts["graphics"] = graphics;
    if (GetUserDefaultLocaleName(name, 256)) s.texts["locale"] = utf8(name);
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &now, nullptr, name, 256, nullptr))
        s.texts["date"] = utf8(name);
    if (GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, nullptr, name, 256)) s.texts["time"] = utf8(name);
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof memory;
    if (GlobalMemoryStatusEx(&memory)) s.memory = (double)memory.ullTotalPhys;
    s.running = (double)GetTickCount64() / 1000;
    return s;
}
bool changeSetting(const std::string& name, int value) {
    for (auto& p : kParameters) {
        if (name != p.name) continue;
        if (value < p.least || value > p.most) return false;
        if (!SystemParametersInfoW(p.set, p.inPointer ? 0 : (UINT)value, p.inPointer ? (void*)(INT_PTR)value : nullptr,
                                   SPIF_UPDATEINIFILE))
            return false;
        announce(p.set, nullptr);
        return true;
    }
    for (auto& w : kSwitches) {
        if (name != w.name) continue;
        const DWORD wanted = value ? w.on : w.off;
        if (RegSetKeyValueW(HKEY_CURRENT_USER, w.key, w.value, REG_DWORD, &wanted, sizeof wanted)) return false;
        if (w.area) announce(0, w.area);
        if (w.key == kExplorer) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return true;
    }
    if (name == "pointer_precision") {
        int mouse[3] = {value ? 6 : 0, value ? 10 : 0, value != 0};
        return SystemParametersInfoW(SPI_SETMOUSE, 0, mouse, SPIF_UPDATEINIFILE);
    }
    if (name == "sticky_keys") {
        STICKYKEYS k{sizeof k, 0};
        SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof k, &k, 0);
        k.dwFlags = value ? k.dwFlags | SKF_STICKYKEYSON : k.dwFlags & ~SKF_STICKYKEYSON;
        return SystemParametersInfoW(SPI_SETSTICKYKEYS, sizeof k, &k, SPIF_UPDATEINIFILE);
    }
    if (name == "toggle_sounds") {
        TOGGLEKEYS k{sizeof k, 0};
        SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof k, &k, 0);
        k.dwFlags = value ? k.dwFlags | TKF_TOGGLEKEYSON : k.dwFlags & ~TKF_TOGGLEKEYSON;
        return SystemParametersInfoW(SPI_SETTOGGLEKEYS, sizeof k, &k, SPIF_UPDATEINIFILE);
    }
    if (name == "left_handed")
        return SystemParametersInfoW(SPI_SETMOUSEBUTTONSWAP, value != 0, nullptr, SPIF_UPDATEINIFILE);
    if (name == "double_click")
        return value >= 200 && value <= 900 &&
               SystemParametersInfoW(SPI_SETDOUBLECLICKTIME, (UINT)value, nullptr, SPIF_UPDATEINIFILE);
    if (name == "screen_off") return value >= 0 && value <= 600 && idleTime(kVideo, kVideoIdle, value) >= 0;
    if (name == "sleep") return value >= 0 && value <= 600 && idleTime(kSleep, kSleepIdle, value) >= 0;
    return false;
}
bool isSettingsApp(const std::string& target) {
    return target == "ms-settings:" || foldText(target).starts_with("shell:appsfolder\\windows.immersivecontrolpanel_");
}
}  // namespace fp
