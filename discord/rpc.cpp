#include <Core/core.hpp>
#include <Discord/rpc.hpp>
#include <windows.h>
#include <chrono>
#include <cstring>
#include <optional>

namespace fp {
namespace {
enum Op : uint32_t { Handshake, Frame, Close, Ping, Pong };
constexpr DWORD kTimeout = 3000;
constexpr uint32_t kMaxFrame = 64 << 10;
constexpr int kRetry = 15000, kBetweenUpdates = 4000;  // Discord accepts 5 updates in 20 s

/// Discord allows 2 to 128 characters.
std::string line(std::string s) {
    if (s.size() > 128) {
        size_t n = 125;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;  // not in the middle of a letter
        s = s.substr(0, n) + "...";
    }
    return s.size() < 2 ? "" : s;
}
std::string activityJson(const Activity& a, int nonce) {
    std::string s = "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"" + std::to_string(nonce) +
                    "\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) +
                    ",\"activity\":{\"instance\":false";
    if (auto t = line(a.details); !t.empty()) s += ",\"details\":" + jsonText(t);
    if (auto t = line(a.state); !t.empty()) s += ",\"state\":" + jsonText(t);
    if (a.since) s += ",\"timestamps\":{\"start\":" + std::to_string(a.since) + "}";
    return s + "}}}";
}
}  // namespace

/// Every operation has a time limit, so a frozen Discord cannot freeze Frostpane when it quits.
class Discord::Pipe {
public:
    explicit Pipe(const std::wstring& name)
        // Discord may learn who is calling, but not act in the user's name.
        : file_(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr)),
          event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~Pipe() {
        if (open()) CloseHandle(file_);
        CloseHandle(event_);
    }
    Pipe(const Pipe&) = delete;
    Pipe& operator=(const Pipe&) = delete;
    bool open() const { return file_ != INVALID_HANDLE_VALUE; }
    bool send(uint32_t op, const std::string& json) {
        const uint32_t head[] = {op, (uint32_t)json.size()};
        std::string out(sizeof head, 0);
        memcpy(out.data(), head, sizeof head);
        out += json;
        return transfer(out.data(), (DWORD)out.size(), true);
    }
    /// Is there something to read? nullopt: Discord has closed the pipe.
    std::optional<bool> waiting() const {
        DWORD n = 0;
        if (!PeekNamedPipe(file_, nullptr, 0, nullptr, &n, nullptr)) return std::nullopt;
        return n >= 8;
    }
    bool receive(uint32_t& op, std::string& json) {
        uint32_t head[2];
        if (!transfer(head, sizeof head, false) || head[1] > kMaxFrame) return false;
        op = head[0];
        json.assign(head[1], 0);
        return json.empty() || transfer(json.data(), head[1], false);
    }

private:
    bool transfer(void* data, DWORD size, bool write) {
        for (DWORD done = 0; done < size;) {
            OVERLAPPED o{};
            o.hEvent = event_;
            DWORD n = 0;
            char* at = (char*)data + done;
            const BOOL now =
                write ? WriteFile(file_, at, size - done, nullptr, &o) : ReadFile(file_, at, size - done, nullptr, &o);
            if (!now && GetLastError() != ERROR_IO_PENDING) return false;
            if (WaitForSingleObject(event_, kTimeout) != WAIT_OBJECT_0) CancelIoEx(file_, &o);
            if (!GetOverlappedResult(file_, &o, &n, TRUE) || !n) return false;
            done += n;
        }
        return true;
    }
    HANDLE file_, event_;
};

Discord::Discord(std::string appId, std::wstring pipe) : appId_(std::move(appId)), pipe_(std::move(pipe)) {
    thread_ = std::thread([this] { run(); });
}
Discord::~Discord() {
    {
        const std::lock_guard lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    thread_.join();
}
void Discord::show(const Activity& a) {
    {
        const std::lock_guard lock(mutex_);
        if (a == wanted_) return;
        wanted_ = a;
        changed_ = true;
    }
    wake_.notify_all();
}
bool Discord::wait(int ms) {
    std::unique_lock lock(mutex_);
    return !wake_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return quit_; });
}
void Discord::run() {
    do {
        for (int i = 0; i < 10; i++) {  // Discord, Discord PTB and Canary can run together
            Pipe pipe(pipe_ + std::to_wstring(i));
            if (!pipe.open()) continue;
            talk(pipe);
            break;
        }
        if (state_ == Connected) state_ = Waiting;
    } while (state_ != Refused && wait(kRetry));
}
/// Returns when Discord ends, refuses the app, or this object is ending.
void Discord::talk(Pipe& pipe) {
    if (!pipe.send(Handshake, "{\"v\":1,\"client_id\":" + jsonText(appId_) + "}")) return;
    int nonce = 0;
    auto next = std::chrono::steady_clock::now();
    for (; wait(100);) {
        const auto data = pipe.waiting();
        if (!data) return;
        if (*data) {
            uint32_t op = 0;
            std::string json;
            if (!pipe.receive(op, json)) return;
            if (op == Ping && !pipe.send(Pong, json)) return;
            if (op == Close) {
                // Code 4000 means a wrong application id: trying again would not help.
                if (json.find("4000") != json.npos) state_ = Refused;
                return;
            }
            if (op == Frame && state_ != Connected && json.find("\"READY\"") != json.npos) {
                state_ = Connected;
                const std::lock_guard lock(mutex_);
                changed_ = true;
            }
            continue;
        }
        const auto now = std::chrono::steady_clock::now();
        if (state_ != Connected || now < next) continue;
        Activity a;
        {
            const std::lock_guard lock(mutex_);
            if (!changed_) continue;
            changed_ = false;
            a = wanted_;
        }
        if (!pipe.send(Frame, activityJson(a, ++nonce))) return;
        next = now + std::chrono::milliseconds(kBetweenUpdates);
    }
}
}  // namespace fp
