#pragma once
// The store of plugins and themes from other people: a GitHub repository with index.json, see docs/store.md.
#include <Core/core.hpp>
#include <functional>

namespace fp {
struct OnlineFile {
    std::string path, sha256;  // path inside the plugin's folder
    size_t size = 0;
};
struct OnlinePlugin {
    Manifest manifest;
    std::vector<OnlineFile> files;
};
struct OnlineTheme {
    std::string id, name, author;
    OnlineFile file;
};
struct OnlineIndex {
    std::map<std::string, OnlinePlugin> plugins;
    std::map<std::string, OnlineTheme> themes;
};
/// Items that do not follow the rules are left out. Throws when the whole text makes no sense.
OnlineIndex parseIndex(std::string_view json);

/// Reads a file of the repository, at most `limit` bytes. Throws std::runtime_error.
using Fetch = std::function<std::string(const std::string& path, size_t limit)>;
/// Makes `folder`/<id> the same as in the store. Files that are there already are not downloaded again.
/// Everything is compared with the index, so a damaged or changed file ends with an error.
void downloadPlugin(const OnlinePlugin&, const Fetch&, const fs::path& folder);
std::string downloadTheme(const OnlineTheme&, const Fetch&);
std::string sha256(std::string_view);
/// Is `b` a later version than `a`? 1.10 is after 1.9.
bool newerVersion(const std::string& a, const std::string& b);
}  // namespace fp
