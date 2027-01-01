#pragma once
// The few WinRT interfaces that Frostpane uses and MinGW does not have. Only the order of the functions matters,
// so those that are not needed are just SLOTs. Checked against the .idl files of the Windows SDK.
#include <asyncinfo.h>
#include <inspectable.h>
#include <windows.h>

namespace winrt_abi {
#define SLOT(n) virtual HRESULT STDMETHODCALLTYPE unused##n() = 0
#define CALL(name, ...) virtual HRESULT STDMETHODCALLTYPE name(__VA_ARGS__) = 0

template <class T>
struct Async : IInspectable {
    SLOT(1);
    SLOT(2);
    CALL(GetResults, T*);
};
template <class T>
struct Vector : IInspectable {  // IVector and IVectorView begin with the same functions
    CALL(GetAt, UINT32, T*);
    CALL(get_Size, UINT32*);
};

// Notifications
struct Text : IInspectable {
    CALL(get_Text, HSTRING*);
};
struct Binding : IInspectable {
    SLOT(1);
    SLOT(2);
    SLOT(3);
    SLOT(4);
    SLOT(5);
    CALL(GetTextElements, Vector<Text*>**);
};
struct Visual : IInspectable {
    SLOT(1);
    SLOT(2);
    SLOT(3);
    CALL(GetBinding, HSTRING, Binding**);
};
struct Notification : IInspectable {
    SLOT(1);
    SLOT(2);
    CALL(get_Visual, Visual**);
};
struct DisplayInfo : IInspectable {
    CALL(get_DisplayName, HSTRING*);
};
struct AppInfo : IInspectable {
    SLOT(1);
    CALL(get_AppUserModelId, HSTRING*);
    CALL(get_DisplayInfo, DisplayInfo**);
};
struct UserNotification : IInspectable {
    CALL(get_Notification, Notification**);
    CALL(get_AppInfo, AppInfo**);
    CALL(get_Id, UINT32*);
    CALL(get_CreationTime, INT64*);
};
struct Listener : IInspectable {
    CALL(RequestAccessAsync, Async<INT32>**);
    CALL(GetAccessStatus, INT32*);  // 0 not asked, 1 allowed, 2 denied
    SLOT(1);
    SLOT(2);
    CALL(GetNotificationsAsync, UINT32 kinds, Async<Vector<UserNotification*>*>**);
    SLOT(3);
    CALL(ClearNotifications);
    CALL(RemoveNotification, UINT32);
};
struct ListenerStatics : IInspectable {
    CALL(get_Current, Listener**);
};
constexpr GUID kListenerStatics = {0xFF6123CF, 0x4386, 0x4AA3, {0xB7, 0x3D, 0xB8, 0x04, 0xE5, 0xB6, 0x3B, 0x23}};

// Music and videos
struct MediaProperties : IInspectable {
    CALL(get_Title, HSTRING*);
    SLOT(1);
    SLOT(2);
    CALL(get_Artist, HSTRING*);
};
struct PlaybackInfo : IInspectable {
    SLOT(1);
    CALL(get_PlaybackStatus, INT32*);  // 4 playing, 5 paused
};
struct Session : IInspectable {
    CALL(get_SourceAppUserModelId, HSTRING*);
    CALL(TryGetMediaPropertiesAsync, Async<MediaProperties*>**);
    SLOT(1);
    CALL(GetPlaybackInfo, PlaybackInfo**);
    SLOT(2);
    SLOT(3);
    SLOT(4);
    SLOT(5);
    SLOT(6);
    SLOT(7);
    CALL(TrySkipNextAsync, Async<boolean>**);
    CALL(TrySkipPreviousAsync, Async<boolean>**);
    SLOT(8);
    SLOT(9);
    CALL(TryTogglePlayPauseAsync, Async<boolean>**);
};
struct SessionManager : IInspectable {
    CALL(GetCurrentSession, Session**);
};
struct SessionManagerStatics : IInspectable {
    CALL(RequestAsync, Async<SessionManager*>**);
};
constexpr GUID kSessionManagerStatics = {0x2050C4EE, 0x11A0, 0x57DE, {0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45}};

// Wi-Fi and Bluetooth
struct Radio : IInspectable {
    CALL(SetStateAsync, INT32, Async<INT32>**);
    SLOT(1);
    SLOT(2);
    CALL(get_State, INT32*);  // 1 on, 2 off
    SLOT(3);
    CALL(get_Kind, INT32*);  // 1 Wi-Fi, 3 Bluetooth
};
struct RadioStatics : IInspectable {
    CALL(GetRadiosAsync, Async<Vector<Radio*>*>**);
    SLOT(1);
    SLOT(2);
    CALL(RequestAccessAsync, Async<INT32>**);  // 1 allowed
};
constexpr GUID kRadioStatics = {0x5FB6A12E, 0x67CB, 0x46AE, {0xAA, 0xE9, 0x65, 0x91, 0x9F, 0x86, 0xEF, 0xF4}};

// The connection to the internet
struct Connection : IInspectable {
    CALL(get_ProfileName, HSTRING*);
    CALL(GetNetworkConnectivityLevel, INT32*);  // 3 internet
};
struct Connection2 : IInspectable {
    SLOT(1);
    CALL(get_IsWlanConnectionProfile, boolean*);
};
constexpr GUID kConnection2 = {0xE2045145, 0x4C9F, 0x400C, {0x91, 0x50, 0x7E, 0xC7, 0xD6, 0xE2, 0x88, 0x8A}};
struct NetworkStatics : IInspectable {
    SLOT(1);
    CALL(GetInternetConnectionProfile, Connection**);
};
constexpr GUID kNetworkStatics = {0x5074F851, 0x950D, 0x4165, {0x9C, 0x15, 0x36, 0x56, 0x19, 0x48, 0x1E, 0xEA}};
#undef SLOT
#undef CALL
}  // namespace winrt_abi
