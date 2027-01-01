#pragma once
#include <Core/core.hpp>
#include <App/gfx.hpp>
#include <App/glass.hpp>
#include <App/images.hpp>
#include <App/taskbar.hpp>
#include <Core/files.hpp>

constexpr int kErrorWidth = 320, kErrorHeight = 120;  // for a script that failed before ui.window()
/// Draws what the script created, or its error.
void drawUi(Gdiplus::Graphics&, const fp::Script&, Images&);

/// A running plugin: a see-through window on the desktop, or at an edge of the screen.
class Widget {
public:
    Widget(HWND owner, const fp::fs::path& dir, const fp::Manifest&, fp::fs::path settings, fp::State&, int index);
    ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    const std::string& error() const { return script_.error; }
    void refresh();  // the theme changed
    /// What it replaces: 0 Start menu, 1 File Explorer, 2 quick settings with notifications, 3 Windows Settings.
    bool opensAs(int role) const {
        if (role & 1) return script_.ui.app == (role == 1 ? "files" : "settings");
        return script_.ui.popup == (role ? "status" : "start");
    }
    /// `fromTop`: the user clicked in a bar at the top of the screen.
    void toggle(bool fromTop);  // opens or closes a popup; brings an app window to the front

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void draw();
    void place();  // size, and the position of an anchored widget
    void placeGlass();
    void after(bool redraw = false);  // the script has run: do what it wanted
    void act(const fp::Action&);
    void mouse(POINT screen, bool inside);
    void drop(HDROP);
    void hold(POINT screen);
    void menu(POINT screen);
    void hideForFullscreen();
    void close();  // a popup or an app window
    void resized();
    void list();  // starts files.list() on another thread
    LRESULT hit(POINT screen);
    bool popup() const { return !script_.ui.popup.empty(); }
    bool app() const { return !script_.ui.app.empty(); }
    bool hidden() const { return (popup() || app()) && (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)); }
    void key(WPARAM);
    bool send(const char* function, std::vector<fp::Arg> args, bool user = false);
    float scale() const { return (float)GetDpiForWindow(hwnd_) / 96.f; }
    POINT position() const;
    HWND owner_, hwnd_ = nullptr;
    Glass glass_;
    std::unique_ptr<HiddenTaskbar> taskbar_;
    Images images_;
    std::string hover_, pressed_, held_;  // ids of buttons
    bool bar_ = false, animating_ = false, tracking_ = false, failed_ = false;
    wchar_t half_ = 0;  // the first part of a character that needs two
    SIZE placed_{};
    POINT down_{};  // where the button was pressed
    std::string caption_;
    struct Inbox {  // from the thread that reads folders
        std::mutex mutex;
        std::shared_ptr<const fp::Listing> listing;
    };
    std::shared_ptr<Inbox> inbox_ = std::make_shared<Inbox>();
    std::shared_ptr<std::atomic<bool>> cancel_;  // the reading that is running now
    std::string id_;
    fp::Script script_;
    fp::State& state_;
};

constexpr UINT WM_WIDGET_OFF = WM_APP + 1;    // lParam: new std::string with the plugin's id
constexpr UINT WM_WIDGET_MOVED = WM_APP + 2;  // positions changed, save them
constexpr UINT WM_WIDGET_ERROR = WM_APP + 3;  // a script stopped, repaint
constexpr UINT WM_TRAY = WM_APP + 4;
constexpr UINT WM_SHOW_STORE = WM_APP + 5;
constexpr UINT WM_QUIT_APP = WM_APP + 6;       // sent by Uninstall.exe
constexpr UINT WM_WIDGET_RELOAD = WM_APP + 7;  // lParam: new std::string with the plugin's id
constexpr UINT WM_WIDGET_ICON = WM_APP + 9;    // an icon has been loaded
constexpr UINT WM_OPEN_PLUGIN =
    WM_APP + 10;  // wParam: 0 Start menu, 1 files, 2 status, 3 settings; returns 0 if no plugin has it
constexpr UINT WM_WIDGET_LISTED = WM_APP + 11;   // a folder has been read
constexpr UINT WM_WIDGET_CHANGED = WM_APP + 12;  // a file operation has ended
constexpr UINT WM_STORE_READY = WM_APP + 13;     // work on another thread has ended
constexpr UINT WM_WIDGET_CALL = WM_APP + 14;     // lParam: new WidgetCall, a function of the script to run
struct WidgetCall {
    std::string function;
    std::vector<fp::Arg> args;
};
constexpr UINT WM_WIDGET_BAR = WM_APP + 8;  // from Windows, about the reserved space
