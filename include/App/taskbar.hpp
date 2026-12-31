#pragma once
#include <windows.h>

/// While it exists, the main Windows taskbar is hidden. A second process brings the taskbar back
/// even if Frostpane crashes. The taskbars of other monitors stay.
class HiddenTaskbar {
public:
    HiddenTaskbar();
    ~HiddenTaskbar();
    HiddenTaskbar(const HiddenTaskbar&) = delete;
    HiddenTaskbar& operator=(const HiddenTaskbar&) = delete;

private:
    HWINEVENTHOOK hook_ = nullptr;
};
/// Shows the taskbar if Frostpane has hidden it and is gone.
void restoreTaskbar();
