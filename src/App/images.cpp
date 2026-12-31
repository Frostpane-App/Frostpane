#include <App/images.hpp>
#include <Core/apps.hpp>
#include <shobjidl.h>
#include <shlobj.h>
#include <mutex>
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

std::unique_ptr<Bitmap> loadIcon(const std::string& target) {
    if (!fp::targetError(target).empty() || target.starts_with("https:") || target.starts_with("ms-settings:"))
        return nullptr;
    std::wstring path = fp::wide(target);
    if (!target.starts_with("shell:")) std::replace(path.begin(), path.end(), L'/', L'\\');
    static std::mutex one;  // Windows refuses some of the icons when more threads ask at once
    const std::lock_guard lock(one);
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
    if (!bmp) return nullptr;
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
        out->UnlockBits(&data);
    }
    DeleteObject(bmp);
    return out;
}
}  // namespace

Bitmap* Images::file(const std::string& name) {
    auto [it, added] = files_.try_emplace(name);
    if (added) it->second = loadFile(dir_, name);
    return it->second.get();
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
