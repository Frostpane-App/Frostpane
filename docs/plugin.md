# How to write a plugin

A plugin is a folder in `example/` (after the program is installed, it is in `plugins\`). Its name must be the same as the `id` in the manifest.

```
example/my-plugin/
  manifest.json
  README.md        the description shown by the store
  LICENSE
  src/main.lua     appearance and behavior
```

## manifest.json

```json
{
  "id": "my-plugin",
  "name": "My plugin",
  "version": "1.0.0",
  "author": "Name",
  "description": "One sentence.",
  "interval": 1000,
  "permissions": []
}
```

- `icon`, `color` – optional: an icon code from the Segoe Fluent Icons font (e.g. `E823`) and the color of its background
- `interval` – how often, in milliseconds, `update()` is called (16 to 3600000)
- `permissions` – what else the plugin is allowed to do; the user sees this in the store before installing

| Permission | What it is for |
| --- | --- |
| `"system"` | `system.cpu()`, `system.memory()` |
| `"apps"` | program icons, the window list, launching, dragging onto the widget |
| `"taskbar"` | hiding the Windows taskbar |
| `"power"` | locking, sleeping, restarting, and shutting down the computer |
| `"files"` | folders and files, a custom File Explorer window |
| `"status"` | notifications, sound, music, network, Wi-Fi, and Bluetooth |
| `"settings"` | reads and changes Windows settings, lists and uninstalls programs |

`python tools/new_plugin.py my-plugin` creates a plugin skeleton for you. Larger examples are `example/dock`, `example/topbar`, `example/start`, `example/files`, `example/status`, and `example/settings`. How to show a plugin to other people is in [store.md](store.md).

## src/main.lua

```lua
ui.window(200, 80)
ui.panel("background", { width = 200, height = 80, radius = "theme", color = "widget", color2 = "widget2", border = "widgetBorder" })
ui.text("time", { x = 20, y = 20, width = 160, size = 32, color = "text" })

function update()
  local t = clock.now()
  ui.set("time", "text", string.format("%d:%02d", t.hour, t.min))
end
```

### Elements

| Function | What it draws |
| --- | --- |
| `ui.panel(id, {x, y, width, height, radius, color, color2, border, glass})` | a rectangle; `color2` makes a gradient, `glass = true` blurs what is behind it |
| `ui.text(id, {x, y, width, size, weight, font, color, align, text})` | a single line of text |
| `ui.bar(id, {x, y, width, height, radius, value, color, track})` | an indicator from 0 to 100 |
| `ui.ring(id, {x, y, size, thickness, value, color, track})` | a circular indicator from 0 to 100 |
| `ui.image(id, {x, y, width, height, radius, src})` | a .png or .jpg image from the plugin folder, e.g. `src = "images/logo.png"` |
| `ui.icon(id, {x, y, size, app})` | a program icon; requires the `apps` permission |
| `ui.icon(id, {x, y, size, file})` | the icon or thumbnail of a file by its path; requires the `files` permission |

Every element also supports:

- `visible = false` hides it; `opacity` is transparency from 0 to 1
- `button = true` turns it into a button (see Mouse and keyboard)
- `menu = "Close|Remove"` adds items to the button's right-click menu; `-` is a line
- `hold = true` turns the button into a slider, see `hold()`
- `cursor = "arrow"` or `"text"` changes the mouse pointer over the button

You can print Windows symbols as text: `font = "Segoe Fluent Icons", text = utf8.char(0xE767)`.

A widget can have glass on one panel, with a color that is at least somewhat transparent (`"widget/80"`) and corner rounding of at most 12. With themes without glass, it is not drawn.

### Changes and animation

| Function | What it does |
| --- | --- |
| `ui.set(id, property, value)` | changes an element that has been created |
| `ui.animate(id, property, value, ms)` | smoothly changes a number or color; without `ms`, over 200 ms |
| `ui.remove(id)`, `ui.clear()` | deletes an element; deletes all of them |
| `ui.close()` | closes the window with `popup` |
| `ui.measure(text, size, weight, font)` | the width of the text |

### Window

`ui.window(width, height)` is required and can be called again when the size needs to change. The user drags the widget wherever they want. A third value pins it to an edge:

```lua
ui.window(screen.width(), 40, { anchor = "top", margin = 0, reserve = 40, top = true })
```

- `anchor` – `top`, `bottom`, `left`, `right`, `center`, `top-left`, `top-right`, `bottom-left`, `bottom-right`
- `margin` – the distance from the edge; 12 by default
- `top = true` – above other windows; it hides itself during a full-screen game or movie
- `reserve` – how much space at the edge other windows should leave free
- `replace_taskbar = true` – hides the Windows taskbar while the widget is running. Only with `anchor = "bottom"`, `reserve`, and the `taskbar` permission.
- `popup = "start"` – a custom Start menu. The window is hidden, `apps.open("start")` from another plugin opens it, and it closes when the user clicks elsewhere. Only with `anchor`.
- `popup = "status"` – the same for a notification panel; `apps.open("notifications")` and `apps.open("quick-settings")` open it
- `app = "files"` – an ordinary window that can be resized and switched to with Alt+Tab; `apps.open("files")` opens it. `title` is the height of the strip at the top by which the window is dragged. Requires the `files` permission, without `anchor`.
- `app = "settings"` – the same in place of Windows Settings; `apps.open("ms-settings:")` opens it. Requires the `settings` permission.

A window with `app` is controlled by `ui.minimize()`, `ui.maximize()`, `ui.close()`, and `ui.caption(text)`, which sets its title.

`screen.width()` and `screen.height()` return the size of the primary monitor.

### Mouse and keyboard

Frostpane calls these functions when your script defines them:

| Function | When |
| --- | --- |
| `update()` | regularly according to `interval`, and after the theme changes |
| `click(id, button)` | a click on an element with `button = true`; `button` is `"left"` or `"middle"` |
| `hover(id)` | the mouse moved onto a different button; `nil` when it is not over any |
| `move(x, y)` | mouse movement; `nil` when it has left |
| `wheel(id, delta)` | the scroll wheel; `delta` is 1 for up and -1 for down |
| `menu(id, text)` | the user chose an item from `menu` |
| `open(from)`, `close()` | the window with `popup` or `app` opened or closed; `from` is `"top"` or `"bottom"` |
| `hold(id, x, y)` | the user holds and drags an element with `hold = true` |
| `resize(width, height, full)` | the window with `app` changed its size; `full` is not `nil` when it covers the whole screen |
| `double(id)` | a double click on an element with `double = true` |
| `drag(id)` | the user started dragging an element with `drag = true`; call `files.drag()` |
| `progress(percent, error)` | how far the work with files is; `-1` means unknown, `nil` means it has ended |
| `conflict(count, name)` | the files already exist in the target; ask the user and call `files.answer()` |
| `opened(folder)` | a shortcut to a folder or an extracted archive was opened |
| `input(text)` | the user typed something; only in a window with `popup` |
| `key(name)` | a key in a window with `popup`: `enter`, `escape`, `backspace`, `delete`, `tab`, `up`, `down`, `left`, `right`, `home`, `end`, `pageup`, `pagedown` |
| `drop(path)` | a file or folder was dragged onto the widget; requires the `apps` permission. In a window with `app` it is `drop(paths, id, keys)` |

In a window with `app`, `click` has a third value, such as `"ctrl+shift"`, and is also called for the `"right"` button. `key` also receives shortcuts there: `ctrl+c`, `alt+left`, `f2`. In `key("ctrl+v")` you can call `ui.paste()` and the text from the clipboard arrives in `input`.

```lua
ui.panel("button", { width = 120, height = 36, radius = 8, color = "control", button = true })

function hover(id)
  ui.animate("button", "color", id == "button" and "accent" or "control", 120)
end
function click(id)
  store.set("clicks", (store.get("clicks") or 0) + 1)
end
```

### Programs and windows (`apps` permission)

| Function | What it does |
| --- | --- |
| `apps.pinned()` | programs pinned to the taskbar: a list of `{name, exe, app}` |
| `apps.windows()` | open windows: a list of `{id, title, exe, app, active, minimized}` |
| `apps.installed()` | all apps from the Start menu in alphabetical order: a list of `{name, app, key}`; `key` is the name used for searching. It is empty for the first moment after startup. |
| `apps.info(path)` | `{name, exe, app}`, or `nil` when the file does not exist |
| `apps.open(target)` | opens a program, shortcut, folder, `https://` address, or `ms-settings:` page |
| `apps.focus(id)`, `apps.minimize(id)`, `apps.close(id)` | switches to a window, hides it, closes it |

`app` belongs in `ui.icon` and `apps.open`. Use `exe` to tell that a window belongs to a program.

`apps.open` also handles parts of Windows: `"start"`, `"search"`, `"quick-settings"`, `"notifications"`, `"files"`, and `"desktop"`. `"frostpane"` opens the Frostpane window. When a plugin for that part is installed, the plugin opens instead.

`apps.power("lock")` locks the computer. It also supports `"sleep"`, `"signout"`, `"restart"`, and `"shutdown"`, all with the `power` permission.

Opening, closing, and shutting down are only possible in `click`, `double`, `menu`, `key`, `wheel`, `hold`, `drag`, and `drop` — that is, when the user has done something. A plugin must not launch a file from its own folder or anything from another computer.

### Files (`files` permission)

| Function | What it does |
| --- | --- |
| `files.places()` | the user's folders and drives: a list of `{name, path, free, total}`; `free` and `total` only for drives |
| `files.list(path, {query, sort, descending, hidden})` | loads a folder; with `query` it also searches subfolders; `sort` is `name`, `date`, `size`, or `type`. When it is done, `listed(path, error)` is called. |
| `files.count()` | how many items there are; the second value is `true` when the search did not list everything |
| `files.item(i)`, `files.path(i)` | `{name, path, folder, hidden, type, date, size}`, or just the path |
| `files.find(path)`, `files.next(start, from)` | the position of an item by its path, or by the start of its name |
| `files.open(path)` | opens a file; for a shortcut to a folder it calls `opened(folder)` instead |
| `files.openers(path)` | programs that can open it: `{id, name, icon}`; `nil` for the first moment |
| `files.open_with(path, id)` | opens it in one of them; without `id`, Windows asks |
| `files.info(paths)` | `{created, changed, opened, readonly, hidden, size, files, folders, ready}`; it counts in the background, so keep asking until `ready` |
| `files.set(path, "hidden", true)` | hides the file, or `"readonly"` makes it read-only |
| `files.explorer`, `properties` | shows it in Windows File Explorer, opens the Windows properties window |
| `files.new_folder(where, name)`, `files.new_file(where, name)` | creates a folder or an empty `.txt` and returns its path |
| `files.extract(archive)`, `files.compress(paths)` | extracts into a new folder and calls `opened(folder)`; packs into a ZIP next to the files |
| `files.list("recycle-bin")` | the Recycle Bin; its items also have `origin`, the place they were deleted from |
| `files.restore(paths)`, `files.erase(paths)`, `files.empty_bin()` | restores, deletes forever, empties; the first two only take paths from the bin |
| `files.answer(what)` | the answer to `conflict`: `"replace"`, `"both"`, `"skip"`, or `"cancel"` |
| `files.stop()` | stops what is running |
| `files.rename(path, name)` | returns `nil` when the name is not valid |
| `files.trash`, `copy`, `cut`, `paste(folder)`, `copy_to(paths, folder)`, `move_to(paths, folder)`, `drag` | work with files; several paths are written one per line |

When the folder on the screen changes, `changed()` is called. A plugin cannot read what is inside files. Deleting always goes through the Recycle Bin.

### Computer status (`status` permission)

| Function | What it does |
| --- | --- |
| `status.get()` | `volume`, `muted`, `network` (`wifi`, `cable`, `none`), `network_name`, `wifi`, `bluetooth`, `battery`, `charging`, `title`, `artist`, `player`, `playing`, `count`, `allowed`. What the computer does not have is `-1`. It returns `nil` for the first moment. |
| `status.notifications()` | notifications from the newest: `{id, name, app, title, text, time}` |
| `status.dismiss(id)`, `status.dismiss_all()` | deletes notifications |
| `status.volume(0 to 100)`, `status.mute(true)` | sound |
| `status.play()`, `status.next()`, `status.previous()` | music and video |
| `status.wifi(true)`, `status.bluetooth(true)` | turns it on or off |

### Windows settings (`settings` permission)

| Function | What it does |
| --- | --- |
| `settings.get()` | a table of values: switches are `0` or `1` (`dark_apps`, `transparency`, `animations`, `game_mode`, ...), sliders are numbers (`mouse`, `wheel`, `double_click`, ...), and the rest is text (`computer`, `windows`, `processor`, ...); what the computer does not have is `-1` |
| `settings.set(name, value)` | changes one of them; returns `true` when Windows accepted it |
| `settings.list(kind)` | a list of `{id, name, note, on, value, icon}`, an error (`"failed"`, `"admin"`), and whether something is still going on; `nil` for the first moment |
| `settings.change(kind, id, value, text)` | changes an item of the list |

Kinds of lists: `outputs`, `inputs`, `mixer`, `resolutions`, `rates`, `scales`, `brightness`, `plans`, `drives`, `bin`, `networks`, `wifi`, `bluetooth`, `printers`, `wallpapers`, `accents`, `fonts`, `programs`, `startup`, `notifiers`, `zones`, `keyboards`, `privacy`, `security`, `updates`, `history`. What each value means is described in `include/Core/lists.hpp`. A new resolution or refresh rate goes back by itself after 15 seconds unless you confirm it with `settings.change("resolutions", "keep")`. Anything can be changed only after the user has done something.

### Other functions

| Function | What it does |
| --- | --- |
| `store.get(name)`, `store.set(name, value)` | a setting that persists until next time; it is stored as text, and `nil` deletes the item |
| `tr(text)` | the translation of a text from the plugin's `lang/<language>.json`, otherwise the same text |
| `text.fold(text)` | lowercase without diacritics; useful for searching |
| `theme.color(color)` | a theme color as `#RRGGBBAA` |
| `theme.mix(color, color, 0 to 1)` | mixes two colors |
| `theme.radius()`, `theme.font()`, `theme.name()` | the theme's corner rounding, font, and name |
| `theme.dark()` | `true` for a dark theme |
| `clock.now()` | a table with `year, month, day, wday, hour, min, sec` |
| `clock.seconds_until(year, month, day)` | seconds until midnight on the given day |
| `system.cpu()` | CPU usage in % |
| `system.memory()` | used and total memory in bytes |

Colors are written as `#RRGGBB`, `#RRGGBBAA`, or by a theme color name: `"accent"`, `"text"`, `"track"`. Adding `/40` makes a color more transparent (40%). Elements using names are recolored automatically when the user changes the theme. `radius = "theme"` uses the theme's corner rounding. All the names are in [theme.md](theme.md).

## Translations

Write the texts in the code and in the manifest in English and wrap them in `tr("Open")`. The translation is in `lang/cs.json`: `{"Open": "Otevřít"}`. The language follows Windows. `python tools/check.py` finds texts that have no translation.

## Limitations

A plugin has no access to file contents, DLLs, or the internet (`io`, `os`, `require`, and `load` are missing). A script is stopped if a single call takes longer than 250 ms or if it uses more than 32 MB of memory. Exception: a single very expensive search through `string.find` cannot be interrupted, so only install plugins from people you trust.
