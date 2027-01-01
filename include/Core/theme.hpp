#pragma once
// Themes: one JSON file each, shared by the store window and by the plugins (docs/theme.md).
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace fp {
using Argb = std::uint32_t;  // 0xAARRGGBB

/// "#RRGGBB" or "#RRGGBBAA"; false when it is neither.
bool parseArgb(std::string_view, Argb& out);
std::string argbText(Argb);  // "#RRGGBBAA"
Argb mix(Argb a, Argb b, double t);

struct Theme {
    std::string id, name, author;
    bool dark = true, systemAccent = true, builtin = true;
    std::string backdrop = "acrylic";  // acrylic, mica, tabbed, none
    std::string font = "Segoe UI", mono = "Consolas";
    int radius = 12;
    std::map<std::string, Argb, std::less<>> colors;  // always has every name from themeColors()

    Argb color(std::string_view name) const;
    /// "#RRGGBB", "#RRGGBBAA", "accent" or "accent/40" (40 % of its opacity).
    Argb resolve(std::string_view text, Argb fallback) const;
    std::string json() const;
};
const std::vector<std::string>& themeColors();
Theme baseTheme(bool dark);
/// Throws std::runtime_error with a readable reason.
Theme loadTheme(const std::filesystem::path& file);

/// The color a picture is remembered by: the most common one among the vivid ones, or a grey when there are none.
Argb mainColor(const std::vector<Argb>& pixels);
/// The same theme (light or dark, glass, roundness, fonts) in shades of this color.
Theme tinted(Theme, Argb color);

/// The theme in use. Scripts and widgets read it, the store window sets it.
const Theme& currentTheme();
void setCurrentTheme(Theme);

/// Themes shipped with the app and the user's own ones, which win when the ids are equal.
class Themes {
public:
    Themes(std::filesystem::path builtin, std::filesystem::path data);
    void scan();
    bool changed() const;  // the user's files differ from the last scan
    void choose(const std::string& id);
    /// Saves an editable copy among the user's themes and chooses it.
    std::filesystem::path copy(const Theme&);
    const Theme* chosen() const;  // nullptr when its file is missing or broken
    std::filesystem::path folder() const { return data_ / "themes"; }
    std::map<std::string, Theme> all;
    std::vector<std::string> problems;
    std::string id = "frost";

private:
    std::string fingerprint() const;
    std::filesystem::path builtin_, data_;
    std::string seen_;
};
}  // namespace fp
