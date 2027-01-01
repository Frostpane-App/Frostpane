#include <Core/apps.hpp>
#include <Core/com.hpp>
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <propsys.h>
#include <algorithm>
#include <mutex>
#include <thread>

namespace fp {
namespace {
constexpr PROPERTYKEY kAppId = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
constexpr std::string_view kStoreApp = "shell:AppsFolder\\";

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};
std::string lower(std::wstring s) {
    CharLowerBuffW(s.data(), (DWORD)s.size());
    return utf8(s);
}
std::string fileName(const std::wstring& path) { return lower(fs::path(path).filename().wstring()); }
std::wstring appId(IPropertyStore* store) {
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring id;
    if (SUCCEEDED(store->GetValue(kAppId, &v)) && v.vt == VT_LPWSTR && v.pwszVal) id = v.pwszVal;
    PropVariantClear(&v);
    return id;
}
/// The id of a Store app, or "" for an ordinary program.
std::wstring packagedId(HANDLE process) {
    using Get = LONG(WINAPI*)(HANDLE, UINT32*, PWSTR);
    static const auto get = reinterpret_cast<Get>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32"), "GetApplicationUserModelId")));
    wchar_t id[256];
    UINT32 n = 256;
    return get && get(process, &n, id) == ERROR_SUCCESS ? id : L"";
}
bool inAltTab(HWND h) {
    if (!IsWindowVisible(h) || !GetWindowTextLengthW(h)) return false;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
    if (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    DWORD cloaked = 0;  // on another desktop, or a sleeping Store app
    DwmGetWindowAttribute(h, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof cloaked);
    return !cloaked;
}
void describe(HWND h, AppWindow& w) {
    if (GetPropW(h, L"FrostpaneFiles")) {  // a plugin's file window belongs to the icon of File Explorer
        wchar_t dir[MAX_PATH];
        GetWindowsDirectoryW(dir, MAX_PATH);
        w.exe = "explorer.exe";
        w.app = utf8(dir) + "\\explorer.exe";
        return;
    }
    if (GetPropW(h, L"FrostpaneSettings")) {
        w.exe = "SystemSettings.exe";
        w.app = std::string(kStoreApp) +
                "windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    // Store apps are drawn inside a window of ApplicationFrameHost.exe
    if (HWND core = FindWindowExW(h, nullptr, L"Windows.UI.Core.CoreWindow", nullptr))
        GetWindowThreadProcessId(core, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    wchar_t path[1024];
    DWORD n = 1024;
    if (QueryFullProcessImageNameW(process, 0, path, &n)) {
        w.exe = fileName(path);
        w.app = utf8(path);
    }
    std::wstring id = packagedId(process);
    CloseHandle(process);
    if (w.exe == "applicationframehost.exe") {
        Com<IPropertyStore> store;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_IPropertyStore, store.out()))) id = appId(store.p);
    }
    if (id.empty()) return;
    w.exe = lower(id);
    w.app = std::string(kStoreApp) + utf8(id);
}
std::string extension(const fs::path& p) { return lower(p.extension().wstring()); }
}  // namespace

App appInfo(const std::string& path) {
    if (path.starts_with(kStoreApp)) {  // these have no file; the id serves as `exe`
        App a{path.substr(kStoreApp.size()), lower(wide(path.substr(kStoreApp.size()))), path};
        const ComScope com;
        Com<IShellItem> item;
        PWSTR name = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(wide(path).c_str(), nullptr, IID_IShellItem, item.out())) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)))
            a.name = utf8(name);
        CoTaskMemFree(name);
        return a;
    }
    const fs::path p = wide(path);
    App a{utf8(p.stem().wstring()), fileName(p.wstring()), path};
    if (extension(p) != ".lnk") return a;
    a.exe.clear();
    const ComScope com;
    Com<IShellLinkW> link;
    Com<IPersistFile> file;
    Com<IPropertyStore> store;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, link.out())) ||
        FAILED(link->QueryInterface(IID_IPersistFile, file.out())) || FAILED(file->Load(p.c_str(), STGM_READ)))
        return a;
    wchar_t text[2048] = L"";
    if (SUCCEEDED(link->GetPath(text, 2048, nullptr, 0)) && *text) a.exe = fileName(text);
    // Programs that update themselves start through a helper: Update.exe --processStart Discord.exe
    if (*text = 0; SUCCEEDED(link->GetArguments(text, 2048))) {
        constexpr std::wstring_view flag = L"--processStart ";
        const std::wstring args = text;
        if (auto at = args.find(flag); at != args.npos) {
            auto name = args.substr(at + flag.size());
            if (name.starts_with(L'"'))
                name = name.substr(1, name.find(L'"', 1) - 1);
            else
                name = name.substr(0, name.find(L' '));
            a.exe = fileName(name);
        }
    }
    if (a.exe.empty() && SUCCEEDED(link->QueryInterface(IID_IPropertyStore, store.out())))
        a.exe = appId(store.p) == L"Microsoft.Windows.Explorer" ? "explorer.exe" : lower(appId(store.p));
    return a;
}

const std::vector<App>& pinnedApps() {
    static std::vector<App> apps;
    static fs::file_time_type stamp;
    static const fs::path dir = [] {
        PWSTR p = nullptr;
        fs::path r;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_UserPinned, 0, nullptr, &p))) r = fs::path(p) / "TaskBar";
        CoTaskMemFree(p);
        return r;
    }();
    std::error_code ec;
    const auto now = fs::last_write_time(dir, ec);
    if (ec || now == stamp) return apps;
    stamp = now;
    apps.clear();
    for (auto& e : fs::directory_iterator(dir, ec))
        if (extension(e.path()) == ".lnk") apps.push_back(appInfo(utf8(e.path().wstring())));
    std::sort(apps.begin(), apps.end(), [](auto& a, auto& b) { return a.name < b.name; });
    return apps;
}

namespace {
/// Installers also put manuals, web links and uninstallers in the Start menu. Those only get in the way,
/// programs are uninstalled in Windows Settings.
bool isProgram(const InstalledApp& a) {
    const auto type = extension(wide(a.app));
    for (auto t : {".url", ".html", ".htm", ".pdf", ".txt", ".chm", ".rtf"})
        if (type == t) return false;
    return !a.key.starts_with("uninstall") && !a.key.starts_with("odinstal") && targetError(a.app).empty();
}
std::vector<InstalledApp> readInstalled() {
    std::vector<InstalledApp> out;
    const ComScope com;
    Com<IShellItem> folder;
    Com<IEnumShellItems> items;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_IShellItem, folder.out())) ||
        FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_IEnumShellItems, items.out())))
        return out;
    for (;;) {
        Com<IShellItem> item;
        if (items->Next(1, &item.p, nullptr) != S_OK) break;
        PWSTR name = nullptr, id = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id))) {
            InstalledApp a{utf8(name), std::string(kStoreApp) + utf8(id), foldText(utf8(name))};
            if (isProgram(a)) out.push_back(std::move(a));
        }
        CoTaskMemFree(name);
        CoTaskMemFree(id);
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.key < b.key; });
    return out;
}
struct Installed {
    std::mutex mutex;
    std::shared_ptr<const std::vector<InstalledApp>> list;
    bool reading = false;
    ULONGLONG read = 0;
};
}  // namespace

std::shared_ptr<const std::vector<InstalledApp>> installedApps() {
    static const auto shared = std::make_shared<Installed>();  // the thread can outlive this DLL's variables
    const std::lock_guard lock(shared->mutex);
    if (!shared->reading && (!shared->list || GetTickCount64() - shared->read > 30000)) {
        shared->reading = true;
        std::thread([s = shared] {
            auto list = std::make_shared<const std::vector<InstalledApp>>(readInstalled());
            const std::lock_guard lock(s->mutex);
            s->list = std::move(list);
            s->read = GetTickCount64();
            s->reading = false;
        }).detach();
    }
    return shared->list;
}

std::vector<AppWindow> openWindows() {
    std::vector<AppWindow> out;
    const ComScope com;
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            if (!inAltTab(h)) return TRUE;
            wchar_t title[256];
            title[GetWindowTextW(h, title, 256)] = 0;
            AppWindow w;
            w.id = (long long)(LONG_PTR)h;
            w.title = utf8(title);
            w.active = h == GetForegroundWindow();
            w.minimized = IsIconic(h);
            describe(h, w);
            reinterpret_cast<std::vector<AppWindow>*>(lp)->push_back(std::move(w));
            return TRUE;
        },
        (LPARAM)&out);
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.id < b.id; });
    return out;
}

std::string targetError(const std::string& t, const fs::path& forbidden) {
    if (t.empty() || t.size() > 1000 || t.find_first_of("\"\n\r") != t.npos) return "invalid target";
    if (t.starts_with("https://") || t.starts_with("ms-settings:")) return "";
    if (t.starts_with(kStoreApp))
        // Ordinary programs have a path in their id: {GUID}\\App\\app.exe. It is only a name inside this folder.
        return t.size() > kStoreApp.size() && t.find("..") == t.npos && t.find("//") == t.npos ? "" : "invalid target";
    // A path on another computer would send the user's login there, even just for the icon.
    if (t.size() < 3 || !isalpha((unsigned char)t[0]) || t[1] != ':' || (t[2] != '\\' && t[2] != '/'))
        return "expected a full path (C:\\...), https:// or ms-settings:";
    const fs::path p = wide(t);
    std::error_code ec;
    const bool folder = fs::is_directory(p, ec);
    if (!folder && !fs::is_regular_file(p, ec)) return "the file does not exist";
    if (auto e = extension(p); !folder && e != ".exe" && e != ".lnk")
        return "only .exe, .lnk and folders can be opened";
    if (!forbidden.empty()) {
        const auto base = lower(fs::weakly_canonical(forbidden, ec).wstring()) + "\\";
        if ((lower(fs::weakly_canonical(p, ec).wstring()) + "\\").starts_with(base))
            return "a plugin must not start its own files";
    }
    return "";
}
}  // namespace fp
