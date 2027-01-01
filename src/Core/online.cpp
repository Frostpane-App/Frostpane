#include <Core/online.hpp>
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <fstream>

namespace fp {
namespace {
constexpr size_t kMostFiles = 100, kPluginLimit = 5u << 20, kThemeLimit = 64u << 10;

const Json* get(const Json::Obj& o, const char* key) {
    auto it = o.find(key);
    return it == o.end() ? nullptr : &it->second;
}
std::string text(const Json::Obj& o, const char* key, size_t most = 300) {
    const Json* j = get(o, key);
    const auto* s = j ? std::get_if<std::string>(&j->v) : nullptr;
    if (!s || s->empty() || s->size() > most) throw std::runtime_error(std::string("store: missing ") + key);
    return *s;
}
/// Names like src/main.lua: nothing that could leave the folder or mean a device.
bool safePath(const std::string& p) {
    if (p.empty() || p.size() > 120) return false;
    for (size_t i = 0; i <= p.size();) {
        const size_t end = std::min(p.find('/', i), p.size());
        const auto part = p.substr(i, end - i);
        if (part.empty() || part.front() == '.' || part.back() == '.') return false;
        if (part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != part.npos)
            return false;
        auto stem = part.substr(0, part.find('.'));
        std::transform(stem.begin(), stem.end(), stem.begin(), [](unsigned char c) { return (char)toupper(c); });
        for (auto d : {"CON", "PRN", "AUX", "NUL"})
            if (stem == d) return false;
        if (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT"))) return false;
        i = end + 1;
    }
    return true;
}
/// Only what a plugin can use: no programs, not even unused ones.
bool knownType(const std::string& p) {
    if (p == "LICENSE") return true;
    for (auto e : {".lua", ".json", ".md", ".png", ".jpg"})
        if (p.ends_with(e)) return true;
    return false;
}
OnlineFile file(const Json::Obj& o) {
    OnlineFile f{text(o, "path"), text(o, "sha256")};
    const Json* size = get(o, "size");
    const auto* n = size ? std::get_if<double>(&size->v) : nullptr;
    if (!n || !(*n >= 0 && *n <= (double)kPluginLimit) || !safePath(f.path) || !knownType(f.path) ||
        f.sha256.size() != 64)
        throw std::runtime_error("store: invalid file");
    f.size = (size_t)*n;
    return f;
}
OnlinePlugin plugin(const Json::Obj& o) {
    OnlinePlugin p;
    auto& m = p.manifest;
    m.id = text(o, "id");
    m.name = text(o, "name");
    m.version = text(o, "version", 30);
    m.author = text(o, "author");
    m.description = text(o, "description");
    if (!validId(m.id)) throw std::runtime_error("store: invalid id");
    if (const Json* j = get(o, "icon"))
        if (auto* s = std::get_if<std::string>(&j->v);
            s && s->size() == 4 && s->find_first_not_of("0123456789abcdefABCDEF") == s->npos)
            m.icon = *s;
    if (const Json* j = get(o, "color"))
        if (auto* s = std::get_if<std::string>(&j->v);
            s && s->size() == 7 && s->find_first_not_of("#0123456789abcdefABCDEF") == s->npos)
            m.color = *s;
    if (const Json* j = get(o, "permissions"))
        if (auto* a = std::get_if<Json::Arr>(&j->v))
            for (auto& x : *a)
                if (auto* s = std::get_if<std::string>(&x.v)) m.permissions.insert(*s);
    if (const Json* j = get(o, "translations"))
        if (auto* all = std::get_if<Json::Obj>(&j->v))
            if (const Json* mine = get(*all, language().c_str()))
                if (auto* t = std::get_if<Json::Obj>(&mine->v)) {
                    if (get(*t, "name")) m.name = text(*t, "name");
                    if (get(*t, "description")) m.description = text(*t, "description");
                }
    const Json* files = get(o, "files");
    const auto* list = files ? std::get_if<Json::Arr>(&files->v) : nullptr;
    if (!list || list->empty() || list->size() > kMostFiles) throw std::runtime_error("store: invalid files");
    size_t total = 0;
    for (auto& f : *list) {
        auto* fo = std::get_if<Json::Obj>(&f.v);
        if (!fo) throw std::runtime_error("store: invalid files");
        p.files.push_back(file(*fo));
        total += p.files.back().size;
    }
    if (total > kPluginLimit) throw std::runtime_error("store: the plugin is too large");
    return p;
}
template <class F>
void each(const Json::Obj& o, const char* key, F f) {
    const Json* j = get(o, key);
    const auto* list = j ? std::get_if<Json::Arr>(&j->v) : nullptr;
    if (!list) return;
    for (auto& item : *list)
        if (auto* x = std::get_if<Json::Obj>(&item.v)) try {
                f(*x);
            } catch (const std::exception&) {  // the others still work
            }
}
std::string fetchFile(const OnlineFile& f, const std::string& path, const Fetch& fetch) {
    std::string data = fetch(path, f.size + 1);
    if (data.size() != f.size || sha256(data) != f.sha256)
        throw std::runtime_error("a file in the store has just changed, try it again in a few minutes");
    return data;
}
}  // namespace

std::string sha256(std::string_view data) {
    unsigned char hash[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), hash, sizeof hash))
        throw std::runtime_error("SHA-256 failed");
    std::string out;
    for (auto b : hash)
        for (int v : {b >> 4, b & 15}) out += "0123456789abcdef"[v];
    return out;
}
bool newerVersion(const std::string& a, const std::string& b) {
    const auto next = [](const std::string& s, size_t& i) {
        long n = 0;
        while (i < s.size() && isdigit((unsigned char)s[i])) n = std::min(n * 10 + (s[i++] - '0'), 100000000l);
        while (i < s.size() && !isdigit((unsigned char)s[i])) i++;
        return n;
    };
    for (size_t i = 0, k = 0; i < a.size() || k < b.size();)
        if (const long x = next(a, i), y = next(b, k); x != y) return y > x;
    return false;
}
OnlineIndex parseIndex(std::string_view json) {
    const Json j = Json::parse(json);
    const auto* o = std::get_if<Json::Obj>(&j.v);
    const Json* format = o ? get(*o, "format") : nullptr;
    const auto* number = format ? std::get_if<double>(&format->v) : nullptr;
    if (!number || *number != 1) throw std::runtime_error("the store needs a newer Frostpane");
    OnlineIndex out;
    each(*o, "plugins", [&](const Json::Obj& x) {
        auto p = plugin(x);
        const auto id = p.manifest.id;
        out.plugins.emplace(id, std::move(p));
    });
    each(*o, "themes", [&](const Json::Obj& x) {
        OnlineTheme t{text(x, "id"), text(x, "name", 60), text(x, "author"), file(x)};
        if (validId(t.id) && t.file.size <= kThemeLimit && t.file.path == t.id + ".json")
            out.themes.emplace(t.id, std::move(t));
    });
    return out;
}
void downloadPlugin(const OnlinePlugin& p, const Fetch& fetch, const fs::path& folder) {
    const auto& id = p.manifest.id;
    const auto to = folder / wide(id), tmp = folder / wide(".new-" + id) / wide(id);
    fs::remove_all(tmp.parent_path());
    for (auto& f : p.files) {
        std::string data;
        std::error_code ec;
        if (fs::file_size(to / wide(f.path), ec) == f.size && !ec) data = readBytes(to / wide(f.path), f.size + 1);
        if (data.size() != f.size || sha256(data) != f.sha256)
            data = fetchFile(f, "plugins/" + id + "/" + f.path, fetch);
        const auto path = tmp / wide(f.path);
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(data.data(), (std::streamsize)data.size());
        if (!out.flush()) throw std::runtime_error("the file cannot be saved");
    }
    // What the user has read about the plugin must be what gets installed.
    const Manifest m = loadManifest(tmp);
    if (m.version != p.manifest.version || m.permissions != p.manifest.permissions)
        throw std::runtime_error("the plugin does not match its description in the store");
    fs::remove_all(to);
    fs::rename(tmp, to);
    fs::remove_all(tmp.parent_path());
}
std::string downloadTheme(const OnlineTheme& t, const Fetch& fetch) {
    return fetchFile(t.file, "themes/" + t.file.path, fetch);
}
}  // namespace fp
