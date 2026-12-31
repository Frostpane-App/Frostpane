#include <Core/apps.hpp>
#include <Core/core.hpp>
#include <Core/lua55.hpp>
#include <Core/theme.hpp>
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>

namespace fp {
namespace {
constexpr size_t kMemoryLimit = 32u << 20;
constexpr unsigned long long kTimeLimit = 250;  // ms per call; the scripts run on the UI thread
Script* g_current = nullptr;                    // set only while a script runs

void* alloc(void* ud, void* ptr, size_t old, size_t size) {
    auto* s = static_cast<Script*>(ud);
    if (!ptr) old = 0;
    if (!size) {
        free(ptr);
        s->memory -= old;
        return nullptr;
    }
    if (size > old && s->memory + (size - old) > kMemoryLimit) return nullptr;
    void* p = realloc(ptr, size);
    if (p) s->memory += size - old;
    return p;
}
constexpr int kMaskCount = 1 << 3;  // LUA_MASKCOUNT
void hook(lua_State* L, lua_Debug*) {
    if (!g_current || GetTickCount64() <= g_current->deadline) return;
    // From now on fail on every instruction, so that a loop around pcall() cannot swallow the error.
    lua_sethook(L, hook, kMaskCount, 1);
    luaL_error(L, "the script has been running for too long");
}
/// setmetatable() without finalizers: Lua runs __gc with hooks off, so it could never be stopped.
int setMetatable(lua_State* L) {
    luaL_checktype(L, 1, 5 /* LUA_TTABLE */);
    if (lua_type(L, 2) != 0) {
        luaL_checktype(L, 2, 5);
        if (lua_getfield(L, 2, "__gc") != 0) return luaL_error(L, "__gc is not allowed");
    }
    if (luaL_getmetafield(L, 1, "__metatable") != 0) return luaL_error(L, "protected metatable");
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}
constexpr int kNil = 0, kString = 4, kTable = 5, kFunction = 6;  // LUA_T...
MeasureText g_measure = nullptr;

// luaL_error jumps out with longjmp, so no C++ object may be alive at the point where it is called.
bool allowed(const char* p) { return g_current->permissions.count(p) != 0; }
void stopTween(const char* id, const char* prop) {
    std::erase_if(g_current->ui.tweens, [&](auto& t) { return t.id == id && (!prop || t.prop == prop); });
}
int uiSet(lua_State* L) {
    const char* id = luaL_checklstring(L, 1, nullptr);
    const char* key = luaL_checklstring(L, 2, nullptr);
    size_t n = 0;
    const char* value = luaL_tolstring(L, 3, &n);
    Element* e = g_current->ui.find(id);
    if (!e) return luaL_error(L, "element '%s' does not exist", id);
    if (n > 4096) return luaL_error(L, "value too long");
    stopTween(id, key);
    g_current->ui.set(*e, key, std::string(value, n));
    return 0;
}
/// ui.animate("id", "x", 100, 200): moves a number or a colour there in 200 ms.
int uiAnimate(lua_State* L) {
    const char* id = luaL_checklstring(L, 1, nullptr);
    const char* prop = luaL_checklstring(L, 2, nullptr);
    const double ms = lua_type(L, 4) <= kNil ? 200 : luaL_checknumber(L, 4);
    size_t n = 0;
    const char* to = luaL_tolstring(L, 3, &n);
    Element* e = g_current->ui.find(id);
    if (!e) return luaL_error(L, "element '%s' does not exist", id);
    if (n > 100) return luaL_error(L, "value too long");
    if (!(ms >= 0 && ms <= 60000)) return luaL_error(L, "ui.animate: the time must be 0 to 60000 ms");
    bool ok = false;
    {
        const std::string target(to, n), name = prop;
        const std::string from = e->str(prop, name == "opacity" ? "1" : "0");
        auto number = [](const std::string& s) {
            char* end = nullptr;
            const double d = strtod(s.c_str(), &end);
            return !s.empty() && !*end && std::isfinite(d);
        };
        auto color = [](const std::string& s) {
            return currentTheme().resolve(s, 1) != 1 || currentTheme().resolve(s, 2) != 2;
        };
        ok = number(target) || color(target);
        if (ok) {
            stopTween(id, prop);
            if (from == target || number(from) != number(target))
                g_current->ui.set(*e, name, target);
            else
                g_current->ui.tweens.push_back({id, name, from, target, nowMs(), ms});
        }
    }
    return ok ? 0 : luaL_error(L, "ui.animate works only with numbers and colors");
}
int uiRemove(lua_State* L) {
    const char* id = luaL_checklstring(L, 1, nullptr);
    stopTween(id, nullptr);
    if (std::erase_if(g_current->ui.elements, [&](auto& e) { return e.id == id; })) g_current->ui.dirty = true;
    return 0;
}
int uiClear(lua_State*) {
    g_current->ui.elements.clear();
    g_current->ui.tweens.clear();
    g_current->ui.dirty = true;
    return 0;
}
int uiMeasure(lua_State* L) {
    const char* text = luaL_checklstring(L, 1, nullptr);
    const double size = lua_type(L, 2) <= kNil ? 16 : luaL_checknumber(L, 2);
    const int weight = lua_type(L, 3) <= kNil ? 400 : (int)luaL_checkinteger(L, 3);
    const char* font = lua_type(L, 4) <= kNil ? currentTheme().font.c_str() : luaL_checklstring(L, 4, nullptr);
    lua_pushnumber(L, g_measure ? g_measure(text, font, size, weight) : size * 0.5 * (double)strlen(text));
    return 1;
}
/// ui.window(width, height, {anchor = "bottom", margin = 8, reserve = 80, top = true})
int uiWindow(lua_State* L) {
    const long long w = std::llround(luaL_checknumber(L, 1)), h = std::llround(luaL_checknumber(L, 2));
    if (w < 20 || h < 20 || w > 8000 || h > 4000)
        return luaL_error(L, "ui.window: the size must be 20 to 8000 x 4000");
    auto& ui = g_current->ui;
    if (lua_type(L, 3) > kNil) {
        luaL_checktype(L, 3, kTable);
        if (lua_getfield(L, 3, "anchor") != kNil) {
            const char* a = luaL_checklstring(L, -1, nullptr);
            bool known = false;
            for (auto k :
                 {"top", "bottom", "left", "right", "center", "top-left", "top-right", "bottom-left", "bottom-right"})
                known |= !strcmp(a, k);
            if (!known) return luaL_error(L, "ui.window: unknown anchor '%s'", a);
            ui.moved |= ui.anchor != a;
            ui.anchor = a;
        }
        lua_getfield(L, 3, "top");
        ui.top = lua_toboolean(L, -1);
        if (lua_getfield(L, 3, "popup") != kNil) {
            const char* p = luaL_checklstring(L, -1, nullptr);
            if (strcmp(p, "start") != 0) return luaL_error(L, "ui.window: popup can only be 'start'");
            ui.popup = p;
        }
        lua_getfield(L, 3, "replace_taskbar");
        const bool replace = lua_toboolean(L, -1);
        if (replace && !allowed("taskbar")) return luaL_error(L, "missing permission taskbar");
        ui.moved |= replace != ui.replaceTaskbar;
        ui.replaceTaskbar = replace;
        if (lua_getfield(L, 3, "margin") != kNil) {
            const double m = luaL_checknumber(L, -1);
            if (!(m >= 0 && m <= 1000)) return luaL_error(L, "ui.window: margin must be 0 to 1000");
            ui.moved |= ui.margin != (int)m;
            ui.margin = (int)m;
        }
        if (lua_getfield(L, 3, "reserve") != kNil) {
            const double r = luaL_checknumber(L, -1);
            if (!(r >= 0 && r <= 400)) return luaL_error(L, "ui.window: reserve must be 0 to 400");
            if (r > 0 && ui.anchor != "top" && ui.anchor != "bottom" && ui.anchor != "left" && ui.anchor != "right")
                return luaL_error(L, "ui.window: reserve needs the anchor top, bottom, left or right");
            ui.moved |= ui.reserve != (int)r;
            ui.reserve = (int)r;
        }
        if (ui.replaceTaskbar && (ui.anchor != "bottom" || !ui.reserve))
            return luaL_error(L, "ui.window: replace_taskbar needs anchor = 'bottom' and reserve");
    }
    if (!ui.popup.empty() && (ui.anchor.empty() || ui.reserve))
        return luaL_error(L, "ui.window: popup needs an anchor and cannot have reserve");
    ui.dirty |= ui.moved || ui.width != w || ui.height != h;
    ui.width = (int)w;
    ui.height = (int)h;
    return 0;
}
constexpr const char* kTypes[] = {"panel", "text", "bar", "ring", "image", "icon"};
/// ui.text("id", {x = 1, ...}): adds an element, drawn in the order of creation.
template <int Type>
int uiAdd(lua_State* L) {
    const char* id = luaL_checklstring(L, 1, nullptr);
    luaL_checktype(L, 2, kTable);
    if (Type == 5 && !allowed("apps")) return luaL_error(L, "missing permission apps");
    if (g_current->ui.find(id)) return luaL_error(L, "element '%s' already exists", id);
    if (g_current->ui.elements.size() >= 500) return luaL_error(L, "too many elements");
    g_current->ui.elements.push_back({id, kTypes[Type], {}});
    g_current->ui.dirty = true;
    lua_settop(L, 2);
    lua_pushnil(L);
    while (lua_next(L, 2)) {  // stack: id, table, key, value
        if (lua_type(L, 3) != kString) return luaL_error(L, "element '%s': expected name = value", id);
        size_t n = 0;
        const char* value = luaL_tolstring(L, 4, &n);
        if (n > 4096) return luaL_error(L, "value too long");
        g_current->ui.elements.back().props[lua_tolstring(L, 3, nullptr)].assign(value, n);
        lua_settop(L, 3);
    }
    return 0;
}

void field(lua_State* L, const char* key, const std::string& value) {
    lua_pushstring(L, value.c_str());
    lua_setfield(L, -2, key);
}
void field(lua_State* L, const char* key, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, key);
}
void pushApp(lua_State* L, const App& a) {
    lua_createtable(L, 0, 3);
    field(L, "name", a.name);
    field(L, "exe", a.exe);
    field(L, "app", a.app);
}
// The lists are static: an error in Lua would skip their destructors.
int appsPinned(lua_State* L) {
    if (!allowed("apps")) return luaL_error(L, "missing permission apps");
    const auto& apps = pinnedApps();
    lua_createtable(L, (int)apps.size(), 0);
    for (size_t i = 0; i < apps.size(); i++) {
        pushApp(L, apps[i]);
        lua_seti(L, -2, (long long)i + 1);
    }
    return 1;
}
int appsInfo(lua_State* L) {
    static App app;
    static std::string error;
    const char* path = luaL_checklstring(L, 1, nullptr);
    if (!allowed("apps")) return luaL_error(L, "missing permission apps");
    error = targetError(path);
    if (!error.empty()) return 0;  // nil: it does not exist any more
    app = appInfo(path);
    pushApp(L, app);
    return 1;
}
int appsWindows(lua_State* L) {
    static std::vector<AppWindow> windows;
    if (!allowed("apps")) return luaL_error(L, "missing permission apps");
    windows = openWindows();
    lua_createtable(L, (int)windows.size(), 0);
    for (size_t i = 0; i < windows.size(); i++) {
        const auto& w = windows[i];
        lua_createtable(L, 0, 6);
        lua_pushinteger(L, w.id);
        lua_setfield(L, -2, "id");
        field(L, "title", w.title);
        field(L, "exe", w.exe);
        field(L, "app", w.app);
        field(L, "active", w.active);
        field(L, "minimized", w.minimized);
        lua_seti(L, -2, (long long)i + 1);
    }
    return 1;
}
/// Only an answer to the user: a plugin cannot open or close anything by itself.
template <Action::Kind Kind>
int appsAct(lua_State* L) {
    static std::string error;
    if (!allowed("apps")) return luaL_error(L, "missing permission apps");
    const char* target = Kind == Action::Open ? luaL_checklstring(L, 1, nullptr) : "";
    const long long window = Kind == Action::Open ? 0 : luaL_checkinteger(L, 1);
    if (!g_current->user) return luaL_error(L, "this works only after the user did something (click, menu, key, drop)");
    if (g_current->actions.size() >= 20) return luaL_error(L, "too many actions at once");
    if (Kind == Action::Open) {
        for (auto& [name, key] : {std::pair{"start", 0},
                                  {"search", 'S'},
                                  {"quick-settings", 'A'},
                                  {"notifications", 'N'},
                                  {"desktop", 'D'}})
            if (!strcmp(target, name)) {
                g_current->actions.push_back({Action::Keys, "", key});
                return 0;
            }
        error = targetError(target, g_current->dir.parent_path());
        if (!error.empty()) return luaL_error(L, "apps.open: %s", error.c_str());
    }
    g_current->actions.push_back({Kind, target, window});
    return 0;
}
int appsInstalled(lua_State* L) {
    static std::shared_ptr<const std::vector<InstalledApp>> apps;
    if (!allowed("apps")) return luaL_error(L, "missing permission apps");
    apps = installedApps();
    const size_t n = apps ? apps->size() : 0;
    lua_createtable(L, (int)n, 0);
    for (size_t i = 0; i < n; i++) {
        lua_createtable(L, 0, 3);
        field(L, "name", (*apps)[i].name);
        field(L, "app", (*apps)[i].app);
        field(L, "key", (*apps)[i].key);
        lua_seti(L, -2, (long long)i + 1);
    }
    return 1;
}
int appsPower(lua_State* L) {
    const char* what = luaL_checklstring(L, 1, nullptr);
    if (!allowed("power")) return luaL_error(L, "missing permission power");
    if (!g_current->user) return luaL_error(L, "this works only after the user did something (click, menu, key)");
    for (auto k : {"lock", "sleep", "signout", "restart", "shutdown"})
        if (!strcmp(what, k)) {
            g_current->actions.push_back({Action::Power, what});
            return 0;
        }
    return luaL_error(L, "apps.power: unknown '%s'", what);
}
int uiClose(lua_State*) {
    if (g_current->actions.size() < 20) g_current->actions.push_back({Action::Hide, ""});
    return 0;
}
/// tr("Open") from the plugin's lang/<code>.json; without a translation the text itself.
int translate(lua_State* L) {
    const char* text = luaL_checklstring(L, 1, nullptr);
    auto it = g_current->phrases.find(text);
    lua_pushstring(L, it == g_current->phrases.end() ? text : it->second.c_str());
    return 1;
}
int textFold(lua_State* L) {
    static std::string out;
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    if (n > 4096) return luaL_error(L, "text too long");
    out = foldText({s, n});
    lua_pushstring(L, out.c_str());
    return 1;
}
int storeGet(lua_State* L) {
    const char* key = luaL_checklstring(L, 1, nullptr);
    auto it = g_current->settings.find(key);
    if (it == g_current->settings.end()) return 0;
    lua_pushstring(L, it->second.c_str());
    return 1;
}
int storeSet(lua_State* L) {
    size_t k = 0, n = 0;
    const char* key = luaL_checklstring(L, 1, &k);
    auto& s = g_current->settings;
    if (lua_type(L, 2) <= kNil) {
        g_current->settingsChanged |= s.erase(key) != 0;
        return 0;
    }
    const char* value = luaL_tolstring(L, 2, &n);
    if (k > 64 || n > 4096) return luaL_error(L, "store.set: too long");
    if (s.size() >= 200 && !s.count(key)) return luaL_error(L, "store.set: at most 200 items");
    s[key].assign(value, n);
    g_current->settingsChanged = true;
    return 0;
}
template <int Metric>
int screenSize(lua_State* L) {  // in the units of ui.window(), without the display scaling
    lua_pushinteger(L, MulDiv(GetSystemMetrics(Metric), 96, (int)GetDpiForSystem()));
    return 1;
}
int clockNow(lua_State* L) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    lua_createtable(L, 0, 7);
    auto f = [L](const char* k, int v) {
        lua_pushinteger(L, v);
        lua_setfield(L, -2, k);
    };
    f("year", t.wYear);
    f("month", t.wMonth);
    f("day", t.wDay);
    f("wday", t.wDayOfWeek);
    f("hour", t.wHour);
    f("min", t.wMinute);
    f("sec", t.wSecond);
    return 1;
}
int clockUntil(lua_State* L) {
    tm t{};
    t.tm_year = (int)luaL_checkinteger(L, 1) - 1900;
    t.tm_mon = (int)luaL_checkinteger(L, 2) - 1;
    t.tm_mday = (int)luaL_checkinteger(L, 3);
    t.tm_isdst = -1;
    lua_pushinteger(L, (long long)(mktime(&t) - time(nullptr)));
    return 1;
}
int systemCpu(lua_State* L) {
    if (!allowed("system")) return luaL_error(L, "missing permission system");
    static ULONGLONG idle0, total0;
    static double last;
    FILETIME i, k, u;
    GetSystemTimes(&i, &k, &u);
    auto n = [](FILETIME f) { return (ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime; };
    ULONGLONG idle = n(i), total = n(k) + n(u);
    if (total - total0 > 2000000) {  // several plugins share one sample
        if (total0) last = 100.0 * (1.0 - double(idle - idle0) / double(total - total0));
        idle0 = idle;
        total0 = total;
    }
    lua_pushnumber(L, last < 0 ? 0 : last);
    return 1;
}
int systemMemory(lua_State* L) {
    if (!allowed("system")) return luaL_error(L, "missing permission system");
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    GlobalMemoryStatusEx(&m);
    lua_pushnumber(L, double(m.ullTotalPhys - m.ullAvailPhys));
    lua_pushnumber(L, double(m.ullTotalPhys));
    return 2;
}
/// A colour argument: "#RRGGBB", "#RRGGBBAA", or a name from the theme such as "accent" or "accent/40".
Argb checkColor(lua_State* L, int arg) {
    const char* s = luaL_checklstring(L, arg, nullptr);
    const Argb c = currentTheme().resolve(s, 1);
    if (c == 1 && currentTheme().resolve(s, 2) == 2) luaL_error(L, "unknown color '%s'", s);
    return c;
}
int pushColor(lua_State* L, Argb c) {
    char s[10];
    snprintf(s, sizeof s, "#%08X", (unsigned)(c << 8 | c >> 24));
    lua_pushstring(L, s);
    return 1;
}
int themeColor(lua_State* L) { return pushColor(L, checkColor(L, 1)); }
int themeMix(lua_State* L) {
    const Argb a = checkColor(L, 1), b = checkColor(L, 2);
    return pushColor(L, mix(a, b, luaL_checknumber(L, 3)));
}
int themeRadius(lua_State* L) {
    lua_pushinteger(L, currentTheme().radius);
    return 1;
}
int themeDark(lua_State* L) {
    lua_pushboolean(L, currentTheme().dark);
    return 1;
}
int themeName(lua_State* L) {
    lua_pushstring(L, currentTheme().name.c_str());
    return 1;
}
int themeFont(lua_State* L) {
    lua_pushstring(L, currentTheme().font.c_str());
    return 1;
}
void table(lua_State* L, const char* name, std::initializer_list<std::pair<const char*, lua_CFunction>> fns) {
    lua_createtable(L, 0, (int)fns.size());
    for (auto& [k, f] : fns) {
        lua_pushcclosure(L, f, 0);
        lua_setfield(L, -2, k);
    }
    lua_setglobal(L, name);
}
/// Runs inside lua_pcallk, so that even running out of memory here is only an error of the script.
int dispatch(lua_State* L) {
    if (lua_getglobal(L, g_current->function) != kFunction) return 0;
    for (auto& a : g_current->args) {
        if (auto* s = std::get_if<std::string>(&a))
            lua_pushstring(L, s->c_str());
        else if (auto* d = std::get_if<double>(&a))
            lua_pushnumber(L, *d);
        else
            lua_pushnil(L);
    }
    lua_callk(L, (int)g_current->args.size(), 0, 0, nullptr);
    return 0;
}
int setup(lua_State* L) {
    // No io, os, package, debug or coroutine: a plugin cannot reach files, programs or DLLs.
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, "table", luaopen_table, 1);
    luaL_requiref(L, "string", luaopen_string, 1);
    luaL_requiref(L, "math", luaopen_math, 1);
    luaL_requiref(L, "utf8", luaopen_utf8, 1);
    for (auto g : {"dofile", "loadfile", "load", "print", "warn"}) {
        lua_pushnil(L);
        lua_setglobal(L, g);
    }
    lua_pushnil(L);
    lua_setglobal(L, "collectgarbage");
    lua_pushcclosure(L, setMetatable, 0);
    lua_setglobal(L, "setmetatable");
    table(L, "ui",
          {{"set", uiSet},
           {"window", uiWindow},
           {"panel", uiAdd<0>},
           {"text", uiAdd<1>},
           {"bar", uiAdd<2>},
           {"ring", uiAdd<3>},
           {"image", uiAdd<4>},
           {"icon", uiAdd<5>},
           {"animate", uiAnimate},
           {"remove", uiRemove},
           {"clear", uiClear},
           {"close", uiClose},
           {"measure", uiMeasure}});
    table(L, "text", {{"fold", textFold}});
    lua_pushcclosure(L, translate, 0);
    lua_setglobal(L, "tr");
    table(L, "apps",
          {{"pinned", appsPinned},
           {"info", appsInfo},
           {"installed", appsInstalled},
           {"power", appsPower},
           {"windows", appsWindows},
           {"open", appsAct<Action::Open>},
           {"focus", appsAct<Action::Focus>},
           {"minimize", appsAct<Action::Minimize>},
           {"close", appsAct<Action::Close>}});
    table(L, "store", {{"get", storeGet}, {"set", storeSet}});
    table(L, "screen", {{"width", screenSize<SM_CXSCREEN>}, {"height", screenSize<SM_CYSCREEN>}});
    table(L, "theme",
          {{"color", themeColor},
           {"mix", themeMix},
           {"radius", themeRadius},
           {"font", themeFont},
           {"dark", themeDark},
           {"name", themeName}});
    table(L, "clock", {{"now", clockNow}, {"seconds_until", clockUntil}});
    table(L, "system", {{"cpu", systemCpu}, {"memory", systemMemory}});
    return 0;
}
}  // namespace

void setMeasureText(MeasureText f) { g_measure = f; }

Script::Script(const fs::path& dir, const Manifest& m, fs::path settings)
    : permissions(m.permissions), dir(dir), file_(std::move(settings)) {
    loadSettings();
    phrases = loadPhrases(dir / "lang");
    auto code = readText(dir / "src" / "main.lua");
    L_ = lua_newstate(alloc, this, (unsigned)GetTickCount64());
    if (!L_) {
        error = "Lua did not start";
        return;
    }
    lua_pushcclosure(L_, setup, 0);
    if (!run(0)) return;
    if (luaL_loadbufferx(L_, code.data(), code.size(), "@main.lua", "t") != 0) {
        error = lua_tolstring(L_, -1, nullptr);
        return;
    }
    if (run(0)) {
        if (!ui.width)
            error = "main.lua must call ui.window(width, height)";
        else
            update();
    }
}
Script::~Script() {
    if (L_) lua_close(L_);
}

bool Script::run(int args) {
    Script* before = g_current;
    g_current = this;
    deadline = GetTickCount64() + kTimeLimit;
    lua_sethook(L_, hook, kMaskCount, 10000);
    int rc = lua_pcallk(L_, args, 0, 0, 0, nullptr);
    g_current = before;
    if (rc != 0) {
        const char* e = lua_tolstring(L_, -1, nullptr);
        error = e ? e : "unknown error";
    }
    lua_settop(L_, 0);
    if (settingsChanged) saveSettings();
    return rc == 0;
}
bool Script::call(const char* name, std::vector<Arg> values, bool byUser) {
    if (!error.empty()) return false;
    function = name;
    args = std::move(values);
    user = byUser;
    lua_pushcclosure(L_, dispatch, 0);
    const bool ok = run(0);
    user = false;
    return ok;
}
void Script::loadSettings() {
    if (file_.empty() || !fs::exists(file_)) return;
    try {
        const Json j = Json::parse(readText(file_, 2 << 20));
        if (auto* o = std::get_if<Json::Obj>(&j.v))
            for (auto& [k, v] : *o)
                if (auto* s = std::get_if<std::string>(&v.v)) settings[k] = *s;
    } catch (const std::exception&) {  // damaged: the plugin starts with its defaults
    }
}
void Script::saveSettings() {
    settingsChanged = false;
    if (file_.empty()) return;
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    auto tmp = file_;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
        const char* comma = "{\n  ";
        for (auto& [k, v] : settings) {
            f << comma << jsonText(k) << ": " << jsonText(v);
            comma = ",\n  ";
        }
        f << (settings.empty() ? "{}\n" : "\n}\n");
        if (!f) return;
    }
    fs::rename(tmp, file_, ec);
}
}  // namespace fp
