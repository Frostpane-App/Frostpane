#include <App/app.hpp>
#include <App/github.hpp>
#include <Core/core.hpp>
#include <Core/online.hpp>
#include <App/wallpaper.hpp>
#include <App/widget.hpp>
#include <Discord/rpc.hpp>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <cmath>
#include <ctime>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <thread>

namespace {
using Gdiplus::ARGB;
using Gdiplus::Color;
using Font = Gdiplus::Font;
/// A colour of the theme in use. Mostly see-through layers: Windows draws the blurred desktop behind them.
ARGB col(const char* token) { return fp::currentTheme().resolve(token, 0xFFFF00FF); }
bool bright(ARGB c) { return (c >> 16 & 255) * 299 + (c >> 8 & 255) * 587 + (c & 255) * 114 > 130000; }
constexpr const wchar_t* kClass = L"FrostpaneStore";
constexpr const char* kDiscordId = FROSTPANE_DISCORD_ID;

/// The accent colour chosen in Windows settings, changed when it would be hard to see on the window.
ARGB systemAccent(bool dark) {
    DWORD c = 0xFFD47800, size = sizeof c;  // ABGR
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr, &c,
                 &size);
    ARGB out = Color::MakeARGB(255, BYTE(c), BYTE(c >> 8), BYTE(c >> 16));
    for (int i = 0; i < 40 && bright(out) != dark; i++) out = fp::mix(out, dark ? 0xFFFFFFFF : 0xFF000000, .1);
    return out;
}

class Store {
public:
    Store(const fp::fs::path& app, const fp::fs::path& data)
        : mgr_(app / "plugins", data), themes_(app / "themes", data), data_(data) {}
    bool create(bool hidden);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);

private:
    struct Hit {
        RECT r;
        std::function<void()> run;
    };
    LRESULT handle(UINT, WPARAM, LPARAM);
    void show() {
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd_);
        lookOnline();
    }
    void tray(bool add);
    void start(const std::string& id);
    void enable(const std::string& id, bool on);
    void act(const std::function<void()>&);
    void select(const std::string& id) {
        id_ = id;
        tab_ = file_ = scroll_ = 0;
        look_ = false;
        message_.clear();
        prepare(id);
    }
    // the store of other people, see docs/store.md
    template <class Work, class Done>
    void aside(Work work, Done done);
    void lookOnline(bool now = false);
    void prepare(const std::string& id);
    void takeTheme(const std::string& id);
    fp::fs::path onlineDir(const std::string& id) const { return data_ / "online" / fp::wide(id); }
    bool fromOthers(const std::string& id) const { return !mgr_.catalog.count(id) && online_.plugins.count(id); }
    /// A newer version than the installed one, or null.
    const fp::Manifest* newer(const std::string& id) const;
    const fp::Manifest* manifest(const std::string& id) const {
        if (auto it = mgr_.plugins.find(id); it != mgr_.plugins.end()) return &it->second;
        auto it = online_.plugins.find(id);
        return it == online_.plugins.end() ? nullptr : &it->second.manifest;
    }
    std::vector<std::string> order() const;  // as shown in the list: installed first
    // painting: positions are in window pixels, sizes go through s()
    int s(double v) const { return (int)(v * dpi_ / 96 + .5); }
    const Font* font(int px, int weight = 400, const wchar_t* face = nullptr);
    const Font* mono(int px);
    int width(const std::wstring&, const Font*);
    int text(const std::wstring&, RECT, const Font*, ARGB, UINT flags = DT_WORDBREAK);
    void box(RECT, ARGB fill, float radius);
    void hit(RECT r, std::function<void()> f) { hits_.push_back({r, std::move(f)}); }
    bool hover(const RECT& r) const { return PtInRect(&r, mouse_); }
    int button(int right, int y, const std::wstring&, bool primary, std::function<void()>);
    void toggle(int right, int y, bool on, std::function<void()>);
    void icon(const fp::Manifest&, int x, int y, int size);
    void paint(HDC);
    void list();
    int detail(int x, int y, int w);
    int look(int x, int y, int w);
    void applyTheme();
    /// The theme as it looks now: with the accent of Windows, or in the colors of the wallpaper.
    fp::Theme dressed(fp::Theme) const;
    void matchWallpaper(bool on);
    void showOnDiscord(bool on);
    void tellDiscord();
    void openPath(const fp::fs::path&);
    int markdown(const std::string&, int x, int y, int w);
    int rich(const std::string&, int x, int y, int w, int size, int weight, ARGB);
    int code(const std::string&, bool lua, int x, int y, int w);

    HWND hwnd_ = nullptr;
    Gdiplus::Graphics* g_ = nullptr;     // set only while painting
    bool glass_ = false, look_ = false;  // look_: the page with themes instead of a plugin
    int dpi_ = 96, width_ = 0, height_ = 0, scroll_ = 0, content_ = 0, tab_ = 0, file_ = 0;
    int side_ = 0, listScroll_ = 0, listContent_ = 0;
    size_t hot_ = 0;
    POINT mouse_{-1, -1};
    std::string id_;
    std::wstring message_;
    std::vector<Hit> hits_;
    std::map<std::tuple<int, int, std::wstring>, std::unique_ptr<Font>> fonts_;
    fp::Manager mgr_;
    fp::Themes themes_;
    fp::fs::path data_;
    fp::OnlineIndex online_;
    enum { kNever, kLoading, kLoaded, kFailed } onlineState_ = kNever;
    std::string onlineError_, waiting_;  // waiting_: the plugin that is being downloaded
    std::set<std::string> ready_;        // downloaded and checked
    ULONGLONG onlineTime_ = 0;
    struct Later {  // work for the thread of this window
        std::mutex mutex;
        std::vector<std::function<void()>> jobs;
    };
    std::shared_ptr<Later> later_ = std::make_shared<Later>();
    std::unique_ptr<fp::Discord> discord_;  // only when the user turned it on
    Wallpaper wallpaper_;
    bool match_ = false;  // colors from the wallpaper
    const long long started_ = time(nullptr);
    std::map<std::string, std::unique_ptr<Widget>> widgets_;  // after mgr_: widgets refer to its states
    UINT taskbarCreated_ = 0;
};

const Font* Store::font(int px, int weight, const wchar_t* face) {
    const auto family = face ? std::wstring(face) : fp::wide(fp::currentTheme().font);
    auto& f = fonts_[{s(px), weight, family}];
    if (!f) f = makeFont(family, (float)s(px), weight);
    return f.get();
}
const Font* Store::mono(int px) { return font(px, 400, fp::wide(fp::currentTheme().mono).c_str()); }
int Store::width(const std::wstring& t, const Font* f) {
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags() | Gdiplus::StringFormatFlagsMeasureTrailingSpaces |
                          Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::RectF r;
    g_->MeasureString(t.c_str(), (int)t.size(), f, Gdiplus::PointF(0, 0), &format, &r);
    return (int)std::ceil(r.Width);
}
/// Draws text with DrawText-like flags and returns its height.
int Store::text(const std::wstring& t, RECT r, const Font* f, ARGB c, UINT flags) {
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    int ff = format.GetFormatFlags() & ~Gdiplus::StringFormatFlagsLineLimit;
    if (flags & DT_SINGLELINE) ff |= Gdiplus::StringFormatFlagsNoWrap;
    if (!(flags & DT_END_ELLIPSIS)) ff |= Gdiplus::StringFormatFlagsNoClip;
    format.SetFormatFlags(ff);
    format.SetTrimming(flags & DT_END_ELLIPSIS ? Gdiplus::StringTrimmingEllipsisCharacter
                                               : Gdiplus::StringTrimmingNone);
    format.SetAlignment(flags & DT_CENTER  ? Gdiplus::StringAlignmentCenter
                        : flags & DT_RIGHT ? Gdiplus::StringAlignmentFar
                                           : Gdiplus::StringAlignmentNear);
    if (flags & DT_VCENTER) format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::RectF area((float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top)), used;
    Gdiplus::SolidBrush b{Color(c)};
    g_->DrawString(t.c_str(), (int)t.size(), f, area, &format, &b);
    if (flags & DT_SINGLELINE) return r.bottom - r.top;
    g_->MeasureString(t.c_str(), (int)t.size(), f, area, &format, &used);
    return (int)std::ceil(used.Height);
}
/// `radius` is for the usual roundness 12; the theme makes it bigger or smaller.
void Store::box(RECT r, ARGB fill, float radius) {
    radius *= fp::currentTheme().radius / 12.f;
    Gdiplus::GraphicsPath p;
    roundPath(p, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), radius * dpi_ / 96);
    Gdiplus::SolidBrush b{Color(fill)};
    g_->FillPath(&b, &p);
}
/// Right-aligned; returns its left edge.
int Store::button(int right, int y, const std::wstring& t, bool primary, std::function<void()> f) {
    const Font* fnt = font(14, 600);
    RECT r{right - width(t, fnt) - s(32), y, right, y + s(32)};
    box(r, primary ? col("accent") : col("control"), 16);
    if (hover(r)) box(r, primary ? 0x30FFFFFF : col("hover"), 16);
    text(t, r, fnt, primary ? (bright(col("accent")) ? 0xFF101014 : 0xFFFFFFFF) : col("text"),
         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    hit(r, std::move(f));
    return r.left;
}
void Store::toggle(int right, int y, bool on, std::function<void()> f) {
    RECT r{right - s(42), y, right, y + s(24)};
    box(r, on ? col("accent") : col("text/22"), 12);
    int d = s(20), x = on ? r.right - d - s(2) : r.left + s(2);
    box({x, y + s(2), x + d, y + s(2) + d}, 0xFFFFFFFF, 10);
    hit(r, std::move(f));
}
void Store::icon(const fp::Manifest& m, int x, int y, int size) {
    RECT r{x, y, x + size, y + size};
    box(r, parseColor(m.color, 0xFF6B7A8F).GetValue(), size * 96.f / dpi_ * .24f);
    text(std::wstring(1, (wchar_t)std::stoul(m.icon, nullptr, 16)), r,
         font(int(size * 96 / dpi_ * .56), 400, L"Segoe Fluent Icons"), 0xFFFFFFFF,
         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

std::vector<std::string> Store::order() const {
    std::vector<std::string> out;
    for (bool installed : {true, false})
        for (auto& [id, m] : mgr_.plugins)
            if (mgr_.installed(id) == installed) out.push_back(id);
    for (auto& [id, p] : online_.plugins)
        if (!mgr_.plugins.count(id)) out.push_back(id);
    return out;
}

/// Runs `work` on another thread and then `done(result, error)` here.
template <class Work, class Done>
void Store::aside(Work work, Done done) {
    std::thread([=, later = later_, h = hwnd_] {
        decltype(work()) result{};
        std::string error;
        try {
            result = work();
        } catch (const std::exception& e) {
            error = e.what();
        }
        const std::lock_guard lock(later->mutex);
        later->jobs.push_back([=] { done(result, error); });
        PostMessageW(h, WM_STORE_READY, 0, 0);
    }).detach();
}
/// Only when the user looks at this window; the plugins themselves run without the internet.
void Store::lookOnline(bool now) {
    if (onlineState_ == kLoading || (!now && onlineTime_ && GetTickCount64() - onlineTime_ < 600000)) return;
    onlineState_ = kLoading;
    onlineTime_ = GetTickCount64();
    aside([] { return fp::parseIndex(readFromStore("index.json", 1 << 20)); },
          [this](const fp::OnlineIndex& index, const std::string& error) {
              onlineState_ = error.empty() ? kLoaded : kFailed;
              onlineError_ = error;
              if (!error.empty()) return;
              online_ = index;
              ready_.clear();
              if (!manifest(id_)) id_.clear();
              prepare(id_);
          });
}
/// Downloads a plugin of somebody else, so that its description and code can be read before installing.
void Store::prepare(const std::string& id) {
    const auto it = online_.plugins.find(id);
    if (it == online_.plugins.end() || !fromOthers(id) || ready_.count(id) || !waiting_.empty()) return;
    if (mgr_.installed(id) && !newer(id)) return;
    waiting_ = id;
    aside(
        [p = it->second, folder = data_ / "online"] {
            fp::downloadPlugin(
                p, [](const std::string& path, size_t limit) { return readFromStore(path, limit); }, folder);
            return true;
        },
        [this, id](bool, const std::string& error) {
            waiting_.clear();
            if (error.empty())
                ready_.insert(id);
            else if (id == id_)
                message_ = fp::wide(fp::tr("It did not work") + ": " + fp::tr(error));
            if (id_ != id) prepare(id_);  // the user has clicked something else in the meantime
        });
}
void Store::takeTheme(const std::string& id) {
    aside(
        [t = online_.themes.at(id)] {
            return fp::downloadTheme(t,
                                     [](const std::string& path, size_t limit) { return readFromStore(path, limit); });
        },
        [this, id](const std::string& json, const std::string& error) {
            act([&] {
                if (!error.empty()) throw std::runtime_error(fp::tr(error));
                const auto file = themes_.folder() / fp::wide(id + ".json");
                if (!fp::fs::exists(file)) {
                    fp::fs::create_directories(file.parent_path());
                    std::ofstream(file, std::ios::binary) << json;
                }
                themes_.scan();
                themes_.choose(id);
                applyTheme();
            });
        });
}
const fp::Manifest* Store::newer(const std::string& id) const {
    if (!mgr_.installed(id) || !mgr_.plugins.count(id)) return nullptr;
    const fp::Manifest* m = nullptr;
    if (auto it = mgr_.catalog.find(id); it != mgr_.catalog.end())
        m = &it->second;
    else if (auto o = online_.plugins.find(id); o != online_.plugins.end())
        m = &o->second.manifest;
    return m && fp::newerVersion(mgr_.plugins.at(id).version, m->version) ? m : nullptr;
}

void Store::list() {
    const int foot = height_ - s(56);  // the item below the list stays in place
    g_->SetClip(Gdiplus::Rect(0, 0, side_, foot));
    int y = s(6) - listScroll_, last = -1;
    const auto heading = [&](int group) {
        if (last == group) return;
        if (last >= 0) y += s(14);
        text(fp::trw(group == 0   ? "Installed"
                     : group == 1 ? "Available"
                                  : "From other people"),
             {s(20), y, side_, y + s(24)}, font(12, 600), col("muted"), DT_SINGLELINE | DT_VCENTER);
        y += s(28);
        last = group;
    };
    for (auto& id : order()) {
        const bool installed = mgr_.installed(id);
        heading(installed ? 0 : fromOthers(id) ? 2 : 1);
        RECT r{s(10), y, side_ - s(10), y + s(42)};
        const bool picked = id == id_ && !look_;
        if (picked || hover(r)) box(r, picked ? col("selected") : col("hover"), 9);
        auto w = widgets_.find(id);
        bool broken = w != widgets_.end() && !w->second->error().empty();
        const std::wstring state = !installed                ? (id == waiting_ ? L"..." : L"")
                                   : broken                  ? fp::trw("error")
                                   : newer(id)               ? fp::trw("update")
                                   : mgr_.states[id].enabled ? L""
                                                             : fp::trw("off");
        const auto& m = *manifest(id);
        icon(m, r.left + s(8), y + s(8), s(26));
        int sw = width(state, font(12));
        text(state, {r.right - s(10) - sw, y, r.right - s(10), r.bottom}, font(12),
             broken      ? col("error")
             : newer(id) ? col("accent")
                         : col("muted"),
             DT_SINGLELINE | DT_VCENTER);
        text(fp::wide(m.name), {r.left + s(44), y, r.right - s(16) - sw, r.bottom}, font(14), col("text"),
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (r.top < foot) hit({r.left, r.top, r.right, std::min<LONG>(r.bottom, foot)}, [this, id] { select(id); });
        y = r.bottom + s(2);
    }
    heading(2);
    const auto line = [&](const std::wstring& t, ARGB color, std::function<void()> run) {
        const RECT r{s(10), y, side_ - s(10), y + s(32)};
        if (run && hover(r)) box(r, col("hover"), 9);
        text(t, {r.left + s(10), y, r.right - s(8), r.bottom}, font(13), color,
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (run && r.bottom < foot) hit(r, std::move(run));
        y = r.bottom + s(2);
    };
    if (onlineState_ == kLoading) line(fp::trw("Loading..."), col("muted"), nullptr);
    if (onlineState_ == kFailed) {
        line(fp::trw(onlineError_), col("muted"), nullptr);
        line(fp::trw("Try again"), col("accent"), [this] { lookOnline(true); });
    }
    line(fp::trw("Add your own plugin"), col("accent"),
         [this] { ShellExecuteA(hwnd_, "open", kStorePage, nullptr, nullptr, SW_SHOWNORMAL); });
    listContent_ = y + listScroll_ + s(66);
    g_->ResetClip();
    box({s(18), foot, side_ - s(18), foot + 1}, col("line"), 0);
    RECT r{s(10), foot + s(7), side_ - s(10), foot + s(49)};
    if (look_ || hover(r)) box(r, look_ ? col("selected") : col("hover"), 9);
    text(L"\uE713", {r.left + s(8), r.top, r.left + s(34), r.bottom}, font(17, 400, L"Segoe Fluent Icons"), col("text"),
         DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    text(fp::trw("Settings"), {r.left + s(44), r.top, r.right, r.bottom}, font(14), col("text"),
         DT_SINGLELINE | DT_VCENTER);
    hit(r, [this] {
        look_ = true;
        scroll_ = 0;
        message_.clear();
    });
}

/// The page with themes: the list, the buttons and the colours a plugin can use.
constexpr const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
std::wstring runLine() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return L"\"" + std::wstring(exe) + L"\" --tray";
}
bool startsWithWindows() {
    wchar_t line[1024];
    DWORD size = sizeof line;
    return RegGetValueW(HKEY_CURRENT_USER, kRun, L"Frostpane", RRF_RT_REG_SZ, nullptr, line, &size) == ERROR_SUCCESS &&
           _wcsicmp(line, runLine().c_str()) == 0;  // not another copy of the program
}
void startWithWindows(bool on) {
    const std::wstring line = runLine();
    const LSTATUS r = on ? RegSetKeyValueW(HKEY_CURRENT_USER, kRun, L"Frostpane", REG_SZ, line.c_str(),
                                           DWORD((line.size() + 1) * sizeof(wchar_t)))
                         : RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, L"Frostpane");
    if (r != ERROR_SUCCESS) throw std::runtime_error("Windows did not allow the change");
}
int Store::look(int x, int y, int w) {
    const int right = x + w;
    text(fp::trw("Settings"), {x, y, right, y + s(32)}, font(23, 600), col("text"), DT_SINGLELINE | DT_VCENTER);
    y += s(46);
    const auto setting = [&](const std::wstring& name, const std::wstring& note, bool on,
                             std::function<void()> change) {
        text(name, {x + s(14), y + s(10), right - s(70), y + s(30)}, font(14, 600), col("text"),
             DT_SINGLELINE | DT_VCENTER);
        text(note, {x + s(14), y + s(30), right - s(70), y + s(48)}, font(12), col("muted"),
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (change) toggle(right - s(14), y + s(17), on, std::move(change));
        y += s(58);
    };
    box({x, y, right, y + s(116)}, col("group"), 10);
    box({x + s(14), y + s(58), right - s(14), y + s(58) + 1}, col("line"), 0);
    const bool starts = startsWithWindows();
    setting(fp::trw("Start with Windows"), fp::trw("The plugins start by themselves after you sign in."), starts,
            [this, starts] { act([&] { startWithWindows(!starts); }); });
    const bool refused = discord_ && discord_->state() == fp::Discord::Refused;
    setting(fp::trw("Show on Discord"),
            !*kDiscordId ? fp::trw("The Application ID is missing, see discord/README.md.")
            : refused    ? fp::trw("Discord refused this Application ID.")
                         : fp::trw("Your profile shows the theme and the running plugins."),
            discord_ != nullptr, *kDiscordId ? std::function<void()>([this] { showOnDiscord(!discord_); }) : nullptr);
    y += s(26);
    text(fp::trw("Appearance"), {x, y, right, y + s(26)}, font(17, 600), col("text"), DT_SINGLELINE | DT_VCENTER);
    y += s(28);
    y += text(fp::trw("A theme changes this window and the plugins that use its colors."), {x, y, right, y + s(80)},
              font(14), col("muted")) +
         s(16);

    box({x, y, right, y + s(58)}, col("group"), 10);
    setting(fp::trw("Match the wallpaper"),
            match_ && !wallpaper_.color() ? fp::trw("There is no picture on the desktop, the theme keeps its colors.")
                                          : fp::trw("Every theme takes its colors from the picture on the desktop."),
            match_, [this] { act([&] { matchWallpaper(!match_); }); });
    y += s(12);

    const int rh = s(58);
    box({x, y, right, y + (int)themes_.all.size() * rh}, col("group"), 10);
    bool first = true;
    for (auto& [id, plain] : themes_.all) {
        const fp::Theme t = dressed(plain);
        const RECT r{x, y, right, y + rh};
        if (!first) box({x + s(14), y, right - s(14), y + 1}, col("line"), 0);
        first = false;
        if (hover(r)) box(r, col("hover"), 10);
        // a small window drawn with the colours of that theme
        const ARGB accent = t.color("accent"), back = t.color("background");
        const auto over = [](ARGB low, ARGB top) {
            return fp::mix(low, top | 0xFF000000, (top >> 24) / 255.) | 0xFF000000;
        };
        const ARGB side = over(back, t.color("sidebar")), sheet = over(side, t.color("panel"));
        const int px = x + s(14), py = y + s(11);
        box({px - 1, py - 1, px + s(56) + 1, py + s(36) + 1}, col("text/22"), 6);
        box({px, py, px + s(56), py + s(36)}, side, 6);
        box({px + s(18), py + s(4), px + s(52), py + s(32)}, sheet, 3);
        box({px + s(5), py + s(8), px + s(14), py + s(11)}, t.resolve("text/60", 0), 1);
        box({px + s(5), py + s(15), px + s(14), py + s(18)}, t.resolve("text/30", 0), 1);
        box({px + s(23), py + s(9), px + s(43), py + s(12)}, t.color("text"), 1);
        box({px + s(23), py + s(16), px + s(47), py + s(18)}, t.color("muted"), 1);
        box({px + s(23), py + s(22), px + s(35), py + s(28)}, accent, 3);
        const int tx = px + s(70);
        text(fp::trw(t.name), {tx, y + s(10), right - s(50), y + s(30)}, font(14, 600), col("text"),
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(!t.builtin         ? fp::trw("your own") + L", " + fp::wide(id) + L".json"
             : t.author.empty() ? fp::trw("part of the program")
                                : fp::wide(t.author),
             {tx, y + s(30), right - s(50), y + s(48)}, font(12), col("muted"),
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (id == fp::currentTheme().id)
            text(L"\uE73E", {right - s(44), y, right - s(14), r.bottom}, font(16, 400, L"Segoe Fluent Icons"),
                 col("accent"), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        hit(r, [this, id = id] {
            act([&] {
                themes_.choose(id);
                applyTheme();
            });
        });
        y = r.bottom;
    }
    y += s(16);
    const int left = button(right, y, fp::trw("Create your own"), true, [this] {
        act([&] {
            auto file = themes_.copy(fp::currentTheme());
            applyTheme();
            openPath(file);
        });
    });
    button(left - s(10), y, fp::trw("Open folder"), false, [this] { openPath(themes_.folder()); });
    y += s(56);

    std::vector<const fp::OnlineTheme*> offered;
    for (auto& [id, t] : online_.themes)
        if (!themes_.all.count(id)) offered.push_back(&t);
    if (!offered.empty()) {
        text(fp::trw("Themes from other people"), {x, y, right, y + s(26)}, font(17, 600), col("text"),
             DT_SINGLELINE | DT_VCENTER);
        y += s(36);
        const int line = s(44);
        box({x, y, right, y + (int)offered.size() * line}, col("group"), 10);
        for (auto* t : offered) {
            text(fp::wide(t->name), {x + s(14), y, x + w / 2, y + line}, font(14, 600), col("text"),
                 DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            const int left =
                button(right - s(8), y + s(6), fp::trw("Use"), false, [this, id = t->id] { takeTheme(id); });
            text(fp::wide(t->author), {x + w / 2, y, left - s(12), y + line}, font(13), col("muted"),
                 DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_END_ELLIPSIS);
            y += line;
        }
        y += s(26);
    }
    y += text(fp::trw("Colors for plugins"), {x, y, right, y + s(40)}, font(17, 600), col("text")) + s(4);
    y = rich(fp::tr("In Lua, write the name instead of the color, for example `color = \"accent\"`, or `\"accent/40\"` "
                    "for a more transparent one."),
             x, y, w, 14, 400, col("muted")) +
        s(12);
    const int across = std::max(1, w / s(150)), cw = w / across;
    int n = 0;
    for (auto& name : fp::themeColors()) {
        const int cx = x + n % across * cw, cy = y + n / across * s(34);
        box({cx, cy + s(3), cx + s(22), cy + s(25)}, col("text/32"), 6);
        box({cx + 1, cy + s(3) + 1, cx + s(22) - 1, cy + s(25) - 1}, col("background") | 0xFF000000, 6);
        box({cx + 1, cy + s(3) + 1, cx + s(22) - 1, cy + s(25) - 1}, col(name.c_str()), 6);
        text(fp::wide(name), {cx + s(32), cy, cx + cw, cy + s(28)}, mono(13), col("text"), DT_SINGLELINE | DT_VCENTER);
        n++;
    }
    return y + (n + across - 1) / across * s(34);
}

void Store::openPath(const fp::fs::path& p) {
    if ((INT_PTR)ShellExecuteW(hwnd_, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        ShellExecuteW(hwnd_, L"open", L"notepad.exe", (L"\"" + p.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

/// Uses the chosen theme. While its file is broken the last working look stays.
/// Menus are drawn by Windows and follow the system, not the app. These two functions have only numbers,
/// no names; without them the menus stay light.
void colorMenus(bool dark) {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    using SetMode = int(WINAPI*)(int);
    using Flush = void(WINAPI*)();
    auto set = reinterpret_cast<SetMode>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
    auto flush = reinterpret_cast<Flush>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(136))));
    if (set && flush) {
        set(dark ? 2 : 3);
        flush();
    }
    FreeLibrary(ux);  // it stays loaded, the program uses it anyway
}
fp::Theme Store::dressed(fp::Theme t) const {
    if (match_ && wallpaper_.color()) return fp::tinted(std::move(t), *wallpaper_.color());
    if (t.systemAccent) t.colors["accent"] = systemAccent(t.dark);
    return t;
}
void Store::matchWallpaper(bool on) {
    std::ofstream f(data_ / "wallpaper.txt");
    f << on;
    if (!f.flush()) throw std::runtime_error("the setting cannot be saved");
    match_ = on;
    applyTheme();
}
void Store::applyTheme() {
    if (match_) wallpaper_.refresh();
    const fp::Theme* chosen = themes_.chosen();
    fp::Theme t = chosen ? dressed(*chosen) : fp::currentTheme();
    fonts_.clear();
    const BOOL dark = t.dark;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    // The desktop behind the window, blurred by Windows. Older versions get a plain window.
    const int backdrop = t.backdrop == "none" ? 1 : t.backdrop == "mica" ? 2 : t.backdrop == "tabbed" ? 4 : 3;
    const int edge = backdrop == 1 ? 0 : -1;
    const MARGINS all{edge, edge, edge, edge};
    glass_ = SUCCEEDED(DwmSetWindowAttribute(hwnd_, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof backdrop)) &&
             SUCCEEDED(DwmExtendFrameIntoClientArea(hwnd_, &all)) && backdrop != 1;
    colorMenus(t.dark);
    fp::setCurrentTheme(std::move(t));
    for (auto& [id, w] : widgets_) w->refresh();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::wstring permissionText(const fp::Manifest& m) {
    std::wstring t;
    if (m.permissions.count("apps")) t = fp::trw("sees open windows, starts programs");
    if (m.permissions.count("files"))
        t += (t.empty() ? L"" : L", ") + fp::trw("sees your files and works with them when you ask for it");
    if (m.permissions.count("status"))
        t += (t.empty() ? L"" : L", ") + fp::trw("reads your notifications, controls sound, music and wireless");
    if (m.permissions.count("settings"))
        t += (t.empty() ? L"" : L", ") + fp::trw("changes Windows settings and uninstalls programs");
    if (m.permissions.count("taskbar")) t += (t.empty() ? L"" : L", ") + (fp::trw("replaces the taskbar"));
    if (m.permissions.count("power")) t += (t.empty() ? L"" : L", ") + (fp::trw("turns off the computer"));
    if (m.permissions.count("system")) t += (t.empty() ? L"" : L", ") + (fp::trw("reads the computer load"));
    return t.empty() ? fp::trw("none") : t;
}
int Store::detail(int x, int y, int w) {
    const fp::Manifest* found = manifest(id_);
    if (!found) {
        text(fp::trw("The plugins folder is empty."), {x, y, x + w, y + s(24)}, font(14), col("muted"), DT_SINGLELINE);
        return y + s(30);
    }
    const auto& m = *found;
    const bool others = fromOthers(id_), known = mgr_.plugins.count(id_) != 0;
    const int right = x + w;
    bool installed = mgr_.installed(id_), on = installed && mgr_.states[id_].enabled;
    icon(m, x, y, s(60));
    int bx = right;
    if (!installed && others && !ready_.count(id_)) {
        if (waiting_ == id_)
            text(fp::trw("Loading..."), {right - s(120), y + s(14), right, y + s(46)}, font(14), col("muted"),
                 DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        else
            button(right, y + s(14), fp::trw("Try again"), false, [this] {
                message_.clear();
                prepare(id_);
            });
        bx -= s(130);
    } else if (!installed)
        bx = button(right, y + s(14), fp::trw("Install"), true, [this, others] {
            act([&] {
                if (others)
                    mgr_.install(id_, onlineDir(id_));
                else
                    mgr_.install(id_);
                start(id_);
            });
        });
    else {
        toggle(right, y + s(18), on, [this, on] { act([&] { enable(id_, !on); }); });
        bx = button(right - s(58), y + s(14), fp::trw("Remove"), false, [this] {
            act([&] {
                widgets_.erase(id_);
                mgr_.uninstall(id_);
            });
        });
    }
    text(fp::wide(m.name), {x + s(76), y + s(3), bx - s(12), y + s(35)}, font(23, 600), col("text"),
         DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    text(fp::wide(m.description), {x + s(76), y + s(35), bx - s(12), y + s(57)}, font(14), col("muted"),
         DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    y += s(78);
    if (auto e = widgets_.find(id_); e != widgets_.end() && !e->second->error().empty())
        y += text(fp::wide(fp::tr("The plugin has stopped") + ": " + e->second->error()), {x, y, right, y + s(200)},
                  font(14), col("error")) +
             s(12);
    if (const fp::Manifest* next = newer(id_); next && (!others || ready_.count(id_))) {
        std::set<std::string> extra;  // the user has not agreed to these yet
        std::set_difference(next->permissions.begin(), next->permissions.end(), m.permissions.begin(),
                            m.permissions.end(), std::inserter(extra, extra.begin()));
        fp::Manifest wants;
        wants.permissions = extra;
        const RECT r{x, y, right, y + s(56)};
        box(r, col("accent/20"), 10);
        const int left = button(right - s(12), y + s(12), fp::trw("Update"), true, [this, others] {
            act([&] {
                widgets_.erase(id_);
                mgr_.update(id_, others ? onlineDir(id_) : mgr_.catalogDir(id_));
                if (mgr_.states[id_].enabled) start(id_);
            });
        });
        text(fp::trw("New version") + L" " + fp::wide(next->version), {x + s(14), y + s(8), left, y + s(30)},
             font(14, 600), col("text"), DT_SINGLELINE | DT_VCENTER);
        text(extra.empty() ? fp::trw("The settings stay as they are.")
                           : fp::trw("New permissions") + L": " + permissionText(wants),
             {x + s(14), y + s(28), left - s(10), y + s(50)}, font(12), col("muted"),
             DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        y += s(70);
    }

    const std::pair<std::wstring, std::wstring> rows[] = {{fp::trw("Author"), fp::wide(m.author)},
                                                          {fp::trw("Version"), fp::wide(m.version)},
                                                          {fp::trw("Permissions"), permissionText(m)}};
    const int rh = s(38), room = right - s(14) - (x + s(140));
    // The permissions are always shown whole: they decide whether the user wants the plugin.
    const int lines = std::max(1, (int)std::ceil(width(rows[2].second, font(14)) * 1.15 / std::max(1, room)));
    const int last = lines == 1 ? rh : s(18) + lines * s(20);
    box({x, y, right, y + 2 * rh + last}, col("group"), 10);
    for (int i = 0; i < 3; i++) {
        const bool wrap = i == 2 && lines > 1;
        if (i) box({x + s(14), y, right - s(14), y + 1}, col("line"), 0);
        text(rows[i].first, {x + s(14), y, x + s(140), y + rh}, font(14), col("text"), DT_SINGLELINE | DT_VCENTER);
        text(rows[i].second, {x + s(140), wrap ? y + s(9) : y, right - s(14), y + (i == 2 ? last : rh)}, font(14),
             col("muted"), wrap ? DT_WORDBREAK | DT_RIGHT : DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_END_ELLIPSIS);
        y += i == 2 ? last : rh;
    }
    y += s(20);

    const std::wstring tabs[] = {fp::trw("About"), fp::trw("Source code"), fp::trw("License")};
    const int tw = std::min(s(128), (w - s(6)) / 3);
    box({x, y, x + 3 * tw + s(6), y + s(34)}, col("group"), 9);
    for (int i = 0; i < 3; i++) {
        RECT r{x + s(3) + i * tw, y + s(3), x + s(3) + (i + 1) * tw, y + s(31)};
        if (i == tab_ || hover(r)) box(r, i == tab_ ? col("selected") : col("hover"), 7);
        text(tabs[i], r, font(13, i == tab_ ? 600 : 400), i == tab_ ? col("text") : col("muted"),
             DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        hit(r, [this, i] { tab_ = i; });
    }
    y += s(52);
    if (!known && !ready_.count(id_)) return y;  // still downloading
    const auto dir = known ? mgr_.dirOf(id_) : onlineDir(id_);
    if (tab_ == 0) {
        auto readme = fp::readText(dir / "README.md");
        // The name is already above, maybe translated.
        const size_t line = readme.starts_with("# ") ? std::min(readme.find('\n'), readme.size()) : 0;
        return markdown(readme.substr(line), x, y, w);
    }
    if (tab_ == 2) return code(fp::readText(dir / "LICENSE"), false, x, y, w);
    const char* files[] = {"src/main.lua", "manifest.json"};
    int tx = x;
    for (int i = 0; i < 2; i++) {
        const Font* f = mono(13);
        auto name = fp::wide(files[i]);
        RECT r{tx, y, tx + width(name, f), y + s(22)};
        text(name, r, f,
             i == file_ ? col("accent")
             : hover(r) ? col("text")
                        : col("muted"),
             DT_SINGLELINE | DT_VCENTER);
        hit(r, [this, i] { file_ = i; });
        tx = r.right + s(22);
    }
    return code(fp::readText(dir / files[file_]), file_ == 0, x, y + s(30), w);
}

int Store::rich(const std::string& src, int x, int y, int w, int size, int weight, ARGB color) {
    bool bold = false, mono = false;
    int cx = x, line = s(size * 1.55);
    std::wstring t = fp::wide(src), word;
    auto put = [&](ARGB c) {
        if (word.empty()) return;
        const Font* f = mono ? this->mono(size - 1) : font(size, bold ? 600 : weight);
        int ww = width(word, f);
        if (cx > x && cx + ww > x + w) cx = x, y += line;
        if (mono) box({cx - s(3), y + s(1), cx + ww + s(3), y + line - s(1)}, col("control"), 4);
        text(word, {cx, y, cx + ww + s(4), y + line}, f, c, DT_SINGLELINE | DT_VCENTER);
        cx += ww;
        word.clear();
    };
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == L'`') {
            put(color);
            mono = !mono;
        } else if (!mono && t.compare(i, 2, L"**") == 0) {
            put(color);
            bold = !bold;
            i++;
        } else if (!mono && t[i] == L'[') {
            size_t e = t.find(L"](", i), z = e == t.npos ? e : t.find(L')', e);
            if (z == t.npos) {
                word += t[i];
                continue;
            }
            put(color);
            word = t.substr(i + 1, e - i - 1);
            put(col("accent"));
            i = z;
        } else if (!mono && t[i] == L' ') {
            put(color);
            cx += width(L" ", font(size, weight));
        } else
            word += t[i];
    }
    put(color);
    return y + line;
}
int Store::markdown(const std::string& src, int x, int y, int w) {
    for (auto& b : fp::parseMarkdown(src)) switch (b.kind) {
            case fp::Block::Heading:
                y = rich(b.text, x, y + s(8), w, b.level == 1 ? 22 : b.level == 2 ? 17 : 15, 600, col("text")) + s(4);
                break;
            case fp::Block::Paragraph:
                y = rich(b.text, x, y, w, 14, 400, col("text/88")) + s(10);
                break;
            case fp::Block::Item:
                box({x + s(6), y + s(9), x + s(11), y + s(14)}, col("accent"), 3);
                y = rich(b.text, x + s(22), y, w - s(22), 14, 400, col("text/88")) + s(4);
                break;
            case fp::Block::Code:
                y = code(b.text, false, x, y + s(4), w) + s(12);
                break;
            case fp::Block::Rule:
                box({x, y + s(8), x + w, y + s(9)}, col("line"), 0);
                y += s(20);
                break;
        }
    return y;
}
int Store::code(const std::string& src, bool lua, int x, int y, int w) {
    std::vector<std::wstring> lines;
    std::istringstream in(src);
    for (std::string l; std::getline(in, l);) {
        for (size_t p; (p = l.find('\t')) != l.npos;) l.replace(p, 1, "    ");
        lines.push_back(fp::wide(l));
    }
    const int lh = s(20), pad = s(12);
    const Font* f = mono(13);
    RECT r{x, y, x + w, y + (int)lines.size() * lh + 2 * pad};
    box(r, col("code"), 10);
    g_->SetClip(Gdiplus::Rect(r.left, r.top, w - s(6), r.bottom - r.top));
    for (size_t i = 0; i < lines.size(); i++) {
        int ly = y + pad + (int)i * lh, cx = x + s(50);
        if (ly + lh < 0 || ly > height_) continue;
        const UINT flags = DT_SINGLELINE | DT_VCENTER;
        text(std::to_wstring(i + 1), {x, ly, x + s(34), ly + lh}, f, col("text/38"), flags | DT_RIGHT);
        auto comment = lua ? lines[i].find(L"--") : std::wstring::npos;
        auto head = lines[i].substr(0, comment);
        text(head, {cx, ly, cx + 10000, ly + lh}, f, col("text/88"), flags);
        if (comment != std::wstring::npos) {
            cx += width(head, f);
            text(lines[i].substr(comment), {cx, ly, cx + 10000, ly + lh}, f, col("comment"), flags);
        }
    }
    g_->ResetClip();
    return r.bottom;
}

void Store::paint(HDC target) {
    RECT c;
    GetClientRect(hwnd_, &c);
    width_ = c.right;
    height_ = c.bottom;
    if (!width_ || !height_) return;
    side_ = s(256);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width_, -height_, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) {
        DeleteDC(dc);
        return;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    std::exception_ptr failed;
    {
        Gdiplus::Bitmap image(width_, height_, width_ * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Gdiplus::Graphics g(&image);
        g_ = &g;
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(glass_ ? 0 : col("background") | 0xFF000000));  // 0 lets the blurred desktop through
        box({0, 0, width_, height_}, col("sidebar"), 0);
        hits_.clear();
        // the right part is one rounded sheet lying on the glass
        box({side_, 0, width_ + s(20), height_ + s(20)}, col("panel"), 12);
        const int x = side_ + s(28), w = width_ - x - s(28);
        int y = s(26) - scroll_;
        try {
            g.SetClip(Gdiplus::Rect(side_, 0, width_ - side_, height_));
            if (!message_.empty()) y += text(message_, {x, y, x + w, y + s(200)}, font(14), col("error")) + s(10);
            const auto problems = [&](const std::vector<std::string>& list) {
                for (auto& p : list)
                    y += text(fp::wide(fp::tr("Cannot load") + " " + p), {x, y, x + w, y + s(200)}, font(13),
                              col("error")) +
                         s(4);
            };
            if (look_) {
                problems(themes_.problems);  // on top: the author of a theme is waiting for them
                y = look(x, y, w) + s(8);
            } else {
                y = detail(x, y, w) + s(8);
                problems(mgr_.problems);
            }
            content_ = y + scroll_ + s(18);
            g.ResetClip();
            list();
        } catch (...) {
            failed = std::current_exception();
        }
        if (content_ > height_) {
            int track = height_ - s(16), bar = std::max(s(30), track * height_ / content_);
            int by = s(8) + (track - bar) * scroll_ / std::max(1, content_ - height_);
            box({width_ - s(9), by, width_ - s(4), by + bar}, col("text/32"), 3);
        }
        g_ = nullptr;
    }
    if (!failed) BitBlt(target, 0, 0, width_, height_, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    if (failed) std::rethrow_exception(failed);
}

void Store::start(const std::string& id) {
    auto m = mgr_.plugins.find(id);
    if (m == mgr_.plugins.end() || widgets_.count(id)) return;
    widgets_[id] = std::make_unique<Widget>(hwnd_, mgr_.dirOf(id), m->second, mgr_.settingsOf(id), mgr_.states.at(id),
                                            (int)widgets_.size());
    mgr_.save();
}
void Store::enable(const std::string& id, bool on) {
    if (!mgr_.installed(id)) return;
    mgr_.states[id].enabled = on;
    if (on)
        start(id);
    else
        widgets_.erase(id);
    mgr_.save();
}
void Store::showOnDiscord(bool on) {
    discord_ = on ? std::make_unique<fp::Discord>(kDiscordId) : nullptr;
    std::ofstream(data_ / "discord.txt") << on;
    tellDiscord();
}
void Store::tellDiscord() {
    if (!discord_) return;
    std::string names;
    for (auto& [id, w] : widgets_)
        if (auto m = mgr_.plugins.find(id); m != mgr_.plugins.end())
            names += (names.empty() ? "" : ", ") + m->second.name;
    discord_->show({fp::tr("Theme") + " " + fp::tr(fp::currentTheme().name), names, started_});
}
void Store::act(const std::function<void()>& f) {
    message_.clear();
    try {
        f();
    } catch (const std::exception& e) {
        message_ = fp::wide(fp::tr("It did not work") + ": " + e.what());
    }
}
void Store::tray(bool add) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n;
    n.hWnd = hwnd_;
    n.uID = 1;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    wcscpy_s(n.szTip, L"Frostpane");
    Shell_NotifyIconW(add ? NIM_ADD : NIM_DELETE, &n);
}
bool Store::create(bool hidden) {
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
    c.lpszClassName = kClass;
    RegisterClassExW(&c);
    dpi_ = GetDpiForSystem();
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    hwnd_ = CreateWindowExW(0, kClass, L"Frostpane", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, s(920), s(660),
                            nullptr, nullptr, c.hInstance, this);
    if (!hwnd_) return false;
    if (std::ifstream f(data_ / "wallpaper.txt"); f.get() == '1') match_ = true;
    applyTheme();
    SetTimer(hwnd_, 1, 1000, nullptr);  // watches the user's themes while the window is open
    if (auto ids = order(); !ids.empty()) select(ids[0]);
    tray(true);
    for (auto& [id, st] : mgr_.states)
        if (st.enabled) act([&, id = id] { start(id); });
    if (std::ifstream f(data_ / "discord.txt"); *kDiscordId && f.get() == '1') showOnDiscord(true);
    if (!hidden) show();
    return true;
}

LRESULT Store::handle(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreated_ && msg) {
        tray(true);
        return 0;
    }
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            try {
                paint(dc);
            } catch (const std::exception& e) {  // a plugin's file disappeared
                id_.clear();
                message_ = fp::wide(e.what());
                PostMessageW(hwnd_, WM_WIDGET_ERROR, 0, 0);
            }
            EndPaint(hwnd_, &ps);
            int limit = std::max(0, content_ - height_);
            if (scroll_ > limit) {
                scroll_ = limit;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_TIMER:
            tellDiscord();                                     // it sends only changes
            if (match_ && wallpaper_.refresh()) applyTheme();  // a slideshow does not tell about the next picture
            if (IsWindowVisible(hwnd_) && themes_.changed()) {
                themes_.scan();
                applyTheme();
            }
            return 0;
        case WM_SIZE:
        case WM_WIDGET_ERROR:
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            auto* r = (RECT*)lp;
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_GETMINMAXINFO:
            ((MINMAXINFO*)lp)->ptMinTrackSize = {s(680), s(420)};
            return 0;
        case WM_MOUSEWHEEL: {
            bool left = mouse_.x >= 0 && mouse_.x < side_;
            int& pos = left ? listScroll_ : scroll_;
            pos = std::clamp(pos - GET_WHEEL_DELTA_WPARAM(wp) * s(60) / 120, 0,
                             std::max(0, (left ? listContent_ : content_) - height_));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            applyTheme();
            return 0;
        case WM_MOUSEMOVE: {
            mouse_ = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            size_t now = 0;
            for (size_t i = 0; i < hits_.size(); i++)
                if (hover(hits_[i].r)) now = i + 1;
            SetCursor(LoadCursorW(nullptr, (LPCWSTR)(now ? IDC_HAND : IDC_ARROW)));
            if (now != hot_) {
                hot_ = now;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            mouse_ = {-1, -1};
            hot_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) return TRUE;
            break;
        case WM_LBUTTONUP: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            for (size_t i = hits_.size(); i-- > 0;)
                if (PtInRect(&hits_[i].r, pt)) {  // the header is on top
                    auto run = hits_[i].run;
                    run();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_UP || wp == VK_DOWN) {
                auto ids = order();
                auto at = std::find(ids.begin(), ids.end(), id_) - ids.begin() + (wp == VK_DOWN ? 1 : -1);
                if (at >= 0 && at < (int)ids.size()) select(ids[at]);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_STORE_READY: {
            std::vector<std::function<void()>> jobs;
            {
                const std::lock_guard lock(later_->mutex);
                jobs.swap(later_->jobs);
            }
            for (auto& f : jobs) f();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_WIDGET_OFF: {
            std::unique_ptr<std::string> id((std::string*)lp);
            act([&] { enable(*id, false); });
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_WIDGET_RELOAD: {
            std::unique_ptr<std::string> id((std::string*)lp);
            if (widgets_.erase(*id)) act([&] { start(*id); });
            return 0;
        }
        case WM_OPEN_PLUGIN:
            for (auto& [id, w] : widgets_)
                if (w->opensAs((int)wp) && w->error().empty()) {
                    w->toggle(lp != 0);
                    return 1;
                }
            return 0;
        case WM_WIDGET_MOVED:
            mgr_.save();
            return 0;
        case WM_SHOW_STORE:
            show();
            return 0;
        case WM_QUIT_APP:
            DestroyWindow(hwnd_);
            return 0;
        case WM_TRAY:
            if (lp == WM_LBUTTONUP) show();
            if (lp == WM_RBUTTONUP) {
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, 1, fp::trw("Open Frostpane").c_str());
                const bool refused = discord_ && discord_->state() == fp::Discord::Refused;
                AppendMenuW(menu, (*kDiscordId ? 0u : MF_GRAYED) | (discord_ ? MF_CHECKED : 0u), 3,
                            fp::trw(!*kDiscordId ? "Show on Discord (ID missing)"
                                    : refused    ? "Show on Discord (ID refused)"
                                                 : "Show on Discord")
                                .c_str());
                AppendMenuW(menu, MF_STRING, 2, fp::trw("Quit").c_str());
                POINT p;
                GetCursorPos(&p);
                SetForegroundWindow(hwnd_);
                int c = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
                DestroyMenu(menu);
                if (c == 1) show();
                if (c == 3) showOnDiscord(!discord_);
                if (c == 2) DestroyWindow(hwnd_);
            }
            return 0;
        case WM_CLOSE:
            ShowWindow(hwnd_, SW_HIDE);
            return 0;  // widgets keep running
        case WM_DESTROY:
            tray(false);
            discord_.reset();
            widgets_.clear();
            fonts_.clear();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
LRESULT CALLBACK Store::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = (Store*)((CREATESTRUCTW*)lp)->lpCreateParams;
        self->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
    }
    auto* self = (Store*)GetWindowLongPtrW(h, GWLP_USERDATA);
    return self ? self->handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

fp::fs::path dataDir() {
    if (const wchar_t* p = _wgetenv(L"FROSTPANE_DATA"); p && *p) return p;
    PWSTR p = nullptr;
    SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p);
    fp::fs::path r = p ? p : L".";
    CoTaskMemFree(p);
    return r / "Frostpane";
}
}  // namespace

int FrostpaneRun(bool hidden) {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\FrostpaneRunning");
    // With its own data folder (tests, benchmark) it can run next to the user's copy.
    if (GetLastError() == ERROR_ALREADY_EXISTS && !_wgetenv(L"FROSTPANE_DATA")) {
        if (HWND h = FindWindowW(kClass, nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(h, WM_SHOW_STORE, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Gdiplus::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &in, nullptr);
    const HRESULT com = OleInitialize(nullptr);  // for the icons of programs and for dragging files
    restoreTaskbar();                            // left hidden if Frostpane and its guard were both killed
    int rc = 1;
    try {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const auto app = fp::fs::path(exe).parent_path();
        fp::useLanguage(app / "lang");
        Store store(app, dataDir());
        if (store.create(hidden)) {
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            rc = 0;
        }
    } catch (const std::exception& e) {
        MessageBoxW(nullptr, fp::wide(e.what()).c_str(), fp::trw("Frostpane did not start").c_str(), MB_ICONERROR);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    Gdiplus::GdiplusShutdown(token);
    CloseHandle(mutex);
    return rc;
}
