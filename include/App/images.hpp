#pragma once
#include <App/gfx.hpp>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <thread>

/// Pictures of one plugin: its own files and the icons of programs. Loaded once, kept until the plugin ends.
class Images {
public:
    explicit Images(fp::fs::path dir) : dir_(std::move(dir)) {}
    ~Images();
    /// This window gets the message when an icon is ready.
    void notify(HWND h, UINT message) { hwnd_ = h, message_ = message; }
    void redrawn() { told_ = false; }
    /// A .png or .jpg in the plugin's folder; null when it is missing or broken.
    Gdiplus::Bitmap* file(const std::string& name);
    /// The icon of what apps.open() could open, exactly `size` pixels large. Null while it is loading.
    /// `missing` is set when there is none.
    Gdiplus::Bitmap* app(const std::string& target, int size, bool& missing);
    /// A small picture of a file, or its icon, inside a square of `size` pixels. Null while it is loading.
    Gdiplus::Bitmap* preview(const std::string& path, int size);
    bool files = false;  // the plugin may see files

private:
    struct Preview {
        std::unique_ptr<Gdiplus::Bitmap> picture;
        unsigned used = 0;  // the higher, the later
        bool ready = false;
    };
    struct Job {
        std::string key, path;
        int size;
        bool picture;
    };
    void work();  // the thread that loads the previews
    void trim();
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
    std::mutex mutex_;  // guards everything below
    std::condition_variable wake_;
    std::map<std::string, Preview> previews_;
    std::deque<Job> jobs_;
    unsigned clock_ = 0;
    bool stop_ = false;
    std::atomic<bool> told_ = false;  // a message is on its way, one is enough for more pictures
    std::thread worker_;
};
