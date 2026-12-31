#pragma once
#include <Core/core.hpp>
#include <App/gfx.hpp>
#include <App/glass.hpp>
#include <App/images.hpp>
#include <App/taskbar.hpp>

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
    bool isStart() const { return script_.ui.popup == "start"; }
    void toggle();  // opens or closes a popup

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
    void menu(POINT screen);
    void hideForFullscreen();
    void close();  // a popup
    void key(WPARAM);
    bool send(const char* function, std::vector<fp::Arg> args, bool user = false);
    float scale() const { return (float)GetDpiForWindow(hwnd_) / 96.f; }
    POINT position() const;
    HWND owner_, hwnd_ = nullptr;
    Glass glass_;
    std::unique_ptr<HiddenTaskbar> taskbar_;
    Images images_;
    std::string hover_, pressed_;  // ids of buttons
    bool bar_ = false, animating_ = false, tracking_ = false, failed_ = false;
    wchar_t half_ = 0;  // the first part of a character that needs two
    SIZE placed_{};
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
constexpr UINT WM_START_MENU = WM_APP + 10;    // opens a plugin's Start menu; returns 0 if there is none
constexpr UINT WM_WIDGET_BAR = WM_APP + 8;     // from Windows, about the reserved space
