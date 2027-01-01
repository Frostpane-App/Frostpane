#include <Core/files.hpp>
#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <Core/com.hpp>
#include <algorithm>
#include <mutex>
#include <thread>

namespace fp {
namespace {
constexpr size_t kMostItems = 100000, kMostFound = 2000;
constexpr ULONGLONG kLongestSearch = 20000;  // ms

std::wstring native(const std::string& path) {
    std::wstring p = wide(path);
    std::replace(p.begin(), p.end(), L'/', L'\\');
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    return p;
}
std::wstring inside(const std::wstring& folder, const std::wstring& name) {
    return folder.back() == L'\\' ? folder + name : folder + L"\\" + name;
}
/// Paths over 260 characters work only with this prefix.
std::wstring longPath(const std::wstring& p) { return p.size() < 240 ? p : L"\\\\?\\" + p; }

template <class F>
DWORD eachFile(const std::wstring& folder, F f) {
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(longPath(inside(folder, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    do {
        if (wcscmp(d.cFileName, L".") && wcscmp(d.cFileName, L"..") && !f(d)) break;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return 0;
}
FileItem makeItem(const std::wstring& folder, const WIN32_FIND_DATAW& d) {
    FileItem i;
    i.name = utf8(d.cFileName);
    i.path = utf8(inside(folder, d.cFileName));
    i.folder = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
    i.hidden = d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    i.size = i.folder ? 0 : (double)((ULONGLONG)d.nFileSizeHigh << 32 | d.nFileSizeLow);
    i.time = (long long)((ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime);
    return i;
}
void sortItems(std::vector<FileItem>& items, const ListRequest& r) {
    struct Key {
        std::wstring name, type;
        size_t at;
    };
    std::vector<Key> keys;
    keys.reserve(items.size());
    for (size_t i = 0; i < items.size(); i++) {
        Key k{wide(items[i].name), {}, i};
        if (r.sort == "type" && !items[i].folder) k.type = fs::path(k.name).extension().wstring();
        keys.push_back(std::move(k));
    }
    std::sort(keys.begin(), keys.end(), [&](const Key& a, const Key& b) {
        const auto &x = items[a.at], &y = items[b.at];
        if (x.folder != y.folder) return x.folder;
        int c = 0;
        if (r.sort == "date") c = x.time < y.time ? -1 : x.time > y.time;
        if (r.sort == "size") c = x.size < y.size ? -1 : x.size > y.size;
        if (r.sort == "type") c = lstrcmpiW(a.type.c_str(), b.type.c_str());
        if (!c) c = StrCmpLogicalW(a.name.c_str(), b.name.c_str());  // 2 before 10
        if (!c) return a.at < b.at;
        return r.descending ? c > 0 : c < 0;
    });
    std::vector<FileItem> out;
    out.reserve(items.size());
    for (auto& k : keys) out.push_back(std::move(items[k.at]));
    items = std::move(out);
}
/// Every drive has a folder for each user. $R... is the file, $I... next to it knows its name and time.
std::vector<std::wstring> binFolders() {
    std::vector<std::wstring> out;
    HANDLE token = nullptr;
    BYTE user[256];
    DWORD size = sizeof user;
    LPWSTR sid = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return out;
    if (GetTokenInformation(token, TokenUser, user, size, &size))
        ConvertSidToStringSidW(((TOKEN_USER*)user)->User.Sid, &sid);
    CloseHandle(token);
    if (!sid) return out;
    for (int i = 0; i < 26; i++) {
        if (!(GetLogicalDrives() >> i & 1)) continue;
        const std::wstring folder = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\$Recycle.Bin\\" + sid;
        if (GetFileAttributesW(folder.c_str()) != INVALID_FILE_ATTRIBUTES) out.push_back(folder);
    }
    LocalFree(sid);
    return out;
}
std::wstring binNote(std::wstring path) {  // ...\$Rabc.txt -> ...\$Iabc.txt
    const auto at = path.find_last_of(L'\\');
    if (path.size() > at + 2) path[at + 2] = L'I';
    return path;
}
bool readBinNote(const std::wstring& path, FileItem& item) {
    std::string data;
    try {
        data = readBytes(path, 70000);
    } catch (const std::exception&) {
        return false;
    }
    long long head[3];
    if (data.size() < 28) return false;
    memcpy(head, data.data(), sizeof head);  // version, size, time
    size_t at = 24, length = 260;
    if (head[0] == 2) {
        unsigned n = 0;
        memcpy(&n, data.data() + 24, 4);
        at = 28;
        length = n;
    } else if (head[0] != 1)
        return false;
    std::wstring origin(std::min(length, (data.size() - at) / 2), 0);
    memcpy(origin.data(), data.data() + at, origin.size() * 2);
    origin.resize(wcsnlen(origin.c_str(), origin.size()));
    item.origin = utf8(origin);
    item.name = utf8(fs::path(origin).filename().wstring());
    item.size = (double)head[1];
    item.time = head[2];
    return !item.name.empty() && pathError(item.origin).empty();
}
void readBin(Listing& out, const ListRequest& r) {
    const std::string words = foldText(r.query);
    for (auto& folder : binFolders())
        eachFile(folder, [&](auto& d) {
            if (wcsncmp(d.cFileName, L"$R", 2)) return true;
            auto i = makeItem(folder, d);
            i.hidden = false;
            if (readBinNote(binNote(native(i.path)), i) &&
                (words.empty() || foldText(i.name).find(words) != i.name.npos))
                out.items.push_back(std::move(i));
            return out.items.size() < kMostItems;
        });
}
}  // namespace

Listing listFiles(const ListRequest& r, const std::atomic<bool>& cancelled) {
    Listing out;
    out.path = r.path;
    out.query = r.query;
    if (r.path == kBin) {
        readBin(out, r);
        sortItems(out.items, r);
        return out;
    }
    if (!pathError(r.path).empty()) {
        out.error = "missing";
        return out;
    }
    const std::wstring root = native(r.path);
    // Before reading, so that no change gets lost in between.
    const HANDLE watch = FindFirstChangeNotificationW(
        longPath(root).c_str(), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (watch != INVALID_HANDLE_VALUE) out.watch = {watch, [](void* h) { FindCloseChangeNotification(h); }};
    const std::string words = foldText(r.query);
    DWORD error = 0;
    if (words.empty()) {
        error = eachFile(root, [&](auto& d) {
            auto i = makeItem(root, d);
            if (r.hidden || !i.hidden) out.items.push_back(std::move(i));
            out.more = out.items.size() >= kMostItems;
            return !out.more && !cancelled;
        });
    } else {
        const ULONGLONG end = GetTickCount64() + kLongestSearch;
        std::vector<std::wstring> folders{root};
        for (size_t n = 0; n < folders.size() && !cancelled && !out.more; n++) {
            const std::wstring folder = folders[n];
            const DWORD e = eachFile(folder, [&](auto& d) {
                auto i = makeItem(folder, d);
                if (i.hidden && !r.hidden) return true;
                // A junction can lead back up and the search would never end.
                if (i.folder && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    folders.push_back(inside(folder, d.cFileName));
                if (foldText(i.name).find(words) != std::string::npos) out.items.push_back(std::move(i));
                out.more = out.items.size() >= kMostFound || GetTickCount64() > end;
                return !out.more && !cancelled;
            });
            if (!n) error = e;  // the folders below may be closed for the user, that is normal
        }
    }
    if (error == ERROR_ACCESS_DENIED)
        out.error = "denied";
    else if (error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_NAME || error == ERROR_DIRECTORY)
        out.error = "missing";
    else if (error && error != ERROR_FILE_NOT_FOUND)  // that is only an empty drive
        out.error = "failed";
    if (!cancelled) sortItems(out.items, r);
    return out;
}

std::string pathError(const std::string& p) {
    // A path on another computer would send the user's login there.
    if (p.size() < 3 || p.size() > 4000 || !isalpha((unsigned char)p[0]) || p[1] != ':' ||
        (p[2] != '\\' && p[2] != '/'))
        return "expected a full path (C:\\...)";
    if (p.find_first_of("\"\n\r\t*?<>|") != p.npos || p.find(':', 2) != p.npos) return "invalid path";
    for (size_t i = 2; i < p.size();) {
        const size_t end = std::min(p.find_first_of("\\/", i + 1), p.size());
        if (const auto part = p.substr(i + 1, end - i - 1); part == ".." || part == ".") return "invalid path";
        i = end;
    }
    return "";
}
bool validFileName(const std::string& n) {
    if (n.empty() || n.size() > 255 || n.find_first_of("\\/:*?\"<>|") != n.npos) return false;
    if (std::any_of(n.begin(), n.end(), [](unsigned char c) { return c < 32; })) return false;
    return n.back() != '.' && n.back() != ' ' && n.front() != ' ';
}
std::string createFolder(const std::string& in, const std::string& name) {
    if (!pathError(in).empty() || !validFileName(name)) return "";
    for (int i = 1; i < 1000; i++) {
        const auto path = inside(native(in), wide(name) + (i > 1 ? L" (" + std::to_wstring(i) + L")" : L""));
        if (CreateDirectoryW(longPath(path).c_str(), nullptr)) return utf8(path);
        if (GetLastError() != ERROR_ALREADY_EXISTS) return "";
    }
    return "";
}
std::string createTextFile(const std::string& in, const std::string& name) {
    if (!pathError(in).empty() || !validFileName(name)) return "";
    for (int i = 1; i < 1000; i++) {
        const auto path = inside(native(in), wide(name) + (i > 1 ? L" (" + std::to_wstring(i) + L")" : L"") + L".txt");
        HANDLE h = CreateFileW(longPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            return utf8(path);
        }
        if (GetLastError() != ERROR_FILE_EXISTS) return "";
    }
    return "";
}
bool setAttribute(const std::string& path, const std::string& what, bool on) {
    const DWORD bit = what == "hidden" ? FILE_ATTRIBUTE_HIDDEN : what == "readonly" ? FILE_ATTRIBUTE_READONLY : 0;
    if (!bit || !pathError(path).empty()) return false;
    const std::wstring p = longPath(native(path));
    const DWORD now = GetFileAttributesW(p.c_str());
    return now != INVALID_FILE_ATTRIBUTES && SetFileAttributesW(p.c_str(), on ? now | bit : now & ~bit);
}
bool insideBin(const std::string& path) {
    if (!pathError(path).empty()) return false;
    const std::wstring p = native(path);
    for (auto& folder : binFolders())
        if (p.size() > folder.size() + 3 && !_wcsnicmp(p.c_str(), (folder + L"\\$R").c_str(), folder.size() + 3) &&
            p.find(L'\\', folder.size() + 1) == p.npos)
            return true;
    return false;
}
std::string restoreFile(const std::string& path) {
    FileItem item;
    if (!insideBin(path) || !readBinNote(binNote(native(path)), item)) return "";
    const fs::path to = wide(item.origin);
    std::error_code ec;
    fs::create_directories(longPath(to.parent_path().wstring()), ec);
    for (int i = 1; i < 1000; i++) {
        const auto target =
            inside(native(utf8(to.parent_path().wstring())),
                   i == 1 ? to.filename().wstring()
                          : to.stem().wstring() + L" (" + std::to_wstring(i) + L")" + to.extension().wstring());
        if (MoveFileExW(longPath(native(path)).c_str(), longPath(target).c_str(), 0)) {
            DeleteFileW(longPath(binNote(native(path))).c_str());
            SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, to.parent_path().c_str(), nullptr);
            return utf8(target);
        }
        const DWORD e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) return "";
    }
    return "";
}

std::string fileType(const FileItem& item) {
    static std::map<std::wstring, std::string> known;
    std::wstring key = item.folder ? L"\\" : fs::path(wide(item.name)).extension().wstring();
    CharLowerBuffW(key.data(), (DWORD)key.size());
    if (known.size() > 2000) known.clear();
    auto [it, added] = known.try_emplace(key);
    if (added) {  // only the extension decides, so the file is not opened
        SHFILEINFOW info{};
        if (SHGetFileInfoW(item.folder ? L"folder" : (L"file" + key).c_str(),
                           item.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info,
                           SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
            it->second = utf8(info.szTypeName);
    }
    return it->second;
}
std::string fileDate(long long time) {
    const FILETIME f{(DWORD)time, (DWORD)(time >> 32)};
    SYSTEMTIME utc, t;
    wchar_t day[64], hour[64];
    if (!time || !FileTimeToSystemTime(&f, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &t) ||
        !GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &t, nullptr, day, 64, nullptr) ||
        !GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, hour, 64))
        return "";
    return utf8(std::wstring(day) + L" " + hour);
}

namespace {
std::string shellName(const std::wstring& path) {
    SHFILEINFOW info{};
    return SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_DISPLAYNAME) ? utf8(info.szDisplayName)
                                                                                  : utf8(path);
}
std::vector<Place> readPlaces() {
    std::vector<Place> out;
    for (const KNOWNFOLDERID* id : {&FOLDERID_Desktop, &FOLDERID_Downloads, &FOLDERID_Documents, &FOLDERID_Pictures,
                                    &FOLDERID_Music, &FOLDERID_Videos}) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &p)) && pathError(utf8(p)).empty() &&
            GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES)
            out.push_back({shellName(p), utf8(p)});
        CoTaskMemFree(p);
    }
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(drives >> i & 1)) continue;
        const std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        ULARGE_INTEGER free, total;
        if (GetDiskFreeSpaceExW(root.c_str(), &free, &total, nullptr))  // fails for a reader without a card
            out.push_back({shellName(root), utf8(root), (double)free.QuadPart, (double)total.QuadPart});
    }
    return out;
}
long long number(const FILETIME& t) { return (long long)((ULONGLONG)t.dwHighDateTime << 32 | t.dwLowDateTime); }
struct Counting {
    std::mutex mutex;
    std::vector<std::string> paths;
    std::shared_ptr<const FileInfo> info;
    unsigned round = 0;  // a newer one stops the older threads
    ULONGLONG ended = 0;
};
void count(const std::shared_ptr<Counting>& s, const std::vector<std::string>& paths, unsigned round) {
    FileInfo info;
    std::vector<std::wstring> folders;
    ULONGLONG told = 0;
    const auto tell = [&](bool ready) {  // false when nobody wants this any more
        const ULONGLONG now = GetTickCount64();
        if (!ready && now - told < 200) return true;
        told = now;
        info.ready = ready;
        const std::lock_guard lock(s->mutex);
        if (s->round != round) return false;
        s->info = std::make_shared<const FileInfo>(info);
        if (ready) s->ended = now;
        return true;
    };
    for (size_t i = 0; i < paths.size(); i++) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        const auto p = native(paths[i]);
        if (!GetFileAttributesExW(longPath(p).c_str(), GetFileExInfoStandard, &d)) continue;
        if (!i) {
            info.created = number(d.ftCreationTime);
            info.changed = number(d.ftLastWriteTime);
            info.opened = number(d.ftLastAccessTime);
            info.readOnly = d.dwFileAttributes & FILE_ATTRIBUTE_READONLY;
            info.hidden = d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN;
        }
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            folders.push_back(p);
        else {
            info.files++;
            info.size += (double)((ULONGLONG)d.nFileSizeHigh << 32 | d.nFileSizeLow);
        }
    }
    bool wanted = tell(false);
    while (!folders.empty() && wanted) {
        const std::wstring folder = std::move(folders.back());
        folders.pop_back();
        eachFile(folder, [&](auto& d) {
            const auto i = makeItem(folder, d);
            if (!i.folder) {
                info.files++;
                info.size += i.size;
            } else {
                info.folders++;
                if (!(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    folders.push_back(inside(folder, d.cFileName));
            }
            return wanted = tell(false);
        });
    }
    if (wanted) tell(true);
}
struct Openers {
    std::mutex mutex;
    std::map<std::wstring, std::shared_ptr<const std::vector<Opener>>> known;  // null while it is being read
};
std::shared_ptr<const std::vector<Opener>> readOpeners(const std::wstring& extension) {
    auto out = std::make_shared<std::vector<Opener>>();
    Com<IEnumAssocHandlers> all;
    if (FAILED(SHAssocEnumHandlers(extension.c_str(), ASSOC_FILTER_RECOMMENDED, all.put()))) return out;
    for (;;) {
        Com<IAssocHandler> h;
        ULONG n = 0;
        LPWSTR id = nullptr, name = nullptr, icon = nullptr;
        int index = 0;
        if (all->Next(1, h.put(), &n) != S_OK || !n) break;
        if (SUCCEEDED(h->GetName(&id)) && SUCCEEDED(h->GetUIName(&name))) {
            Opener o{utf8(id), utf8(name), ""};
            if (SUCCEEDED(h->GetIconLocation(&icon, &index)) && icon && pathError(utf8(icon)).empty())
                o.icon = utf8(icon);
            if (o.icon.empty() && pathError(o.id).empty()) o.icon = o.id;
            if (std::none_of(out->begin(), out->end(), [&](auto& k) { return k.name == o.name; }))
                out->push_back(std::move(o));
        }
        CoTaskMemFree(id);
        CoTaskMemFree(name);
        CoTaskMemFree(icon);
    }
    return out;
}
struct Places {
    std::mutex mutex;
    std::shared_ptr<const std::vector<Place>> list;
    bool reading = false;
    ULONGLONG read = 0;
};
}  // namespace

std::shared_ptr<const std::vector<Place>> places() {
    static const auto shared = std::make_shared<Places>();  // the thread can outlive this DLL's variables
    const std::lock_guard lock(shared->mutex);
    if (!shared->reading && (!shared->list || GetTickCount64() - shared->read > 5000)) {
        shared->reading = true;
        std::thread([s = shared] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);  // no "insert a disk" window
            auto list = std::make_shared<const std::vector<Place>>(readPlaces());
            if (SUCCEEDED(com)) CoUninitialize();
            const std::lock_guard lock(s->mutex);
            s->list = std::move(list);
            s->read = GetTickCount64();
            s->reading = false;
        }).detach();
    }
    return shared->list;
}
std::shared_ptr<const FileInfo> fileInfo(const std::vector<std::string>& paths) {
    static const auto shared = std::make_shared<Counting>();
    for (auto& p : paths)
        if (!pathError(p).empty()) return nullptr;
    const std::lock_guard lock(shared->mutex);
    const bool same = shared->paths == paths;
    if (!same) shared->info = nullptr;
    if (!same || (shared->ended && GetTickCount64() - shared->ended > 5000)) {
        shared->paths = paths;
        shared->ended = 0;
        std::thread(count, shared, paths, ++shared->round).detach();
    }
    return shared->info;
}
std::shared_ptr<const std::vector<Opener>> openers(const std::string& path) {
    static const auto shared = std::make_shared<Openers>();
    std::wstring key = fs::path(wide(path)).extension().wstring();
    CharLowerBuffW(key.data(), (DWORD)key.size());
    if (key.empty()) return std::make_shared<const std::vector<Opener>>();
    const std::lock_guard lock(shared->mutex);
    auto [it, added] = shared->known.try_emplace(key);
    if (added)
        std::thread([s = shared, key] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            auto list = readOpeners(key);
            if (SUCCEEDED(com)) CoUninitialize();
            const std::lock_guard lock(s->mutex);
            s->known[key] = std::move(list);
        }).detach();
    return it->second;
}
}  // namespace fp
