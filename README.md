# Frostpane

A store for widgets, docks, and bars for Windows. It comes with a dock, a Start menu, a top bar, a file manager, Windows settings, and a notification panel. The core is written in C++, and plugins are written in Lua.

## Files after installation

| File | What it contains |
| --- | --- |
| `Frostpane.exe` | only launches the program |
| `Frostpane.dll` | the store window and widgets |
| `Frostpane.Core.dll` | the plugin format, installation, and running Lua |
| `Uninstall.exe` | uninstalls the program |
| `lua55.dll` | Lua 5.5 |
| `plugins\` | the plugin catalog |
| `themes\` | appearance themes |
| `lang\` | translations; the texts in the code are in English |

Installed plugins, custom themes, and settings are in `%LOCALAPPDATA%\Frostpane`.

## Building

You need MSYS2 with the MinGW-w64 GCC, CMake, and Ninja packages (the `mingw64\bin` folder must be in PATH).

```
cmake --preset release
cmake --build build
ctest --preset release
```

## Installation

```
powershell -ExecutionPolicy Bypass -File install.ps1
```

The program installs to `Program Files\Frostpane`. Choose a different folder with `-Dir`. Uninstall it in Windows Settings (Apps, Installed apps) or with `Uninstall.exe` in the program folder.

Source code: `src/App` and `src/Core`, headers in `include`, example plugins in `example`, themes in `assets/themes`.

## Tools

They require Python 3.10 or newer; nothing else needs to be installed.

| Command | What it does |
| --- | --- |
| `python tools/new_plugin.py my-plugin` | creates a plugin |
| `python tools/new_theme.py pink "#FF4D8D"` | makes a theme from a single color |
| `python tools/check.py` | building, tests, translations, and formatting all at once |
| `python benchmark/bench.py` | measures startup, CPU, and memory |

## Guides

Showing Frostpane on Discord: [discord/README.md](discord/README.md)

How to write your own plugin: [docs/plugin.md](docs/plugin.md)

How to make your own theme: [docs/theme.md](docs/theme.md)

Plugins from other people and how to add yours: [docs/store.md](docs/store.md)
