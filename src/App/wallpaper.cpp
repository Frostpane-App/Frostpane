#include <App/gfx.hpp>
#include <App/wallpaper.hpp>
#include <shlobj.h>
#include <shlwapi.h>
#include <vector>
using namespace Gdiplus;

namespace {
constexpr int kSide = 96;  // enough to know the colors

std::wstring stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return L"";
    return path + L'|' + std::to_wstring(d.ftLastWriteTime.dwHighDateTime) + L'|' +
           std::to_wstring(d.ftLastWriteTime.dwLowDateTime) + L'\n';
}
/// The picture as Windows has prepared it for the desktop. In a slideshow it is the one on the screen.
std::wstring prepared() {
    wchar_t p[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, p))) return L"";
    return std::wstring(p) + L"\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
}
std::optional<fp::Argb> read(const std::wstring& path) {
    std::string bytes;
    try {
        bytes = fp::readBytes(path, 64u << 20);  // a copy, GDI+ would keep the file open
    } catch (const std::exception&) {
        return {};
    }
    IStream* stream = SHCreateMemStream((const BYTE*)bytes.data(), (UINT)bytes.size());
    if (!stream) return {};
    std::optional<fp::Argb> out;
    {
        Bitmap source(stream), small(kSide, kSide, PixelFormat32bppARGB);
        Graphics g(&small);
        BitmapData data;
        const Rect all(0, 0, kSide, kSide);
        if (source.GetLastStatus() == Ok && g.DrawImage(&source, all) == Ok &&
            small.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &data) == Ok) {
            std::vector<fp::Argb> pixels;
            for (int y = 0; y < kSide; y++) {
                const auto* row = (const fp::Argb*)((const BYTE*)data.Scan0 + y * data.Stride);
                pixels.insert(pixels.end(), row, row + kSide);
            }
            small.UnlockBits(&data);
            out = fp::mainColor(pixels);
        }
    }
    stream->Release();
    return out;
}
}  // namespace

bool Wallpaper::refresh() {
    wchar_t path[1024] = L"";
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, 1024, path, 0);
    const std::wstring ready = *path ? prepared() : L"";  // it stays there even after a plain color was chosen
    const std::wstring now = *path ? path + (L'\n' + stamp(path)) + stamp(ready) : L"none";
    if (now == seen_) return false;
    seen_ = now;
    color_.reset();
    if (*path) color_ = read(ready);
    if (*path && !color_) color_ = read(path);
    return true;
}
