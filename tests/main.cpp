#include <Core/apps.hpp>
#include <Core/core.hpp>
#include <Core/files.hpp>
#include <Core/online.hpp>
#include <Core/lists.hpp>
#include <Core/settings.hpp>
#include <Core/status.hpp>
#include <Core/theme.hpp>
#include <Discord/rpc.hpp>
#include <windows.h>
#include <fstream>
#include <cmath>
#include <iostream>
using namespace fp;
static int bad = 0;
#define CHECK(x)                                              \
    do {                                                      \
        if (!(x)) {                                           \
            bad++;                                            \
            std::cout << "FAIL " << __LINE__ << ": " #x "\n"; \
        }                                                     \
    } while (0)
template <class F>
bool throws(F f) {
    try {
        f();
        return false;
    } catch (const std::exception&) {
        return true;
    }
}
/// Plays the Discord app on a pipe of its own: accepts a connection, answers and returns what it got.
class FakeDiscord {
public:
    explicit FakeDiscord(const std::wstring& name)
        : pipe_(CreateNamedPipeW((name + L"0").c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE, 1, 65536, 65536, 0,
                                 nullptr)) {}
    ~FakeDiscord() { CloseHandle(pipe_); }
    void accept() { ConnectNamedPipe(pipe_, nullptr); }
    void send(unsigned op, const std::string& json) {
        const unsigned head[] = {op, (unsigned)json.size()};
        DWORD n = 0;
        WriteFile(pipe_, head, sizeof head, &n, nullptr);
        WriteFile(pipe_, json.data(), head[1], &n, nullptr);
    }
    std::pair<unsigned, std::string> read() {
        unsigned head[2]{};
        DWORD n = 0;
        if (!ReadFile(pipe_, head, sizeof head, &n, nullptr) || n != 8 || head[1] > 65536) return {99, ""};
        std::string s(head[1], 0);
        if (head[1] && (!ReadFile(pipe_, s.data(), head[1], &n, nullptr) || n != head[1])) return {99, ""};
        return {head[0], s};
    }

private:
    HANDLE pipe_;
};
static void testDiscord() {
    const std::wstring name = L"\\\\.\\pipe\\frostpane-test-" + std::to_wstring(GetCurrentProcessId()) + L"-";
    auto until = [](auto&& ready) {
        for (int i = 0; i < 200 && !ready(); i++) Sleep(10);
        return ready();
    };
    {
        FakeDiscord server(name);
        Discord d("123", name);
        d.show({"Theme \"X\"", std::string(127, 'a') + "ž" + "end", 1000});
        server.accept();
        auto [op, hello] = server.read();
        CHECK(op == 0 && hello == R"({"v":1,"client_id":"123"})" && d.state() == Discord::Waiting);
        server.send(1, R"({"cmd":"DISPATCH","evt":"READY"})");
        auto [op2, text] = server.read();
        CHECK(op2 == 1 && !throws([&, &text = text] { Json::parse(text); }));
        CHECK(text.find(R"("details":"Theme \"X\"")") != text.npos && text.find(R"("start":1000)") != text.npos);
        CHECK(text.find("\"state\":\"" + std::string(125, 'a') + "...\"") != text.npos &&
              d.state() == Discord::Connected);
        server.send(3, "ping");
        CHECK(server.read() == std::pair(4u, std::string("ping")));
    }
    {
        FakeDiscord server(name);
        Discord d("1", name);
        server.accept();
        server.read();
        server.send(2, R"({"code":4000,"message":"Invalid Client ID"})");
        CHECK(until([&] { return d.state() == Discord::Refused; }));
    }
    const auto start = GetTickCount64();
    {
        Discord nobody("1", name);
    }
    CHECK(GetTickCount64() - start < 1000);
}
static void write(const fs::path& p, std::string_view s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
static void plugin(const fs::path& dir, std::string lua, std::string extra = "") {
    write(dir / "manifest.json", "{\"id\":\"" + utf8(dir.filename().wstring()) +
                                     "\",\"name\":\"T\",\"version\":\"1\",\"author\":\"A\",\"description\":\"D\"" +
                                     extra + "}");
    write(dir / "README.md", "# T");
    write(dir / "LICENSE", "MIT");
    write(dir / "src/main.lua", "ui.window(100, 50) ui.text('t', {x = 1.5, text = 'a'}) " + lua);
}
int main(int argc, char** argv) {
    auto root = fs::temp_directory_path() / "frostpane-test";
    fs::remove_all(root);
    auto cat = root / "catalog";
    setLanguage("en");
    // JSON
    CHECK(std::get<std::string>(std::get<Json::Obj>(Json::parse(R"({"a":"\u017e\n"})").v)["a"].v) == "ž\n");
    for (auto s : {"", "{", "[1,]", "{\"a\":1} x", "\"\\q\"", "nul"}) CHECK(throws([&] { Json::parse(s); }));
    CHECK(throws([] { Json::parse(std::string(10000, '[')); }));
    // ids, ui, markdown
    CHECK(validId("my-clock") && !validId("..") && !validId("a/b") && !validId("") && !validId("A"));
    auto md = parseMarkdown("# N\n\ntext\ntwo\n- x\n```\ncode\n```\n");
    CHECK(md.size() == 4 && md[1].text == "text two" && md[3].kind == Block::Code && md[3].text == "code\n");
    // scripts
    auto script = [&](std::string lua, std::string extra = "") {
        auto d = root / "s";
        fs::remove_all(d);
        plugin(d, lua, extra);
        return std::make_unique<Script>(d, loadManifest(d));
    };
    auto a = script("local n=0 function update() n=n+1 ui.set('t','text',n) end");
    CHECK(a->error.empty() && a->ui.find("t")->str("text") == "1");
    a->update();
    CHECK(a->ui.find("t")->str("text") == "2");
    CHECK(script("assert(io==nil and os==nil and require==nil and load==nil and dofile==nil and debug==nil)")
              ->error.empty());
    CHECK(!script("system.cpu()")->error.empty());
    CHECK(script("system.cpu() system.memory()", ",\"permissions\":[\"system\"]")->error.empty());
    CHECK(!script("while true do end")->error.empty());
    CHECK(!script("while true do pcall(function() while true do end end) end")->error.empty());
    CHECK(!script("local t={} for i=1,1e9 do t[i]=('x'):rep(1000)..i end")->error.empty());
    CHECK(!script("ui.set('none','text',1)")->error.empty());
    CHECK(a->ui.width == 100 && a->ui.find("t")->num("x", 0) == 1.5 && a->ui.find("t")->type == "text");
    CHECK(!script("ui.text('t', {})")->error.empty() && !script("ui.panel('p', {1})")->error.empty() &&
          !script("ui.window(1, 1)")->error.empty());
    CHECK(!script("for i=1,3000 do ui.panel(i, {}) end")->error.empty());
    CHECK(!script("setmetatable({}, {__gc = function() while true do end end})")->error.empty());
    CHECK(script("local t = setmetatable({}, {__index = {a = 1}}) assert(t.a == 1)")->error.empty());
    CHECK(!script("function (")->error.empty());
    CHECK(throws([&] { script("", ",\"permissions\":[\"admin\"]"); }));
    CHECK(script("", ",\"icon\":\"E823\",\"color\":\"#112233\"")->error.empty());
    CHECK(throws([&] { script("", ",\"icon\":\"clock\""); }) && throws([&] { script("", ",\"color\":\"red\""); }));
    // languages
    {
        const auto d = root / "l";
        plugin(d, "assert(tr('Open') == 'Otevřít' and tr('Other') == 'Other')");
        write(d / "lang/cs.json", R"({"Open":"Otevřít"})");
        setLanguage("cs");
        CHECK(Script(d, loadManifest(d)).error.empty());
        useLanguage(d / "lang");
        CHECK(tr("Open") == "Otevřít" && tr("Other") == "Other" && trw("Open") == L"Otev\x159\xEDt");
        write(d / "lang/cs.json", "{");
        CHECK(throws([&] { loadPhrases(d / "lang"); }));
        setLanguage("en");
        useLanguage(d / "lang");
        CHECK(tr("Open") == "Open" && loadPhrases(d / "lang").empty());
    }
    // install, restart, uninstall
    plugin(cat / "good", "function update() end");
    plugin(cat / "bad", "");
    fs::remove(cat / "bad/LICENSE");
    {
        Manager m(cat, root / "data");
        CHECK(m.plugins.size() == 1 && m.problems.size() == 1);
        m.install("good");
        CHECK(fs::exists(root / "data/installed/good/src/main.lua") && m.states["good"].enabled);
        CHECK(throws([&] { m.install("bad"); }) && throws([&] { m.install("../good"); }));
        m.states["good"].x = -1500;
        m.save();
    }
    {
        Manager m(cat, root / "data");
        CHECK(m.installed("good") && m.states["good"].x == -1500);
        m.uninstall("good");
        m.uninstall("../data");
        CHECK(!fs::exists(root / "data/installed/good") && fs::exists(cat / "good") && fs::exists(root / "data"));
    }
    // plugins from other people
    CHECK(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(newerVersion("1.9", "1.10") && newerVersion("1.0", "1.0.1") && !newerVersion("1.0", "1.0.0") &&
          !newerVersion("2.0", "1.9.9"));
    {
        const auto d = root / "shop/clock";
        plugin(root / "shop/s", "function update() end");  // id "s"
        std::map<std::string, std::string> files;
        for (auto f : {"manifest.json", "README.md", "LICENSE", "src/main.lua"})
            files[f] = readBytes(root / "shop/s" / f, 9999);
        const auto index = [&](const std::string& extra = "", const std::string& more = "") {
            std::string s = R"({"format":1,"plugins":[{"id":"../x"},{"id":"s","name":"S","version":"1","author":"A",)"
                            R"("description":"D")" +
                            more + R"(,"files":[)" + extra;
            const char* comma = "";
            for (auto& [path, data] : files) {
                s += comma + ("{\"path\":" + jsonText(path)) + ",\"size\":" + std::to_string(data.size()) +
                     ",\"sha256\":\"" + sha256(data) + "\"}";
                comma = ",";
            }
            return s + "]}]}";
        };
        const std::string rest = R"(,"size":1,"sha256":")" + std::string(64, 'a') + "\"},";
        for (auto p :
             {"../a.lua", "/a.lua", "C:/a.lua", "a\\\\b.lua", "a.exe", "src/../a.lua", "con.lua", ".a.lua", "a//b.lua"})
            CHECK(parseIndex(index(std::string("{\"path\":\"") + p + "\"" + rest)).plugins.empty());
        CHECK(throws([] { parseIndex(R"({"format":2})"); }) && throws([] { parseIndex("<html>"); }));
        const auto all = parseIndex(index());
        CHECK(all.plugins.size() == 1 && all.plugins.count("s"));
        int fetched = 0;
        auto fetch = [&](const std::string& path, size_t) {
            fetched++;
            return files.at(path.substr(std::string("plugins/s/").size()));
        };
        auto item = all.plugins.at("s");
        item.manifest.version = loadManifest(root / "shop/s").version;
        downloadPlugin(item, fetch, root / "online");
        CHECK(fetched == 4 && fs::exists(root / "online/s/src/main.lua"));
        downloadPlugin(item, fetch, root / "online");
        CHECK(fetched == 4);  // nothing has changed
        auto greedy = item;   // the description in the store hides a permission
        greedy.manifest.permissions = {"power"};
        CHECK(throws([&] { downloadPlugin(greedy, fetch, root / "online"); }));
        files["src/main.lua"] += " ";
        fs::remove_all(root / "online/s");
        CHECK(throws([&] { downloadPlugin(item, fetch, root / "online"); }) && !fs::exists(root / "online/s"));
    }
    // themes
    Argb c = 0;
    CHECK(parseArgb("#112233", c) && c == 0xFF112233 && parseArgb("#11223344", c) && c == 0x44112233);
    CHECK(argbText(0x44112233) == "#11223344" && !parseArgb("#12", c) && !parseArgb("#11223G", c));
    CHECK(mix(0xFF000000, 0xFFFFFFFF, 0.5) == 0xFF808080 && mix(1, 2, -5) == 1 && mix(1, 2, 0.0 / 0.0) == 1);
    auto t = baseTheme(true);
    t.colors["accent"] = 0x80112233;
    CHECK(t.resolve("accent", 7) == 0x80112233 && t.resolve("accent/50", 7) == 0x40112233);
    for (auto s : {"", "x", "accent/", "accent/101", "accent/-1", "accent/5x", "#1"}) CHECK(t.resolve(s, 7) == 7);
    auto theme = [&](std::string_view json) {
        write(root / "t/mine.json", json);
        return loadTheme(root / "t/mine.json");
    };
    auto l = theme(R"({"name":"M","base":"light","radius":3,"colors":{"accent":"#010203"}})");
    CHECK(l.id == "mine" && !l.dark && l.radius == 3 && !l.systemAccent && l.color("accent") == 0xFF010203 &&
          l.color("text") == baseTheme(false).color("text"));
    for (auto s : {"[]", R"({"x":1})", R"({"base":"blue"})", R"({"backdrop":"glass"})", R"({"radius":99})",
                   R"({"radius":"1"})", R"({"colors":{"accnt":"#112233"}})", R"({"colors":{"text":"red"}})",
                   R"({"colors":{"text":"system"}})", R"({"font":""})"})
        CHECK(throws([&] { theme(s); }));
    {
        write(root / "themes/frost.json", R"({"name":"Frost \"1\""})");
        write(root / "themes/broken.json", "{");
        Themes a(root / "themes", root / "data");
        CHECK(a.all.size() == 1 && a.problems.size() == 1 && a.chosen() && a.chosen()->builtin && !a.changed());
        auto file = a.copy(*a.chosen());
        CHECK(fs::exists(file) && a.id == "my-theme" && !a.chosen()->builtin && a.chosen()->systemAccent);
        CHECK(a.chosen()->colors == baseTheme(true).colors && a.copy(*a.chosen()) != file && a.id == "my-theme-2");
        a.choose("my-theme");
        CHECK(throws([&] { a.choose("none"); }) && !a.changed());
        write(file, R"({"name":"Other name"})");
        CHECK(a.changed());
        a.scan();
        CHECK(a.chosen()->name == "Other name");
        Themes b(root / "themes", root / "data");
        CHECK(b.id == "my-theme" && b.all.size() == 3);
        fs::remove(file);
        b.scan();
        CHECK(!b.chosen() && b.id == "my-theme");
    }
    {  // colors from a picture
        std::vector<Argb> picture(1000, 0xFF000000);
        std::fill_n(picture.begin(), 300, 0xFF8020E0);  // purple on black, with a little of yellow and much white
        std::fill_n(picture.begin() + 300, 60, 0xFFFFD000);
        std::fill_n(picture.begin() + 400, 400, 0xFFFFFFFF);
        const auto part = [](Argb p, int shift) { return (int)(p >> shift & 255); };
        const Argb main = mainColor(picture);
        for (int shift : {0, 8, 16}) CHECK(std::abs(part(main, shift) - part(0xFF8020E0, shift)) < 8);
        const Argb grey = mainColor({0xFF202020, 0xFF909090});
        CHECK(part(grey, 0) == part(grey, 8) && part(grey, 8) == part(grey, 16) && mainColor({}) >> 24 == 255);
        const auto luminance = [&](Argb p) {
            const auto v = [&](int shift) { return std::pow(part(p, shift) / 255., 2.2); };
            return 0.2126 * v(16) + 0.7152 * v(8) + 0.0722 * v(0) + 0.05;
        };
        for (bool dark : {true, false})
            for (Argb seed :
                 {0xFF8020E0u, 0xFFFFD000u, 0xFF0000FFu, 0xFF00FF00u, 0xFFFF0000u, 0xFF777777u, 0xFFFFFFFFu}) {
                const Theme x = tinted(baseTheme(dark), seed);
                CHECK(x.dark == dark && !x.systemAccent && x.colors.size() == baseTheme(dark).colors.size());
                for (auto [front, least] : {std::pair{"text", 10.}, {"accent", 4.}})
                    for (auto back : {"background", "panel", "widget", "widget2"}) {
                        const double a = luminance(x.color(front)), b = luminance(x.color(back));
                        CHECK(std::max(a, b) / std::min(a, b) > least);
                    }
            }
        CHECK(part(tinted(baseTheme(true), 0xFF8020E0).color("accent"), 0) > 200);
    }
    setCurrentTheme(t);
    CHECK(script("assert(theme.color('accent') == '#11223380' and theme.color('accent/50') == '#11223340')")
              ->error.empty());
    CHECK(
        script("assert(theme.mix('#000000', '#ffffff', 0.5) == '#808080FF' and theme.dark() == true)")->error.empty());
    CHECK(script("assert(theme.radius() == 12 and theme.font() == 'Segoe UI' and theme.name() == 'dark')")
              ->error.empty());
    CHECK(!script("theme.color('accnt')")->error.empty() && !script("theme.color(1/0)")->error.empty());
    // buttons, events, animations
    auto e = script(R"(
        ui.panel('b', {x = 10, y = 10, width = 20, height = 20, button = true, color = '#000000'})
        ui.panel('c', {x = 10, y = 10, width = 5, height = 5, button = true, visible = false})
        function click(id, button) ui.set('t', 'text', id .. button) end
        function hover(id) ui.set('t', 'text', tostring(id)) end
        function move(x, y) ui.animate('b', 'x', x, 100) ui.animate('b', 'color', '#ffffff', 100) end
        function drop() error('x') end)");
    CHECK(e->error.empty() && e->ui.at(12, 12) && e->ui.at(12, 12)->id == "b" && !e->ui.at(30, 12) && !e->ui.at(2, 2));
    CHECK(e->call("click", {"b", "left"}, true) && e->ui.find("t")->str("text") == "bleft");
    CHECK(e->call("hover", {nullptr}) && e->ui.find("t")->str("text") == "nil" && e->call("none"));
    CHECK(e->call("move", {30.0, 0.0}) && e->ui.tweens.size() == 2);
    const double t0 = e->ui.tweens[0].start;
    CHECK(e->ui.step(t0 + 50) && std::abs(e->ui.find("b")->num("x", 0) - 27.5) < 0.1);
    CHECK(e->ui.step(t0 + 500) && !e->ui.step(t0 + 501) && e->ui.find("b")->str("x") == "30.0" &&
          e->ui.find("b")->str("color") == "#ffffff");
    e->ui.dirty = false;
    CHECK(e->call("click", {"b", "left"}) && e->ui.dirty);
    e->ui.dirty = false;
    CHECK(e->call("click", {"b", "left"}) && !e->ui.dirty);
    CHECK(!e->call("drop", {"x"}) && !e->error.empty() && !e->call("click"));
    CHECK(script("ui.remove('t') ui.text('t', {}) ui.clear() ui.text('t', {}) ui.measure('a')")->error.empty());
    for (auto s : {"ui.animate('t','text','x')", "ui.animate('t','x',1,-1)", "ui.animate('none','x',1)"})
        CHECK(!script(s)->error.empty());
    // the place of the window
    auto d = script("ui.window(300, 40, {anchor = 'bottom', margin = 4, reserve = 48, top = true})");
    CHECK(d->error.empty() && d->ui.anchor == "bottom" && d->ui.margin == 4 && d->ui.reserve == 48 && d->ui.top);
    for (auto s : {"{anchor = 'dole'}", "{reserve = 40}", "{anchor = 'top-left', reserve = 40}", "{margin = -1}"})
        CHECK(!script("ui.window(300, 40, " + std::string(s) + ")")->error.empty());
    const std::string bar = "ui.window(300, 40, {anchor = 'bottom', reserve = 48, replace_taskbar = true})";
    CHECK(!script(bar)->error.empty() && script(bar, ",\"permissions\":[\"taskbar\"]")->ui.replaceTaskbar);
    // programs: only with the permission, only after a click, nothing of the plugin's own
    const std::string apps = ",\"permissions\":[\"apps\"]", open = "function click(id) apps.open(id) end ";
    CHECK(!script("apps.windows()")->error.empty() && !script("ui.icon('i', {})")->error.empty());
    CHECK(script("apps.pinned() for _, w in ipairs(apps.windows()) do assert(w.id and w.title) end", apps)
              ->error.empty());
    CHECK(!script("apps.open('https://example.com')", apps)->error.empty());
    auto o = script(open, apps);
    CHECK(o->call("click", {"C:\\Windows\\explorer.exe"}, true) && o->call("click", {"start"}, true) &&
          o->actions.size() == 2 && o->actions[1].kind == Action::Keys);
    CHECK(!o->call("click", {"start"}));
    write(root / "s/evil.exe", "MZ");
    CHECK(!targetError(utf8((root / "s/evil.exe").wstring()), root).empty());
    CHECK(targetError(utf8((root / "s/evil.exe").wstring())).empty());
    for (auto s :
         {"", "cmd.exe", "\\\\server\\x\\a.exe", "//server/x/a.exe", "http://a", "file:///C:/a.exe", "C:\\none.exe",
          "C:\\Windows\\win.ini", "shell:AppsFolder\\..\\b", "shell:AppsFolder\\", "shell:startup", "C:a.exe"})
        CHECK(!targetError(s).empty());
    for (auto s : {"https://a.cz", "ms-settings:display", "C:\\Windows", "shell:AppsFolder\\Id!App",
                   "shell:AppsFolder\\{6D809377-6AF0-444B-8957-A3773F02200E}\\a\\a.exe"})
        CHECK(targetError(s).empty());
    // the Start menu
    CHECK(foldText("Průzkumník ŽLUŤOUČKÝ") == "pruzkumnik zlutoucky" && foldText("").empty());
    const std::string popup = "ui.window(300, 40, {anchor = 'bottom', popup = 'start'}) ";
    CHECK(script(popup + "ui.close()")->ui.popup == "start" &&
          !script("ui.window(300, 40, {popup = 'start'})")->error.empty());
    CHECK(!script("function key() apps.power('lock') end")->call("key", {}, true));
    auto w = script("function key(k) apps.power(k) end", ",\"permissions\":[\"power\"]");
    CHECK(w->call("key", {"restart"}, true) && w->actions.size() == 1 && w->actions[0].kind == Action::Power);
    CHECK(!w->call("key", {"restart"}));
    for (int i = 0; i < 300 && !installedApps(); i++) Sleep(20);
    CHECK(installedApps() && installedApps()->size() > 5);
    // status
    CHECK(!script("status.get()")->error.empty() && !script("status.notifications()")->error.empty());
    CHECK(!script("status.dismiss_all()", ",\"permissions\":[\"status\"]")->error.empty());  // only after a click
    for (int i = 0; i < 250 && !status(); i++) Sleep(20);
    CHECK(status() && status()->volume <= 100 && !status()->network.empty());
    CHECK(script("local s = status.get() assert(type(s.count) == 'number' and type(s.title) == 'string')",
                 ",\"permissions\":[\"status\"]")
              ->error.empty());
    CHECK(noticeTime(0).empty());
    // settings
    {
        const std::string can = ",\"permissions\":[\"settings\"]";
        CHECK(!script("settings.get()")->error.empty() && !script("settings.set('mouse', 10)", can)->error.empty());
        CHECK(script("local s = settings.get() assert(s.mouse >= 1 and s.mouse <= 20 and s.windows:find('^Windows 1'))",
                     can)
                  ->error.empty());
        CHECK(
            script("function click() assert(not settings.set('nothing', 1) and not settings.set('mouse', 21)) end", can)
                ->call("click", {}, true));
        CHECK(!script("settings.list('nothing')", can)->error.empty() &&
              !script("settings.list('zones')")->error.empty());
        CHECK(!script("settings.change('zones', 'x', 1)", can)->error.empty());  // not without the user
        for (int i = 0; i < 250 && !settingList("zones"); i++) Sleep(20);
        CHECK(settingList("zones") && settingList("zones")->items.size() > 50 && !settingList("nothing"));
        CHECK(script("ui.window(800, 600, {app = 'settings'})", can)->ui.app == "settings");
        CHECK(!script("ui.window(800, 600, {app = 'settings'})")->error.empty());
        CHECK(isSettingsApp("ms-settings:") && !isSettingsApp("ms-settings:display"));
    }
    // files
    {
        const auto d = root / "files";
        for (auto f : {"b/x2.txt", "b/x10.txt", "b/deep/N\u011bco.txt"})
            write(d / "b" / fs::path(wide(f)).lexically_relative("b"), "1");
        const std::atomic<bool> go = false;
        const std::string b = utf8((d / "b").wstring());
        auto l = listFiles({b, ""}, go);
        CHECK(l.error.empty() && l.items.size() == 3 && l.items[0].folder && l.items[1].name == "x2.txt" && l.watch);
        l = listFiles({b, "NECO"}, go);
        CHECK(l.items.size() == 1 && l.items[0].path == b + "\\deep\\N\u011bco.txt");
        CHECK(listFiles({b + "\\none", ""}, go).error == "missing");
        CHECK(createTextFile(b, "note") == b + "\\note.txt" && createTextFile(b, "note") == b + "\\note (2).txt" &&
              createTextFile(b, "a:b").empty());
        CHECK(setAttribute(b + "\\note.txt", "hidden", true) && !setAttribute(b + "\\note.txt", "system", true));
        CHECK(!insideBin(b + "\\note.txt") && !insideBin("C:\\$Recycle.Bin") && restoreFile(b + "\\note.txt").empty());
        std::shared_ptr<const FileInfo> info;
        for (int i = 0; i < 100 && !(info && info->ready); i++, Sleep(20)) info = fileInfo({b + "\\note.txt"});
        CHECK(info && info->ready && info->hidden && info->files == 1 && info->size == 0 && info->folders == 0);
        CHECK(createFolder(b, "deep") == b + "\\deep (2)" && createFolder(b, "a/b").empty());
        for (auto p : {"", "x", "\\\\server\\x", "C:", "C:\\a\\..\\b", "C:\\a|b", "C:\\a:b"})
            CHECK(!pathError(p).empty());
        for (auto p : {"C:\\", "C:\\..a\\b..c", "d:/x"}) CHECK(pathError(p).empty());
        CHECK(validFileName("a.txt") && !validFileName("a.") && !validFileName("..") && !validFileName("a/b"));
        const std::string can = ",\"permissions\":[\"files\"]";
        CHECK(!script("files.list('C:\\\\')")->error.empty() && !script("files.list('x')", can)->error.empty());
        CHECK(script("files.list('C:\\\\', {query = 'a'})", can)->request->query == "a");
        CHECK(!script("files.trash('C:\\\\x')", can)->error.empty());  // not without the user
        auto t = script("function click() files.trash('C:\\\\x\\nC:\\\\y') end", can);
        CHECK(t->call("click", {}, true) && t->actions.size() == 1 && t->actions[0].paths.size() == 2);
    }
    // store
    {
        const auto file = root / "data/settings/s.json";
        fs::remove_all(root / "s");
        plugin(root / "s", R"(if not store.get('a') then store.set('a', 'x\n"y"') store.set('b', 1) store.set('b', nil)
                              else assert(store.get('a') == 'x\n"y"' and store.get('b') == nil) store.set('c', 5) end)");
        const auto m = loadManifest(root / "s");
        CHECK(Script(root / "s", m, file).error.empty() && Script(root / "s", m, file).error.empty());
        CHECK(Script(root / "s", m, file).settings["c"] == "5");
        write(file, "{");
        CHECK(Script(root / "s", m, file).error.empty());
        CHECK(!script("store.set('a', ('x'):rep(5000))")->error.empty());
    }
    testDiscord();
    // themes and plugins shipped with the app
    if (argc > 2)
        for (auto& f : fs::directory_iterator(argv[2])) CHECK(!throws([&] { loadTheme(f.path()); }));
    if (argc > 1 && fs::is_directory(argv[1]))
        for (auto& d : fs::directory_iterator(argv[1])) {
            Script s(d.path(), loadManifest(d.path()));
            if (!s.error.empty()) {
                bad++;
                std::cout << "FAIL " << d.path().string() << ": " << s.error << "\n";
            }
        }
    fs::remove_all(root);
    std::cout << (bad ? "FAILED\n" : "all ok\n");
    return bad != 0;
}
