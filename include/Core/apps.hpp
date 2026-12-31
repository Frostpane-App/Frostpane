#pragma once
// Programs and windows, for plugins with the permission "apps" (docks, launchers, bars).
#include <Core/core.hpp>

namespace fp {
struct App {
    std::string name, exe,
        app;  // exe: file name in lower case (Store apps: their id); app: what to open and whose icon to draw
};
struct AppWindow {
    long long id = 0;
    std::string title, exe, app;
    bool active = false, minimized = false;
};
/// A shortcut, a program or a folder.
App appInfo(const std::string& path);
/// Programs pinned to the Windows taskbar. Cached until the user changes them.
const std::vector<App>& pinnedApps();
struct InstalledApp {
    std::string name, app, key;  // key: the name for searching, see foldText()
};
/// Everything in the Start menu, sorted. Read on another thread: null for the first moment,
/// later the last known list while a newer one is being read.
std::shared_ptr<const std::vector<InstalledApp>> installedApps();
/// The windows that Alt+Tab offers, in an order that does not change when the user switches between them.
std::vector<AppWindow> openWindows();
/// Why a plugin may not open this, or "". Only existing programs, shortcuts and folders on a local disk,
/// Store apps, https addresses and pages of Windows Settings; never anything from the folder `forbidden`.
std::string targetError(const std::string& target, const fs::path& forbidden = {});
}  // namespace fp
