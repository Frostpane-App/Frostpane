#include <Core/core.hpp>
#include <fstream>
#include <sstream>

namespace fp {
Manager::Manager(fs::path catalog, fs::path data) : catalog_(std::move(catalog)), data_(std::move(data)) {
    fs::create_directories(data_ / "installed");
    std::ifstream f(data_ / "state.txt");
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string id;
        State s;
        if (in >> id >> s.enabled >> s.placed >> s.x >> s.y && validId(id) && fs::is_directory(installedDir(id)))
            states[id] = s;
    }
    scan();
}
fs::path Manager::installedDir(const std::string& id) const {
    if (!validId(id)) throw std::runtime_error("invalid id");
    return data_ / "installed" / wide(id);
}
fs::path Manager::dirOf(const std::string& id) const { return installed(id) ? installedDir(id) : catalog_ / wide(id); }
fs::path Manager::settingsOf(const std::string& id) const {
    if (!validId(id)) throw std::runtime_error("invalid id");
    return data_ / "settings" / wide(id + ".json");
}
void Manager::scan() {
    plugins.clear();
    catalog.clear();
    problems.clear();
    auto add = [&](const fs::path& dir) {
        try {
            auto m = loadManifest(dir);
            plugins[m.id] = m;
        } catch (const std::exception& e) {
            problems.push_back(utf8(dir.filename().wstring()) + ": " + e.what());
        }
    };
    std::error_code ec;
    for (auto& d : fs::directory_iterator(catalog_, ec))
        if (d.is_directory()) add(d.path());
    catalog = plugins;
    for (auto& [id, s] : states) add(installedDir(id));  // the installed version wins
}
void Manager::copyIn(const std::string& id, const fs::path& from) {
    const auto to = installedDir(id);
    loadManifest(from);
    uintmax_t size = 0;
    for (auto& e : fs::recursive_directory_iterator(from)) {
        if (e.is_symlink() || (!e.is_regular_file() && !e.is_directory()))
            throw std::runtime_error("the plugin contains a link");
        if (e.is_regular_file() && (size += e.file_size()) > (50u << 20))
            throw std::runtime_error("the plugin is larger than 50 MB");
    }
    auto tmp = data_ / "installed" / (".tmp-" + id);
    fs::remove_all(tmp);
    fs::remove_all(to);
    fs::copy(from, tmp, fs::copy_options::recursive);
    fs::rename(tmp, to);
}
void Manager::update(const std::string& id, const fs::path& from) {
    if (!installed(id)) return;
    copyIn(id, from);
    scan();
}
void Manager::install(const std::string& id, const fs::path& from) {
    if (installed(id)) return;
    copyIn(id, from);
    states[id] = {true, false, 0, 0};
    save();
    scan();
}
void Manager::uninstall(const std::string& id) {
    if (!installed(id)) return;
    fs::remove_all(installedDir(id));
    fs::remove(settingsOf(id));
    states.erase(id);
    save();
    scan();
}
void Manager::save() const {
    auto tmp = data_ / "state.tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        for (auto& [id, s] : states) f << id << ' ' << s.enabled << ' ' << s.placed << ' ' << s.x << ' ' << s.y << '\n';
        if (!f) return;
    }
    std::error_code ec;
    fs::rename(tmp, data_ / "state.txt", ec);
}
}  // namespace fp
