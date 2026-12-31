# Frostpane

Obchod s widgety, docky a lištami pro Windows. Jádro je v C++, pluginy se píšou v Lue.

## Soubory po instalaci

| Soubor | Co obsahuje |
| --- | --- |
| `Frostpane.exe` | jen spouští program |
| `Frostpane.dll` | okno obchodu a widgety |
| `Frostpane.Core.dll` | formát pluginů, instalace, spouštění Luy |
| `Uninstall.exe` | odinstaluje program |
| `lua55.dll` | Lua 5.5 |
| `plugins\` | katalog pluginů |
| `themes\` | motivy vzhledu |

Nainstalované pluginy, vlastní motivy a nastavení jsou v `%LOCALAPPDATA%\Frostpane`.

## Překlad

Potřebuješ MSYS2 s balíčky MinGW-w64 GCC, CMake a Ninja (složka `mingw64\bin` musí být v PATH).

```
cmake --preset release
cmake --build build
ctest --preset release
```

## Instalace

```
powershell -ExecutionPolicy Bypass -File install.ps1
```

Program se nainstaluje do `Program Files\Frostpane`. Jinou složku zvolíš přes `-Dir`. Odinstaluješ ho v Nastavení Windows (Aplikace, Nainstalované aplikace) nebo přes `Uninstall.exe` ve složce programu.

Zdrojový kód: `src/App` a `src/Core`, hlavičky v `include`, ukázkové pluginy v `example`, motivy v `assets/themes`.

## Nástroje

Potřebují Python 3.10 nebo novější, nic dalšího se neinstaluje.

| Příkaz | Co dělá |
| --- | --- |
| `python tools/new_plugin.py muj-plugin` | založí plugin |
| `python tools/new_theme.py ruzovy "#FF4D8D"` | udělá motiv z jedné barvy |
| `python tools/check.py` | překlad, testy a formátování najednou |
| `python benchmark/bench.py` | změří spuštění, procesor a paměť |

## Návody

Ukazovat Frostpane na Discordu: [discord/README.md](discord/README.md)

Jak napsat vlastní plugin: [docs/plugin.md](docs/plugin.md)

Jak udělat vlastní motiv: [docs/theme.md](docs/theme.md)
