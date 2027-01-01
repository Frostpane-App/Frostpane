#pragma once
#include <windows.h>

/// While it exists, the main Windows taskbar is hidden. A second process brings the taskbar back
/// even if Frostpane crashes. The taskbars of other monitors stay.
class HiddenTaskbar {
public:
    HiddenTaskbar();
    ~HiddenTaskbar();
    /// Hides it again if something has brought it back. Called every second.
    void keep();
    HiddenTaskbar(const HiddenTaskbar&) = delete;
    HiddenTaskbar& operator=(const HiddenTaskbar&) = delete;

private:
    HWND window_ = nullptr;
    HWINEVENTHOOK hook_ = nullptr;
};
/// Shows the taskbar if this process has hidden it, or one that is gone.
void restoreTaskbar();
