#include <Core/core.hpp>
#include <Core/theme.hpp>
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>

namespace fp {
namespace {
std::string trim(std::string_view s) {
    auto a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == s.npos ? "" : std::string(s.substr(a, b - a + 1));
}
}  // namespace

bool validId(std::string_view id) {
    return !id.empty() && id.size() <= 40 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == id.npos;
}

Manifest loadManifest(const fs::path& dir) {
    for (auto f : {"README.md", "LICENSE", "src/main.lua"})
        if (!fs::is_regular_file(dir / f)) throw std::runtime_error(std::string("missing file ") + f);
    Json j = Json::parse(readText(dir / "manifest.json"));
    auto* o = std::get_if<Json::Obj>(&j.v);
    if (!o) throw std::runtime_error("manifest.json must be an object");
    auto text = [&](const char* k) {
        auto it = o->find(k);
        auto* s = it == o->end() ? nullptr : std::get_if<std::string>(&it->second.v);
        if (!s || s->empty()) throw std::runtime_error(std::string("manifest.json: missing ") + k);
        return *s;
    };
    Manifest m;
    m.id = text("id");
    m.name = text("name");
    m.version = text("version");
    m.author = text("author");
    m.description = text("description");
    const auto phrases = loadPhrases(dir / "lang");
    for (auto* s : {&m.name, &m.description})
        if (auto it = phrases.find(*s); it != phrases.end()) *s = it->second;
    if (!validId(m.id) || wide(m.id) != dir.filename().wstring())
        throw std::runtime_error("id must match the folder name (lowercase letters, digits, hyphen)");
    if (auto it = o->find("permissions"); it != o->end()) {
        auto* a = std::get_if<Json::Arr>(&it->second.v);
        if (!a) throw std::runtime_error("permissions must be a list");
        for (auto& p : *a) {
            auto* s = std::get_if<std::string>(&p.v);
            if (!s || (*s != "system" && *s != "apps" && *s != "taskbar" && *s != "power" && *s != "files" &&
                       *s != "status" && *s != "settings"))
                throw std::runtime_error("unknown permission");
            m.permissions.insert(*s);
        }
    }
    auto optional = [&](const char* k, std::string& out, size_t size, const char* chars) {
        auto it = o->find(k);
        if (it == o->end()) return;
        auto* s = std::get_if<std::string>(&it->second.v);
        if (!s || s->size() != size || s->find_first_not_of(chars) != s->npos)
            throw std::runtime_error(std::string("manifest.json: invalid ") + k);
        out = *s;
    };
    optional("icon", m.icon, 4, "0123456789abcdefABCDEF");
    optional("color", m.color, 7, "#0123456789abcdefABCDEF");
    if (auto it = o->find("interval"); it != o->end()) {
        auto* d = std::get_if<double>(&it->second.v);
        if (!d || *d < 16 || *d > 3600000) throw std::runtime_error("interval must be 16 to 3600000 ms");
        m.interval = (int)*d;
    }
    return m;
}

double Element::num(const char* key, double fallback) const {
    auto it = props.find(key);
    if (it == props.end()) return fallback;
    double d = fallback;
    std::from_chars(it->second.data(), it->second.data() + it->second.size(), d);
    return std::isfinite(d) ? d : fallback;
}
std::string Element::str(const char* key, const char* fallback) const {
    auto it = props.find(key);
    return it == props.end() ? fallback : it->second;
}
Bounds boundsOf(const Element& e) {
    const double size = e.num("size", e.type == "text" ? 16 : e.type == "icon" ? 48 : 60);
    Bounds b{e.num("x", 0), e.num("y", 0), e.num("width", 100), e.num("height", 20)};
    if (e.type == "text") b.height = size * 1.4;
    if (e.type == "ring" || e.type == "icon") b.width = b.height = size;
    return b;
}
const Element* UiDoc::at(double x, double y) const {
    for (auto e = elements.rbegin(); e != elements.rend(); ++e) {
        if (e->str("button") != "true" || e->str("visible") == "false") continue;
        const auto b = boundsOf(*e);
        if (x >= b.x && y >= b.y && x < b.x + b.width && y < b.y + b.height) return &*e;
    }
    return nullptr;
}
void UiDoc::set(Element& e, const std::string& prop, std::string value) {
    auto [it, added] = e.props.try_emplace(prop);
    if (!added && it->second == value) return;
    it->second = std::move(value);
    dirty = true;
}
bool UiDoc::step(double now) {
    auto number = [](const std::string& s, double& d) {
        auto r = std::from_chars(s.data(), s.data() + s.size(), d);
        return r.ec == std::errc() && r.ptr == s.data() + s.size() && std::isfinite(d);
    };
    const bool running = !tweens.empty();
    std::erase_if(tweens, [&](const Tween& t) {
        Element* e = find(t.id);
        if (!e) return true;
        const double part = t.ms > 0 ? std::clamp((now - t.start) / t.ms, 0.0, 1.0) : 1;
        if (part >= 1) {
            set(*e, t.prop, t.to);
            return true;
        }
        const double k = 1 - std::pow(1 - part, 3);  // fast start, soft end
        double a = 0, b = 0;
        if (number(t.from, a) && number(t.to, b)) {
            char out[32];
            auto r = std::to_chars(out, out + sizeof out, a + (b - a) * k, std::chars_format::fixed, 2);
            set(*e, t.prop, r.ec == std::errc() ? std::string(out, r.ptr) : t.to);
        } else {
            const auto& theme = currentTheme();
            set(*e, t.prop, argbText(mix(theme.resolve(t.from, 0), theme.resolve(t.to, 0), k)));
        }
        return false;
    });
    return running;
}
double nowMs() {
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return 1000.0 * (double)t.QuadPart / (double)f.QuadPart;
}
Element* UiDoc::find(std::string_view id) {
    for (auto& e : elements)
        if (e.id == id) return &e;
    return nullptr;
}

std::vector<Block> parseMarkdown(std::string_view text) {
    std::vector<Block> out;
    std::istringstream in{std::string(text)};
    std::string line, para;
    bool code = false;
    auto flush = [&] {
        if (!para.empty()) out.push_back({Block::Paragraph, 0, para});
        para.clear();
    };
    while (std::getline(in, line)) {
        if (line.starts_with("```")) {
            flush();
            code = !code;
            if (code) out.push_back({Block::Code, 0, ""});
            continue;
        }
        if (code) {
            out.back().text += line + "\n";
            continue;
        }
        auto t = trim(line);
        size_t h = t.find_first_not_of('#');
        if (t.empty())
            flush();
        else if (h != t.npos && h > 0 && h <= 6 && t[h] == ' ') {
            flush();
            out.push_back({Block::Heading, (int)h, trim(t.substr(h))});
        } else if (t == "---" || t == "***") {
            flush();
            out.push_back({Block::Rule, 0, ""});
        } else if (t.starts_with("- ") || t.starts_with("* ")) {
            flush();
            out.push_back({Block::Item, 0, trim(t.substr(2))});
        } else if (para.empty() && !out.empty() && out.back().kind == Block::Item && line[0] == ' ')
            out.back().text += " " + t;
        else
            para += (para.empty() ? "" : " ") + t;
    }
    flush();
    return out;
}
}  // namespace fp
