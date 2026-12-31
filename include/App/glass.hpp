#pragma once
#include <windows.h>

/// Blurred glass under a panel of a widget. A separate window, because Windows cannot blur
/// what is behind a window with see-through pixels.
class Glass {
public:
    Glass() = default;
    ~Glass();
    Glass(const Glass&) = delete;
    Glass& operator=(const Glass&) = delete;
    /// `area` in screen pixels, placed right below `widget`. `radius` without the display scaling.
    void show(HWND widget, const RECT& area, int radius);
    void hide();

private:
    HWND hwnd_ = nullptr;
    int radius_ = -1;
};
