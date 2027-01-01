#include <winsock2.h>
#include <Core/apps.hpp>
#include <Core/com.hpp>
#include <Core/core.hpp>
#include <Core/lists.hpp>
#include <windows.h>
#include <audiopolicy.h>
#include <bluetoothapis.h>
#include <endpointvolume.h>
#include <highlevelmonitorconfigurationapi.h>
#include <iphlpapi.h>
#include <mmdeviceapi.h>
#include <physicalmonitorenumerationapi.h>
#include <powrprof.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winspool.h>
#include <wlanapi.h>
#include <wscapi.h>
#include <wuapi.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace fp {
namespace {
using Items = std::vector<SettingItem>;
struct Change {
    std::string id;
    double value = 0;
    std::string text;
};
enum Result { Ok, Failed, Admin };
/// Of an HRESULT, or of an error code from the registry.
Result resultOf(LONG e) { return !e ? Ok : e == ERROR_ACCESS_DENIED || e == E_ACCESSDENIED ? Admin : Failed; }
bool byName(const SettingItem& a, const SettingItem& b) { return foldText(a.name) < foldText(b.name); }

// Registry
struct Key {
    HKEY h = nullptr;
    Key(HKEY root, const std::wstring& path, REGSAM access = KEY_READ) {
        if (RegOpenKeyExW(root, path.c_str(), 0, access, &h)) h = nullptr;
    }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
    ~Key() {
        if (h) RegCloseKey(h);
    }
    std::wstring text(const wchar_t* name) const {
        wchar_t v[1024];
        DWORD n = sizeof v;
        return h && !RegGetValueW(h, nullptr, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, v, &n) ? v : L"";
    }
    DWORD number(const wchar_t* name, DWORD fallback = 0) const {
        DWORD v = 0, n = sizeof v;
        return h && !RegGetValueW(h, nullptr, name, RRF_RT_REG_DWORD, nullptr, &v, &n) ? v : fallback;
    }
    std::vector<std::wstring> keys() const {
        std::vector<std::wstring> out;
        wchar_t name[256];
        for (DWORD i = 0, n = 256; h && !RegEnumKeyExW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
             i++, n = 256)
            out.push_back(name);
        return out;
    }
    std::vector<std::wstring> values() const {
        std::vector<std::wstring> out;
        static thread_local wchar_t name[16384];
        for (DWORD i = 0, n = 16384; h && !RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
             i++, n = 16384)
            out.push_back(name);
        return out;
    }
};
Result setNumber(HKEY root, const std::wstring& path, const wchar_t* name, DWORD value) {
    return resultOf(RegSetKeyValueW(root, path.c_str(), name, REG_DWORD, &value, sizeof value));
}

// Sound
constexpr PROPERTYKEY kDeviceName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
                                     14};
struct PolicyConfig : IUnknown {  // not documented, but the only way; sound switchers use it since Windows 7
#define SLOT(n) virtual HRESULT STDMETHODCALLTYPE unused##n() = 0
    SLOT(1);
    SLOT(2);
    SLOT(3);
    SLOT(4);
    SLOT(5);
    SLOT(6);
    SLOT(7);
    SLOT(8);
    SLOT(9);
    SLOT(10);
#undef SLOT
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
};
constexpr GUID kPolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};
constexpr GUID kPolicyClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

bool soundDevices(Com<IMMDeviceEnumerator>& e) {
    return SUCCEEDED(
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), e.out()));
}
std::string idOf(IMMDevice* d) {
    LPWSTR id = nullptr;
    std::string s;
    if (SUCCEEDED(d->GetId(&id))) s = utf8(id);
    CoTaskMemFree(id);
    return s;
}
template <EDataFlow Flow>
void readDevices(Items& out) {
    Com<IMMDeviceEnumerator> all;
    Com<IMMDevice> chosen;
    Com<IMMDeviceCollection> list;
    UINT n = 0;
    if (!soundDevices(all) || FAILED(all->EnumAudioEndpoints(Flow, DEVICE_STATE_ACTIVE, list.put()))) return;
    const std::string now =
        SUCCEEDED(all->GetDefaultAudioEndpoint(Flow, eMultimedia, chosen.put())) ? idOf(chosen.p) : "";
    list->GetCount(&n);
    for (UINT i = 0; i < n; i++) {
        Com<IMMDevice> d;
        Com<IPropertyStore> props;
        Com<IAudioEndpointVolume> volume;
        PROPVARIANT name;
        PropVariantInit(&name);
        if (FAILED(list->Item(i, d.put()))) continue;
        SettingItem item;
        item.id = idOf(d.p);
        item.on = item.id == now;
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, props.put())) && SUCCEEDED(props->GetValue(kDeviceName, &name)) &&
            name.vt == VT_LPWSTR)
            item.name = utf8(name.pwszVal);
        PropVariantClear(&name);
        float level = 0;
        if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, volume.out())) &&
            SUCCEEDED(volume->GetMasterVolumeLevelScalar(&level)))
            item.value = std::lround(level * 100);
        out.push_back(std::move(item));
    }
}
/// A negative value chooses the device, the others are its volume.
Result changeDevice(const Change& c) {
    if (c.value < 0) {
        Com<PolicyConfig> policy;
        if (const HRESULT hr = CoCreateInstance(kPolicyClient, nullptr, CLSCTX_ALL, kPolicyConfig, policy.out());
            FAILED(hr))
            return resultOf(hr);
        HRESULT hr = S_OK;
        for (ERole role : {eConsole, eMultimedia, eCommunications})
            if (SUCCEEDED(hr)) hr = policy->SetDefaultEndpoint(wide(c.id).c_str(), role);
        return resultOf(hr);
    }
    Com<IMMDeviceEnumerator> all;
    Com<IMMDevice> d;
    Com<IAudioEndpointVolume> volume;
    if (!soundDevices(all) || FAILED(all->GetDevice(wide(c.id).c_str(), d.put())) ||
        FAILED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, volume.out())))
        return Failed;
    return resultOf(volume->SetMasterVolumeLevelScalar((float)std::clamp(c.value / 100, 0.0, 1.0), nullptr));
}
std::wstring programOf(DWORD pid) {
    wchar_t path[1024];
    DWORD n = 1024;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const bool ok = p && QueryFullProcessImageNameW(p, 0, path, &n);
    if (p) CloseHandle(p);
    return ok ? path : L"";
}
std::string describeProgram(const std::wstring& path) {
    DWORD unused = 0;
    std::vector<BYTE> data(GetFileVersionInfoSizeW(path.c_str(), &unused));
    struct Language {
        WORD language, page;
    }* lang = nullptr;
    UINT n = 0;
    wchar_t *name = nullptr, query[80];
    if (!data.empty() && GetFileVersionInfoW(path.c_str(), 0, (DWORD)data.size(), data.data()) &&
        VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&lang, &n) && n >= sizeof *lang) {
        swprintf(query, 80, L"\\StringFileInfo\\%04x%04x\\FileDescription", lang->language, lang->page);
        if (VerQueryValueW(data.data(), query, (void**)&name, &n) && n > 1 && *name) return utf8(name);
    }
    return utf8(fs::path(path).stem().wstring());
}
template <class F>
void eachSession(F f) {
    Com<IMMDeviceEnumerator> all;
    Com<IMMDevice> d;
    Com<IAudioSessionManager2> manager;
    Com<IAudioSessionEnumerator> list;
    int n = 0;
    if (!soundDevices(all) || FAILED(all->GetDefaultAudioEndpoint(eRender, eMultimedia, d.put())) ||
        FAILED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.out())) ||
        FAILED(manager->GetSessionEnumerator(list.put())))
        return;
    list->GetCount(&n);
    for (int i = 0; i < n; i++) {
        Com<IAudioSessionControl> control;
        Com<IAudioSessionControl2> more;
        Com<ISimpleAudioVolume> volume;
        AudioSessionState state = AudioSessionStateExpired;
        DWORD pid = 0;
        if (FAILED(list->GetSession(i, control.put())) || FAILED(control->GetState(&state)) ||
            state == AudioSessionStateExpired ||
            FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2), more.out())) ||
            FAILED(control->QueryInterface(__uuidof(ISimpleAudioVolume), volume.out())) ||
            FAILED(more->GetProcessId(&pid)) || !pid || more->IsSystemSoundsSession() == S_OK)
            continue;
        if (const auto path = programOf(pid); !path.empty()) f(path, volume.p);
    }
}
/// One program can have more sessions; here it is one line.
void readMixer(Items& out) {
    eachSession([&](const std::wstring& path, ISimpleAudioVolume* v) {
        const std::string id = utf8(path);
        if (std::any_of(out.begin(), out.end(), [&](auto& i) { return i.id == id; })) return;
        float level = 0;
        BOOL muted = FALSE;
        v->GetMasterVolume(&level);
        v->GetMute(&muted);
        out.push_back({id, describeProgram(path), "", !muted, (double)std::lround(level * 100), id});
    });
    std::sort(out.begin(), out.end(), byName);
}
Result changeMixer(const Change& c) {
    bool any = false;
    eachSession([&](const std::wstring& path, ISimpleAudioVolume* v) {
        if (utf8(path) != c.id) return;
        any = true;
        if (c.value < 0) {
            BOOL muted = FALSE;
            v->GetMute(&muted);
            v->SetMute(!muted, nullptr);
        } else
            v->SetMasterVolume((float)std::clamp(c.value / 100, 0.0, 1.0), nullptr);
    });
    return any ? Ok : Failed;
}

// Display: the main monitor
DEVMODEW modeNow() {
    DEVMODEW m{};
    m.dmSize = sizeof m;
    EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &m);
    return m;
}
template <class F>
void eachMode(F f) {
    DEVMODEW m{};
    m.dmSize = sizeof m;
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &m); i++)
        if (m.dmBitsPerPel == 32) f(m);
}
std::atomic<unsigned> g_trial = 0;  // odd while a new mode waits for the user to confirm it
void readResolutions(Items& out) {
    const auto now = modeNow();
    eachMode([&](const DEVMODEW& m) {
        const std::string id = std::to_string(m.dmPelsWidth) + "x" + std::to_string(m.dmPelsHeight);
        if (m.dmPelsWidth < 800 || std::any_of(out.begin(), out.end(), [&](auto& i) { return i.id == id; })) return;
        out.push_back({id, std::to_string(m.dmPelsWidth) + " \u00d7 " + std::to_string(m.dmPelsHeight), "",
                       m.dmPelsWidth == now.dmPelsWidth && m.dmPelsHeight == now.dmPelsHeight,
                       (double)m.dmPelsWidth * m.dmPelsHeight, ""});
    });
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.value > b.value; });
}
void readRates(Items& out) {
    const auto now = modeNow();
    eachMode([&](const DEVMODEW& m) {
        const std::string id = std::to_string(m.dmDisplayFrequency);
        if (m.dmPelsWidth != now.dmPelsWidth || m.dmPelsHeight != now.dmPelsHeight ||
            std::any_of(out.begin(), out.end(), [&](auto& i) { return i.id == id; }))
            return;
        out.push_back(
            {id, id + " Hz", "", m.dmDisplayFrequency == now.dmDisplayFrequency, (double)m.dmDisplayFrequency, ""});
    });
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.value > b.value; });
}
/// A new mode is only tried. Without "keep" in 15 seconds the old one comes back, in case nothing can be seen.
Result changeMode(const Change& c) {
    if (c.id == "keep") {
        if (!(g_trial & 1)) return Failed;
        g_trial++;
        auto m = modeNow();
        m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
        return ChangeDisplaySettingsExW(nullptr, &m, nullptr, CDS_UPDATEREGISTRY, nullptr) == DISP_CHANGE_SUCCESSFUL
                   ? Ok
                   : Failed;
    }
    if (c.id == "back") {
        if (!(g_trial & 1)) return Ok;
        g_trial++;
        ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
        return Ok;
    }
    auto best = modeNow();
    int w = 0, h = 0;
    bool found = false;
    if (sscanf(c.id.c_str(), "%dx%d", &w, &h) == 2) {
        const DWORD hz = best.dmDisplayFrequency;  // the same rate when the monitor has it, otherwise the highest
        eachMode([&](const DEVMODEW& m) {
            if ((int)m.dmPelsWidth != w || (int)m.dmPelsHeight != h) return;
            if (!found || m.dmDisplayFrequency == hz ||
                (best.dmDisplayFrequency != hz && m.dmDisplayFrequency > best.dmDisplayFrequency))
                best = m;
            found = true;
        });
    } else {
        const auto now = best;
        eachMode([&](const DEVMODEW& m) {
            if (m.dmPelsWidth == now.dmPelsWidth && m.dmPelsHeight == now.dmPelsHeight &&
                std::to_string(m.dmDisplayFrequency) == c.id)
                best = m, found = true;
        });
    }
    if (!found) return Failed;
    best.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    if (ChangeDisplaySettingsExW(nullptr, &best, nullptr, 0, nullptr) != DISP_CHANGE_SUCCESSFUL) return Failed;
    unsigned mine = ++g_trial;
    if (!(mine & 1)) mine = ++g_trial;
    std::thread([mine] {
        Sleep(15000);
        unsigned expected = mine;
        if (g_trial.compare_exchange_strong(expected, mine + 1))
            ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
    }).detach();
    return Ok;
}
// The size of text and windows. Not documented, but Windows Settings does it like this since Windows 10.
struct ScaleGet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 least, now, most;
};
struct ScaleSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 wanted;
};
constexpr int kScales[] = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};
bool mainSource(ScaleGet& g) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm)) return false;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr)) return false;
    for (UINT32 i = 0; i < np; i++) {
        const auto& s = paths[i].sourceInfo;
        if (s.modeInfoIdx >= nm || modes[s.modeInfoIdx].sourceMode.position.x ||
            modes[s.modeInfoIdx].sourceMode.position.y)
            continue;
        g.header = {(DISPLAYCONFIG_DEVICE_INFO_TYPE)-3, sizeof g, s.adapterId, s.id};
        return !DisplayConfigGetDeviceInfo(&g.header);
    }
    return false;
}
void readScales(Items& out) {
    ScaleGet g{};
    if (!mainSource(g)) return;
    for (int i = 0; i <= g.most - g.least && i < 12; i++) {
        const std::string id = std::to_string(kScales[i]);
        out.push_back(
            {id, id + " %", g.least + i == 0 ? "recommended" : "", g.least + i == g.now, (double)kScales[i], ""});
    }
}
Result changeScale(const Change& c) {
    ScaleGet g{};
    const auto* at = std::find(std::begin(kScales), std::end(kScales), atoi(c.id.c_str()));
    if (!mainSource(g) || at == std::end(kScales)) return Failed;
    const int wanted = g.least + int(at - kScales);
    if (wanted > g.most) return Failed;
    ScaleSet s{{(DISPLAYCONFIG_DEVICE_INFO_TYPE)-4, sizeof s, g.header.adapterId, g.header.id}, wanted};
    return resultOf(DisplayConfigSetDeviceInfo(&s.header));
}
template <class F>
void eachMonitor(F f) {
    std::vector<HMONITOR> all;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
            ((std::vector<HMONITOR>*)lp)->push_back(m);
            return TRUE;
        },
        (LPARAM)&all);
    int number = 0;
    for (HMONITOR m : all) {
        DWORD n = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &n) || !n) continue;
        std::vector<PHYSICAL_MONITOR> list(n);
        if (!GetPhysicalMonitorsFromHMONITOR(m, n, list.data())) continue;
        for (auto& p : list) f(++number, p.hPhysicalMonitor);
        DestroyPhysicalMonitors(n, list.data());
    }
}
void readBrightness(Items& out) {
    eachMonitor([&](int i, HANDLE m) {
        DWORD least = 0, now = 0, most = 0;
        if (GetMonitorBrightness(m, &least, &now, &most) && most > least)
            out.push_back({std::to_string(i), std::to_string(i), "", -1,
                           (double)std::lround(100.0 * (now - least) / (most - least)), ""});
    });
}
Result changeBrightness(const Change& c) {
    Result r = Failed;
    eachMonitor([&](int i, HANDLE m) {
        DWORD least = 0, now = 0, most = 0;
        if (std::to_string(i) == c.id && GetMonitorBrightness(m, &least, &now, &most) &&
            SetMonitorBrightness(m, least + (DWORD)std::lround((most - least) * std::clamp(c.value, 0.0, 100.0) / 100)))
            r = Ok;
    });
    return r;
}

// Power
std::string guidText(const GUID& g) {
    wchar_t s[64];
    StringFromGUID2(g, s, 64);
    return utf8(s);
}
void readPlans(Items& out) {
    GUID* now = nullptr;
    if (PowerGetActiveScheme(nullptr, &now)) return;
    GUID plan;
    DWORD n = sizeof plan;
    for (ULONG i = 0; !PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, (UCHAR*)&plan, &n);
         i++, n = sizeof plan) {
        wchar_t name[256];
        DWORD size = sizeof name;
        if (!PowerReadFriendlyName(nullptr, &plan, nullptr, nullptr, (UCHAR*)name, &size))
            out.push_back({guidText(plan), utf8(name), "", IsEqualGUID(plan, *now), 0, ""});
    }
    LocalFree(now);
}
Result changePlan(const Change& c) {
    GUID plan;
    if (FAILED(CLSIDFromString(wide(c.id).c_str(), &plan))) return Failed;
    return resultOf((LSTATUS)PowerSetActiveScheme(nullptr, &plan));
}

// Storage
void readDrives(Items& out) {
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);
    for (int i = 0; i < 26; i++) {
        if (!(GetLogicalDrives() >> i & 1)) continue;
        const std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        ULARGE_INTEGER free, total;
        SHFILEINFOW info{};
        if (!GetDiskFreeSpaceExW(root.c_str(), nullptr, &total, &free)) continue;
        SHGetFileInfoW(root.c_str(), 0, &info, sizeof info, SHGFI_DISPLAYNAME);
        out.push_back({std::to_string((ULONGLONG)total.QuadPart), utf8(info.szDisplayName), "", -1,
                       (double)free.QuadPart, utf8(root)});
    }
}
void readBin(Items& out) {
    SHQUERYRBINFO q{};
    q.cbSize = sizeof q;
    if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &q)))
        out.push_back({"bin", std::to_string(q.i64NumItems), "", -1, (double)q.i64Size, ""});
}
Result emptyBin(const Change&) {
    return resultOf(SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND));
}

// Network
void readNetworks(Items& out) {
    ULONG size = 32768;
    std::vector<BYTE> data;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && rc == ERROR_BUFFER_OVERFLOW; i++) {
        data.resize(size);
        rc =
            GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_INCLUDE_GATEWAYS,
                                 nullptr, (IP_ADAPTER_ADDRESSES*)data.data(), &size);
    }
    if (rc) return;
    for (auto* a = (IP_ADAPTER_ADDRESSES*)data.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || !a->FirstUnicastAddress)
            continue;
        SettingItem item{
            a->AdapterName, utf8(a->FriendlyName), "", a->FirstGatewayAddress ? 1 : 0, (double)a->ReceiveLinkSpeed, ""};
        const auto add = [&](const SOCKET_ADDRESS& s) {  // the lines are separated by \n
            wchar_t text[64];
            if (s.lpSockaddr->sa_family != AF_INET) return;
            InetNtopW(AF_INET, &((sockaddr_in*)s.lpSockaddr)->sin_addr, text, 64);
            item.note += (item.note.empty() || item.note.back() == '|' ? "" : "\n") + utf8(text);
        };
        // The address, then the router, then the DNS servers; with | between them.
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) add(u->Address);
        item.note += "|";
        for (auto* g = a->FirstGatewayAddress; g; g = g->Next) add(g->Address);
        item.note += "|";
        for (auto* d = a->FirstDnsServerAddress; d; d = d->Next) add(d->Address);
        out.push_back(std::move(item));
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.on > b.on; });
}
struct Wlan {
    HANDLE h = nullptr;
    GUID card{};
    bool ok = false;
    Wlan() {
        DWORD version = 0;
        WLAN_INTERFACE_INFO_LIST* list = nullptr;
        if (WlanOpenHandle(2, nullptr, &version, &h)) return;
        if (!WlanEnumInterfaces(h, nullptr, &list) && list->dwNumberOfItems) {
            card = list->InterfaceInfo[0].InterfaceGuid;
            ok = true;
        }
        if (list) WlanFreeMemory(list);
    }
    Wlan(const Wlan&) = delete;
    Wlan& operator=(const Wlan&) = delete;
    ~Wlan() {
        if (h) WlanCloseHandle(h, nullptr);
    }
};
template <class F>
void eachWifi(Wlan& w, F f) {
    WLAN_AVAILABLE_NETWORK_LIST* list = nullptr;
    if (!w.ok || WlanGetAvailableNetworkList(w.h, &w.card, 0, nullptr, &list)) return;
    for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
        const auto& n = list->Network[i];
        if (const std::string name((const char*)n.dot11Ssid.ucSSID, n.dot11Ssid.uSSIDLength); !name.empty()) f(name, n);
    }
    WlanFreeMemory(list);
}
/// note: "open", "saved" or "locked"
void readWifi(Items& out) {
    Wlan w;
    if (!w.ok) return;
    WlanScan(w.h, &w.card, nullptr, nullptr, nullptr);  // for the next reading
    eachWifi(w, [&](const std::string& name, const WLAN_AVAILABLE_NETWORK& n) {
        const bool on = n.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED,
                   saved = n.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE;
        auto it = std::find_if(out.begin(), out.end(), [&](auto& i) { return i.id == name; });
        if (it == out.end()) it = out.insert(out.end(), {name, name, n.bSecurityEnabled ? "locked" : "open", 0, 0, ""});
        if (saved) it->note = "saved";
        if (on) it->on = 1;
        it->value = std::max(it->value, (double)n.wlanSignalQuality);
    });
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.on != b.on ? a.on > b.on : a.value > b.value; });
}
std::wstring xml(const std::string& s) {
    std::wstring out;
    for (wchar_t c : wide(s))
        out += c == L'&' ? L"&amp;" : c == L'<' ? L"&lt;" : c == L'>' ? L"&gt;" : std::wstring(1, c);
    return out;
}
Result changeWifi(const Change& c) {
    Wlan w;
    if (!w.ok) return Failed;
    if (c.value == 0) return resultOf((LSTATUS)WlanDisconnect(w.h, &w.card, nullptr));
    std::wstring profile;
    WLAN_AVAILABLE_NETWORK net{};
    eachWifi(w, [&](const std::string& name, const WLAN_AVAILABLE_NETWORK& n) {
        if (name != c.id) return;
        if (*n.strProfileName) profile = n.strProfileName;
        net = n;
    });
    if (!net.dot11Ssid.uSSIDLength) return Failed;
    if (profile.empty() || !c.text.empty()) {
        const bool sae = net.dot11DefaultAuthAlgorithm == (DOT11_AUTH_ALGORITHM)9;  // WPA3
        const bool psk = net.dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_RSNA_PSK ||
                         net.dot11DefaultAuthAlgorithm == DOT11_AUTH_ALGO_WPA_PSK;
        if (net.bSecurityEnabled && !sae && !psk) return Failed;  // a company network with a login
        profile = wide(c.id);
        const std::wstring security =
            net.bSecurityEnabled ? std::wstring(L"<authEncryption><authentication>") + (sae ? L"WPA3SAE" : L"WPA2PSK") +
                                       L"</authentication><encryption>AES</encryption><useOneX>false</useOneX></"
                                       L"authEncryption><sharedKey>"
                                       L"<keyType>passPhrase</keyType><protected>false</protected><keyMaterial>" +
                                       xml(c.text) + L"</keyMaterial></sharedKey>"
                                 : L"<authEncryption><authentication>open</authentication><encryption>none</encryption>"
                                   L"<useOneX>false</useOneX></authEncryption>";
        const std::wstring text =
            L"<?xml version=\"1.0\"?><WLANProfile "
            L"xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>" +
            xml(c.id) + L"</name><SSIDConfig><SSID><name>" + xml(c.id) +
            L"</name></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode><MSM>"
            L"<security>" +
            security + L"</security></MSM></WLANProfile>";
        DWORD why = 0;
        if (const DWORD e = WlanSetProfile(w.h, &w.card, 0, text.c_str(), nullptr, TRUE, nullptr, &why))
            return resultOf((LSTATUS)e);
    }
    WLAN_CONNECTION_PARAMETERS p{};
    p.wlanConnectionMode = wlan_connection_mode_profile;
    p.strProfile = profile.c_str();
    p.dot11BssType = dot11_BSS_type_any;
    if (WlanConnect(w.h, &w.card, &p, nullptr)) return Failed;
    for (int i = 0; i < 40; i++) {
        Sleep(250);
        WLAN_CONNECTION_ATTRIBUTES* a = nullptr;
        DWORD size = 0;
        bool on = false;
        if (!WlanQueryInterface(w.h, &w.card, wlan_intf_opcode_current_connection, nullptr, &size, (void**)&a,
                                nullptr)) {
            on = a->isState == wlan_interface_state_connected && profile == a->strProfileName;
            WlanFreeMemory(a);
        }
        if (on) return Ok;
    }
    return Failed;
}

// Devices
void readBluetooth(Items& out) {
    BLUETOOTH_DEVICE_SEARCH_PARAMS s{};
    s.dwSize = sizeof s;
    s.fReturnAuthenticated = s.fReturnRemembered = s.fReturnConnected = TRUE;
    BLUETOOTH_DEVICE_INFO d{};
    d.dwSize = sizeof d;
    HBLUETOOTH_DEVICE_FIND h = BluetoothFindFirstDevice(&s, &d);
    if (!h) return;
    do out.push_back({std::to_string(d.Address.ullLong), utf8(d.szName), "", d.fConnected ? 1 : 0, 0, ""});
    while (BluetoothFindNextDevice(h, &d));
    BluetoothFindDeviceClose(h);
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.on != b.on ? a.on > b.on : byName(a, b); });
}
Result removeBluetooth(const Change& c) {
    BLUETOOTH_ADDRESS a{};
    a.ullLong = strtoull(c.id.c_str(), nullptr, 10);
    return resultOf((LSTATUS)BluetoothRemoveDevice(&a));
}
void readPrinters(Items& out) {
    DWORD size = 0, n = 0;
    EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, nullptr, 0, &size, &n);
    std::vector<BYTE> data(size);
    wchar_t now[512] = L"";
    DWORD length = 512;
    GetDefaultPrinterW(now, &length);
    if (!size ||
        !EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, data.data(), size, &size, &n))
        return;
    for (DWORD i = 0; i < n; i++) {
        const wchar_t* name = ((PRINTER_INFO_4W*)data.data())[i].pPrinterName;
        out.push_back({utf8(name), utf8(name), "", !wcscmp(name, now), 0, ""});
    }
    std::sort(out.begin(), out.end(), byName);
}
Result choosePrinter(const Change& c) { return SetDefaultPrinterW(wide(c.id).c_str()) ? Ok : Failed; }

// Appearance
std::wstring known(const KNOWNFOLDERID& id) {
    PWSTR p = nullptr;
    std::wstring s = SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) ? p : L"";
    CoTaskMemFree(p);
    return s;
}
std::wstring wallpaperNow() {
    wchar_t p[1024] = L"";
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, 1024, p, 0);
    return p;
}
bool isPicture(const fs::path& p) {
    std::string e = foldText(utf8(p.extension().wstring()));
    return e == ".jpg" || e == ".jpeg" || e == ".png" || e == ".bmp";
}
void readWallpapers(Items& out) {
    const std::wstring now = wallpaperNow();
    std::error_code ec;
    const auto add = [&](const fs::path& p) {
        const std::string path = utf8(p.wstring());
        if (out.size() < 300 && std::none_of(out.begin(), out.end(), [&](auto& i) { return i.id == path; }))
            out.push_back({path, utf8(p.stem().wstring()), "", !lstrcmpiW(p.c_str(), now.c_str()), 0, path});
    };
    if (!now.empty() && fs::exists(now, ec)) add(now);
    std::vector<fs::path> mine;
    for (fs::directory_iterator it(known(FOLDERID_Pictures), fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && isPicture(it->path())) mine.push_back(it->path());
    std::sort(mine.begin(), mine.end());
    for (auto& p : mine) add(p);
    for (fs::recursive_directory_iterator
             it(known(FOLDERID_Windows) + L"\\Web\\Wallpaper", fs::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec))
        if (isPicture(it->path())) add(it->path());
}
Result changeWallpaper(const Change& c) {
    std::error_code ec;
    const fs::path p = wide(c.id);
    if (c.id.size() < 3 || c.id[1] != ':' || !isPicture(p) || !fs::is_regular_file(p, ec)) return Failed;
    Com<IDesktopWallpaper> w;
    if (SUCCEEDED(
            CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), w.out())))
        return resultOf(w->SetWallpaper(nullptr, p.c_str()));
    return Failed;
}
constexpr const wchar_t* kDwm = L"Software\\Microsoft\\Windows\\DWM";
constexpr const wchar_t* kAccent = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
void readAccents(Items& out) {
    static constexpr const char* colors[] = {
        "#FFB900", "#FF8C00", "#F7630C", "#CA5010", "#DA3B01", "#D13438", "#E74856", "#E81123", "#EA005E",
        "#C30052", "#E3008C", "#BF0077", "#C239B3", "#9A0089", "#881798", "#744DA9", "#8764B8", "#6B69D6",
        "#0063B1", "#0078D4", "#0099BC", "#2D7D9A", "#00B7C3", "#038387", "#00B294", "#018574", "#00CC6A",
        "#10893E", "#107C10", "#498205", "#647C64", "#525E54", "#7E735F", "#68768A", "#5D5A58", "#767676"};
    const DWORD now = Key(HKEY_CURRENT_USER, kDwm).number(L"AccentColor");  // ABGR
    char text[16];
    snprintf(text, 16, "#%02X%02X%02X", (unsigned)now & 255, (unsigned)now >> 8 & 255, (unsigned)now >> 16 & 255);
    bool found = false;
    for (const char* c : colors) {
        out.push_back({c, c, "", !strcmp(c, text), 0, ""});
        found |= !strcmp(c, text);
    }
    if (!found && now) out.insert(out.begin(), {text, text, "", 1, 0, ""});
}
Result changeAccent(const Change& c) {
    unsigned r = 0, g = 0, b = 0;
    if (c.id.size() != 7 || sscanf(c.id.c_str(), "#%2x%2x%2x", &r, &g, &b) != 3) return Failed;
    // Eight shades from light to dark; the fourth is the color itself.
    BYTE shades[32];
    const double mix[] = {.6, .4, .2, 0, -.2, -.4, -.6, 0};
    for (int i = 0; i < 8; i++) {
        const auto shade = [&](unsigned v) {
            return (BYTE)std::lround(mix[i] >= 0 ? v + (255 - v) * mix[i] : v * (1 + mix[i]));
        };
        shades[i * 4] = shade(r), shades[i * 4 + 1] = shade(g), shades[i * 4 + 2] = shade(b), shades[i * 4 + 3] = 0;
    }
    const DWORD abgr = 0xFF000000 | b << 16 | g << 8 | r, argb = 0xC4000000 | r << 16 | g << 8 | b;
    const DWORD start = 0xFF000000 | (DWORD)shades[18] << 16 | (DWORD)shades[17] << 8 | shades[16];
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kAccent, L"AccentPalette", REG_BINARY, shades, sizeof shades)) return Failed;
    setNumber(HKEY_CURRENT_USER, kAccent, L"AccentColorMenu", abgr);
    setNumber(HKEY_CURRENT_USER, kAccent, L"StartColorMenu", start);
    setNumber(HKEY_CURRENT_USER, kDwm, L"AccentColor", abgr);
    setNumber(HKEY_CURRENT_USER, kDwm, L"ColorizationColor", argb);
    setNumber(HKEY_CURRENT_USER, kDwm, L"ColorizationAfterglow", argb);
    DWORD_PTR answer = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 200,
                        &answer);
    return Ok;
}
void readFonts(Items& out) {
    HDC dc = GetDC(nullptr);
    LOGFONTW f{};
    f.lfCharSet = DEFAULT_CHARSET;
    std::set<std::wstring> names;
    EnumFontFamiliesExW(
        dc, &f,
        [](const LOGFONTW* l, const TEXTMETRICW*, DWORD, LPARAM lp) -> int {
            if (l->lfFaceName[0] != L'@') ((std::set<std::wstring>*)lp)->insert(l->lfFaceName);
            return 1;
        },
        (LPARAM)&names, 0);
    ReleaseDC(nullptr, dc);
    for (auto& n : names) out.push_back({utf8(n), utf8(n), "", -1, 0, ""});
}

// Programs
constexpr const wchar_t* kUninstall = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
struct Root {
    const char* name;
    HKEY key;
    REGSAM view;
};
const Root kRoots[] = {{"machine", HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY},
                       {"machine32", HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY},
                       {"user", HKEY_CURRENT_USER, 0}};
void readPrograms(Items& out) {
    std::set<std::string> seen;
    for (auto& root : kRoots) {
        Key all(root.key, kUninstall, KEY_READ | root.view);
        for (auto& name : all.keys()) {
            Key k(all.h, name, KEY_READ | root.view);
            const std::string title = utf8(k.text(L"DisplayName"));
            if (title.empty() || k.number(L"SystemComponent") || !k.text(L"ParentKeyName").empty() ||
                k.text(L"UninstallString").empty())
                continue;
            const std::string version = utf8(k.text(L"DisplayVersion")), publisher = utf8(k.text(L"Publisher"));
            if (!seen.insert(title + "\n" + version).second) continue;
            std::wstring icon = k.text(L"DisplayIcon");
            if (const auto comma = icon.find_last_of(L','); comma != icon.npos && comma > 3) icon.resize(comma);
            std::erase(icon, L'"');
            std::error_code ec;
            if (icon.size() < 3 || icon[1] != L':' || !fs::is_regular_file(icon, ec)) icon.clear();
            out.push_back({std::string(root.name) + "\\" + utf8(name), title,
                           publisher + (publisher.empty() || version.empty() ? "" : ", ") + version, -1,
                           k.number(L"EstimatedSize") * 1024.0, utf8(icon)});
        }
    }
    std::sort(out.begin(), out.end(), byName);
}
/// Starts the program's own uninstaller, like Windows does.
Result uninstall(const Change& c) {
    const auto slash = c.id.find('\\');
    for (auto& root : kRoots) {
        if (slash == c.id.npos || c.id.substr(0, slash) != root.name) continue;
        Key k(root.key, std::wstring(kUninstall) + L"\\" + wide(c.id.substr(slash + 1)), KEY_READ | root.view);
        wchar_t line[2048];
        if (!ExpandEnvironmentStringsW(k.text(L"UninstallString").c_str(), line, 2048) || !*line) return Failed;
        std::wstring command = line;
        if (k.number(L"WindowsInstaller")) command = L"msiexec.exe /x " + wide(c.id.substr(slash + 1));
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        std::wstring writable = command;
        if (CreateProcessW(nullptr, writable.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return Ok;
        }
        if (GetLastError() != ERROR_ELEVATION_REQUIRED) return Failed;
        size_t end = command[0] == L'"' ? command.find(L'"', 1) : foldText(utf8(command)).find(".exe");
        if (end == command.npos) return Failed;
        end += command[0] == L'"' ? 1 : 4;
        std::wstring exe = command.substr(0, end);
        std::erase(exe, L'"');
        return (INT_PTR)ShellExecuteW(nullptr, L"runas", exe.c_str(),
                                      command.substr(std::min(end, command.size())).c_str(), nullptr,
                                      SW_SHOWNORMAL) > 32
                   ? Ok
                   : Failed;
    }
    return Failed;
}
// What starts after signing in. Windows keeps the switches apart, in StartupApproved.
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kApproved = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";
constexpr const wchar_t* kStoreTasks =
    L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\SystemAppData";
struct StartupPlace {
    const char* name;
    HKEY root;
    const wchar_t* approved;
    REGSAM view;
    const KNOWNFOLDERID* folder;
};
const StartupPlace kStartup[] = {{"user", HKEY_CURRENT_USER, L"Run", 0, nullptr},
                                 {"machine", HKEY_LOCAL_MACHINE, L"Run", KEY_WOW64_64KEY, nullptr},
                                 {"machine32", HKEY_LOCAL_MACHINE, L"Run32", KEY_WOW64_32KEY, nullptr},
                                 {"folder", HKEY_CURRENT_USER, L"StartupFolder", 0, &FOLDERID_Startup},
                                 {"common", HKEY_LOCAL_MACHINE, L"StartupFolder", 0, &FOLDERID_CommonStartup}};
std::wstring exeOf(std::wstring command) {
    wchar_t full[2048];
    if (ExpandEnvironmentStringsW(command.c_str(), full, 2048)) command = full;
    if (command.starts_with(L'"')) return command.substr(1, command.find(L'"', 1) - 1);
    const auto end = foldText(utf8(command)).find(".exe");
    return end == std::string::npos ? command : command.substr(0, end + 4);
}
std::string packageTitle(const std::wstring& family) {  // Microsoft.WindowsTerminal_8wekyb3d8bbwe -> WindowsTerminal
    std::wstring s = family.substr(0, family.find(L'_'));
    if (const auto apps = installedApps())
        for (auto& a : *apps)
            if (foldText(a.app).find(foldText(utf8(family))) != std::string::npos) return a.name;
    return utf8(s.substr(s.find_last_of(L'.') + 1));
}
void readStartup(Items& out) {
    std::error_code ec;
    for (auto& p : kStartup) {
        Key approved(p.root, std::wstring(kApproved) + p.approved, KEY_READ | KEY_WOW64_64KEY);
        const auto add = [&](const std::wstring& name, const std::wstring& exe, const std::string& title) {
            BYTE state[12] = {2};
            DWORD n = sizeof state;
            if (approved.h) RegQueryValueExW(approved.h, name.c_str(), nullptr, nullptr, state, &n);
            const bool file = exe.size() > 3 && exe[1] == L':' && fs::is_regular_file(exe, ec);
            out.push_back({std::string(p.name) + "\\" + utf8(name),
                           title.empty() && file ? describeProgram(exe) : title,
                           p.root == HKEY_LOCAL_MACHINE ? "admin" : "", !(state[0] & 1), 0, file ? utf8(exe) : ""});
            if (out.back().name.empty()) out.back().name = utf8(name);
        };
        if (p.folder) {
            for (fs::directory_iterator it(known(*p.folder), ec), end; !ec && it != end; it.increment(ec))
                if (foldText(utf8(it->path().extension().wstring())) != ".ini")
                    add(it->path().filename().wstring(), it->path().wstring(), utf8(it->path().stem().wstring()));
            continue;
        }
        Key run(p.root, kRunKey, KEY_READ | p.view);
        for (auto& name : run.values())
            if (!name.empty()) add(name, exeOf(run.text(name.c_str())), "");
    }
    Key store(HKEY_CURRENT_USER, kStoreTasks);
    for (auto& family : store.keys()) {
        Key package(store.h, family);
        for (auto& task : package.keys()) {
            const DWORD state = Key(package.h, task).number(L"State", 99);
            if (state <= 2 || state == 4)
                out.push_back({"store\\" + utf8(family) + "\\" + utf8(task), packageTitle(family), "",
                               state == 2 || state == 4, 0, ""});
        }
    }
    std::sort(out.begin(), out.end(), byName);
}
Result changeStartup(const Change& c) {
    const auto slash = c.id.find('\\');
    if (slash == c.id.npos) return Failed;
    const std::string place = c.id.substr(0, slash);
    const std::wstring name = wide(c.id.substr(slash + 1));
    if (place == "store") {
        Key k(HKEY_CURRENT_USER, std::wstring(kStoreTasks) + L"\\" + name, KEY_READ | KEY_WRITE);
        const DWORD state = c.value != 0 ? 2 : 1;
        if (!k.h || k.number(L"State", 99) == 99) return Failed;
        return resultOf(RegSetValueExW(k.h, L"State", 0, REG_DWORD, (const BYTE*)&state, sizeof state));
    }
    for (auto& p : kStartup) {
        if (place != p.name) continue;
        BYTE state[12] = {(BYTE)(c.value != 0 ? 2 : 3)};
        if (c.value == 0) GetSystemTimeAsFileTime((FILETIME*)(state + 4));
        HKEY h = nullptr;
        if (const LSTATUS e = RegCreateKeyExW(p.root, (std::wstring(kApproved) + p.approved).c_str(), 0, nullptr, 0,
                                              KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &h, nullptr))
            return resultOf(e);
        const LSTATUS e = RegSetValueExW(h, name.c_str(), 0, REG_BINARY, state, sizeof state);
        RegCloseKey(h);
        return resultOf(e);
    }
    return Failed;
}
// Which programs may show notifications
constexpr const wchar_t* kNotifiers = L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings";
void readNotifiers(Items& out) {
    auto apps = installedApps();
    for (int i = 0; i < 100 && (!apps || apps->empty()); i++, apps = installedApps()) Sleep(50);
    Key all(HKEY_CURRENT_USER, kNotifiers);
    for (auto& id : all.keys()) {
        const std::string app = "shell:AppsFolder\\" + utf8(id);
        std::string name;
        if (apps)
            for (auto& a : *apps)
                if (foldText(a.app) == foldText(app)) name = a.name;
        if (!name.empty()) out.push_back({utf8(id), name, "", Key(all.h, id).number(L"Enabled", 1) != 0, 0, app});
    }
    std::sort(out.begin(), out.end(), byName);
}
Result changeNotifier(const Change& c) {
    Key k(HKEY_CURRENT_USER, std::wstring(kNotifiers) + L"\\" + wide(c.id), KEY_READ | KEY_WRITE);
    const DWORD on = c.value != 0;
    return k.h ? resultOf(RegSetValueExW(k.h, L"Enabled", 0, REG_DWORD, (const BYTE*)&on, sizeof on)) : Failed;
}

// Time
void readZones(Items& out) {
    DYNAMIC_TIME_ZONE_INFORMATION z{}, now{};
    GetDynamicTimeZoneInformation(&now);
    for (DWORD i = 0; !EnumDynamicTimeZoneInformation(i, &z); i++) {
        Key k(HKEY_LOCAL_MACHINE,
              std::wstring(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\") + z.TimeZoneKeyName);
        wchar_t name[256];
        if (!k.h || RegLoadMUIStringW(k.h, L"MUI_Display", name, sizeof name, nullptr, 0, nullptr))
            wcscpy_s(name, k.text(L"Display").substr(0, 255).c_str());
        out.push_back({utf8(z.TimeZoneKeyName), utf8(name), "", !wcscmp(z.TimeZoneKeyName, now.TimeZoneKeyName),
                       -(double)z.Bias, ""});
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.value < b.value; });
}
Result changeZone(const Change& c) {
    HANDLE token = nullptr;
    TOKEN_PRIVILEGES p{};
    p.PrivilegeCount = 1;
    p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token)) {
        if (LookupPrivilegeValueW(nullptr, L"SeTimeZonePrivilege", &p.Privileges[0].Luid))
            AdjustTokenPrivileges(token, FALSE, &p, 0, nullptr, nullptr);
        CloseHandle(token);
    }
    DYNAMIC_TIME_ZONE_INFORMATION z{};
    for (DWORD i = 0; !EnumDynamicTimeZoneInformation(i, &z); i++) {
        if (utf8(z.TimeZoneKeyName) != c.id) continue;
        if (!SetDynamicTimeZoneInformation(&z)) return GetLastError() == ERROR_PRIVILEGE_NOT_HELD ? Admin : Failed;
        DWORD_PTR answer = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_TIMECHANGE, 0, 0, SMTO_ABORTIFHUNG, 200, &answer);
        return Ok;
    }
    return Failed;
}
void readKeyboards(Items& out) {
    HKL list[32];
    const int n = GetKeyboardLayoutList(32, list);
    for (int i = 0; i < n; i++) {
        wchar_t locale[LOCALE_NAME_MAX_LENGTH], name[128];
        const auto id = (LANGID)((ULONG_PTR)list[i] & 0xFFFF);
        if (LCIDToLocaleName(MAKELCID(id, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0) &&
            GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, 128))
            out.push_back({std::to_string((ULONG_PTR)list[i]), utf8(name), utf8(locale), -1, 0, ""});
    }
}

// Privacy and security
constexpr const wchar_t* kConsent =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\";
constexpr const char* kCapabilities[] = {"location",         "webcam",
                                         "microphone",       "userNotificationListener",
                                         "contacts",         "appointments",
                                         "phoneCallHistory", "email",
                                         "userDataTasks",    "chat",
                                         "radios",           "appDiagnostics",
                                         "documentsLibrary", "picturesLibrary",
                                         "videosLibrary",    "downloadsFolder",
                                         "musicLibrary"};
void readPrivacy(Items& out) {
    for (const char* name : kCapabilities) {
        const std::wstring value = Key(HKEY_CURRENT_USER, kConsent + wide(name)).text(L"Value");
        if (!value.empty()) out.push_back({name, name, "", value == L"Allow", 0, ""});
    }
}
Result changePrivacy(const Change& c) {
    if (std::none_of(std::begin(kCapabilities), std::end(kCapabilities), [&](auto n) { return c.id == n; }))
        return Failed;
    Key k(HKEY_CURRENT_USER, kConsent + wide(c.id), KEY_READ | KEY_WRITE);
    const std::wstring value = c.value != 0 ? L"Allow" : L"Deny";
    return k.h ? resultOf(RegSetValueExW(k.h, L"Value", 0, REG_SZ, (const BYTE*)value.c_str(),
                                         DWORD((value.size() + 1) * 2)))
               : Failed;
}
void readSecurity(Items& out) {
    for (auto [name, provider] : {std::pair{"antivirus", WSC_SECURITY_PROVIDER_ANTIVIRUS},
                                  {"firewall", WSC_SECURITY_PROVIDER_FIREWALL},
                                  {"control", WSC_SECURITY_PROVIDER_USER_ACCOUNT_CONTROL}}) {
        WSC_SECURITY_PROVIDER_HEALTH health = WSC_SECURITY_PROVIDER_HEALTH_NOTMONITORED;
        if (WscGetSecurityProviderHealth(provider, &health) == S_OK)
            out.push_back({name, name, "", health == WSC_SECURITY_PROVIDER_HEALTH_GOOD, 0, ""});
    }
}

// Windows Update
struct Bstr {
    BSTR s = nullptr;
    ~Bstr() { SysFreeString(s); }
    std::string str() const { return s ? utf8(s) : ""; }
};
bool updateSearcher(Com<IUpdateSearcher>& s) {
    static constexpr GUID clsid = {0x4CB43D7F, 0x7EEE, 0x4906, {0x86, 0x98, 0x60, 0xDA, 0x1C, 0x38, 0xF2, 0xFE}};
    static constexpr GUID iid = {0x816858A4, 0x260D, 0x4260, {0x93, 0x3A, 0x25, 0x85, 0xF1, 0xAB, 0xC7, 0x6B}};
    Com<IUpdateSession> session;
    return SUCCEEDED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, iid, session.out())) &&
           SUCCEEDED(session->CreateUpdateSearcher(s.put()));
}
void readUpdates(Items& out) {
    Com<IUpdateSearcher> s;
    Com<ISearchResult> found;
    Com<IUpdateCollection> list;
    Bstr what{SysAllocString(L"IsInstalled=0 and IsHidden=0")};
    LONG n = 0;
    if (!updateSearcher(s) || FAILED(s->Search(what.s, found.put())) || FAILED(found->get_Updates(list.put()))) {
        out.push_back({"error", "", "", -1, 0, ""});
        return;
    }
    list->get_Count(&n);
    for (LONG i = 0; i < n; i++) {
        Com<IUpdate> u;
        Bstr title;
        DECIMAL size{};
        double bytes = 0;
        if (FAILED(list->get_Item(i, u.put())) || FAILED(u->get_Title(&title.s))) continue;
        if (SUCCEEDED(u->get_MaxDownloadSize(&size))) VarR8FromDec(&size, &bytes);
        out.push_back({std::to_string(i), title.str(), "", -1, bytes, ""});
    }
}
void readHistory(Items& out) {
    Com<IUpdateSearcher> s;
    Com<IUpdateHistoryEntryCollection> list;
    LONG n = 0;
    if (!updateSearcher(s)) return;
    // It answers with nothing while another search is starting.
    for (int i = 0; i < 20 && (FAILED(s->GetTotalHistoryCount(&n)) || n < 1); i++) Sleep(250);
    if (n < 1 || FAILED(s->QueryHistory(0, std::min(n, 60L), list.put()))) return;
    list->get_Count(&n);
    for (LONG i = 0; i < n; i++) {
        Com<IUpdateHistoryEntry> e;
        Bstr title;
        DATE date = 0;
        OperationResultCode result = orcNotStarted;
        SYSTEMTIME t{};
        wchar_t day[64] = L"";
        if (FAILED(list->get_Item(i, e.put())) || FAILED(e->get_Title(&title.s)) || !title.s) continue;
        e->get_Date(&date);
        e->get_ResultCode(&result);
        if (VariantTimeToSystemTime(date, &t))
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &t, nullptr, day, 64, nullptr);
        out.push_back({std::to_string(i), title.str(), utf8(day), result == orcSucceeded, 0, ""});
    }
}

struct Kind {
    unsigned fresh;  // seconds after which it is read again, when somebody still asks
    void (*read)(Items&);
    Result (*change)(const Change&);
};
const std::map<std::string, Kind>& kinds() {
    static const std::map<std::string, Kind> all = {{"outputs", {3, readDevices<eRender>, changeDevice}},
                                                    {"inputs", {3, readDevices<eCapture>, changeDevice}},
                                                    {"mixer", {2, readMixer, changeMixer}},
                                                    {"resolutions", {2, readResolutions, changeMode}},
                                                    {"rates", {2, readRates, changeMode}},
                                                    {"scales", {3, readScales, changeScale}},
                                                    {"brightness", {60, readBrightness, changeBrightness}},
                                                    {"plans", {5, readPlans, changePlan}},
                                                    {"drives", {10, readDrives, nullptr}},
                                                    {"bin", {5, readBin, emptyBin}},
                                                    {"networks", {5, readNetworks, nullptr}},
                                                    {"wifi", {8, readWifi, changeWifi}},
                                                    {"bluetooth", {5, readBluetooth, removeBluetooth}},
                                                    {"printers", {10, readPrinters, choosePrinter}},
                                                    {"wallpapers", {30, readWallpapers, changeWallpaper}},
                                                    {"accents", {3, readAccents, changeAccent}},
                                                    {"fonts", {300, readFonts, nullptr}},
                                                    {"programs", {15, readPrograms, uninstall}},
                                                    {"startup", {5, readStartup, changeStartup}},
                                                    {"notifiers", {10, readNotifiers, changeNotifier}},
                                                    {"zones", {60, readZones, changeZone}},
                                                    {"keyboards", {10, readKeyboards, nullptr}},
                                                    {"privacy", {3, readPrivacy, changePrivacy}},
                                                    {"security", {10, readSecurity, nullptr}},
                                                    {"updates", {3600, readUpdates, nullptr}},
                                                    {"history", {600, readHistory, nullptr}}};
    return all;
}
struct Reading {
    std::shared_ptr<const SettingList> list;
    std::deque<Change> changes;
    ULONGLONG read = 0;
    bool running = false;
};
struct Shared {
    std::mutex mutex;
    std::map<std::string, Reading> states;
};
const std::shared_ptr<Shared>& shared() {
    static const auto s = std::make_shared<Shared>();  // the threads can outlive this DLL's variables
    return s;
}
void run(const std::shared_ptr<Shared>& s, const std::string& name, const Kind& kind) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::unique_lock lock(s->mutex);
    Reading& state = s->states[name];
    std::string error = state.list && state.changes.empty() ? state.list->error : "";
    do {
        while (!state.changes.empty()) {
            const Change c = std::move(state.changes.front());
            state.changes.pop_front();
            // Dragging a slider makes many of these; only the last one matters.
            if (!state.changes.empty() && state.changes.front().id == c.id && c.value >= 0 &&
                state.changes.front().value >= 0)
                continue;
            lock.unlock();
            const Result r = kind.change(c);
            lock.lock();
            error = r == Ok ? "" : r == Admin ? "admin" : "failed";
        }
        lock.unlock();
        auto list = std::make_shared<SettingList>();
        kind.read(list->items);
        list->error = error;
        lock.lock();
        if (state.changes.empty()) {
            state.list = std::move(list);
            state.read = GetTickCount64();
        }
    } while (!state.changes.empty());
    state.running = false;
    lock.unlock();
    if (SUCCEEDED(com)) CoUninitialize();
}
void start(Reading& state, const std::string& name, const Kind& kind) {  // the mutex is locked
    if (state.running) return;
    state.running = true;
    std::thread(run, shared(), name, std::cref(kind)).detach();
}
}  // namespace

bool knownList(const std::string& kind) { return kinds().count(kind) != 0; }
std::shared_ptr<const SettingList> settingList(const std::string& name) {
    const auto kind = kinds().find(name);
    if (kind == kinds().end()) return nullptr;
    auto& s = *shared();
    const std::lock_guard lock(s.mutex);
    Reading& state = s.states[name];
    if (!state.list || GetTickCount64() - state.read > kind->second.fresh * 1000ull) start(state, name, kind->second);
    if (!state.list || state.list->busy == state.running) return state.list;
    auto next = std::make_shared<SettingList>(*state.list);
    next->busy = state.running;
    return state.list = std::move(next);
}
void changeItem(const std::string& name, const std::string& id, double value, const std::string& text) {
    const auto kind = kinds().find(name);
    if (kind == kinds().end() || !kind->second.change) return;
    auto& s = *shared();
    const std::lock_guard lock(s.mutex);
    Reading& state = s.states[name];
    if (state.changes.size() < 200) state.changes.push_back({id, value, text});
    start(state, name, kind->second);
}
}  // namespace fp
