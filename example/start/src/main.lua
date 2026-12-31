-- Settings
local WIDTH, HEIGHT = 640, 588
local COLUMNS, ROWS = 6, 3       -- the grid of all apps
local RESULTS = 8                -- rows of search results
local WEB = "https://www.google.com/search?q="

local PAD = 24
local CELL, TALL = (WIDTH - 2 * PAD) / COLUMNS, 88
local CLEAR = "#00000001"        -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"
local ALPHABET = "#abcdefghijklmnopqrstuvwxyz"

local SETTINGS = {
  { "Windows Settings", "ms-settings:" }, { "Sound", "ms-settings:sound" },
  { "Display and resolution", "ms-settings:display" }, { "Bluetooth and devices", "ms-settings:bluetooth" },
  { "Network, Wi-Fi and internet", "ms-settings:network" }, { "Windows Update", "ms-settings:windowsupdate" },
  { "Installed apps, uninstall", "ms-settings:appsfeatures" }, { "Default apps", "ms-settings:defaultapps" },
  { "Startup apps", "ms-settings:startupapps" }, { "Background and wallpaper", "ms-settings:personalization-background" },
  { "Colors, dark mode", "ms-settings:colors" }, { "Storage and disk space", "ms-settings:storagesense" },
  { "Power and sleep", "ms-settings:powersleep" }, { "Mouse", "ms-settings:mousetouchpad" },
  { "Date and time", "ms-settings:dateandtime" }, { "About this computer", "ms-settings:about" },
}
local BUTTONS = {  -- id, symbol, label
  { "explorer", 0xE8B7, "File Explorer" }, { "settings", 0xE713, "Settings" },
  { "lock", 0xE72E, "Lock" }, { "sleep", 0xE708, "Sleep" },
  { "restart", 0xE777, "Restart" }, { "shutdown", 0xE7E8, "Shut down" },
}

local all = {}         -- all apps in alphabetical order
local often = {}       -- the most used ones, the first row
local results = {}     -- what the search has found
local query = ""
local scroll = 0       -- by how many rows the grid is scrolled
local selected = 0     -- the selected item, 0 = none
local armed, armed_for = nil, 0  -- shutting down waits for the second click
local hovered = nil
local letters = {}       -- letter -> number of its first app

-- How many times an app was opened: lines "count<tab>app"
local function counts()
  local list = {}
  for n, app in (store.get("counts") or ""):gmatch("(%d+)\t([^\n]+)") do
    list[#list + 1] = { n = tonumber(n), app = app }
  end
  return list
end
local function count(app)
  local list, found = counts(), false
  for _, c in ipairs(list) do
    if c.app == app then c.n, found = c.n + 1, true end
  end
  if not found then list[#list + 1] = { n = 1, app = app } end
  table.sort(list, function(a, b) return a.n > b.n end)
  local lines, size = {}, 0
  for i = 1, math.min(#list, 24) do
    local line = list[i].n .. "\t" .. list[i].app
    size = size + #line + 1
    if size > 4000 then break end
    lines[i] = line
  end
  store.set("counts", table.concat(lines, "\n"))
end

local function collect()
  all = apps.installed()
  local by_app, by_key, used = {}, {}, {}
  letters = {}
  for i, a in ipairs(all) do
    by_app[a.app] = a
    by_key[a.key] = a
    local letter = a.key:match("^%l") or "#"
    letters[letter] = letters[letter] or i
  end
  often = {}
  local function add(a)
    if a and #often < COLUMNS and not used[a.key] then
      used[a.key] = true
      often[#often + 1] = a
    end
  end
  for _, c in ipairs(counts()) do add(by_app[c.app]) end
  for _, p in ipairs(apps.pinned()) do  -- at first the pinned ones
    local key = text.fold(p.name)
    add(by_key[key] or { name = p.name, app = p.app, key = key })
  end
end

local function search()
  results = {}
  local words = text.fold(query)
  if words == "" then return end
  local opened = {}
  for _, c in ipairs(counts()) do opened[c.app] = c.n end
  local function rate(key)
    local at = key:find(words, 1, true)
    if not at then return nil end
    if at == 1 then return 0 end
    return key:sub(at - 1, at - 1):find("[%w]") and 200 or 100
  end
  for _, a in ipairs(all) do
    local r = rate(a.key)
    if r then results[#results + 1] = { name = a.name, app = a.app, note = tr("App"), rate = r - math.min(50, opened[a.app] or 0) } end
  end
  for _, s in ipairs(SETTINGS) do
    local r = rate(text.fold(tr(s[1])))
    if r then results[#results + 1] = { name = tr(s[1]), target = s[2], glyph = 0xE713, note = tr("Settings"), rate = r + 20 } end
  end
  table.sort(results, function(a, b)
    if a.rate ~= b.rate then return a.rate < b.rate end
    return a.name < b.name
  end)
  while #results > RESULTS - 1 do results[#results] = nil end
  local encoded = query:gsub("[^%w]", function(c) return string.format("%%%02X", c:byte()) end)
  results[#results + 1] = { name = tr("Search the web for") .. " \"" .. query .. "\"", target = WEB .. encoded, glyph = 0xE774, note = "Google" }
end

local function item(i)  -- item number i as it is on the screen
  if query ~= "" then return results[i] end
  if i <= COLUMNS then return often[i] end
  return all[scroll * COLUMNS + i - COLUMNS]
end

local function show_message()
  local message = ""
  if armed then
    message = armed == "shutdown" and tr("Click again to shut down") or tr("Click again to restart")
  else
    for _, b in ipairs(BUTTONS) do if b[1] == hovered then message = tr(b[3]) end end
  end
  ui.set("message", "text", message)
  ui.set("message", "color", armed and "error" or "muted")
end

-- The alphabet: highlights the letters of the apps that can be seen now
local function show_letters(visible)
  local now = {}
  for i = 1, COLUMNS * ROWS do
    local a = all[scroll * COLUMNS + i]
    if a then now[a.key:match("^%l") or "#"] = true end
  end
  for letter in ALPHABET:gmatch(".") do
    local id = "letter" .. letter
    ui.set(id, "visible", visible)
    ui.set(id, "button", letters[letter] ~= nil)
    ui.set(id, "color", not letters[letter] and "muted/30" or (now[letter] or hovered == id) and "accent" or "text")
  end
end

local function show()
  local searching = query ~= ""
  ui.set("query", "text", searching and query or tr("Search apps and settings"))
  ui.set("query", "color", searching and "text" or "muted")
  ui.set("caret", "x", PAD + 44 + (searching and math.min(WIDTH - 2 * PAD - 70, ui.measure(query, 16)) or 0))
  ui.set("often", "visible", not searching)
  ui.set("all", "visible", not searching)
  for i = 1, COLUMNS * (ROWS + 1) do
    local a = not searching and item(i) or nil
    ui.set("cell" .. i, "visible", a ~= nil)
    ui.set("cicon" .. i, "visible", a ~= nil)
    ui.set("cname" .. i, "visible", a ~= nil)
    if a then
      ui.set("cicon" .. i, "app", a.app)
      ui.set("cname" .. i, "text", a.name)
      ui.set("cell" .. i, "color", i == selected and "selected" or hovered == "cell" .. i and "hover" or CLEAR)
    end
  end
  for i = 1, RESULTS do
    local r = searching and results[i] or nil
    ui.set("row" .. i, "visible", r ~= nil)
    ui.set("rname" .. i, "visible", r ~= nil)
    ui.set("rnote" .. i, "visible", r ~= nil)
    ui.set("ricon" .. i, "visible", r ~= nil and r.app ~= nil)
    ui.set("rglyph" .. i, "visible", r ~= nil and r.glyph ~= nil)
    if r then
      if r.app then ui.set("ricon" .. i, "app", r.app) else ui.set("rglyph" .. i, "text", utf8.char(r.glyph)) end
      ui.set("rname" .. i, "text", r.name)
      ui.set("rnote" .. i, "text", r.note)
      ui.set("row" .. i, "color", i == selected and "selected" or hovered == "row" .. i and "hover" or CLEAR)
    end
  end
  show_letters(not searching)
  -- scroll bar
  local rows = math.ceil(#all / COLUMNS)
  local needed = not searching and rows > ROWS
  ui.set("bar", "visible", needed)
  if needed then
    local space = ROWS * TALL
    local length = math.max(30, space * ROWS / rows)
    ui.set("bar", "height", length)
    ui.animate("bar", "y", 224 + (space - length) * scroll / (rows - ROWS), 120)
  end
  show_message()
end

local function launch(i)
  local a = item(i)
  if not a then return end
  apps.open(a.app or a.target)
  if a.app then count(a.app) end
  ui.close()
end

local function scroll_to(row)
  scroll = math.max(0, math.min(row, math.ceil(#all / COLUMNS) - ROWS))
end

-- Look
ui.window(WIDTH, HEIGHT, { anchor = "bottom", margin = 12, popup = "start" })
ui.panel("back", { width = WIDTH, height = HEIGHT, radius = "theme", glass = true, color = "widget/85", border = "widgetBorder" })
ui.panel("field", { x = PAD, y = 20, width = WIDTH - 2 * PAD, height = 44, radius = 10, color = "control" })
ui.text("glass", { x = PAD + 14, y = 33, width = 24, size = 16, font = FLUENT, text = utf8.char(0xE721), color = "muted" })
ui.text("query", { x = PAD + 44, y = 31, width = WIDTH - 2 * PAD - 60, size = 16 })
ui.panel("caret", { x = PAD + 44, y = 32, width = 2, height = 20, color = "accent" })
ui.text("often", { x = PAD + 8, y = 80, width = 300, size = 13, weight = 600, text = tr("Often used"), color = "muted" })
ui.text("all", { x = PAD + 8, y = 200, width = 300, size = 13, weight = 600, text = tr("All apps"), color = "muted" })
for i = 1, #ALPHABET do
  local letter = ALPHABET:sub(i, i)
  local step = (WIDTH - 2 * PAD - 140) / #ALPHABET
  ui.text("letter" .. letter, { x = PAD + 132 + (i - 1) * step, y = 199, width = step, size = 13, weight = 600, align = "center", text = letter:upper() })
end
for i = 1, COLUMNS * (ROWS + 1) do
  local x = PAD + (i - 1) % COLUMNS * CELL
  local y = i <= COLUMNS and 104 or 224 + ((i - 1) // COLUMNS - 1) * TALL
  ui.panel("cell" .. i, { x = x + 2, y = y, width = CELL - 4, height = TALL - 4, radius = 10, color = CLEAR, button = true })
  ui.icon("cicon" .. i, { x = x + CELL / 2 - 20, y = y + 10, size = 40 })
  ui.text("cname" .. i, { x = x + 8, y = y + 58, width = CELL - 16, size = 12, align = "center", color = "text" })
end
ui.panel("bar", { x = WIDTH - 12, y = 224, width = 4, height = 40, radius = 2, color = "track" })
for i = 1, RESULTS do
  local y = 80 + (i - 1) * 50
  ui.panel("row" .. i, { x = PAD, y = y, width = WIDTH - 2 * PAD, height = 48, radius = 10, color = CLEAR, button = true })
  ui.icon("ricon" .. i, { x = PAD + 12, y = y + 8, size = 32 })
  ui.text("rglyph" .. i, { x = PAD + 12, y = y + 13, width = 32, size = 20, align = "center", font = FLUENT, color = "accent" })
  ui.text("rname" .. i, { x = PAD + 58, y = y + 14, width = WIDTH - 2 * PAD - 170, size = 15, color = "text" })
  ui.text("rnote" .. i, { x = WIDTH - PAD - 112, y = y + 16, width = 100, size = 12, align = "right", color = "muted" })
end
ui.panel("line", { x = PAD, y = 506, width = WIDTH - 2 * PAD, height = 1, color = "line" })
ui.text("message", { x = PAD + 100, y = 538, width = WIDTH - 2 * PAD - 284, size = 13, align = "center" })
for i, b in ipairs(BUTTONS) do
  local x = i <= 2 and PAD + (i - 1) * 46 or WIDTH - PAD - (#BUTTONS - i + 1) * 46 + 4
  ui.panel(b[1], { x = x, y = 526, width = 42, height = 42, radius = 10, color = CLEAR, button = true })
  ui.text("g" .. b[1], { x = x, y = 538, width = 42, size = 17, align = "center", font = FLUENT, text = utf8.char(b[2]), color = "text" })
end
collect()
show()

function open()
  query, scroll, selected, armed, hovered = "", 0, 0, nil, nil
  for _, b in ipairs(BUTTONS) do ui.set(b[1], "color", CLEAR) end
  collect()
  show()
end

function update()
  if #all == 0 then collect() end
  if armed then
    armed_for = armed_for + 1
    if armed_for > 16 then armed = nil end
  end
  show()
end

function input(letters)
  query = query .. letters
  if #query > 100 then query = query:sub(1, utf8.offset(query, -1) - 1) end
  search()
  selected = 1
  show()
end

function key(name)
  if name == "escape" then
    if query == "" then return ui.close() end
    query, selected = "", 0
  elseif name == "backspace" and query ~= "" then
    query = query:sub(1, utf8.offset(query, -1) - 1)
    search()
    selected = query ~= "" and 1 or 0
  elseif name == "enter" then
    if selected > 0 then return launch(selected) end
  elseif query ~= "" then
    if name == "down" then selected = math.min(#results, selected + 1) end
    if name == "up" then selected = math.max(1, selected - 1) end
  elseif name == "pagedown" then
    scroll_to(scroll + ROWS)
  elseif name == "pageup" then
    scroll_to(scroll - ROWS)
  else
    local step = ({ left = -1, right = 1, up = -COLUMNS, down = COLUMNS })[name]
    if step then
      local to = selected == 0 and 1 or selected + step
      if to > COLUMNS * (ROWS + 1) then
        scroll_to(scroll + 1)
        to = to - COLUMNS
      elseif step == -COLUMNS and scroll > 0 and selected > COLUMNS and to <= COLUMNS then
        scroll_to(scroll - 1)
        to = selected
      end
      if to >= 1 and item(to) then selected = to end
    end
  end
  show()
end

function wheel(_, by)
  if query ~= "" then return end
  scroll_to(scroll - (by > 0 and 1 or -1))
  selected = 0
  show()
end

function hover(id)
  for _, b in ipairs(BUTTONS) do
    if b[1] == hovered or b[1] == id then ui.animate(b[1], "color", b[1] == id and "hover" or CLEAR, 120) end
  end
  hovered = id
  show()
end

function click(id)
  local letter = id:match("^letter(.)$")
  if letter then  -- jumps to the first app with this letter and selects it
    scroll_to((letters[letter] - 1) // COLUMNS)
    selected = letters[letter] - scroll * COLUMNS + COLUMNS
    return show()
  end
  local i = tonumber(id:match("^%a+(%d+)$"))
  if i then return launch(i) end
  if id == "restart" or id == "shutdown" then
    if armed ~= id then
      armed, armed_for = id, 0
      return show()
    end
    armed = nil
    apps.power(id)
  elseif id == "explorer" then
    apps.open("C:\\Windows\\explorer.exe")
  elseif id == "settings" then
    apps.open("ms-settings:")
  else
    apps.power(id)
  end
  ui.close()
end
