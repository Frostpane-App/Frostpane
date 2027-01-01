#include <Core/apps.hpp>
#include <Core/com.hpp>
#include <Core/status.hpp>
#include <Core/winrt.hpp>
#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <roapi.h>
#include <winstring.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace fp {
namespace {
using namespace winrt_abi;

struct Text16 {  // an HSTRING that Windows has returned
    HSTRING h = nullptr;
    ~Text16() { WindowsDeleteString(h); }
    std::string str() const {
        UINT32 n = 0;
        const wchar_t* s = WindowsGetStringRawBuffer(h, &n);
        return utf8({s, n});
    }
};
template <class Object, class Get>
std::string textOf(Object* o, Get get) {
    Text16 t;
    return o && SUCCEEDED((o->*get)(&t.h)) ? t.str() : "";
}
template <class T>
bool factory(const wchar_t* name, const GUID& id, Com<T>& out) {
    HSTRING_HEADER header;
    HSTRING text = nullptr;
    return SUCCEEDED(WindowsCreateStringReference(name, (UINT32)wcslen(name), &header, &text)) &&
           SUCCEEDED(RoGetActivationFactory(text, id, out.out()));
}
/// Waits for the end of an operation; false when it failed or takes too long.
template <class T>
bool finish(Com<Async<T>>& op, T* result) {
    static constexpr GUID kAsyncInfo = {0x00000036, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
    Com<IAsyncInfo> info;
    if (!op || FAILED(op->QueryInterface(kAsyncInfo, info.out()))) return false;
    AsyncStatus state = (AsyncStatus)0;  // started
    for (int i = 0; i < 400; i++) {
        if (FAILED(info->get_Status(&state)) || (int)state != 0) break;
        Sleep(5);
    }
    return (int)state == 1 && SUCCEEDED(op->GetResults(result));
}
std::string appTarget(const std::string& id) {
    const std::string target = "shell:AppsFolder\\" + id;
    return !id.empty() && targetError(target).empty() ? target : "";
}

/// Lives on the thread that reads everything.
class Reader {
public:
    void read(Status& s, bool closely) {
        const bool rare = round_ % 10 == 0, often = round_ % 4 == 0;  // seconds; these cost more
        round_++;
        if (rare) findSound();
        readSound(s);
        readMedia(s);
        readBattery(s);
        if (rare) readNetwork();
        if (often || closely) readNotices();
        s.network = network_;
        s.networkName = networkName_;
        s.wifi = wifi_;
        s.bluetooth = bluetooth_;
        s.noticesAllowed = allowed_;
        s.notices = notices_;
    }
    void change(const StatusChange& c) {
        Com<Async<boolean>> done;
        switch (c.kind) {
            case StatusChange::Volume:
                if (sound_) {
                    sound_->SetMasterVolumeLevelScalar((float)std::clamp(c.value / 100, 0.0, 1.0), nullptr);
                    sound_->SetMute(c.value < 0.5, nullptr);
                }
                break;
            case StatusChange::Mute:
                if (sound_) sound_->SetMute(c.value != 0, nullptr);
                break;
            case StatusChange::Play:
                if (session_) session_->TryTogglePlayPauseAsync(done.put());
                break;
            case StatusChange::Next:
                if (session_) session_->TrySkipNextAsync(done.put());
                break;
            case StatusChange::Previous:
                if (session_) session_->TrySkipPreviousAsync(done.put());
                break;
            case StatusChange::Dismiss:
                if (listener_) listener_->RemoveNotification((UINT32)c.value);
                std::erase_if(notices_, [&](auto& n) { return n.id == (unsigned)c.value; });
                break;
            case StatusChange::DismissAll:
                if (listener_) listener_->ClearNotifications();
                notices_.clear();
                break;
            case StatusChange::Wifi:
            case StatusChange::Bluetooth:
                setRadio(c.kind == StatusChange::Wifi ? 1 : 3, c.value != 0);
                break;
        }
        boolean ok = 0;
        if (done) finish(done, &ok);
    }

private:
    void findSound() {
        Com<IMMDeviceEnumerator> devices;
        Com<IMMDevice> device;
        sound_.reset();
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                       devices.out())) &&
            SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device.put())))
            device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, sound_.out());
    }
    void readSound(Status& s) {
        float level = 0;
        BOOL muted = FALSE;
        if (!sound_ || FAILED(sound_->GetMasterVolumeLevelScalar(&level))) return;
        sound_->GetMute(&muted);
        s.volume = (int)std::lround(level * 100);
        s.muted = muted;
    }
    void readMedia(Status& s) {
        if (!sessions_) {
            Com<SessionManagerStatics> statics;
            Com<Async<SessionManager*>> op;
            if (!factory(L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager",
                         kSessionManagerStatics, statics) ||
                FAILED(statics->RequestAsync(op.put())) || !finish(op, sessions_.put()))
                return;
        }
        Com<PlaybackInfo> info;
        INT32 state = 0;
        if (FAILED(sessions_->GetCurrentSession(session_.put())) || !session_ ||
            FAILED(session_->GetPlaybackInfo(info.put())) || !info || FAILED(info->get_PlaybackStatus(&state)) ||
            (state != 4 && state != 5))
            return;
        Com<Async<MediaProperties*>> op;
        Com<MediaProperties> media;
        if (FAILED(session_->TryGetMediaPropertiesAsync(op.put())) || !finish(op, media.put()) || !media) return;
        s.playing = state == 4;
        s.title = textOf(media.p, &MediaProperties::get_Title);
        s.artist = textOf(media.p, &MediaProperties::get_Artist);
        s.player = appTarget(textOf(session_.p, &Session::get_SourceAppUserModelId));
    }
    static void readBattery(Status& s) {
        SYSTEM_POWER_STATUS p{};
        if (!GetSystemPowerStatus(&p) || p.BatteryFlag & 128 || p.BatteryLifePercent > 100) return;
        s.battery = p.BatteryLifePercent;
        s.charging = p.ACLineStatus == 1;
    }
    void readNetwork() {
        network_ = "none";
        networkName_.clear();
        Com<NetworkStatics> statics;
        Com<Connection> c;
        if (factory(L"Windows.Networking.Connectivity.NetworkInformation", kNetworkStatics, statics) &&
            SUCCEEDED(statics->GetInternetConnectionProfile(c.put())) && c) {
            Com<Connection2> more;
            boolean wireless = 0;
            if (SUCCEEDED(c->QueryInterface(kConnection2, more.out()))) more->get_IsWlanConnectionProfile(&wireless);
            network_ = wireless ? "wifi" : "cable";
            networkName_ = textOf(c.p, &Connection::get_ProfileName);
        }
        wifi_ = bluetooth_ = -1;
        eachRadio([&](Radio* r, INT32 kind) {
            INT32 state = 0;
            if (FAILED(r->get_State(&state)) || (state != 1 && state != 2)) return;
            if (kind == 1) wifi_ = state == 1;
            if (kind == 3) bluetooth_ = state == 1;
        });
    }
    template <class F>
    void eachRadio(F f) {
        Com<RadioStatics> statics;
        Com<Async<Vector<Radio*>*>> op;
        Com<Vector<Radio*>> all;
        UINT32 n = 0;
        if (!factory(L"Windows.Devices.Radios.Radio", kRadioStatics, statics) ||
            FAILED(statics->GetRadiosAsync(op.put())) || !finish(op, all.put()) || !all || FAILED(all->get_Size(&n)))
            return;
        for (UINT32 i = 0; i < n; i++) {
            Com<Radio> r;
            INT32 kind = 0;
            if (SUCCEEDED(all->GetAt(i, r.put())) && r && SUCCEEDED(r->get_Kind(&kind))) f(r.p, kind);
        }
    }
    void setRadio(INT32 wanted, bool on) {
        Com<RadioStatics> statics;
        Com<Async<INT32>> access;
        INT32 answer = 0;
        if (!factory(L"Windows.Devices.Radios.Radio", kRadioStatics, statics) ||
            FAILED(statics->RequestAccessAsync(access.put())) || !finish(access, &answer) || answer != 1)
            return;
        eachRadio([&](Radio* r, INT32 kind) {
            Com<Async<INT32>> op;
            if (kind == wanted && SUCCEEDED(r->SetStateAsync(on ? 1 : 2, op.put()))) finish(op, &answer);
        });
        readNetwork();
    }
    void readNotices() {
        if (!listener_) {
            Com<ListenerStatics> statics;
            if (!factory(L"Windows.UI.Notifications.Management.UserNotificationListener", kListenerStatics, statics) ||
                FAILED(statics->get_Current(listener_.put())))
                return;
        }
        INT32 access = 0;
        listener_->GetAccessStatus(&access);
        if (!access && !asked_) {
            asked_ = true;
            Com<Async<INT32>> op;
            if (SUCCEEDED(listener_->RequestAccessAsync(op.put()))) finish(op, &access);
        }
        allowed_ = access == 1;
        Com<Async<Vector<UserNotification*>*>> op;
        Com<Vector<UserNotification*>> all;
        UINT32 n = 0;
        if (!allowed_) return notices_.clear();
        if (FAILED(listener_->GetNotificationsAsync(1 /* toasts */, op.put())) || !finish(op, all.put()) || !all ||
            FAILED(all->get_Size(&n)))
            return;
        std::vector<Notice> next;
        for (UINT32 i = 0; i < n && next.size() < 200; i++) {
            Com<UserNotification> u;
            Notice note;
            UINT32 id = 0;
            INT64 time = 0;
            if (FAILED(all->GetAt(i, u.put())) || !u || FAILED(u->get_Id(&id))) continue;
            u->get_CreationTime(&time);
            note.id = id;
            note.time = time;
            const auto known = std::find_if(notices_.begin(), notices_.end(),
                                            [&](auto& k) { return k.id == note.id && k.time == note.time; });
            if (known != notices_.end())
                note = *known;
            else
                describe(u.p, note);
            if (!note.title.empty() || !note.text.empty()) next.push_back(std::move(note));
        }
        std::stable_sort(next.begin(), next.end(), [](auto& a, auto& b) { return a.time > b.time; });
        notices_ = std::move(next);
    }
    static void describe(UserNotification* u, Notice& note) {
        Com<AppInfo> app;
        if (SUCCEEDED(u->get_AppInfo(app.put())) && app) {
            Com<DisplayInfo> info;
            if (SUCCEEDED(app->get_DisplayInfo(info.put()))) note.name = textOf(info.p, &DisplayInfo::get_DisplayName);
            note.app = appTarget(textOf(app.p, &AppInfo::get_AppUserModelId));
        }
        Com<Notification> n;
        Com<Visual> visual;
        Com<Binding> binding;
        Com<Vector<Text*>> texts;
        HSTRING_HEADER header;
        HSTRING kind = nullptr;
        WindowsCreateStringReference(L"ToastGeneric", 12, &header, &kind);
        UINT32 count = 0;
        if (FAILED(u->get_Notification(n.put())) || !n || FAILED(n->get_Visual(visual.put())) || !visual ||
            FAILED(visual->GetBinding(kind, binding.put())) || !binding ||
            FAILED(binding->GetTextElements(texts.put())) || !texts || FAILED(texts->get_Size(&count)))
            return;
        for (UINT32 i = 0; i < count && i < 5; i++) {
            Com<winrt_abi::Text> t;
            if (FAILED(texts->GetAt(i, t.put())) || !t) continue;
            std::string s = textOf(t.p, &winrt_abi::Text::get_Text);
            std::replace_if(s.begin(), s.end(), [](unsigned char c) { return c < 32; }, ' ');
            if (s.size() > 1000) s = utf8(wide(s).substr(0, 300));
            if (!i)
                note.title = s;
            else if (!s.empty())
                note.text += (note.text.empty() ? "" : " ") + s;
        }
    }

    Com<IAudioEndpointVolume> sound_;
    Com<SessionManager> sessions_;
    Com<Session> session_;
    Com<Listener> listener_;
    std::string network_ = "none", networkName_;
    int wifi_ = -1, bluetooth_ = -1;
    bool allowed_ = false, asked_ = false;
    std::vector<Notice> notices_;
    unsigned round_ = 0;
};

struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    std::shared_ptr<const Status> now;
    std::deque<StatusChange> changes;
    ULONGLONG asked = 0, watched = 0;  // when somebody wanted the status, and the notifications
    bool running = false;
};
void run(const std::shared_ptr<Shared>& s) {
    const HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
    {
        Reader reader;
        std::unique_lock lock(s->mutex);
        for (;;) {
            const bool closely = GetTickCount64() - s->watched < 3000;
            lock.unlock();
            auto next = std::make_shared<Status>();
            reader.read(*next, closely);
            lock.lock();
            s->now = std::move(next);
            s->wake.wait_for(lock, std::chrono::seconds(1), [&] { return !s->changes.empty(); });
            while (!s->changes.empty()) {
                const auto change = s->changes.front();
                s->changes.pop_front();
                // Dragging the volume makes many of these; only the last one matters.
                if (change.kind == StatusChange::Volume && !s->changes.empty() &&
                    s->changes.front().kind == StatusChange::Volume)
                    continue;
                lock.unlock();
                reader.change(change);
                lock.lock();
            }
            if (GetTickCount64() - s->asked > 10000) break;  // nobody is interested any more
        }
        s->running = false;
        s->now = nullptr;
    }
    if (SUCCEEDED(ro)) RoUninitialize();
}
const std::shared_ptr<Shared>& shared() {
    static const auto s = std::make_shared<Shared>();  // the thread can outlive this DLL's variables
    return s;
}
void ask(Shared& s) {  // the mutex is locked
    s.asked = GetTickCount64();
    if (s.running) return;
    s.running = true;
    std::thread(run, shared()).detach();
}
}  // namespace

std::shared_ptr<const Status> status(bool closely) {
    auto& s = *shared();
    const std::lock_guard lock(s.mutex);
    if (closely) s.watched = GetTickCount64();
    ask(s);
    return s.now;
}
void changeStatus(StatusChange c) {
    auto& s = *shared();
    const std::lock_guard lock(s.mutex);
    if (s.changes.size() < 200) s.changes.push_back(c);
    ask(s);
    s.wake.notify_one();
    if (!s.now) return;
    // Shown at once; the thread will read the real values soon.
    auto next = std::make_shared<Status>(*s.now);
    if (c.kind == StatusChange::Volume) next->volume = (int)std::lround(c.value), next->muted = c.value < 0.5;
    if (c.kind == StatusChange::Mute) next->muted = c.value != 0;
    if (c.kind == StatusChange::Play) next->playing = !next->playing;
    if (c.kind == StatusChange::Wifi) next->wifi = c.value != 0;
    if (c.kind == StatusChange::Bluetooth) next->bluetooth = c.value != 0;
    if (c.kind == StatusChange::DismissAll) next->notices.clear();
    if (c.kind == StatusChange::Dismiss)
        std::erase_if(next->notices, [&](auto& n) { return n.id == (unsigned)c.value; });
    s.now = std::move(next);
}
std::string noticeTime(long long time) {
    const FILETIME f{(DWORD)time, (DWORD)(time >> 32)};
    SYSTEMTIME utc, t, now;
    wchar_t text[64];
    if (!time || !FileTimeToSystemTime(&f, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &t)) return "";
    GetLocalTime(&now);
    const bool today = t.wYear == now.wYear && t.wMonth == now.wMonth && t.wDay == now.wDay;
    if (!(today ? GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, text, 64)
                : GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_MONTHDAY, &t, nullptr, text, 64, nullptr)))
        return "";
    return utf8(text);
}
}  // namespace fp
