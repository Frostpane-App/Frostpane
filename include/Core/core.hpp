#pragma once
// Frostpane core: plugin format, installation and the Lua host. No windows are created here.
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct lua_State;
namespace fp {
namespace fs = std::filesystem;

std::wstring wide(std::string_view utf8);
std::string utf8(std::wstring_view w);
/// The text as a JSON string, with quotes.
std::string jsonText(std::string_view);
std::string readBytes(const fs::path&, size_t limit);
std::string readText(const fs::path&, size_t limit = 1 << 20);  // without BOM and \r

/// The texts in the code are English. Their translations are in lang/<code>.json: {"English": "translated"}.
const std::string& language();  // of Windows, for example "cs"
void setLanguage(std::string code);
std::map<std::string, std::string> loadPhrases(const fs::path& folder);
void useLanguage(const fs::path& folder);  // for tr()
std::string tr(const std::string& english);
std::wstring trw(const std::string& english);

struct Json {
    using Arr = std::vector<Json>;
    using Obj = std::map<std::string, Json>;
    std::variant<std::nullptr_t, bool, double, std::string, Arr, Obj> v = nullptr;
    static Json parse(std::string_view);
};

struct Manifest {
    std::string id, name, version, author, description;
    std::string icon = "E71D", color = "#6B7A8F";  // Segoe Fluent Icons code and tile colour
    std::set<std::string> permissions;
    int interval = 1000;  // milliseconds between update() calls
};
bool validId(std::string_view);
/// Reads and checks a plugin folder. Throws std::runtime_error with a readable reason.
Manifest loadManifest(const fs::path& dir);

struct Element {
    std::string id, type;
    std::map<std::string, std::string> props;
    double num(const char* key, double fallback) const;
    std::string str(const char* key, const char* fallback = "") const;
};
struct Bounds {
    double x = 0, y = 0, width = 0, height = 0;
};
Bounds boundsOf(const Element&);
/// A property on its way to another value: ui.animate().
struct Tween {
    std::string id, prop, from, to;
    double start = 0, ms = 0;
};
/// What the script drew with ui.window(), ui.panel(), ui.text() and the others.
struct UiDoc {
    int width = 0, height = 0;
    std::string anchor;            // "" = the user puts the widget anywhere; otherwise an edge or a corner
    int margin = 12, reserve = 0;  // distance from the edge; space that other windows leave free
    bool top = false;              // above the other windows instead of below them
    bool replaceTaskbar = false;   // hide the Windows taskbar and take its place
    std::string popup;             // "start": hidden until the user opens the Start menu, takes the keyboard
    std::string app;               // "files" or "settings": an ordinary window, opened instead of the one of Windows
    std::string caption;           // of that window; for Alt+Tab and docks
    int title = 0;                 // height of the strip at the top by which it can be moved
    bool moved = false;            // one of the lines above has changed
    bool dirty = true;             // something to redraw
    std::vector<Element> elements;
    std::vector<Tween> tweens;
    Element* find(std::string_view id);
    const Element* at(double x, double y) const;  // the topmost visible button there
    void set(Element&, const std::string& prop, std::string value);
    bool step(double now);  // moves the animations; true while some are running
};
double nowMs();

struct Block {
    enum Kind { Heading, Paragraph, Item, Code, Rule } kind;
    int level = 0;
    std::string text;
};
std::vector<Block> parseMarkdown(std::string_view);

/// A value given to a function of the script.
using Arg = std::variant<std::nullptr_t, double, std::string>;
/// What the script wants from the app. Done after the script returns.
struct Action {
    enum Kind { Open, Focus, Minimize, Close, Keys, Power, Hide, Shrink, Grow, Paste, Files } kind;
    // Hide, Shrink (minimize), Grow (maximize or back): the plugin's own window
    std::string target{};  // for Open; for Power: lock, sleep, signout, restart, shutdown; for Files: what to do
    long long window = 0;  // for Keys: the key pressed together with the Windows key, or 0
    std::vector<std::string> paths{};  // for Files
    std::string to{};                  // for Files: the folder or the new name
};
/// Small letters without accents, for searching.
std::string foldText(std::string_view);
/// Width of a text; set by the app, because the core draws nothing.
using MeasureText = double (*)(const std::string& text, const std::string& font, double size, int weight);
void setMeasureText(MeasureText);

struct Listing;
struct ListRequest;
/// One running Lua script. It can touch only its own UI and the APIs it has permission for.
class Script {
public:
    /// `settings`: the file for store.set(); without it nothing is kept.
    Script(const fs::path& dir, const Manifest&, fs::path settings = {});
    ~Script();
    Script(const Script&) = delete;
    Script& operator=(const Script&) = delete;
    bool update() { return call("update"); }
    /// Calls a function of the script if it has one; false after an error.
    /// `user`: the user has just clicked or dropped something, so the script may open programs.
    bool call(const char* function, std::vector<Arg> args = {}, bool user = false);
    UiDoc ui;
    std::string error;
    std::set<std::string> permissions;
    std::map<std::string, std::string> phrases;  // for tr() in Lua
    std::vector<Action> actions;
    std::shared_ptr<const Listing> listing;  // the last finished files.list()
    std::shared_ptr<ListRequest> request;    // a new files.list() for the app to run
    const fs::path dir;
    bool user = false;
    size_t memory = 0;
    unsigned long long deadline = 0;

    // For the functions that Lua calls:
    const char* function = nullptr;
    std::vector<Arg> args;
    std::map<std::string, std::string> settings;
    bool settingsChanged = false;

private:
    bool run(int args);
    void loadSettings();
    void saveSettings();
    fs::path file_;
    lua_State* L_ = nullptr;
};

struct State {
    bool enabled = false, placed = false;
    int x = 0, y = 0;
};

/// The catalog (read only, shipped with the app) and the installed plugins (user data).
class Manager {
public:
    Manager(fs::path catalog, fs::path data);
    void scan();
    void install(const std::string& id) { install(id, catalog_ / wide(id)); }
    void install(const std::string& id, const fs::path& from);
    /// Replaces the installed copy; the settings and the position stay.
    void update(const std::string& id, const fs::path& from);
    fs::path catalogDir(const std::string& id) const { return catalog_ / wide(id); }
    void uninstall(const std::string& id);
    void save() const;
    fs::path dirOf(const std::string& id) const;  // installed copy first, then the catalog
    fs::path settingsOf(const std::string& id) const;
    bool installed(const std::string& id) const { return states.count(id) != 0; }
    std::map<std::string, Manifest> plugins;
    std::map<std::string, Manifest> catalog;  // as shipped; the installed copy can be older
    std::map<std::string, State> states;
    std::vector<std::string> problems;

private:
    fs::path installedDir(const std::string& id) const;
    void copyIn(const std::string& id, const fs::path& from);
    fs::path catalog_, data_;
};
}  // namespace fp
