#pragma once
#include <string>

constexpr const char* kStorePage = "https://github.com/Bloby22/frostpane-store";
/// A file from the main branch of the store's repository. Waits for the network, so call it on another thread.
/// Throws std::runtime_error. With FROSTPANE_STORE it reads a folder instead: for testing before publishing.
std::string readFromStore(const std::string& path, size_t limit);
