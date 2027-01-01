-- Settings
local SIZE = 44      -- size of an icon
local ZOOM = 1.35    -- how much an icon grows under the mouse, 1 = not at all
local GAP = 10       -- space between the icons
local PAD = 10       -- padding of the dock
local MARGIN = 8     -- distance from the edge of the screen

local ABOVE = 58     -- room above the dock for large icons and the name
local BAR = SIZE + 2 * PAD + 4
local HEIGHT = ABOVE + BAR

local CLOCK, QUICK = 58, 30           -- width of the clock and of the sound button
local CLEAR = "#00000001"             -- almost invisible, but it can be clicked
local replace = store.get("taskbar") ~= "show"  -- take the place of the Windows taskbar
local buttons = { start = true, quick = true, clock = true }

local items = {}     -- what is in the dock, from the left
local shown = ""     -- tells that the list has changed
local first = nil    -- number of the first icon behind the line
local hovered = nil

local function split(text)
  local list = {}
  for line in (text or ""):gmatch("[^\n]+") do list[#list + 1] = line end
  return list
end

-- A list of paths kept between runs
local function listed(key, path)
  for _, line in ipairs(split(store.get(key))) do
    if line == path then return true end
  end
  return false
end
local function change(key, path, add)
  local list = {}
  for _, line in ipairs(split(store.get(key))) do
    if line ~= path then list[#list + 1] = line end
  end
  if add then list[#list + 1] = path end
  store.set(key, #list > 0 and table.concat(list, "\n") or nil)
end

-- Pinned, added, and then the other open programs
local function collect()
  local list, by_exe = {}, {}
  local function add(app, pinned)
    if app.exe ~= "" and by_exe[app.exe] then return by_exe[app.exe] end
    local item = { name = app.name, exe = app.exe, app = app.app, pinned = pinned, windows = {} }
    list[#list + 1] = item
    if app.exe ~= "" then by_exe[app.exe] = item end
    return item
  end
  for _, app in ipairs(apps.pinned()) do
    if not listed("hidden", app.app) then add(app, true) end
  end
  for _, path in ipairs(split(store.get("added"))) do
    local app = apps.info(path)
    if app then add(app, true) end
  end
  local pinned = #list
  for _, w in ipairs(apps.windows()) do
    local item = add({ name = w.title, exe = w.exe, app = w.app }, false)
    item.windows[#item.windows + 1] = w
  end
  return list, #list > pinned and pinned > 0 and pinned + 1 or nil
end

-- Room for Start on the left and the clock on the right
local function left() return replace and SIZE + GAP or 0 end
local function right() return replace and GAP + QUICK + CLOCK or 0 end

local function row_width()
  return #items * (SIZE + GAP) - GAP + (first and GAP or 0) + left() + right()
end
local function window_width() return row_width() * 1.2 + 2 * PAD + 240 end

-- Middle of an icon when the mouse is not on the dock
local function center(i)
  local x = (window_width() - row_width()) / 2 + left() + (i - 1) * (SIZE + GAP) + SIZE / 2
  return first and i >= first and x + GAP or x
end

-- Start goes to x, the sound and the clock to `to`
local function place_buttons(x, to, ms)
  ui.animate("start", "x", x, ms)
  for i = 0, 3 do ui.animate("tile" .. i, "x", x + SIZE / 2 - 14 + (i % 2) * 15, ms) end
  ui.animate("quick", "x", to, ms)
  ui.animate("sound", "x", to, ms)
  ui.animate("clock", "x", to + QUICK, ms)
  ui.animate("time", "x", to + QUICK, ms)
  ui.animate("date", "x", to + QUICK, ms)
  ui.animate("news", "x", to + QUICK + CLOCK - 13, ms)
  ui.animate("count", "x", to + QUICK + CLOCK - 13, ms)
end

-- Places the icons; mouse = where the mouse is, or nil
local function layout(mouse, ms)
  local sizes, total = {}, (first and GAP or 0) + left() + right()
  for i = 1, #items do
    local near = 0
    if mouse then near = math.max(0, 1 - math.abs(mouse - center(i)) / (2.2 * (SIZE + GAP))) end
    sizes[i] = SIZE * (1 + (ZOOM - 1) * near * near * (3 - 2 * near))
    total = total + sizes[i] + (i > 1 and GAP or 0)
  end
  local x = (window_width() - total) / 2
  local bottom = ABOVE + PAD + SIZE
  ui.animate("bar", "x", x - PAD, ms)
  ui.animate("bar", "width", total + 2 * PAD, ms)
  if replace then place_buttons(x, x + total - QUICK - CLOCK, ms) end
  x = x + left()
  for i = 1, #items do
    if i == first then
      ui.animate("line", "x", x + GAP / 2 - 1, ms)
      x = x + GAP
    end
    ui.animate("icon" .. i, "x", x, ms)
    ui.animate("icon" .. i, "y", bottom - sizes[i], ms)
    ui.animate("icon" .. i, "size", sizes[i], ms)
    items[i].middle, items[i].top = x + sizes[i] / 2, bottom - sizes[i]
    ui.animate("dot" .. i, "x", items[i].middle - items[i].dot / 2, ms)
    x = x + sizes[i] + GAP
  end
end

local function label()
  local item = hovered and items[hovered]
  ui.set("label", "visible", item ~= nil)
  ui.set("name", "visible", item ~= nil)
  if not item then return end
  local width = math.min(220, ui.measure(item.name, 13)) + 20
  local x = math.max(0, math.min(item.middle - width / 2, window_width() - width))
  ui.set("name", "text", item.name)
  ui.set("label", "width", width)
  ui.set("name", "width", width - 20)
  ui.set("label", "x", x)
  ui.set("name", "x", x + 10)
end

local function build()
  ui.clear()
  ui.window(window_width(), HEIGHT, { anchor = "bottom", margin = MARGIN, reserve = BAR + 2 * MARGIN, top = true, replace_taskbar = replace })
  local width = row_width() + 2 * PAD
  ui.panel("bar", {
    x = (window_width() - width) / 2, y = ABOVE, width = width, height = BAR,
    radius = "theme", glass = true, color = "widget/80",
  })
  if first then ui.panel("line", { x = center(first) - SIZE / 2 - GAP - 1, y = ABOVE + 14, width = 2, height = BAR - 28, color = "track" }) end
  for i, item in ipairs(items) do
    item.dot = 0
    ui.icon("icon" .. i, { x = center(i) - SIZE / 2, y = ABOVE + PAD, size = SIZE, app = item.app, button = true })
    ui.panel("dot" .. i, { x = center(i), y = ABOVE + BAR - 7, width = 0, height = 4, radius = 2, color = "muted" })
  end
  if replace then
    local y, options = ABOVE + PAD - 2, tr("Show the taskbar")
    ui.panel("start", { y = y, width = SIZE, height = SIZE + 4, radius = 8, color = CLEAR, button = true, menu = options })
    for i = 0, 3 do
      ui.panel("tile" .. i, { y = ABOVE + BAR / 2 - 14 + (i // 2) * 15, width = 13, height = 13, radius = 2, color = "accent" })
    end
    ui.panel("quick", { y = y, width = QUICK, height = SIZE + 4, radius = 8, color = CLEAR, button = true, menu = options })
    ui.text("sound", { y = ABOVE + BAR / 2 - 8, width = QUICK, size = 16, align = "center", font = "Segoe Fluent Icons", text = utf8.char(0xE767), color = "text" })
    ui.panel("clock", { y = y, width = CLOCK, height = SIZE + 4, radius = 8, color = CLEAR, button = true, menu = options })
    ui.text("time", { y = ABOVE + BAR / 2 - 18, width = CLOCK, size = 15, weight = 600, align = "center", color = "text" })
    ui.panel("news", { y = ABOVE + PAD - 1, width = 16, height = 16, radius = 8, color = "accent", visible = false })
    ui.text("count", { y = ABOVE + PAD + 1, width = 16, size = 9, weight = 600, align = "center", color = "background", visible = false })
    ui.text("date", { y = ABOVE + BAR / 2 + 3, width = CLOCK, size = 11, align = "center", color = "muted" })
  end
  ui.panel("label", { y = 0, height = 26, radius = 8, color = "background", border = "widgetBorder", visible = false })
  ui.text("name", { y = 4, size = 13, align = "center", color = "text", visible = false })
  hovered = nil
end

-- A dot under an open program, longer and colored under the one in front
local function states()
  for i, item in ipairs(items) do
    local active = false
    for _, w in ipairs(item.windows) do active = active or w.active end
    local dot = active and 16 or #item.windows > 0 and 4 or 0
    if dot ~= item.dot then
      item.dot = dot
      ui.animate("dot" .. i, "x", item.middle - dot / 2, 150)
      ui.animate("dot" .. i, "width", dot, 150)
    end
    ui.set("dot" .. i, "color", active and "accent" or "muted")
    local menu = tr("Open a new window")
    if #item.windows > 0 then menu = menu .. "|" .. tr(#item.windows > 1 and "Close all windows" or "Close the window") end
    ui.set("icon" .. i, "menu", menu .. "|" .. tr(item.pinned and "Remove from the dock" or "Keep in the dock") .. (replace and "" or "|" .. tr("Hide the taskbar")))
  end
end

-- The symbol of the sound as it is now
local function sound_symbol(s)
  if s.volume < 0 then return 0xE767 end
  if s.muted or s.volume == 0 then return 0xE74F end
  return s.volume < 34 and 0xE993 or s.volume < 67 and 0xE994 or 0xE995
end

function update()
  local t = clock.now()
  local list, line = collect()
  local key = tostring(line)
  for _, item in ipairs(list) do key = key .. "\n" .. item.app end
  if key == shown then
    for i, item in ipairs(list) do items[i].windows = item.windows end
  else
    shown, items, first = key, list, line
    build()
    layout(nil, 0)
  end
  states()
  if replace then
    ui.set("time", "text", string.format("%d:%02d", t.hour, t.min))
    ui.set("date", "text", string.format("%d. %d.", t.day, t.month))
    local s = status.get()
    if s then
      ui.set("sound", "text", utf8.char(sound_symbol(s)))
      ui.set("news", "visible", s.count > 0)
      ui.set("count", "visible", s.count > 0)
      ui.set("count", "text", s.count > 9 and "9+" or s.count)
    end
  end
end

function move(x)
  layout(x, x and 70 or 160)
  label()
end

function hover(id)
  hovered = id and tonumber(id:match("^icon(%d+)$"))
  if replace then
    for name in pairs(buttons) do ui.animate(name, "color", name == id and "hover" or CLEAR, 120) end
  end
  label()
end

function wheel(id, by)  -- over the sound
  local s = status.get()
  if id ~= "quick" or not s or s.volume < 0 then return end
  status.volume(math.max(0, math.min(100, s.volume + by * 2)))
  update()
end

function click(id, button)
  if id == "start" then return apps.open("start") end
  if id == "quick" then return apps.open("quick-settings") end
  if id == "clock" then return apps.open("notifications") end
  local item = items[tonumber(id:match("%d+"))]
  if button == "middle" or #item.windows == 0 then return apps.open(item.exe == "explorer.exe" and "files" or item.app) end
  -- More windows: every click shows the next one. One window: show or hide it.
  for i, w in ipairs(item.windows) do
    if w.active then
      if #item.windows == 1 then return apps.minimize(w.id) end
      return apps.focus(item.windows[i % #item.windows + 1].id)
    end
  end
  apps.focus(item.windows[1].id)
end

function menu(id, choice)
  if choice == tr("Show the taskbar") or choice == tr("Hide the taskbar") then
    replace = choice == tr("Hide the taskbar")
    store.set("taskbar", replace and "hide" or "show")
    shown = ""
    return update()
  end
  local item = items[tonumber(id:match("%d+"))]
  if not item then return end
  if choice == tr("Open a new window") then
    apps.open(item.app)
  elseif choice == tr("Remove from the dock") then
    if listed("added", item.app) then change("added", item.app, false) else change("hidden", item.app, true) end
    update()
  elseif choice == tr("Keep in the dock") then
    change("added", item.app, true)
    update()
  else
    for _, w in ipairs(item.windows) do apps.close(w.id) end
  end
end

function drop(path)
  if not apps.info(path) then return end
  change("hidden", path, false)
  change("added", path, true)
  update()
end

items, first = collect()
build()
