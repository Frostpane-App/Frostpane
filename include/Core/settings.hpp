#pragma once
// A few settings of Windows that can be changed directly, for plugins with the permission "settings".
#include <map>
#include <string>

namespace fp {
struct Settings {
    std::map<std::string, int> values;  // switches are 0 or 1; the names are in src/Core/settings.cpp
    std::map<std::string, std::string>
        texts;                       // computer, user, windows, processor, board, graphics, locale, date, time
    double memory = 0, running = 0;  // bytes; seconds since the computer was started
};
Settings settings();
/// Changes one of the values. False when the name or the value is wrong, or when Windows refused it.
bool changeSetting(const std::string& name, int value);
/// Windows Settings, as they are in the list of installed apps.
bool isSettingsApp(const std::string& target);
}  // namespace fp
