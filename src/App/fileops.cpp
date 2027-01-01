#include <App/fileops.hpp>
#include <App/widget.hpp>
#include <Core/com.hpp>
#include <Core/files.hpp>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <thread>

namespace {
using Paths = std::vector<std::wstring>;

std::wstring native(const std::string& path) {
    std::wstring p = fp::wide(path);
    std::replace(p.begin(), p.end(), L'/', L'\\');
    return p;
}
std::wstring parent(const std::wstring& p) { return fp::fs::path(p).parent_path().wstring(); }
UINT dropEffect() {
    static const UINT format = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    return format;
}

void toClipboard(HWND owner, const Paths& paths, bool cut) {
    std::wstring list;
    for (auto& p : paths) list += p + L'\0';
    list += L'\0';
    const size_t size = list.size() * sizeof(wchar_t);
    HGLOBAL files = GlobalAlloc(GMEM_MOVEABLE, sizeof(DROPFILES) + size);
    HGLOBAL effect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!files || !effect || !OpenClipboard(owner)) {
        GlobalFree(files);
        GlobalFree(effect);
        return;
    }
    auto* head = (DROPFILES*)GlobalLock(files);
    *head = {sizeof(DROPFILES), {}, FALSE, TRUE};
    memcpy(head + 1, list.data(), size);
    GlobalUnlock(files);
    *(DWORD*)GlobalLock(effect) = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    GlobalUnlock(effect);
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, files)) GlobalFree(files);
    if (!SetClipboardData(dropEffect(), effect)) GlobalFree(effect);
    CloseClipboard();
}
Paths fromClipboard(HWND owner, bool& cut) {
    Paths out;
    cut = false;
    if (!OpenClipboard(owner)) return out;
    if (auto drop = (HDROP)GetClipboardData(CF_HDROP)) {
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            std::wstring p(DragQueryFileW(drop, i, nullptr, 0), 0);
            DragQueryFileW(drop, i, p.data(), (UINT)p.size() + 1);
            out.push_back(std::move(p));
        }
        if (HGLOBAL h = GetClipboardData(dropEffect()))
            if (auto* e = (const DWORD*)GlobalLock(h)) {
                cut = *e & DROPEFFECT_MOVE;
                GlobalUnlock(h);
            }
    }
    if (cut) EmptyClipboard();  // moved files can be pasted only once
    CloseClipboard();
    return out;
}

void tell(HWND owner, const char* function, std::vector<fp::Arg> args) {
    auto* t = new WidgetCall{function, std::move(args)};
    if (!PostMessageW(owner, WM_WIDGET_CALL, 0, (LPARAM)t)) delete t;
}
std::atomic<unsigned> g_stopped = 0;  // grows when the user stops what is running

/// Hears from Windows how far it is. The plugin shows it instead of a window of Windows.
class Progress final : public IFileOperationProgressSink {
public:
    explicit Progress(HWND owner) : owner_(owner) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        *out = id == __uuidof(IUnknown) || id == __uuidof(IFileOperationProgressSink) ? this : nullptr;
        return *out ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }  // it lives longer than the operation
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return go(); }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT hr, IShellItem*) override {
        return keep(hr);
    }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return go(); }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem*) override {
        return keep(hr);
    }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return go(); }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem*) override {
        return keep(hr);
    }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem*) override { return go(); }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem*) override { return keep(hr); }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return go(); }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT hr,
                                          IShellItem*) override {
        return keep(hr);
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT all, UINT done) override {
        const ULONGLONG now = GetTickCount64();
        if (now - began_ > 400 && now - told_ > 100) {  // short ones are not worth showing
            told_ = now;
            tell(owner_, "progress", {all ? 100.0 * done / all : 0.0});
        }
        return go();
    }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
    bool failed = false;

private:
    HRESULT go() const { return g_stopped == round_ ? S_OK : HRESULT_FROM_WIN32(ERROR_CANCELLED); }
    HRESULT keep(HRESULT hr) {
        failed |= FAILED(hr) && g_stopped == round_;
        return S_OK;
    }
    HWND owner_;
    ULONGLONG began_ = GetTickCount64(), told_ = 0;
    unsigned round_ = g_stopped;
};

/// `answer`: what to do with files that are there already, "replace" or "both".
void change(HWND owner, const std::string& what, const Paths& paths, const std::wstring& to,
            const std::string& answer) {
    fp::Com<IFileOperation> op;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, op.out()))) return;
    // Windows still asks by itself before it deletes something too large for the Recycle Bin, and for an administrator.
    DWORD flags = FOF_NOCONFIRMMKDIR | FOF_SILENT | FOF_NOERRORUI |
                  FOFX_SHOWELEVATIONPROMPT;  // one locked file does not stop the others
    if (what != "erase") flags |= FOF_ALLOWUNDO;
    if (what == "trash") flags |= FOF_WANTNUKEWARNING | FOFX_RECYCLEONDELETE;
    if (what == "erase" || answer == "replace") flags |= FOF_NOCONFIRMATION;
    // A copy next to the original gets a new name instead of a question.
    if (answer == "both" || (what == "copy_to" && std::all_of(paths.begin(), paths.end(), [&](auto& p) {
                                 return !lstrcmpiW((parent(p) + L"\\").c_str(),
                                                   (to + (to.ends_with(L'\\') ? L"" : L"\\")).c_str());
                             })))
        flags |= FOF_RENAMEONCOLLISION | FOFX_PRESERVEFILEEXTENSIONS;
    op->SetOperationFlags(flags);
    op->SetOwnerWindow(owner);
    Progress progress(owner);
    DWORD cookie = 0;
    op->Advise(&progress, &cookie);
    fp::Com<IShellItem> folder;
    const bool moves = what == "copy_to" || what == "move_to";
    HRESULT result = E_FAIL;
    if (!moves || SUCCEEDED(SHCreateItemFromParsingName(to.c_str(), nullptr, IID_IShellItem, folder.out()))) {
        bool any = false;
        for (auto& p : paths) {
            fp::Com<IShellItem> item;
            if (FAILED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_IShellItem, item.out()))) continue;
            any |= SUCCEEDED(what == "trash" || what == "erase" ? op->DeleteItem(item.p, nullptr)
                             : what == "rename"                 ? op->RenameItem(item.p, to.c_str(), nullptr)
                             : what == "move_to"                ? op->MoveItem(item.p, folder.p, nullptr, nullptr)
                                                                : op->CopyItem(item.p, folder.p, nullptr, nullptr));
        }
        if (any) result = op->PerformOperations();
    }
    op->Unadvise(cookie);
    const bool stopped = result == HRESULT_FROM_WIN32(ERROR_CANCELLED) || result == E_ABORT;
    tell(owner, "progress",
         {nullptr, progress.failed || (FAILED(result) && !stopped) ? fp::Arg("failed") : fp::Arg(nullptr)});
}
/// Windows has a program for archives; it runs without a window.
bool archive(const std::wstring& arguments) {
    wchar_t dir[MAX_PATH];
    GetSystemDirectoryW(dir, MAX_PATH);
    const std::wstring exe = std::wstring(dir) + L"\\tar.exe";
    std::wstring line = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (line.size() > 32000 ||
        !CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir, &si, &pi))
        return false;
    const unsigned round = g_stopped;
    while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT)
        if (g_stopped != round) TerminateProcess(pi.hProcess, 1);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}
void extract(HWND owner, const std::wstring& path) {
    const std::string to = fp::createFolder(fp::utf8(parent(path)), fp::utf8(fp::fs::path(path).stem().wstring()));
    tell(owner, "progress", {-1.0});
    const bool ok = !to.empty() && archive(L"-xf \"" + path + L"\" -C \"" + native(to) + L"\"");
    if (!ok && !to.empty()) RemoveDirectoryW(native(to).c_str());  // only when it is empty
    tell(owner, "progress", {nullptr, ok ? fp::Arg(nullptr) : fp::Arg("failed")});
    if (ok) tell(owner, "opened", {to});
}
void compress(HWND owner, const Paths& paths) {
    const std::wstring folder = parent(paths[0]), name = fp::fs::path(paths[0]).stem().wstring();
    std::wstring to, list;
    for (int i = 1; i < 1000 && (to.empty() || GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES); i++)
        to = folder + (folder.ends_with(L'\\') ? L"" : L"\\") + name +
             (i > 1 ? L" (" + std::to_wstring(i) + L")" : L"") + L".zip";
    for (auto& p : paths) list += L" \"./" + fp::fs::path(p).filename().wstring() + L"\"";
    tell(owner, "progress", {-1.0});
    // "C:\." because a quote after a backslash would belong to the name
    const bool ok =
        archive(L"-a -c -f \"" + to + L"\" -C \"" + folder + (folder.ends_with(L'\\') ? L"." : L"") + L"\"" + list);
    if (!ok) DeleteFileW(to.c_str());
    tell(owner, "progress", {nullptr, ok ? fp::Arg(nullptr) : fp::Arg("failed")});
}
void openWith(HWND owner, const std::wstring& path, const std::wstring& id) {
    fp::Com<IEnumAssocHandlers> all;
    if (FAILED(SHAssocEnumHandlers(fp::fs::path(path).extension().c_str(), ASSOC_FILTER_RECOMMENDED, all.put())))
        return;
    for (;;) {
        fp::Com<IAssocHandler> h;
        ULONG n = 0;
        LPWSTR name = nullptr;
        if (all->Next(1, h.put(), &n) != S_OK || !n) break;
        const bool found = SUCCEEDED(h->GetName(&name)) && id == name;
        CoTaskMemFree(name);
        if (!found) continue;
        fp::Com<IShellItem> item;
        fp::Com<IDataObject> data;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItem, item.out())) &&
            SUCCEEDED(item->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, data.out())) &&
            SUCCEEDED(h->Invoke(data.p)))
            return;
        break;
    }
    tell(owner, "progress", {nullptr, "failed"});
}
/// The folder a shortcut leads to, or "".
std::wstring folderOf(const std::wstring& shortcut) {
    fp::Com<IShellLinkW> link;
    fp::Com<IPersistFile> file;
    wchar_t to[1024] = L"";
    if (_wcsicmp(fp::fs::path(shortcut).extension().c_str(), L".lnk") ||
        FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_ALL, IID_IShellLinkW, link.out())) ||
        FAILED(link->QueryInterface(IID_IPersistFile, file.out())) || FAILED(file->Load(shortcut.c_str(), STGM_READ)) ||
        FAILED(link->GetPath(to, 1024, nullptr, 0)) || !fp::pathError(fp::utf8(to)).empty())
        return L"";
    const DWORD a = GetFileAttributesW(to);
    return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_DIRECTORY ? to : L"";
}
void open(HWND owner, const std::wstring& path, const wchar_t* verb) {
    SHELLEXECUTEINFOW e{};
    e.cbSize = sizeof e;
    e.fMask = SEE_MASK_NOASYNC;
    e.hwnd = owner;
    e.lpVerb = verb;
    e.lpFile = path.c_str();
    const std::wstring folder = parent(path);
    e.lpDirectory = folder.c_str();
    e.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&e);
}
void drag(HWND owner, const Paths& paths) {
    std::vector<PIDLIST_ABSOLUTE> ids;
    for (auto& p : paths)
        if (auto id = ILCreateFromPathW(p.c_str())) ids.push_back(id);
    IShellItemArray* items = nullptr;
    IDataObject* data = nullptr;
    if (!ids.empty() &&
        SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)ids.size(), (PCIDLIST_ABSOLUTE*)ids.data(), &items)) &&
        SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, IID_IDataObject, (void**)&data))) {
        DWORD effect = 0;
        SHDoDragDrop(owner, data, nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
    }
    if (data) data->Release();
    if (items) items->Release();
    for (auto id : ids) ILFree(id);
}

struct Waiting {  // files that are there already; the plugin asks the user
    std::string what;
    Paths paths;
    std::wstring to;
};
std::map<HWND, Waiting> g_waiting;  // only the thread of the windows uses it
std::wstring inFolder(const std::wstring& folder, const std::wstring& path) {
    return folder + (folder.ends_with(L'\\') ? L"" : L"\\") + fp::fs::path(path).filename().wstring();
}
bool taken(const std::wstring& path, const std::wstring& to) {
    return lstrcmpiW(inFolder(to, path).c_str(), path.c_str()) &&
           GetFileAttributesW(inFolder(to, path).c_str()) != INVALID_FILE_ATTRIBUTES;
}
}  // namespace

void runFileAction(HWND owner, UINT done, const fp::Action& a) {
    Paths paths;
    for (auto& p : a.paths) paths.push_back(native(p));
    std::string what = a.target, answer;
    std::wstring to = what == "rename" || what == "open_with" ? fp::wide(a.to) : native(a.to);
    if (what == "copy" || what == "cut") return toClipboard(owner, paths, what == "cut");
    if (what == "drag") return drag(owner, paths);  // here, because it follows the mouse of this thread
    if (what == "stop") {
        g_stopped++;
        return;
    }
    if (what == "properties") {
        if (!paths.empty()) SHObjectProperties(owner, SHOP_FILEPATH, paths[0].c_str(), nullptr);
        return;
    }
    if (what == "paste") {
        bool cut = false;
        paths = fromClipboard(owner, cut);
        what = cut ? "move_to" : "copy_to";
    }
    if (what == "answer") {
        auto it = g_waiting.find(owner);
        if (it == g_waiting.end()) return;
        Waiting w = std::move(it->second);
        g_waiting.erase(it);
        answer = a.to;
        if (answer != "replace" && answer != "both" && answer != "skip") return;
        if (answer == "skip") std::erase_if(w.paths, [&](auto& p) { return taken(p, w.to); });
        what = w.what;
        paths = std::move(w.paths);
        to = w.to;
    } else if (what == "copy_to" || what == "move_to") {
        const auto n = std::count_if(paths.begin(), paths.end(), [&](auto& p) { return taken(p, to); });
        if (n) {
            const auto first = std::find_if(paths.begin(), paths.end(), [&](auto& p) { return taken(p, to); });
            tell(owner, "conflict", {(double)n, fp::utf8(fp::fs::path(*first).filename().wstring())});
            g_waiting[owner] = {what, std::move(paths), to};
            return;
        }
    }
    if (paths.empty() && what != "empty_bin") return;
    std::thread([=] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (what == "open_with" && !to.empty())
            openWith(owner, paths[0], to);
        else if (what == "open" || what == "open_with") {
            const std::wstring folder = what == "open" ? folderOf(paths[0]) : L"";
            if (folder.empty())
                open(owner, paths[0], what == "open" ? nullptr : L"openas");
            else
                tell(owner, "opened", {fp::utf8(folder)});
        } else if (what == "explorer")
            ShellExecuteW(owner, nullptr, L"explorer.exe", (L"\"" + paths[0] + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        else {
            if (what == "extract")
                extract(owner, paths[0]);
            else if (what == "compress")
                compress(owner, paths);
            else if (what == "restore") {
                bool ok = true;
                for (auto& p : paths) ok &= !fp::restoreFile(fp::utf8(p)).empty();
                tell(owner, "progress", {nullptr, ok ? fp::Arg(nullptr) : fp::Arg("failed")});
            } else if (what == "empty_bin")
                SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
            else {
                change(owner, what, paths, to, answer);
                if (what == "erase")  // and what Windows remembers about them
                    for (auto p : paths)
                        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES &&
                            fp::fs::path(p).filename().wstring().starts_with(L"$R")) {
                            p[p.find_last_of(L'\\') + 2] = L'I';
                            DeleteFileW(p.c_str());
                        }
            }
            PostMessageW(owner, done, 0, 0);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }).detach();
}
