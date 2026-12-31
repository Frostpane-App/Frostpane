#pragma once
#include <App/gfx.hpp>
#include <atomic>
#include <future>
#include <map>

/// Pictures of one plugin: its own files and the icons of programs. Loaded once, kept until the plugin ends.
class Images {
public:
    explicit Images(fp::fs::path dir) : dir_(std::move(dir)) {}
    /// This window gets the message when an icon is ready.
    void notify(HWND h, UINT message) { hwnd_ = h, message_ = message; }
    /// A .png or .jpg in the plugin's folder; null when it is missing or broken.
    Gdiplus::Bitmap* file(const std::string& name);
    /// The icon of what apps.open() could open, exactly `size` pixels large. Null while it is loading.
    /// `missing` is set when there is none.
    Gdiplus::Bitmap* app(const std::string& target, int size, bool& missing);

private:
    struct Icon {
        std::unique_ptr<Gdiplus::Bitmap> full;
        std::map<int, std::unique_ptr<Gdiplus::Bitmap>> sizes;  // scaling is too slow for every frame
        std::atomic<bool> ready = false;
        std::future<void> loading;  // last: its destructor waits for the thread that writes the others
    };
    fp::fs::path dir_;
    HWND hwnd_ = nullptr;
    UINT message_ = 0;
    std::map<std::string, std::unique_ptr<Gdiplus::Bitmap>> files_;
    std::map<std::string, Icon> apps_;
};
