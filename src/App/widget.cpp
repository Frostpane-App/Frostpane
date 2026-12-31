#include <App/widget.hpp>
#include <Core/apps.hpp>
#include <shellapi.h>
#include <windowsx.h>
#include <objbase.h>
#include <powrprof.h>
#include <thread>
#include <utility>
using namespace Gdiplus;

namespace {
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
        roundPath(p, x + .5f, y + .5f, w - 1, h - 1, radius());
        const Color end = e.str("color2").empty() ? color : paint("color2", 0);
        if (end.GetValue() == color.GetValue()) {
            SolidBrush b(color);
            g.FillPath(&b, &p);
        } else {
            LinearGradientBrush b(PointF(x, y), PointF(x + w, y + h), color, end);
            g.FillPath(&b, &p);
        }
        Pen pen(paint("border", 0));
        g.DrawPath(&pen, &p);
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
        if (auto* b = images.app(e.str("app"), size, missing)) {  // pixel for pixel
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
    g.DrawString((fp::trw("The plugin has stopped") + L"\n" + fp::wide(script.error)).c_str(), -1, &font, RectF(14, 12, w - 28, h - 24),
                 nullptr, &ink);
}

Widget::Widget(HWND owner, const fp::fs::path& dir, const fp::Manifest& m, fp::fs::path settings, fp::State& state,
               int index)
    : owner_(owner), images_(dir), id_(m.id), script_(dir, m, std::move(settings)), state_(state) {
    if (!script_.ui.width) script_.ui.width = kErrorWidth, script_.ui.height = kErrorHeight;  // room for the error text
    static const ATOM cls = [] {
        (void)kMeasure;
        WNDCLASSW c{};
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
        state_.x = area.right - w - int(32 * k);
        state_.y = area.top + int((32 + index * 170) * k);
        state_.placed = true;
    }
    hwnd_ =
        CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, MAKEINTATOM(cls), fp::wide(m.name).c_str(),
                        WS_POPUP, state_.x, state_.y, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) throw std::runtime_error("the widget window cannot be created");
    images_.notify(hwnd_, WM_WIDGET_ICON);
    if (m.permissions.count("apps")) DragAcceptFiles(hwnd_, TRUE);
    after(true);
    SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (script_.ui.popup.empty() ? SWP_SHOWWINDOW : 0u));
    placeGlass();
    SetTimer(hwnd_, kUpdate, m.interval, nullptr);
    SetTimer(hwnd_, kWatch, 1000, nullptr);
}
Widget::~Widget() {
    if (!hwnd_) return;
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
    auto actions = std::move(script_.actions);
    script_.actions.clear();
    for (auto& a : actions) act(a);
}
void Widget::toggle() {
    if (IsWindowVisible(hwnd_)) return close();
    place();
    script_.call("open");
    after(true);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    placeGlass();
}
void Widget::close() {
    if (script_.ui.popup.empty() || !IsWindowVisible(hwnd_)) return;
    ShowWindow(hwnd_, SW_HIDE);
    placeGlass();
    hover_.clear();
    pressed_.clear();
    send("close", {});
}
void Widget::key(WPARAM code) {
    static constexpr std::pair<WPARAM, const char*> names[] = {
        {VK_UP, "up"},         {VK_DOWN, "down"},      {VK_LEFT, "left"},     {VK_RIGHT, "right"}, {VK_RETURN, "enter"},
        {VK_ESCAPE, "escape"}, {VK_BACK, "backspace"}, {VK_DELETE, "delete"}, {VK_TAB, "tab"},     {VK_HOME, "home"},
        {VK_END, "end"},       {VK_PRIOR, "pageup"},   {VK_NEXT, "pagedown"}};
    for (auto& [vk, name] : names)
        if (vk == code) {
            send("key", {name}, true);
            return;
        }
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
    if (a.kind == fp::Action::Power) return power(a.target);
    if (a.kind == fp::Action::Keys) {
        // A plugin's own Start menu comes first; from inside it, this is the one of Windows.
        if (!a.window && script_.ui.popup.empty() && SendMessageW(owner_, WM_START_MENU, 0, 0)) return;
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
        std::thread([target = fp::wide(a.target)] {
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
        SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOACTIVATE);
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
    if (failed_ || panel == ui.elements.end() || fp::currentTheme().backdrop == "none" || !IsWindowVisible(hwnd_)) {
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
void Widget::drop(HDROP files) {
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
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < texts.size(); i++) AppendMenuW(menu, MF_STRING, 10 + i, fp::wide(texts[i]).c_str());
    if (!texts.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 1, fp::trw("Open Frostpane").c_str());
    AppendMenuW(menu, MF_STRING, 2, fp::trw("Turn off widget").c_str());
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
    const float k = GetDpiForWindow(hwnd_) / 96.f;
    const int w = int(script_.ui.width * k), h = int(script_.ui.height * k);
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
                if (!script_.ui.popup.empty() && !IsWindowVisible(hwnd_)) return 0;
                script_.update();
                after();
            } else if (wp == kAnimate) {
                if (!script_.ui.step(fp::nowMs())) {
                    animating_ = false;
                    KillTimer(hwnd_, kAnimate);
                }
                after();
            } else if (wp == kWatch)
                hideForFullscreen();
            return 0;
        case WM_NCHITTEST:  // drag it anywhere, except by its buttons
            return anchored || !button(p).empty() ? HTCLIENT : HTCAPTION;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && !hover_.empty()) {
                SetCursor(LoadCursorW(nullptr, (LPCWSTR)IDC_HAND));
                return TRUE;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) close();
            break;
        case WM_KEYDOWN:
            key(wp);
            return 0;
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
            return MA_NOACTIVATE;
        case WM_MOUSEMOVE:
        case WM_NCMOUSEMOVE: {
            if (msg == WM_MOUSEMOVE) ClientToScreen(hwnd_, &p);
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | (msg == WM_NCMOUSEMOVE ? TME_NONCLIENT : 0u), hwnd_, 0};
            TrackMouseEvent(&t);
            tracking_ = true;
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
        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN:
            ClientToScreen(hwnd_, &p);
            pressed_ = button(p);
            return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP: {
            ClientToScreen(hwnd_, &p);
            const std::string id = std::exchange(pressed_, "");
            if (!id.empty() && id == button(p)) send("click", {id, msg == WM_LBUTTONUP ? "left" : "middle"}, true);
            return 0;
        }
        case WM_MOUSEWHEEL:
            send("wheel", {button(p), (double)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA});
            return 0;
        case WM_DROPFILES:
            drop((HDROP)wp);
            return 0;
        case WM_RBUTTONUP:
            ClientToScreen(hwnd_, &p);
            [[fallthrough]];
        case WM_NCRBUTTONUP:
            menu(p);
            return 0;
        case WM_NCLBUTTONDBLCLK:
            return 0;
        case WM_WINDOWPOSCHANGING:
            ((WINDOWPOS*)lp)->hwndInsertAfter =
                script_.ui.top || !script_.ui.popup.empty() ? HWND_TOPMOST : HWND_BOTTOM;
            return 0;
        case WM_WINDOWPOSCHANGED:
            placeGlass();
            return 0;
        case WM_WIDGET_ICON:
        case WM_DPICHANGED:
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
            const auto at = position();
            state_.x = at.x;
            state_.y = at.y;
            PostMessageW(owner_, WM_WIDGET_MOVED, 0, 0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
