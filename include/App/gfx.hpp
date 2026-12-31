#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <algorithm>
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>
#include <Core/core.hpp>
#include <Core/theme.hpp>
#include <memory>
#include <string>

inline void roundPath(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    r = std::max(0.f, std::min(r, std::min(w, h) / 2));
    if (r < 0.5f) {
        p.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
inline Gdiplus::Color parseColor(const std::string& s, Gdiplus::ARGB fallback) {
    fp::Argb c = fallback;
    fp::parseArgb(s, c);
    return Gdiplus::Color(c);
}
/// Also understands the names of the theme colours, e.g. "accent" or "accent/40".
inline Gdiplus::Color themeColor(const std::string& s, Gdiplus::ARGB fallback) {
    return Gdiplus::Color((Gdiplus::ARGB)fp::currentTheme().resolve(s, fallback));
}
/// Fonts have their light and semibold cuts as separate families; without them the regular one is used.
inline std::unique_ptr<Gdiplus::Font> makeFont(const std::wstring& family, float size, int weight) {
    const wchar_t* cut = weight < 350 ? L" Light" : weight >= 550 ? L" Semibold" : L"";
    std::wstring name = family + cut;
    int style = Gdiplus::FontStyleRegular;
    if (*cut && !Gdiplus::FontFamily(name.c_str()).IsAvailable()) {
        name = family;
        if (weight >= 550) style = Gdiplus::FontStyleBold;
    }
    if (!Gdiplus::FontFamily(name.c_str()).IsAvailable()) name = L"Segoe UI";
    return std::make_unique<Gdiplus::Font>(name.c_str(), size, style, Gdiplus::UnitPixel);
}
