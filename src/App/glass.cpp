#include <App/glass.hpp>
#include <dwmapi.h>

Glass::~Glass() {
    if (hwnd_) DestroyWindow(hwnd_);
}
void Glass::hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}
void Glass::show(HWND widget, const RECT& r, int radius) {
    if (!hwnd_) {
        static const ATOM cls = [] {
            WNDCLASSW c{};
            c.lpfnWndProc = DefWindowProcW;
            c.hInstance = GetModuleHandleW(nullptr);
            c.lpszClassName = L"FrostpaneGlass";
            return RegisterClassW(&c);
        }();
        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, MAKEINTATOM(cls), L"",
                                WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hwnd_) return;
        // The documented backdrops (DWMWA_SYSTEMBACKDROP_TYPE) turn grey in a window that is never active.
        // Without this function the panel is only see-through.
        struct Accent {
            int state, flags;
            DWORD color;
            int animation;
        } accent{4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */, 0, 0x01000000, 0};
        struct Data {
            int attribute;
            void* data;
            SIZE_T size;
        } data{19 /* WCA_ACCENT_POLICY */, &accent, sizeof accent};
        using Set = BOOL(WINAPI*)(HWND, Data*);
        if (auto set = reinterpret_cast<Set>(
                reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32"), "SetWindowCompositionAttribute"))))
            set(hwnd_, &data);
    }
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (radius_ != radius) {
        radius_ = radius;
        // A region would not cut the blur. Windows can, but it knows only these corners: none, 4 and 8 px.
        const int corner = radius < 3 ? 1 : radius < 7 ? 3 : 2;
        const COLORREF noBorder = 0xFFFFFFFE;
        DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
        DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &noBorder, sizeof noBorder);
    }
    SetWindowPos(hwnd_, widget, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
