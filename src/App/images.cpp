#include <App/images.hpp>
#include <Core/apps.hpp>
#include <Core/files.hpp>
#include <shobjidl.h>
#include <shlobj.h>
using namespace Gdiplus;

namespace {
constexpr int kIcon = 128;  // enough for a 64 px icon at 200 %

std::unique_ptr<Bitmap> loadFile(const fp::fs::path& dir, const std::string& name) {
    // Only a plain relative path inside the folder: no drive, no other computer, no "..".
    if (name.empty() || name.find_first_of(":\\") != name.npos || name[0] == '/' || name.find("..") != name.npos)
        return nullptr;
    const auto path = dir / fp::wide(name);
    std::error_code ec;
    if (!fp::fs::is_regular_file(path, ec) || fp::fs::file_size(path, ec) > (10u << 20)) return nullptr;
    Bitmap source(path.c_str());
    const int w = (int)source.GetWidth(), h = (int)source.GetHeight();
    if (source.GetLastStatus() != Ok || w < 1 || h < 1 || w > 4096 || h > 4096) return nullptr;
    // A copy, because GDI+ keeps the file open and the plugin could not be removed.
    auto copy = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
    Graphics g(copy.get());
    g.DrawImage(&source, Rect(0, 0, w, h), 0, 0, w, h, UnitPixel);
    return copy;
}

std::unique_ptr<Bitmap> toBitmap(HBITMAP bmp) {
    BITMAP info{};
    GetObjectW(bmp, sizeof info, &info);
    const int w = info.bmWidth, h = info.bmHeight;
    auto out = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
    BitmapData data;
    Rect all(0, 0, w, h);
    if (out->LockBits(&all, ImageLockModeWrite, PixelFormat32bppPARGB, &data) == Ok) {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, bmp, 0, h, data.Scan0, &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        auto* pixels = (DWORD*)data.Scan0;  // some photos come without the transparency filled in
        if (std::none_of(pixels, pixels + w * h, [](DWORD p) { return p >> 24; }))
            std::for_each(pixels, pixels + w * h, [](DWORD& p) { p |= 0xFF000000; });
        // Small icons come with colors that are not multiplied by the transparency: their edges would turn green.
        const auto part = [](DWORD p, int shift) { return p >> shift & 255; };
        if (std::any_of(pixels, pixels + w * h,
                        [&](DWORD p) { return std::max({part(p, 0), part(p, 8), part(p, 16)}) > part(p, 24); }))
            std::for_each(pixels, pixels + w * h, [&](DWORD& p) {
                const DWORD a = part(p, 24);
                DWORD out = a << 24;
                for (int shift : {0, 8, 16}) out |= (part(p, shift) * a + 127) / 255 << shift;
                p = out;
            });
        out->UnlockBits(&data);
    }
    DeleteObject(bmp);
    return out;
}
std::mutex g_shell;  // Windows refuses some of the icons when more threads ask at once

std::unique_ptr<Bitmap> loadIcon(const std::string& target) {
    if (!fp::targetError(target).empty() || target.starts_with("https:") || target.starts_with("ms-settings:"))
        return nullptr;
    std::wstring path = fp::wide(target);
    if (!target.starts_with("shell:")) std::replace(path.begin(), path.end(), L'/', L'\\');
    const std::lock_guard lock(g_shell);
    IShellItemImageFactory* factory = nullptr;
    HBITMAP bmp = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItemImageFactory, (void**)&factory)))
        return nullptr;
    // It can still be busy with another program's request. The next try is usually enough.
    for (int i = 0; i < 20 && !bmp; i++) {
        if (i) Sleep(25);
        factory->GetImage({kIcon, kIcon}, SIIGBF_ICONONLY, &bmp);
    }
    factory->Release();
    return bmp ? toBitmap(bmp) : nullptr;
}
/// `picture`: what is in the file, when Windows can show it; otherwise its icon.
std::unique_ptr<Bitmap> loadPreview(const std::string& path, int size, bool picture) {
    std::wstring p = fp::wide(path);
    std::replace(p.begin(), p.end(), L'/', L'\\');
    IShellItemImageFactory* factory = nullptr;
    HBITMAP bmp = nullptr;
    if (FAILED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_IShellItemImageFactory, (void**)&factory)))
        return nullptr;
    if (picture) factory->GetImage({size, size}, SIIGBF_THUMBNAILONLY, &bmp);
    if (!bmp) {
        const std::lock_guard lock(g_shell);
        for (int i = 0; i < 10 && !bmp; i++) {
            if (i) Sleep(25);
            factory->GetImage({size, size}, SIIGBF_ICONONLY, &bmp);
        }
    }
    factory->Release();
    if (!bmp) return nullptr;
    const auto source = toBitmap(bmp);
    const int w = (int)source->GetWidth(), h = (int)source->GetHeight();
    const float k = std::min((float)size / (float)std::max(w, h), 1.f);
    const int tw = std::max(1, (int)((float)w * k + .5f)), th = std::max(1, (int)((float)h * k + .5f));
    auto out = std::make_unique<Bitmap>(size, size, PixelFormat32bppPARGB);
    ImageAttributes edges;
    edges.SetWrapMode(WrapModeTileFlipXY);
    Graphics g(out.get());
    g.SetInterpolationMode(tw == w && th == h ? InterpolationModeNearestNeighbor : InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(source.get(), Rect((size - tw) / 2, (size - th) / 2, tw, th), 0, 0, w, h, UnitPixel, &edges);
    return out;
}
/// Files of the other types all look the same.
bool looksOwn(const std::string& extension) {
    static const std::set<std::string> own = {
        ".exe",  ".lnk", ".url", ".ico",  ".cur", ".ani",  ".scr",  ".msc",  ".appref-ms", ".png", ".jpg",  ".jpeg",
        ".jfif", ".gif", ".bmp", ".webp", ".tif", ".tiff", ".heic", ".heif", ".avif",      ".svg", ".mp4",  ".mkv",
        ".avi",  ".mov", ".wmv", ".webm", ".m4v", ".pdf",  ".psd",  ".ttf",  ".otf",       ".mp3", ".flac", ".m4a"};
    return own.count(extension) != 0;
}
}  // namespace

Bitmap* Images::file(const std::string& name) {
    auto [it, added] = files_.try_emplace(name);
    if (added) it->second = loadFile(dir_, name);
    return it->second.get();
}
Images::~Images() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}
Bitmap* Images::preview(const std::string& path, int size) {
    if (!files || !fp::pathError(path).empty()) return nullptr;
    const auto dot = path.find_last_of("./\\");
    const std::string extension = dot != path.npos && path[dot] == '.' ? fp::foldText(path.substr(dot)) : "";
    const DWORD attributes = GetFileAttributesW(fp::wide(path).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return nullptr;
    const bool folder = attributes & FILE_ATTRIBUTE_DIRECTORY;
    // Folders with their own icon are marked as read-only or system.
    const bool own = folder ? attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM) || path.size() <= 3
                            : looksOwn(extension);
    const std::string key = (own ? path : folder ? "/" : extension) + "\n" + std::to_string(size);
    const std::lock_guard lock(mutex_);
    auto [it, added] = previews_.try_emplace(key);
    it->second.used = ++clock_;
    if (added) {
        if (!worker_.joinable()) worker_ = std::thread([this] { work(); });
        jobs_.push_front({key, path, size, own && !folder && size >= 40});  // what the user sees now comes first
        wake_.notify_one();
        trim();
        return nullptr;
    }
    return it->second.picture.get();
}
void Images::trim() {
    while (jobs_.size() > 300) {  // scrolled away before they could load
        previews_.erase(jobs_.back().key);
        jobs_.pop_back();
    }
    if (previews_.size() < 1200) return;
    std::erase_if(previews_, [&](auto& p) { return p.second.ready && p.second.used + 600 < clock_; });
}
void Images::work() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
        if (stop_) break;
        const Job job = jobs_.front();
        jobs_.pop_front();
        lock.unlock();
        auto picture = loadPreview(job.path, job.size, job.picture);
        lock.lock();
        if (auto it = previews_.find(job.key); it != previews_.end()) {
            it->second.picture = std::move(picture);
            it->second.ready = true;
        }
        if (!told_.exchange(true)) PostMessageW(hwnd_, message_, 0, 0);
    }
    lock.unlock();
    if (SUCCEEDED(com)) CoUninitialize();
}
Bitmap* Images::app(const std::string& target, int size, bool& missing) {
    auto [it, added] = apps_.try_emplace(target);
    Icon& icon = it->second;
    if (added)  // Windows needs up to 100 ms for one icon
        icon.loading = std::async(std::launch::async, [&icon, target, h = hwnd_, message = message_] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            icon.full = loadIcon(target);
            if (SUCCEEDED(com)) CoUninitialize();
            icon.ready = true;
            if (h) PostMessageW(h, message, 0, 0);
        });
    if (!icon.ready) return nullptr;
    missing = !icon.full;
    if (missing) return nullptr;
    if (icon.sizes.size() > 200) icon.sizes.clear();
    auto& scaled = icon.sizes[size];
    if (!scaled) {
        scaled = std::make_unique<Bitmap>(size, size, PixelFormat32bppPARGB);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        Graphics g(scaled.get());
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.DrawImage(icon.full.get(), Rect(0, 0, size, size), 0, 0, (int)icon.full->GetWidth(),
                    (int)icon.full->GetHeight(), UnitPixel, &edges);
    }
    return scaled.get();
}
