#pragma once
// Discord Rich Presence: what the user's profile in Discord says about Frostpane.
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace fp {
struct Activity {
    std::string details, state;  // two lines under the name of the app
    long long since = 0;         // Unix time in seconds, 0 = do not show how long
    bool operator==(const Activity&) const = default;
};

/// Talks to the Discord app on this computer, on its own thread. Works also when Discord starts later.
/// Discord removes the activity when this object ends.
class Discord {
public:
    enum State { Waiting, Connected, Refused };
    /// `appId`: from discord.com/developers. `pipe` is different only in the tests.
    explicit Discord(std::string appId, std::wstring pipe = L"\\\\.\\pipe\\discord-ipc-");
    ~Discord();
    Discord(const Discord&) = delete;
    Discord& operator=(const Discord&) = delete;
    void show(const Activity&);
    State state() const { return state_; }

private:
    class Pipe;
    void run();
    void talk(Pipe&);
    bool wait(int ms);  // false when the object is ending
    std::string appId_;
    std::wstring pipe_;
    std::atomic<State> state_ = Waiting;
    std::mutex mutex_;
    std::condition_variable wake_;
    Activity wanted_;
    bool quit_ = false, changed_ = false;
    std::thread thread_;  // last: it uses all of the above
};
}  // namespace fp
