#include <Core/core.hpp>
#include <windows.h>
#include <charconv>
#include <cmath>
#include <fstream>

namespace fp {
std::wstring wide(std::string_view s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string utf8(std::wstring_view w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::string jsonText(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if ((unsigned char)c >= 32) {
            out += c;
            continue;
        }
        constexpr char hex[] = "0123456789abcdef";
        out += "\\u00";
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    return out + '"';
}
std::string readBytes(const fs::path& p, size_t limit) {
    std::error_code ec;
    auto size = fs::file_size(p, ec);
    if (ec) throw std::runtime_error("missing file " + utf8(p.filename().wstring()));
    if (size > limit) throw std::runtime_error("file too large: " + utf8(p.filename().wstring()));
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
std::string readText(const fs::path& p, size_t limit) {
    std::string s = readBytes(p, limit);
    if (s.starts_with("\xEF\xBB\xBF")) s.erase(0, 3);
    std::erase(s, '\r');
    return s;
}

namespace {
struct Parser {
    std::string_view s;
    size_t i = 0;
    int depth = 0;
    [[noreturn]] void fail() { throw std::runtime_error("invalid JSON at position " + std::to_string(i)); }
    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++;
    }
    char peek() {
        ws();
        if (i >= s.size()) fail();
        return s[i];
    }
    void expect(char c) {
        if (peek() != c) fail();
        i++;
    }
    bool word(std::string_view w) {
        if (s.substr(i, w.size()) != w) return false;
        i += w.size();
        return true;
    }
    unsigned hex4() {
        unsigned u = 0;
        if (i + 4 > s.size()) fail();
        auto r = std::from_chars(s.data() + i, s.data() + i + 4, u, 16);
        if (r.ptr != s.data() + i + 4) fail();
        i += 4;
        return u;
    }
    std::string string() {
        expect('"');
        std::string out;
        for (;;) {
            if (i >= s.size()) fail();
            char c = s[i++];
            if (c == '"') return out;
            if ((unsigned char)c < 32) fail();
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) fail();
            switch (char e = s[i++]) {
                case 'n':
                    out += '\n';
                    break;
                case 't':
                    out += '\t';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 'b':
                    out += '\b';
                    break;
                case 'f':
                    out += '\f';
                    break;
                case '"':
                case '\\':
                case '/':
                    out += e;
                    break;
                case 'u': {
                    std::wstring w(1, (wchar_t)hex4());
                    if (w[0] >= 0xD800 && w[0] < 0xDC00 && word("\\u")) w += (wchar_t)hex4();
                    out += utf8(w);
                    break;
                }
                default:
                    fail();
            }
        }
    }
    Json value() {
        if (++depth > 64) fail();
        Json j;
        char c = peek();
        if (c == '{') {
            i++;
            Json::Obj o;
            if (peek() != '}')
                for (;;) {
                    peek();
                    auto k = string();
                    expect(':');
                    o[k] = value();
                    if (peek() == ',') {
                        i++;
                        continue;
                    }
                    break;
                }
            expect('}');
            j.v = std::move(o);
        } else if (c == '[') {
            i++;
            Json::Arr a;
            if (peek() != ']')
                for (;;) {
                    a.push_back(value());
                    if (peek() == ',') {
                        i++;
                        continue;
                    }
                    break;
                }
            expect(']');
            j.v = std::move(a);
        } else if (c == '"')
            j.v = string();
        else if (word("true"))
            j.v = true;
        else if (word("false"))
            j.v = false;
        else if (word("null"))
            j.v = nullptr;
        else {
            double d = 0;
            auto r = std::from_chars(s.data() + i, s.data() + s.size(), d);
            if (r.ec != std::errc() || !std::isfinite(d)) fail();
            i = r.ptr - s.data();
            j.v = d;
        }
        depth--;
        return j;
    }
};
}  // namespace

Json Json::parse(std::string_view s) {
    Parser p{s};
    Json j = p.value();
    p.ws();
    if (p.i != s.size()) p.fail();
    return j;
}

std::string foldText(std::string_view text) {
    const std::wstring in = wide(text);
    if (in.empty()) return "";
    std::wstring out(in.size() * 4 + 16, 0);
    out.resize(FoldStringW(MAP_COMPOSITE, in.data(), (int)in.size(), out.data(), (int)out.size()));
    std::erase_if(out, [](wchar_t c) { return c >= 0x300 && c <= 0x36F; });  // the accents, now separate
    CharLowerBuffW(out.data(), (DWORD)out.size());
    return utf8(out);
}

namespace {
std::map<std::string, std::string>& phrases() {
    static std::map<std::string, std::string> all;
    return all;
}
std::string& languageCode() {
    static std::string code = [] {
        wchar_t name[LOCALE_NAME_MAX_LENGTH] = L"en";
        LCIDToLocaleName(GetUserDefaultUILanguage(), name, LOCALE_NAME_MAX_LENGTH, 0);
        return utf8(name).substr(0, 2);
    }();
    return code;
}
}  // namespace

const std::string& language() { return languageCode(); }
void setLanguage(std::string code) {
    languageCode() = std::move(code);
    phrases().clear();
}
std::map<std::string, std::string> loadPhrases(const fs::path& folder) {
    std::map<std::string, std::string> out;
    const auto file = folder / (language() + ".json");
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return out;
    const Json j = Json::parse(readText(file));
    if (auto* o = std::get_if<Json::Obj>(&j.v))
        for (auto& [k, v] : *o)
            if (auto* t = std::get_if<std::string>(&v.v)) out[k] = *t;
    return out;
}
void useLanguage(const fs::path& folder) { phrases() = loadPhrases(folder); }
std::string tr(const std::string& text) {
    auto it = phrases().find(text);
    return it == phrases().end() ? text : it->second;
}
std::wstring trw(const std::string& text) { return wide(tr(text)); }
}  // namespace fp
