#include <App/fileops.hpp>
#include <App/widget.hpp>
#include <Core/apps.hpp>
#include <Core/settings.hpp>
#include <shellapi.h>
#include <windowsx.h>
#include <objbase.h>
#include <powrprof.h>
#include <thread>
#include <utility>
using namespace Gdiplus;

namespace {
constexpr int kAppMinWidth = 780, kAppMinHeight = 480;
enum Timer { kUpdate = 1, kAnimate, kWatch };

float scaleOf(const Matrix& m) {
    float e[6];
    m.GetElements(e);
    return e[0];
}
double radiusOf(const fp::Element& e) {
    const double r = e.str("radius") == "theme" ? fp::currentTheme().radius : e.num("radius", 0);
    // Rounder corners than Windows can cut out of the glass would show it behind them.
    const bool glass = e.str("glass") == "true" && fp::currentTheme().backdrop != "none";
    return glass ? std::min(r, 12.0) : r;
}
void drawPicture(Graphics& g, Bitmap& b, RectF to, float opacity, float radius) {
    ColorMatrix m = {{{1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, opacity, 0}, {0, 0, 0, 0, 1}}};
    ImageAttributes look;
    look.SetColorMatrix(&m);
    look.SetWrapMode(WrapModeTileFlipXY);  // no pale edges after scaling
    const float w = (float)b.GetWidth(), h = (float)b.GetHeight();
    if (radius > 0) {  // a brush has smooth round corners, a clip would not
        TextureBrush brush(&b, RectF(0, 0, w, h), &look);
        brush.TranslateTransform(to.X, to.Y);
        brush.ScaleTransform(to.Width / w, to.Height / h);
        GraphicsPath p;
        roundPath(p, to.X, to.Y, to.Width, to.Height, radius);
        g.FillPath(&brush, &p);
    } else
        g.DrawImage(&b, to, 0, 0, w, h, UnitPixel, &look);
}
void drawElement(Graphics& g, const fp::Element& e, Images& images) {
    if (e.str("visible") == "false") return;
    auto n = [&](const char* k, double d) { return (float)e.num(k, d); };
    auto radius = [&] { return (float)radiusOf(e); };
    float x = n("x", 0), y = n("y", 0), w = n("width", 100), h = n("height", 20);
    const float opacity = std::clamp(n("opacity", 1), 0.f, 1.f);
    auto paint = [&](const char* key, ARGB fallback) {
        Color c = themeColor(e.str(key), fallback);
        return Color((BYTE)((float)c.GetA() * opacity + .5f), c.GetR(), c.GetG(), c.GetB());
    };
    const Color color = paint("color", 0xFFFFFFFF), track = paint("track", 0x22FFFFFF);
    if (w <= 0 || h <= 0 || opacity <= 0) return;
    if (e.type == "panel") {
        GraphicsPath p;
        roundPath(p, x, y, w, h, radius());
        const Color end = e.str("color2").empty() ? color : paint("color2", 0);
        if (end.GetValue() == color.GetValue()) {
            SolidBrush b(color);
            g.FillPath(&b, &p);
        } else {
            LinearGradientBrush b(PointF(x, y), PointF(x + w, y + h), color, end);
            g.FillPath(&b, &p);
        }
        if (const Color border = paint("border", 0); border.GetA()) {
            GraphicsPath line;  // inside the panel
            roundPath(line, x + .5f, y + .5f, w - 1, h - 1, radius());
            Pen pen(border);
            g.DrawPath(&pen, &line);
        }
    } else if (e.type == "bar") {
        float v = std::clamp(n("value", 0), 0.f, 100.f), r = radius();
        GraphicsPath a, b;
        roundPath(a, x, y, w, h, r);
        SolidBrush ta(track), tb(color);
        g.FillPath(&ta, &a);
        if (v > 0) {
            roundPath(b, x, y, std::max(w * v / 100, std::min(h, w)), h, r);
            g.FillPath(&tb, &b);
        }
    } else if (e.type == "ring") {
        float v = std::clamp(n("value", 0), 0.f, 100.f), t = std::max(1.f, n("thickness", 8)), d = n("size", 60) - t;
        if (d <= 0) return;
        Pen a(track, t), b(color, t);
        b.SetStartCap(LineCapRound);
        b.SetEndCap(LineCapRound);
        g.DrawEllipse(&a, x + t / 2, y + t / 2, d, d);
        if (v > 0) g.DrawArc(&b, x + t / 2, y + t / 2, d, d, -90, 3.6f * v);
    } else if (e.type == "image") {
        if (auto* b = images.file(e.str("src"))) drawPicture(g, *b, {x, y, w, h}, opacity, radius());
    } else if (e.type == "icon") {
        const float d = n("size", 48);
        if (d <= 0) return;
        Matrix m;
        g.GetTransform(&m);
        PointF at(x, y);
        m.TransformPoints(&at);
        const float k = std::max(.01f, scaleOf(m));
        const int size = std::max(1, (int)std::lround(d * k));
        bool missing = false;
        const std::string file = e.str("file");
        if (auto* b = file.empty() ? images.app(e.str("app"), size, missing)
                                   : images.preview(file, size)) {  // pixel for pixel
            const auto state = g.Save();
            g.ResetTransform();
            g.SetInterpolationMode(InterpolationModeNearestNeighbor);
            const Rect to((int)std::lround(at.X), (int)std::lround(at.Y), size, size);
            if (opacity >= 1)
                g.DrawImage(b, to, 0, 0, size, size, UnitPixel);  // ten times faster than with attributes
            else
                drawPicture(g, *b, {(float)to.X, (float)to.Y, (float)size, (float)size}, opacity, 0);
            g.Restore(state);
        } else if (missing) {  // the program is gone
            GraphicsPath p;
            roundPath(p, x, y, d, d, d / 4);
            SolidBrush brush(track);
            g.FillPath(&brush, &p);
        }
    } else if (e.type == "text") {
        int weight = (int)n("weight", 400);
        const auto family = fp::wide(e.str("font", fp::currentTheme().font.c_str()));
        const auto font = makeFont(family, std::clamp(n("size", 16), 1.f, 500.f), weight);
        StringFormat f(StringFormat::GenericTypographic());
        f.SetFormatFlags(f.GetFormatFlags() | StringFormatFlagsNoWrap);
        f.SetTrimming(StringTrimmingEllipsisCharacter);
        auto align = e.str("align");
        f.SetAlignment(align == "center"  ? StringAlignmentCenter
                       : align == "right" ? StringAlignmentFar
                                          : StringAlignmentNear);
        SolidBrush b(color);
        g.DrawString(fp::wide(e.str("text")).c_str(), -1, font.get(), RectF(x, y, w, font->GetHeight(&g) + 2), &f, &b);
    }
}

double measureText(const std::string& text, const std::string& family, double size, int weight) {
    Bitmap b(1, 1, PixelFormat32bppPARGB);
    Graphics g(&b);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    const auto font = makeFont(fp::wide(family), std::clamp((float)size, 1.f, 500.f), weight);
    StringFormat f(StringFormat::GenericTypographic());
    f.SetFormatFlags(f.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    RectF r;
    g.MeasureString(fp::wide(text).c_str(), -1, font.get(), PointF(0, 0), &f, &r);
    return std::ceil(r.Width) + 1;
}
const bool kMeasure = (fp::setMeasureText(measureText), true);  // before the first script runs

/// A game or a film over the whole screen. Bars and docks must not cover it.
bool fullscreenOn(HMONITOR monitor) {
    HWND h = GetForegroundWindow();
    if (!h || MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != monitor) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    wchar_t name[64] = L"";
    GetClassNameW(h, name, 64);
    for (auto shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"XamlExplorerHostIslandWindow"})
        if (!wcscmp(name, shell)) return false;
    // A maximized window can be as large as the screen too, but it still has its title bar.
    if (pid == GetCurrentProcessId() || (IsZoomed(h) && (GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION))
        return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    RECT r;
    return GetMonitorInfoW(monitor, &mi) && GetWindowRect(h, &r) && r.left <= mi.rcMonitor.left &&
           r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}
}  // namespace

void drawUi(Graphics& g, const fp::Script& script, Images& images) {
    const auto& ui = script.ui;
    if (script.error.empty()) {
        for (auto& e : ui.elements) drawElement(g, e, images);
        return;
    }
    const float w = (float)(ui.width ? ui.width : kErrorWidth), h = (float)(ui.height ? ui.height : kErrorHeight);
    GraphicsPath p;
    roundPath(p, 0, 0, w, h, 16);
    SolidBrush back(Color(232, 90, 30, 40)), ink(Color(255, 255, 220, 220));
    g.FillPath(&back, &p);
    Font font(L"Segoe UI", 13, FontStyleRegular, UnitPixel);
    g.DrawString((fp::trw("The plugin has stopped") + L"\n" + fp::wide(script.error)).c_str(), -1, &font,
                 RectF(14, 12, w - 28, h - 24), nullptr, &ink);
}

Widget::Widget(HWND owner, const fp::fs::path& dir, const fp::Manifest& m, fp::fs::path settings, fp::State& state,
               int index)
    : owner_(owner), images_(dir), id_(m.id), script_(dir, m, std::move(settings)), state_(state) {
    if (!script_.ui.width) script_.ui.width = kErrorWidth, script_.ui.height = kErrorHeight;  // room for the error text
    static const ATOM cls = [] {
        (void)kMeasure;
        WNDCLASSW c{};
        c.style = CS_DBLCLKS;
        c.lpfnWndProc = proc;
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
        c.lpszClassName = L"FrostpaneWidget";
        return RegisterClassW(&c);
    }();
    const double k = GetDpiForSystem() / 96.0;
    const int w = int(script_.ui.width * k), h = int(script_.ui.height * k);
    POINT middle{state_.x + w / 2, state_.y + h / 2};
    if (script_.ui.anchor.empty() && (!state_.placed || !MonitorFromPoint(middle, MONITOR_DEFAULTTONULL))) {
        RECT area;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        state_.x = app() ? (area.left + area.right - w) / 2 : area.right - w - int(32 * k);
        state_.y =
            app() ? std::max(area.top, (area.top + area.bottom - h) / 2) : area.top + int((32 + index * 170) * k);
        state_.placed = true;
    }
    hwnd_ = CreateWindowExW(WS_EX_LAYERED | (app() ? WS_EX_APPWINDOW : WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE),
                            MAKEINTATOM(cls), fp::wide(m.name).c_str(),
                            app() ? WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU : WS_POPUP,
                            state_.x, state_.y, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) throw std::runtime_error("the widget window cannot be created");
    images_.notify(hwnd_, WM_WIDGET_ICON);
    images_.files = m.permissions.count("files") || m.permissions.count("settings");
    if (m.permissions.count("apps") || m.permissions.count("files")) DragAcceptFiles(hwnd_, TRUE);
    if (app()) {
        const bool files = script_.ui.app == "files";
        SetPropW(hwnd_, files ? L"FrostpaneFiles" : L"FrostpaneSettings", (HANDLE)1);  // see openWindows()
        SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        wchar_t program[MAX_PATH];
        GetWindowsDirectoryW(program, MAX_PATH);
        wcscat_s(program, files ? L"\\explorer.exe" : L"\\ImmersiveControlPanel\\SystemSettings.exe");
        HICON large = nullptr, small = nullptr;
        ExtractIconExW(program, 0, &large, &small, 1);
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, (LPARAM)large);
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, (LPARAM)small);
    }
    after(true);
    if (!app())
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (popup() ? 0u : SWP_SHOWWINDOW));
    placeGlass();
    SetTimer(hwnd_, kUpdate, m.interval, nullptr);
    SetTimer(hwnd_, kWatch, 1000, nullptr);
}
Widget::~Widget() {
    if (cancel_) *cancel_ = true;
    if (!hwnd_) return;
    if (app()) {
        if (IsWindowVisible(hwnd_)) script_.call("close");
        for (WPARAM size : {ICON_BIG, ICON_SMALL}) DestroyIcon((HICON)SendMessageW(hwnd_, WM_SETICON, size, 0));
        RemovePropW(hwnd_, L"FrostpaneFiles");
        RemovePropW(hwnd_, L"FrostpaneSettings");
    }
    if (bar_) {
        APPBARDATA d{};
        d.cbSize = sizeof d;
        d.hWnd = hwnd_;
        SHAppBarMessage(ABM_REMOVE, &d);
    }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
}

void Widget::refresh() {
    script_.update();  // it may read the colours itself
    after(true);
}
bool Widget::send(const char* function, std::vector<fp::Arg> args, bool user) {
    const bool ok = script_.call(function, std::move(args), user);
    after();
    return ok;
}
void Widget::after(bool redraw) {
    auto& ui = script_.ui;
    if (!script_.error.empty() && !failed_) {
        failed_ = redraw = true;
        KillTimer(hwnd_, kUpdate);
        ui.tweens.clear();
        PostMessageW(owner_, WM_WIDGET_ERROR, 0, 0);
    }
    if (!ui.tweens.empty() && !animating_) {
        animating_ = true;
        SetTimer(hwnd_, kAnimate, USER_TIMER_MINIMUM, nullptr);
    }
    if (redraw || ui.dirty) {
        if (ui.moved || ui.width != placed_.cx || ui.height != placed_.cy) place();
        draw();
        placeGlass();
    }
    ui.dirty = false;
    if (ui.caption != caption_) {
        caption_ = ui.caption;
        SetWindowTextW(hwnd_, fp::wide(caption_).c_str());
    }
    if (script_.request) list();
    auto actions = std::move(script_.actions);
    script_.actions.clear();
    for (auto& a : actions) act(a);
}
void Widget::list() {
    if (cancel_) *cancel_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    std::thread([request = std::move(script_.request), cancel = cancel_, inbox = inbox_, h = hwnd_] {
        auto listing = std::make_shared<const fp::Listing>(fp::listFiles(*request, *cancel));
        const std::lock_guard lock(inbox->mutex);
        if (*cancel) return;
        inbox->listing = std::move(listing);
        PostMessageW(h, WM_WIDGET_LISTED, 0, 0);
    }).detach();
    script_.request.reset();
}
void Widget::toggle(bool fromTop) {
    if (app()) {
        const bool opening = !IsWindowVisible(hwnd_);
        if (opening) script_.call("open");
        after(opening);
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd_);
        placeGlass();
        return;
    }
    if (IsWindowVisible(hwnd_)) return close();
    script_.call("open", {fromTop ? "top" : "bottom"});
    place();
    after(true);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    placeGlass();
}
void Widget::close() {
    if ((!popup() && !app()) || !IsWindowVisible(hwnd_)) return;
    ShowWindow(hwnd_, SW_HIDE);
    placeGlass();
    hover_.clear();
    pressed_.clear();
    send("close", {});
}
std::string modifiers() {
    std::string s;
    for (auto [vk, name] : {std::pair{VK_CONTROL, "ctrl"}, {VK_MENU, "alt"}, {VK_SHIFT, "shift"}})
        if (GetKeyState(vk) < 0) s += (s.empty() ? "" : "+") + std::string(name);
    return s;
}
void Widget::key(WPARAM code) {
    static constexpr std::pair<WPARAM, const char*> names[] = {
        {VK_UP, "up"},         {VK_DOWN, "down"},      {VK_LEFT, "left"},     {VK_RIGHT, "right"}, {VK_RETURN, "enter"},
        {VK_ESCAPE, "escape"}, {VK_BACK, "backspace"}, {VK_DELETE, "delete"}, {VK_TAB, "tab"},     {VK_HOME, "home"},
        {VK_END, "end"},       {VK_PRIOR, "pageup"},   {VK_NEXT, "pagedown"}};
    for (auto& [vk, name] : names)
        if (vk == code) {
            const std::string with = app() ? modifiers() : "";
            send("key", {with + (with.empty() ? "" : "+") + name}, true);
            return;
        }
    if (!app()) return;
    const std::string with = modifiers();  // ctrl+alt writes characters on some keyboards
    if (code >= VK_F1 && code <= VK_F12)
        send("key", {with + (with.empty() ? "f" : "+f") + std::to_string(code - VK_F1 + 1)}, true);
    else if (code >= 'A' && code <= 'Z' && (with == "ctrl" || with == "ctrl+shift"))
        send("key", {with + "+" + (char)(code - 'A' + 'a')}, true);
}
/// No force: programs with unsaved work can still stop it.
void power(const std::string& what) {
    if (what == "lock") {
        LockWorkStation();
        return;
    }
    std::thread([what] {
        if (what == "sleep") {
            SetSuspendState(FALSE, FALSE, FALSE);
            return;
        }
        wchar_t dir[MAX_PATH];
        GetSystemDirectoryW(dir, MAX_PATH);
        const std::wstring exe = std::wstring(dir) + L"\\shutdown.exe";
        std::wstring line = L"\"" + exe + L"\" " +
                            (what == "signout"   ? L"/l"
                             : what == "restart" ? L"/r /t 0"
                                                 : L"/s /hybrid /t 0");
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir, &si,
                           &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }).detach();
}
void Widget::act(const fp::Action& a) {
    if (a.kind == fp::Action::Hide) return close();
    if (a.kind == fp::Action::Paste) {
        std::wstring text;
        if (!OpenClipboard(hwnd_)) return;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
            if (auto* t = (const wchar_t*)GlobalLock(h)) {
                text.assign(t, std::min(wcscspn(t, L"\r\n"), (size_t)1000));  // one line
                GlobalUnlock(h);
            }
        CloseClipboard();
        if (!text.empty()) send("input", {fp::utf8(text)});
        return;
    }
    if (a.kind == fp::Action::Files) return runFileAction(hwnd_, WM_WIDGET_CHANGED, a);
    if (a.kind == fp::Action::Shrink || a.kind == fp::Action::Grow) {
        if (app())
            ShowWindow(hwnd_, a.kind == fp::Action::Shrink ? SW_MINIMIZE : IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
        return;
    }
    if (a.kind == fp::Action::Power) return power(a.target);
    if (a.kind == fp::Action::Keys) {
        // A plugin's own Start menu comes first; from inside it, this is the one of Windows.
        if (!a.window && script_.ui.popup.empty() && SendMessageW(owner_, WM_OPEN_PLUGIN, 0, 0)) return;
        if ((a.window == 'A' || a.window == 'N') && !popup() &&
            SendMessageW(owner_, WM_OPEN_PLUGIN, 2, script_.ui.anchor.starts_with("top")))
            return;
        INPUT in[4]{};
        const WORD keys[] = {VK_LWIN, (WORD)a.window, (WORD)a.window, VK_LWIN};
        for (int i = 0; i < 4; i++) {
            in[i].type = INPUT_KEYBOARD;
            in[i].ki.wVk = keys[i];
            in[i].ki.dwFlags = i > 1 ? KEYEVENTF_KEYUP : 0;
        }
        if (a.window)
            SendInput(4, in, sizeof(INPUT));
        else {  // the Windows key alone
            in[1] = in[3];
            SendInput(2, in, sizeof(INPUT));
        }
        return;
    }
    if (a.kind == fp::Action::Open) {
        // On its own thread: starting a program can take seconds.
        const bool files = a.target == "files";
        if (a.target == "frostpane") {
            PostMessageW(owner_, WM_SHOW_STORE, 0, 0);
            return;
        }
        if (files && script_.ui.app != "files" && SendMessageW(owner_, WM_OPEN_PLUGIN, 1, 0)) return;
        if (fp::isSettingsApp(a.target) && script_.ui.app != "settings" && SendMessageW(owner_, WM_OPEN_PLUGIN, 3, 0))
            return;
        std::thread([target = files ? L"explorer.exe" : fp::wide(a.target)] {
            const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (SUCCEEDED(hr)) CoUninitialize();
        }).detach();
        return;
    }
    HWND h = (HWND)(LONG_PTR)a.window;
    const auto windows = fp::openWindows();  // only what the script could have seen
    if (std::none_of(windows.begin(), windows.end(), [&](auto& w) { return w.id == a.window; })) return;
    if (a.kind == fp::Action::Minimize) ShowWindowAsync(h, SW_MINIMIZE);
    if (a.kind == fp::Action::Close) PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0);
    if (a.kind == fp::Action::Focus) {
        if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
        SetForegroundWindow(h);
    }
}

void Widget::place() {
    const auto& ui = script_.ui;
    const float k = scale();
    const int w = int((float)ui.width * k), h = int((float)ui.height * k), m = int((float)ui.margin * k);
    placed_ = {ui.width, ui.height};
    script_.ui.moved = false;
    if (ui.replaceTaskbar != (taskbar_ != nullptr))
        taskbar_ = ui.replaceTaskbar ? std::make_unique<HiddenTaskbar>() : nullptr;
    if (ui.anchor.empty()) {
        if (!app() || !IsZoomed(hwnd_))
            SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
        return;
    }
    const auto has = [&](const char* side) { return ui.anchor.find(side) != ui.anchor.npos; };
    RECT area;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    if (ui.reserve) {
        APPBARDATA d{};
        d.cbSize = sizeof d;
        d.hWnd = hwnd_;
        d.uCallbackMessage = WM_WIDGET_BAR;
        if (!bar_) bar_ = SHAppBarMessage(ABM_NEW, &d) != 0;
        const int size = int((float)ui.reserve * k);
        const RECT screen{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        d.uEdge = has("top") ? ABE_TOP : has("bottom") ? ABE_BOTTOM : has("left") ? ABE_LEFT : ABE_RIGHT;
        d.rc = screen;
        const auto cut = [&] {
            if (d.uEdge == ABE_TOP) d.rc.bottom = d.rc.top + size;
            if (d.uEdge == ABE_BOTTOM) d.rc.top = d.rc.bottom - size;
            if (d.uEdge == ABE_LEFT) d.rc.right = d.rc.left + size;
            if (d.uEdge == ABE_RIGHT) d.rc.left = d.rc.right - size;
        };
        cut();
        if (bar_) {
            SHAppBarMessage(ABM_QUERYPOS, &d);  // moves it away from the taskbar
            cut();
            // The hidden taskbar keeps its space, so the widget needs only the rest of its own.
            if (taskbar_) d.rc.top = std::min(d.rc.bottom, screen.bottom - size);
            SHAppBarMessage(ABM_SETPOS, &d);
            if (taskbar_) d.rc.bottom = screen.bottom;
            area = d.uEdge == ABE_TOP      ? RECT{d.rc.left, d.rc.top, d.rc.right, screen.bottom}
                   : d.uEdge == ABE_BOTTOM ? RECT{d.rc.left, screen.top, d.rc.right, d.rc.bottom}
                   : d.uEdge == ABE_LEFT   ? RECT{d.rc.left, d.rc.top, screen.right, d.rc.bottom}
                                           : RECT{screen.left, d.rc.top, d.rc.right, d.rc.bottom};
        }
    }
    const int x = has("left") ? area.left + m : has("right") ? area.right - w - m : (area.left + area.right - w) / 2;
    const int y = has("top") ? area.top + m : has("bottom") ? area.bottom - h - m : (area.top + area.bottom - h) / 2;
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOACTIVATE);
}
void Widget::placeGlass() {
    const auto& ui = script_.ui;
    const auto panel = std::find_if(ui.elements.begin(), ui.elements.end(), [](auto& e) {
        return e.type == "panel" && e.str("glass") == "true" && e.str("visible") != "false";
    });
    if (failed_ || panel == ui.elements.end() || fp::currentTheme().backdrop == "none" || !IsWindowVisible(hwnd_) ||
        IsIconic(hwnd_)) {
        glass_.hide();
        return;
    }
    const float k = scale();
    const auto b = fp::boundsOf(*panel);
    const double radius = std::min(radiusOf(*panel), std::min(b.width, b.height) / 2);
    RECT r;
    GetWindowRect(hwnd_, &r);
    // One pixel smaller, so that it does not look out from under the round corners.
    const auto from = [&](double v) { return (LONG)std::lround(v * k) + 1; };
    const auto to = [&](double v) { return (LONG)std::lround(v * k) - 1; };
    glass_.show(hwnd_, {r.left + from(b.x), r.top + from(b.y), r.left + to(b.x + b.width), r.top + to(b.y + b.height)},
                (int)radius);
}
void Widget::hideForFullscreen() {
    if (!script_.ui.top || !script_.ui.popup.empty()) return;
    const bool hide = fullscreenOn(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY));
    if (hide != !IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, hide ? SW_HIDE : SW_SHOWNOACTIVATE);
        placeGlass();
    }
}

POINT Widget::position() const {
    RECT r;
    GetWindowRect(hwnd_, &r);
    return {r.left, r.top};
}
void Widget::resized() {
    RECT r;
    GetClientRect(hwnd_, &r);
    if (IsIconic(hwnd_) || r.right < 20 || r.bottom < 20) return;
    const int w = (int)std::lround((float)r.right / scale()), h = (int)std::lround((float)r.bottom / scale());
    if (w == placed_.cx && h == placed_.cy) return;
    script_.ui.width = placed_.cx = w;
    script_.ui.height = placed_.cy = h;
    script_.call("resize", {(double)w, (double)h, IsZoomed(hwnd_) ? fp::Arg(1.0) : fp::Arg(nullptr)});
    after(true);
}
/// Which part of an app window is under the mouse: an edge, the title, or the content.
LRESULT Widget::hit(POINT p) {
    RECT r;
    GetWindowRect(hwnd_, &r);
    const int edge = int(6 * scale());
    if (!IsZoomed(hwnd_)) {
        const bool left = p.x < r.left + edge, right = p.x >= r.right - edge, top = p.y < r.top + edge,
                   bottom = p.y >= r.bottom - edge;
        if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        if (left || right) return left ? HTLEFT : HTRIGHT;
    }
    const auto* e = script_.ui.at((p.x - r.left) / scale(), (p.y - r.top) / scale());
    return !e && p.y < r.top + int((float)script_.ui.title * scale()) ? HTCAPTION : HTCLIENT;
}
void Widget::mouse(POINT p, bool inside) {
    if (!inside) {
        tracking_ = false;
        if (!hover_.empty()) {
            hover_.clear();
            script_.call("hover", {nullptr});
        }
        script_.call("move", {nullptr, nullptr});
        after();
        return;
    }
    const auto at = position();
    const double x = (p.x - at.x) / scale(), y = (p.y - at.y) / scale();
    const auto* e = script_.ui.at(x, y);
    if (const std::string id = e ? e->id : ""; id != hover_) {
        hover_ = id;
        script_.call("hover", {id.empty() ? fp::Arg(nullptr) : fp::Arg(id)});
    }
    script_.call("move", {x, y});
    after();
}
/// The user keeps the button pressed on a slider or a scroll bar.
void Widget::hold(POINT p) {
    const auto at = position();
    send("hold", {held_, (p.x - at.x) / scale(), (p.y - at.y) / scale()}, true);
}
void Widget::drop(HDROP files) {
    if (app()) {  // all at once, and where they fell
        POINT p{};
        DragQueryPoint(files, &p);
        const auto* e = script_.ui.at(p.x / scale(), p.y / scale());
        std::string paths;
        const UINT n = DragQueryFileW(files, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            std::wstring path(DragQueryFileW(files, i, nullptr, 0), 0);
            DragQueryFileW(files, i, path.data(), (UINT)path.size() + 1);
            if (const auto s = fp::utf8(path); fp::pathError(s).empty()) paths += (paths.empty() ? "" : "\n") + s;
        }
        DragFinish(files);
        if (!paths.empty()) send("drop", {paths, e ? fp::Arg(e->id) : fp::Arg(nullptr), modifiers()}, true);
        return;
    }
    const UINT n = std::min(DragQueryFileW(files, 0xFFFFFFFF, nullptr, 0), 10u);
    for (UINT i = 0; i < n; i++) {
        wchar_t path[1024];
        if (DragQueryFileW(files, i, path, 1024)) script_.call("drop", {fp::utf8(path)}, true);
    }
    DragFinish(files);
    after();
}
/// A button adds its own items with menu = "Close|Remove". Turning the widget off is always there.
void Widget::menu(POINT p) {
    const auto at = position();
    const auto* e = script_.ui.at((p.x - at.x) / scale(), (p.y - at.y) / scale());
    const std::string button = e ? e->id : "", items = e ? e->str("menu") : "";
    std::vector<std::string> texts;
    for (size_t i = 0; i < items.size() && texts.size() < 20;) {
        const size_t end = std::min(items.find('|', i), items.size());
        if (end > i) texts.push_back(items.substr(i, end - i));
        i = end + 1;
    }
    if (app() && texts.empty()) return;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < texts.size(); i++) {
        if (texts[i] == "-")
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        else
            AppendMenuW(menu, MF_STRING, 10 + i, fp::wide(texts[i]).c_str());
    }
    if (!app()) {
        if (!texts.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 1, fp::trw("Open Frostpane").c_str());
        AppendMenuW(menu, MF_STRING, 2, fp::trw("Turn off widget").c_str());
    }
    HWND h = hwnd_, owner = owner_;
    const std::string id = id_;
    SetForegroundWindow(h);
    UINT flags = TPM_RETURNCMD | TPM_NONOTIFY;
    if (e && script_.ui.anchor.starts_with("bottom")) {  // above the button, not over the dock
        const auto b = fp::boundsOf(*e);
        p = {at.x + (LONG)std::lround((b.x + b.width / 2) * scale()), at.y + (LONG)std::lround((b.y - 12) * scale())};
        flags |= TPM_BOTTOMALIGN | TPM_CENTERALIGN;
    }
    const int c = TrackPopupMenu(menu, flags, p.x, p.y, 0, h, nullptr);
    DestroyMenu(menu);
    if (c == 1) PostMessageW(owner, WM_SHOW_STORE, 0, 0);
    if (c == 2) PostMessageW(owner, WM_WIDGET_OFF, 0, (LPARAM) new std::string(id));
    // The widget may have been closed while the menu was open.
    if (c >= 10 && IsWindow(h) && (Widget*)GetWindowLongPtrW(h, GWLP_USERDATA) == this)
        send("menu", {button, texts[(size_t)c - 10]}, true);
}

void Widget::draw() {
    if (app() && IsIconic(hwnd_)) return;
    const float k = scale();
    int w = int((float)script_.ui.width * k), h = int((float)script_.ui.height * k);
    if (app()) {  // exactly as large as the user has made it
        RECT r;
        GetClientRect(hwnd_, &r);
        w = std::max(1l, r.right);
        h = std::max(1l, r.bottom);
    }
    images_.redrawn();
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ old = SelectObject(dc, bmp);
        {
            Bitmap image(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&image);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            g.ScaleTransform(k, k);
            drawUi(g, script_, images_);
        }
        SIZE size{w, h};
        POINT src{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd_, screen, nullptr, &size, dc, &src, 0, &blend, ULW_ALPHA);
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK Widget::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    auto* self = (Widget*)GetWindowLongPtrW(h, GWLP_USERDATA);
    return self && self->hwnd_ ? self->handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}
LRESULT Widget::handle(UINT msg, WPARAM wp, LPARAM lp) {
    static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    const bool anchored = !script_.ui.anchor.empty();
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    const auto button = [&](POINT screen) {
        const auto at = position();
        const auto* e = script_.ui.at((screen.x - at.x) / scale(), (screen.y - at.y) / scale());
        return e ? e->id : std::string();
    };
    if (msg == taskbarCreated && msg && bar_) PostMessageW(owner_, WM_WIDGET_RELOAD, 0, (LPARAM) new std::string(id_));
    switch (msg) {
        case WM_TIMER:
            if (wp == kUpdate) {
                if (hidden()) return 0;
                script_.update();
                after();
            } else if (wp == kAnimate) {
                if (!script_.ui.step(fp::nowMs())) {
                    animating_ = false;
                    KillTimer(hwnd_, kAnimate);
                }
                after();
            } else if (wp == kWatch) {
                hideForFullscreen();
                if (taskbar_) taskbar_->keep();
                const auto* folder = script_.listing.get();
                if (folder && folder->watch && !hidden() &&
                    WaitForSingleObject(folder->watch.get(), 0) == WAIT_OBJECT_0) {
                    FindNextChangeNotification(folder->watch.get());
                    send("changed", {});
                }
            }
            return 0;
        case WM_WIDGET_CHANGED:
            send("changed", {});
            return 0;
        case WM_WIDGET_CALL: {
            const std::unique_ptr<WidgetCall> c((WidgetCall*)lp);
            send(c->function.c_str(), c->args);
            return 0;
        }
        case WM_WIDGET_LISTED: {
            {
                const std::lock_guard lock(inbox_->mutex);
                if (!inbox_->listing) return 0;
                script_.listing = std::move(inbox_->listing);
            }
            const auto& l = *script_.listing;
            send("listed", {l.path, l.error.empty() ? fp::Arg(nullptr) : fp::Arg(l.error)});
            return 0;
        }
        case WM_NCCALCSIZE:  // the whole window belongs to the plugin
            if (app() && wp) return 0;
            break;
        case WM_NCACTIVATE:
            if (app()) return DefWindowProcW(hwnd_, msg, wp, -1);
            break;
        case WM_GETMINMAXINFO:
            if (app()) {
                auto* m = (MINMAXINFO*)lp;
                MONITORINFO mi{};
                mi.cbSize = sizeof mi;
                if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) {
                    m->ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
                    m->ptMaxSize = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
                }
                m->ptMinTrackSize = {int(kAppMinWidth * scale()), int(kAppMinHeight * scale())};
                return 0;
            }
            break;
        case WM_NCHITTEST:  // drag it anywhere, except by its buttons
            if (app()) return hit(p);
            return anchored || !button(p).empty() ? HTCLIENT : HTCAPTION;
        case WM_SETCURSOR:
            if (const auto* e = script_.ui.find(hover_); e && LOWORD(lp) == HTCLIENT) {
                const auto shape = e->str("cursor");
                SetCursor(LoadCursorW(nullptr, (LPCWSTR)(shape == "arrow"  ? IDC_ARROW
                                                         : shape == "text" ? IDC_IBEAM
                                                                           : IDC_HAND)));
                return TRUE;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && popup()) close();
            break;
        case WM_KEYDOWN:
            key(wp);
            return 0;
        case WM_SYSKEYDOWN:
            if (!app() || (wp != VK_LEFT && wp != VK_RIGHT && wp != VK_UP && wp != VK_RETURN)) break;
            key(wp);
            return 0;
        case WM_XBUTTONUP:  // the buttons on the side of the mouse
            send("key", {GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? "back" : "forward"}, true);
            return TRUE;
        case WM_CHAR: {
            const wchar_t ch = (wchar_t)wp;
            if (IS_HIGH_SURROGATE(ch)) {
                half_ = ch;
                return 0;
            }
            std::wstring text = IS_LOW_SURROGATE(ch) && half_ ? std::wstring{half_, ch} : std::wstring(1, ch);
            half_ = 0;
            if (ch >= 32 && ch != 127) send("input", {fp::utf8(text)});
            return 0;
        }
        case WM_CLOSE:
            close();
            return 0;
        case WM_MOUSEACTIVATE:
            return app() ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_MOUSEMOVE:
        case WM_NCMOUSEMOVE: {
            if (msg == WM_MOUSEMOVE) ClientToScreen(hwnd_, &p);
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | (msg == WM_NCMOUSEMOVE ? TME_NONCLIENT : 0u), hwnd_, 0};
            TrackMouseEvent(&t);
            tracking_ = true;
            if (!held_.empty()) {
                hold(p);
                return 0;
            }
            if (const auto* e = script_.ui.find(pressed_); e && e->str("drag") == "true" && wp & MK_LBUTTON &&
                                                           msg == WM_MOUSEMOVE &&
                                                           (abs(p.x - down_.x) > GetSystemMetrics(SM_CXDRAG) ||
                                                            abs(p.y - down_.y) > GetSystemMetrics(SM_CYDRAG))) {
                send("drag", {std::exchange(pressed_, "")}, true);  // returns after the files have been dropped
                return 0;
            }
            mouse(p, true);
            return 0;
        }
        case WM_MOUSELEAVE:
        case WM_NCMOUSELEAVE: {
            POINT now;
            GetCursorPos(&now);  // between a button and the rest of the widget the mouse has not really left
            if (tracking_ && WindowFromPoint(now) != hwnd_) mouse(now, false);
            return 0;
        }
        case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDBLCLK: {
            POINT at = p;
            ClientToScreen(hwnd_, &at);
            const std::string id = msg == WM_LBUTTONDBLCLK ? button(at) : "";
            if (const auto* e = script_.ui.find(id); e && e->str("double") == "true") {
                pressed_.clear();
                send("double", {id}, true);
                return 0;
            }
        }
            [[fallthrough]];
        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN:
            ClientToScreen(hwnd_, &p);
            pressed_ = button(p);
            down_ = p;
            if (const auto* e = script_.ui.find(pressed_); e && e->str("hold") == "true" && msg != WM_MBUTTONDOWN) {
                held_ = std::exchange(pressed_, "");
                SetCapture(hwnd_);
                hold(p);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP: {
            ClientToScreen(hwnd_, &p);
            if (!held_.empty()) {
                ReleaseCapture();
                return 0;
            }
            const std::string id = std::exchange(pressed_, "");
            if (!id.empty() && id == button(p))
                send("click", {id, msg == WM_LBUTTONUP ? "left" : "middle", modifiers()}, true);
            return 0;
        }
        case WM_CAPTURECHANGED:
            held_.clear();
            return 0;
        case WM_MOUSEWHEEL:
            send("wheel", {button(p), (double)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA}, true);
            return 0;
        case WM_DROPFILES:
            drop((HDROP)wp);
            return 0;
        case WM_RBUTTONUP:
            ClientToScreen(hwnd_, &p);
            if (app())  // the script can select what was clicked
                if (const std::string id = button(p); !id.empty()) send("click", {id, "right", modifiers()}, true);
            [[fallthrough]];
        case WM_NCRBUTTONUP:
            if (app() && msg == WM_NCRBUTTONUP) break;
            menu(p);
            return 0;
        case WM_NCLBUTTONDBLCLK:
            if (app()) break;
            return 0;
        case WM_WINDOWPOSCHANGING:
            if (app()) break;
            ((WINDOWPOS*)lp)->hwndInsertAfter =
                script_.ui.top || !script_.ui.popup.empty() ? HWND_TOPMOST : HWND_BOTTOM;
            return 0;
        case WM_WINDOWPOSCHANGED:
            if (app()) resized();
            placeGlass();
            return 0;
        case WM_DPICHANGED:
            if (const auto* r = (const RECT*)lp; app()) {
                placed_ = {};
                SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            [[fallthrough]];
        case WM_WIDGET_ICON:
            after(true);
            return 0;
        case WM_SETTINGCHANGE:
            if (anchored && !bar_ && wp == SPI_SETWORKAREA) place();
            return 0;
        case WM_WIDGET_BAR:
            if (wp == ABN_POSCHANGED) place();
            return 0;
        case WM_DISPLAYCHANGE:  // the script may have used the size of the screen
            if (anchored) PostMessageW(owner_, WM_WIDGET_RELOAD, 0, (LPARAM) new std::string(id_));
            return 0;
        case WM_EXITSIZEMOVE: {
            if (IsZoomed(hwnd_)) return 0;
            const auto at = position();
            state_.x = at.x;
            state_.y = at.y;
            PostMessageW(owner_, WM_WIDGET_MOVED, 0, 0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
