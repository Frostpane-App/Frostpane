#pragma once
// Sound, network, music and notifications, for plugins with the permission "status".
#include <Core/core.hpp>

namespace fp {
struct Notice {
    unsigned id = 0;
    std::string name, app;  // name of the program; app: see App::app, "" when unknown
    std::string title, text;
    long long time = 0;  // FILETIME
};
struct Status {
    int volume = -1;  // 0 to 100, -1 without a sound card
    bool muted = false;
    std::string network, networkName;  // network: "wifi", "cable" or "none"
    int wifi = -1, bluetooth = -1;     // 1 on, 0 off, -1 the computer has none
    int battery = -1;                  // 0 to 100, -1 without a battery
    bool charging = false;
    std::string title, artist, player;  // what is playing or paused; player: like Notice::app
    bool playing = false;
    bool noticesAllowed = false;  // Windows Settings > Privacy > Notifications
    std::vector<Notice> notices;  // the newest first
};
/// Read on another thread and only while somebody keeps asking. Null for the first moment.
/// `closely`: the user is looking at the notifications, so look for new ones more often.
std::shared_ptr<const Status> status(bool closely = false);

struct StatusChange {
    enum Kind { Volume, Mute, Play, Next, Previous, Dismiss, DismissAll, Wifi, Bluetooth } kind;
    double value = 0;  // volume; 0 or 1 for Mute, Wifi and Bluetooth; id for Dismiss
};
void changeStatus(StatusChange);
std::string noticeTime(long long);  // "14:05", or the day when it was not today
}  // namespace fp
