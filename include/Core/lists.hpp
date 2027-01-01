#pragma once
// Lists from Windows Settings (sound devices, resolutions, startup apps...), for plugins with the permission
// "settings".
#include <memory>
#include <string>
#include <vector>

namespace fp {
struct SettingItem {
    std::string id, name, note;
    int on = -1;       // 1 on or chosen, 0 off, -1 it cannot be changed here
    double value = 0;  // volume, size, strength of the signal...
    std::string icon;  // a file with the picture
};
struct SettingList {
    std::vector<SettingItem> items;
    std::string error;  // of the last change: "", "failed" or "admin"
    bool busy = false;  // something is being read or changed
};
/// Read on another thread; null until it is ready and for an unknown kind. The kinds are in src/Core/lists.cpp.
std::shared_ptr<const SettingList> settingList(const std::string& kind);
bool knownList(const std::string& kind);
/// Changes one item on another thread and reads the list again. `text`: the password of a Wi-Fi network.
void changeItem(const std::string& kind, const std::string& id, double value, const std::string& text = {});
}  // namespace fp
