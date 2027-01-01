#include <Core/core.hpp>
#include <Core/theme.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <numbers>

namespace fp {
namespace {
struct Token {
    const char* name;
    Argb dark, light;
};
constexpr Token kTokens[] = {
    {"accent", 0xFF4CC2FF, 0xFF0067C0},        // buttons, switches, links
    {"text", 0xFFF4F4F6, 0xFF1B1B1F},          //
    {"muted", 0xA6FFFFFF, 0x99000000},         // secondary text
    {"background", 0xFF26262B, 0xFFF0F0F3},    // under everything when there is no glass
    {"sidebar", 0x00000000, 0x00000000},       // tint of the glass
    {"panel", 0xA81A1A1F, 0xB8FFFFFF},         // the sheet with the details
    {"group", 0x12FFFFFF, 0x0C000000},         // boxes on the sheet
    {"line", 0x18FFFFFF, 0x18000000},          //
    {"hover", 0x10FFFFFF, 0x0C000000},         //
    {"selected", 0x24FFFFFF, 0x18000000},      //
    {"control", 0x20FFFFFF, 0x14000000},       // plain buttons
    {"code", 0x50000000, 0x0E000000},          //
    {"comment", 0xFF7EC878, 0xFF2E7D32},       //
    {"error", 0xFFFF8A8A, 0xFFC42B1C},         //
    {"widget", 0xD8141828, 0xE6FFFFFF},        // background of a widget
    {"widget2", 0xD8202638, 0xE6F1F3F8},       // the other end of its gradient
    {"widgetBorder", 0x28FFFFFF, 0x1E000000},  //
    {"track", 0x22FFFFFF, 0x1C000000},         // empty part of bars and rings
};
constexpr const char* kBackdrops[] = {"acrylic", "mica", "tabbed", "none"};
/// OKLCH: colors with the same lightness look equally light, which HSL cannot do.
struct Lch {
    double l = 0, c = 0, h = 0;
};
Lch toLch(Argb p) {
    const auto linear = [p](int shift) {
        const double v = (p >> shift & 255) / 255.;
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    const double r = linear(16), g = linear(8), b = linear(0);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    const double a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    const double c = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, std::hypot(a, c), std::atan2(c, a)};
}
Argb fromLch(Lch x, Argb alpha = 255) {
    for (;; x.c *= 0.95) {  // less vivid until a monitor can show it
        const double a = x.c * std::cos(x.h), c = x.c * std::sin(x.h);
        const double l = std::pow(x.l + 0.3963377774 * a + 0.2158037573 * c, 3);
        const double m = std::pow(x.l - 0.1055613458 * a - 0.0638541728 * c, 3);
        const double s = std::pow(x.l - 0.0894841775 * a - 1.2914855480 * c, 3);
        const double rgb[] = {4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
                              -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                              -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s};
        if (x.c > 0.002 && std::any_of(rgb, rgb + 3, [](double v) { return v < -0.001 || v > 1.001; })) continue;
        Argb out = alpha;
        for (double v : rgb) {
            v = std::clamp(v, 0., 1.);
            v = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
            out = out << 8 | (Argb)std::lround(v * 255);
        }
        return out;
    }
}
Theme& active() {
    static Theme t = baseTheme(true);
    return t;
}
}  // namespace

bool parseArgb(std::string_view s, Argb& out) {
    if ((s.size() != 7 && s.size() != 9) || s[0] != '#') return false;
    Argb v = 0;
    auto r = std::from_chars(s.data() + 1, s.data() + s.size(), v, 16);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return false;
    out = s.size() == 7 ? 0xFF000000u | v : v >> 8 | v << 24;
    return true;
}
std::string argbText(Argb c) {
    char s[10];
    std::snprintf(s, sizeof s, "#%08X", (unsigned)(c << 8 | c >> 24));
    return s;
}
Argb mix(Argb a, Argb b, double t) {
    t = std::isfinite(t) ? std::clamp(t, 0.0, 1.0) : 0;
    Argb out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        double x = a >> shift & 255, y = b >> shift & 255;
        out |= (Argb)std::lround(x + (y - x) * t) << shift;
    }
    return out;
}

const std::vector<std::string>& themeColors() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (auto& t : kTokens) v.push_back(t.name);
        return v;
    }();
    return names;
}
Theme baseTheme(bool dark) {
    Theme t;
    t.id = t.name = dark ? "dark" : "light";
    t.dark = dark;
    for (auto& k : kTokens) t.colors[k.name] = dark ? k.dark : k.light;
    return t;
}
Argb Theme::color(std::string_view name) const {
    auto it = colors.find(name);
    return it == colors.end() ? 0 : it->second;
}
Argb Theme::resolve(std::string_view s, Argb fallback) const {
    Argb c = 0;
    if (parseArgb(s, c)) return c;
    const auto slash = s.find('/');
    auto it = colors.find(s.substr(0, slash));
    if (it == colors.end()) return fallback;
    c = it->second;
    if (slash == s.npos) return c;
    int percent = 0;
    auto rest = s.substr(slash + 1);
    auto r = std::from_chars(rest.data(), rest.data() + rest.size(), percent);
    if (rest.empty() || r.ec != std::errc() || r.ptr != rest.data() + rest.size() || percent < 0 || percent > 100)
        return fallback;
    return (c & 0xFFFFFF) | (c >> 24) * percent / 100 << 24;
}
std::string Theme::json() const {
    std::string s = "{\n  \"name\": " + jsonText(name) + ",\n  \"author\": " + jsonText(author) + ",\n  \"base\": \"" +
                    (dark ? "dark" : "light") + "\",\n  \"backdrop\": " + jsonText(backdrop) +
                    ",\n  \"radius\": " + std::to_string(radius) + ",\n  \"font\": " + jsonText(font) +
                    ",\n  \"mono\": " + jsonText(mono) + ",\n  \"colors\": {\n";
    for (auto& k : themeColors())
        s += "    " + jsonText(k) + ": " +
             (k == "accent" && systemAccent ? "\"system\"" : jsonText(argbText(color(k)))) +
             (k == themeColors().back() ? "\n" : ",\n");
    return s + "  }\n}\n";
}

Theme loadTheme(const fs::path& file) {
    const Json j = Json::parse(readText(file, 64 << 10));
    auto* o = std::get_if<Json::Obj>(&j.v);
    if (!o) throw std::runtime_error("a theme must be an object");
    static constexpr const char* known[] = {"name", "author", "base", "backdrop", "radius", "font", "mono", "colors"};
    for (auto& [k, v] : *o)
        if (std::find(std::begin(known), std::end(known), k) == std::end(known))
            throw std::runtime_error("unknown item " + k);
    auto text = [&](const char* k, std::string fallback) {
        auto it = o->find(k);
        if (it == o->end()) return fallback;
        auto* s = std::get_if<std::string>(&it->second.v);
        if (!s || s->empty() || s->size() > 60) throw std::runtime_error(std::string("invalid ") + k);
        return *s;
    };
    const auto base = text("base", "dark");
    if (base != "dark" && base != "light") throw std::runtime_error("base must be dark or light");
    Theme t = baseTheme(base == "dark");
    t.id = utf8(file.stem().wstring());
    if (!validId(t.id))
        throw std::runtime_error("the file name may contain only lowercase letters, digits and hyphens");
    t.name = text("name", t.id);
    t.author = text("author", "");
    t.font = text("font", t.font);
    t.mono = text("mono", t.mono);
    t.backdrop = text("backdrop", t.backdrop);
    if (std::find(std::begin(kBackdrops), std::end(kBackdrops), t.backdrop) == std::end(kBackdrops))
        throw std::runtime_error("backdrop must be acrylic, mica, tabbed or none");
    if (auto it = o->find("radius"); it != o->end()) {
        auto* d = std::get_if<double>(&it->second.v);
        if (!d || *d < 0 || *d > 32) throw std::runtime_error("radius must be 0 to 32");
        t.radius = (int)*d;
    }
    if (auto it = o->find("colors"); it != o->end()) {
        auto* colors = std::get_if<Json::Obj>(&it->second.v);
        if (!colors) throw std::runtime_error("colors must be an object");
        for (auto& [k, v] : *colors) {
            auto at = t.colors.find(k);
            if (at == t.colors.end()) throw std::runtime_error("unknown color " + k);
            auto* s = std::get_if<std::string>(&v.v);
            const bool system = k == "accent" && s && *s == "system";
            if (!system && (!s || !parseArgb(*s, at->second)))
                throw std::runtime_error("color " + k + " must be #RRGGBB or #RRGGBBAA");
            if (k == "accent") t.systemAccent = system;
        }
    }
    return t;
}

Argb mainColor(const std::vector<Argb>& pixels) {
    constexpr int kBins = 36;
    struct Bin {
        double weight = 0, l = 0, x = 0, y = 0;
    } bins[kBins];
    double light = 0, vivid = 0;
    for (Argb p : pixels) {
        const Lch c = toLch(p);
        light += c.l;
        if (c.c < 0.03 || c.l < 0.12) continue;  // greys, and darkness where the color cannot be seen
        vivid += 1;
        auto& b = bins[(int)((c.h / std::numbers::pi + 1) / 2 * kBins) % kBins];
        b.weight += c.c;
        b.l += c.l * c.c;
        b.x += std::cos(c.h) * c.c * c.c;
        b.y += std::sin(c.h) * c.c * c.c;
    }
    if (pixels.empty()) return 0xFF808080;
    if (vivid < (double)pixels.size() * 0.02) return fromLch({light / (double)pixels.size(), 0, 0});
    const auto around = [&](int i) {  // with the neighbours, a color does not end at the edge of a bin
        Bin sum;
        for (int k : {i + kBins - 1, i, i + 1}) {
            const auto& b = bins[k % kBins];
            sum.weight += b.weight, sum.l += b.l, sum.x += b.x, sum.y += b.y;
        }
        return sum;
    };
    Bin best;
    for (int i = 0; i < kBins; i++)
        if (const Bin b = around(i); b.weight > best.weight) best = b;
    return fromLch({best.l / best.weight, std::hypot(best.x, best.y) / best.weight, std::atan2(best.y, best.x)});
}
Theme tinted(Theme t, Argb color) {
    const Lch seed = toLch(color);
    const bool grey = seed.c < 0.02;
    const double strength = grey ? 0 : std::min(1., seed.c / 0.08);
    // the lightness is always the same, so the text can be read with every picture
    const auto set = [&](const char* name, double l, double c, Argb alpha) {
        t.colors[name] = fromLch({l, c * strength, seed.h}, alpha);
    };
    const auto keep = [&](const char* name) { return t.color(name) >> 24; };
    const double vivid = grey ? 0 : std::clamp(seed.c, 0.09, 0.16);
    t.systemAccent = false;
    t.colors["accent"] = fromLch({t.dark ? 0.77 : 0.5, vivid, seed.h});
    t.colors["track"] = (t.color("accent") & 0xFFFFFF) | 0x2A000000;
    if (t.dark) {
        set("text", 0.965, 0.01, 255);
        set("muted", 0.93, 0.02, 0xA6);
        set("background", 0.21, 0.035, 255);
        set("sidebar", 0.28, 0.06, 0x66);
        set("panel", 0.18, 0.03, keep("panel"));
        set("widget", 0.21, 0.04, keep("widget"));
        set("widget2", 0.29, 0.06, keep("widget2"));
    } else {
        set("text", 0.22, 0.03, 255);
        set("muted", 0.3, 0.04, 0xB0);
        set("background", 0.95, 0.02, 255);
        set("sidebar", 0.92, 0.04, 0x66);
        set("panel", 0.985, 0.008, keep("panel"));
        set("widget", 0.965, 0.018, keep("widget"));
        set("widget2", 0.925, 0.035, keep("widget2"));
    }
    return t;
}

const Theme& currentTheme() { return active(); }
void setCurrentTheme(Theme t) { active() = std::move(t); }

Themes::Themes(fs::path builtin, fs::path data) : builtin_(std::move(builtin)), data_(std::move(data)) {
    fs::create_directories(folder());
    std::ifstream f(data_ / "theme.txt");
    if (std::string s; std::getline(f, s) && validId(s)) id = s;
    scan();
}
std::string Themes::fingerprint() const {
    std::string s;
    std::error_code ec;
    for (auto& f : fs::directory_iterator(folder(), ec))
        s += utf8(f.path().filename().wstring()) + '|' + std::to_string(f.file_size(ec)) + '|' +
             std::to_string(f.last_write_time(ec).time_since_epoch().count()) + '\n';
    return s;
}
bool Themes::changed() const { return fingerprint() != seen_; }
void Themes::scan() {
    seen_ = fingerprint();  // first, so that a change during the scan is seen the next time
    all.clear();
    problems.clear();
    for (bool own : {false, true}) {
        std::error_code ec;
        for (auto& f : fs::directory_iterator(own ? folder() : builtin_, ec)) {
            if (!f.is_regular_file(ec) || f.path().extension() != ".json") continue;
            try {
                auto t = loadTheme(f.path());
                t.builtin = !own;
                all[t.id] = t;
            } catch (const std::exception& e) {
                problems.push_back(utf8(f.path().filename().wstring()) + ": " + e.what());
            }
        }
    }
}
const Theme* Themes::chosen() const {
    auto it = all.find(id);
    return it == all.end() ? nullptr : &it->second;
}
void Themes::choose(const std::string& next) {
    if (!all.count(next)) throw std::runtime_error("the theme does not exist");
    id = next;
    std::ofstream(data_ / "theme.txt", std::ios::trunc) << id << '\n';
}
fs::path Themes::copy(const Theme& from) {
    std::string next = "my-theme";
    for (int i = 2; all.count(next) || fs::exists(folder() / (next + ".json")); i++)
        next = "my-theme-" + std::to_string(i);
    Theme t = from;
    t.name = tr("My theme") + (next == "my-theme" ? "" : " " + next.substr(9));
    t.author.clear();
    auto text = t.json();
    if (auto at = text.find("  \"author\": \"\",\n"); at != text.npos) text.erase(at, 16);
    const auto file = folder() / (next + ".json");
    {
        std::ofstream f(file, std::ios::binary);
        f << text;
        if (!f) throw std::runtime_error("the theme cannot be saved");
    }
    scan();
    choose(next);
    return file;
}
}  // namespace fp
