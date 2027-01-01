#pragma once
#include <Core/theme.hpp>
#include <optional>

/// The main color of the picture on the desktop. Reads it again only after the picture has changed.
class Wallpaper {
public:
    /// True when the picture has changed since the last call.
    bool refresh();
    /// Empty when there is no picture, only a plain color.
    std::optional<fp::Argb> color() const { return color_; }

private:
    std::wstring seen_;  // path and time of the last change
    std::optional<fp::Argb> color_;
};
