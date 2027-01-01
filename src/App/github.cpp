#include <App/github.hpp>
#include <Core/core.hpp>
#include <windows.h>
#include <winhttp.h>
#include <memory>

namespace {
constexpr const wchar_t* kHost = L"raw.githubusercontent.com";
constexpr const wchar_t* kFolder = L"/Bloby22/frostpane-store/main/";

struct CloseInternet {
    void operator()(void* h) const { WinHttpCloseHandle(h); }
};
using Internet = std::unique_ptr<void, CloseInternet>;
}  // namespace

std::string readFromStore(const std::string& path, size_t limit) {
    wchar_t local[MAX_PATH];
    if (const DWORD n = GetEnvironmentVariableW(L"FROSTPANE_STORE", local, MAX_PATH); n && n < MAX_PATH)
        return fp::readBytes(fp::fs::path(local) / fp::wide(path), limit);
    const std::runtime_error offline("no connection to the store");
    const Internet session(WinHttpOpen(L"Frostpane", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) throw offline;
    WinHttpSetTimeouts(session.get(), 8000, 8000, 10000, 15000);
    const Internet server(WinHttpConnect(session.get(), kHost, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!server) throw offline;
    const Internet request(WinHttpOpenRequest(server.get(), L"GET", (kFolder + fp::wide(path)).c_str(), nullptr,
                                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request || !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr))
        throw offline;
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size,
                        nullptr);
    if (status == 404) throw std::runtime_error("the store is not ready yet");
    if (status != 200) throw std::runtime_error("the store answered with error " + std::to_string(status));
    std::string out;
    char part[16384];
    for (DWORD n = 0;;) {
        if (!WinHttpReadData(request.get(), part, sizeof part, &n)) throw offline;
        if (!n) return out;
        if (out.size() + n > limit) throw std::runtime_error("a file in the store is too large");
        out.append(part, n);
    }
}
