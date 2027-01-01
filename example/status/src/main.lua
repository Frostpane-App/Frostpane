-- Settings
local WIDTH = 380
local MONDAY = true               -- weeks begin on Monday

local HEIGHT = math.min(800, screen.height() - 130)
local PAD = 16
local INNER = WIDTH - 2 * PAD
local CLEAR = "#00000001"         -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"
local MONTHS = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" }
local DAYS = { [0] = "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" }

local anchor = "top-right"
local s = nil                     -- what status.get() has returned
local notes = {}                  -- the notifications
local cards = {}                  -- the same with the text split into lines
local first = 1                   -- the first one on the screen
local fits = 0                    -- how many are there
local month, year = nil, nil      -- in the calendar
local calendar = store.get("calendar") ~= "hidden"
local hovered = nil
local holding = 0                 -- the volume stays under the mouse for a moment
local wanted = nil

local render

local function button(id, x, y, width, height, options)
  options = options or {}
  options.x, options.y, options.width, options.height, options.button = x, y, width, height, true
  options.radius, options.rest = options.radius or 8, options.color or CLEAR
  options.color = hovered == id and "hover" or options.rest
  ui.panel(id, options)
end
local function symbol(id, code, x, y, width, size, color)
  ui.text(id, { x = x, y = y, width = width, size = size, align = "center", font = FLUENT, text = utf8.char(code), color = color or "text" })
end

-- One text element is one line, so a long text is cut into words
local function lines_of(value, width, size, most)
  local lines, line = {}, ""
  for word in value:gmatch("%S+") do
    local longer = line == "" and word or line .. " " .. word
    if line == "" or #lines == most - 1 or ui.measure(longer, size) <= width then
      line = longer
    else
      lines[#lines + 1], line = line, word
    end
  end
  if line ~= "" then lines[#lines + 1] = line end
  return lines
end

local function collect()
  notes = status.notifications()
  local known = {}
  for _, c in ipairs(cards) do known[c.id] = c end
  cards = {}
  for i, n in ipairs(notes) do
    local c = known[n.id]
    if not c or c.title ~= n.title or c.text ~= n.text then
      c = { id = n.id, app = n.app, name = n.name, title = n.title, text = n.text, lines = lines_of(n.text, INNER - 34, 12, 3) }
      c.height = 58 + #c.lines * 17
    end
    c.time = n.time
    cards[i] = c
  end
  first = math.max(1, math.min(first, #cards))
end

-- A round switch: on, off, or only a link to the settings
local function tile(id, code, name, x, y, width, on)
  button(id, x, y, width, 50, { radius = 10, color = on and "accent/35" or "control", menu = tr("Settings") })
  symbol(id .. "?", code, x + 10, y + 17, 20, 16, on and "accent" or "text")
  ui.text(id .. "!", { x = x + 38, y = y + 8, width = width - 44, size = 12, weight = 600, text = name[1], color = "text" })
  ui.text(id .. "!!", { x = x + 38, y = y + 26, width = width - 44, size = 11, text = name[2], color = "muted" })
end

local function draw_tiles(y)
  local half = (INNER - 8) / 2
  local wireless = s.wifi >= 0
  local connected = s.network ~= "none"
  tile("network", s.network == "cable" and 0xE839 or connected and 0xE701 or wireless and s.wifi == 1 and 0xE701 or 0xF384,
    { s.network == "cable" and tr("Network") or "Wi-Fi", connected and s.network_name or wireless and s.wifi == 0 and tr("Off") or tr("Not connected") },
    PAD, y, half, connected or s.wifi == 1)
  if s.bluetooth >= 0 then
    tile("bluetooth", 0xE702, { "Bluetooth", s.bluetooth == 1 and tr("On") or tr("Off") }, PAD + half + 8, y, half, s.bluetooth == 1)
  else
    tile("system", 0xE713, { tr("Settings"), "Windows" }, PAD + half + 8, y, half, false)
  end
  return y + 58
end

local function sound_symbol(v, muted)
  if v < 0 or muted or v == 0 then return 0xE74F end
  return v < 34 and 0xE993 or v < 67 and 0xE994 or 0xE995
end
local BAR_X, BAR_W = PAD + 48, INNER - 48 - 50
local function draw_sound(y)
  local v = wanted or s.volume
  ui.panel("soundback", { x = PAD, y = y, width = INNER, height = 44, radius = 10, color = "control" })
  if v < 0 then
    symbol("mute?", 0xE74F, PAD + 6, y + 14, 34, 16, "muted")
    ui.text("nosound", { x = BAR_X, y = y + 13, width = INNER - 60, size = 13, text = tr("No sound device"), color = "muted" })
    return y + 52
  end
  button("mute", PAD + 5, y + 5, 36, 34)
  symbol("mute?", sound_symbol(v, s.muted), PAD + 5, y + 14, 36, 16)
  local color = s.muted and "muted" or "accent"
  ui.bar("level", { x = BAR_X, y = y + 19, width = BAR_W, height = 6, radius = 3, value = v, color = color, track = "track" })
  ui.panel("knob", { x = BAR_X + BAR_W * v / 100 - 8, y = y + 14, width = 16, height = 16, radius = 8, color = "text" })
  ui.panel("volume", { x = BAR_X - 8, y = y + 4, width = BAR_W + 16, height = 36, color = CLEAR, button = true, hold = true })
  ui.text("percent", { x = WIDTH - PAD - 44, y = y + 13, width = 36, size = 13, align = "center", text = math.floor(v + 0.5), color = "text" })
  return y + 52
end

local function draw_music(y)
  if s.title == "" then return y end
  ui.panel("musicback", { x = PAD, y = y, width = INNER, height = 60, radius = 10, color = "control" })
  if s.player ~= "" then ui.icon("player", { x = PAD + 12, y = y + 14, size = 32, app = s.player }) else symbol("player", 0xE8D6, PAD + 12, y + 20, 32, 20, "accent") end
  ui.text("song", { x = PAD + 56, y = y + 11, width = INNER - 170, size = 13, weight = 600, text = s.title, color = "text" })
  ui.text("artist", { x = PAD + 56, y = y + 31, width = INNER - 170, size = 12, text = s.artist, color = "muted" })
  for i, b in ipairs({ { "previous", 0xE892 }, { "play", s.playing and 0xE769 or 0xE768 }, { "next", 0xE893 } }) do
    local x = WIDTH - PAD - 114 + (i - 1) * 36
    button(b[1], x, y + 13, 34, 34)
    symbol(b[1] .. "?", b[2], x, y + 23, 34, 14)
  end
  return y + 68
end

local function days_in(m, y)
  if m == 2 then return (y % 4 == 0 and y % 100 ~= 0 or y % 400 == 0) and 29 or 28 end
  return (m == 4 or m == 6 or m == 9 or m == 11) and 30 or 31
end
local function weekday(y, m)  -- of the first day; 0 = Sunday
  local shift = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }
  if m < 3 then y = y - 1 end
  return (y + y // 4 - y // 100 + y // 400 + shift[m] + 1) % 7
end
local function calendar_height() return calendar and 224 or 44 end
local function draw_calendar()
  local y = HEIGHT - PAD - calendar_height() + 4
  local now = clock.now()
  ui.panel("line", { x = PAD, y = y - 6, width = INNER, height = 1, color = "line" })
  button("month", PAD, y, INNER - 80, 32)
  ui.text("month!", { x = PAD + 8, y = y + 7, width = INNER - 100, size = 13, weight = 600, text = tr(MONTHS[month]) .. " " .. year, color = "text" })
  if not calendar then return symbol("fold", 0xE70E, WIDTH - PAD - 32, y + 10, 32, 11, "muted") end
  button("earlier", WIDTH - PAD - 70, y, 34, 32)
  symbol("earlier?", 0xE76B, WIDTH - PAD - 70, y + 11, 34, 11)
  button("later", WIDTH - PAD - 34, y, 34, 32)
  symbol("later?", 0xE76C, WIDTH - PAD - 34, y + 11, 34, 11)
  local cell = INNER / 7
  local begin = (weekday(year, month) - (MONDAY and 1 or 0)) % 7
  for i = 0, 6 do
    ui.text("day" .. i, { x = PAD + i * cell, y = y + 38, width = cell, size = 11, align = "center", text = tr(DAYS[(i + (MONDAY and 1 or 0)) % 7]), color = "muted" })
  end
  for d = 1, days_in(month, year) do
    local at = begin + d - 1
    local x, dy = PAD + at % 7 * cell, y + 58 + at // 7 * 26
    local today = d == now.day and month == now.month and year == now.year
    if today then ui.panel("today", { x = x + cell / 2 - 13, y = dy - 3, width = 26, height = 24, radius = 12, color = "accent" }) end
    ui.text("date" .. d, { x = x, y = dy, width = cell, size = 12, weight = today and 600 or 400, align = "center", text = d, color = today and "background" or "text" })
  end
end

local function draw_notes(y)
  local bottom = HEIGHT - PAD - calendar_height() - 8
  ui.text("notes", { x = PAD + 2, y = y + 6, width = 200, size = 13, weight = 600, text = tr("Notifications") .. (#cards > 0 and "  " .. #cards or ""), color = "text" })
  if #cards > 0 then
    local wide = ui.measure(tr("Clear all"), 12) + 20
    button("clear", WIDTH - PAD - wide, y, wide, 28)
    ui.text("clear!", { x = WIDTH - PAD - wide, y = y + 6, width = wide, size = 12, align = "center", text = tr("Clear all"), color = "accent" })
  end
  y = y + 34
  fits = 0
  for i = first, #cards do
    local c = cards[i]
    if y + c.height > bottom then break end
    fits = fits + 1
    button("note" .. i, PAD, y, INNER, c.height, { radius = 10, color = "control" })
    if c.app ~= "" then ui.icon("nicon" .. i, { x = PAD + 12, y = y + 10, size = 16, app = c.app }) end
    ui.text("nname" .. i, { x = PAD + (c.app ~= "" and 34 or 12), y = y + 10, width = INNER - 130, size = 11, text = c.name, color = "muted" })
    ui.text("ntime" .. i, { x = WIDTH - PAD - 110, y = y + 10, width = 74, size = 11, align = "right", text = c.time, color = "muted" })
    button("x" .. i, WIDTH - PAD - 30, y + 5, 24, 24, { radius = 6 })
    symbol("x?" .. i, 0xE711, WIDTH - PAD - 30, y + 13, 24, 9, "muted")
    ui.text("ntitle" .. i, { x = PAD + 12, y = y + 31, width = INNER - 24, size = 13, weight = 600, text = c.title, color = "text" })
    for k, line in ipairs(c.lines) do
      ui.text("nline" .. i .. "-" .. k, { x = PAD + 12, y = y + 34 + k * 17, width = INNER - 24, size = 12, text = line, color = "muted" })
    end
    y = y + c.height + 6
  end
  if #cards == 0 then
    symbol("bell", 0xEA8F, 0, (y + bottom) / 2 - 34, WIDTH, 26, "muted/60")
    ui.text("empty", { y = (y + bottom) / 2 + 4, width = WIDTH, size = 13, align = "center", text = s.allowed and tr("No notifications") or tr("Windows does not let apps read notifications"), color = "muted" })
    if not s.allowed then
      button("allow", WIDTH / 2 - 60, (y + bottom) / 2 + 30, 120, 30, { color = "control" })
      ui.text("allow!", { x = WIDTH / 2 - 60, y = (y + bottom) / 2 + 37, width = 120, size = 12, align = "center", text = tr("Settings"), color = "accent" })
    end
  elseif first > 1 or first + fits <= #cards then
    ui.text("more", { x = PAD, y = bottom - 12, width = INNER, size = 11, align = "center", text = first .. "-" .. first + fits - 1 .. " / " .. #cards, color = "muted" })
  end
end

function render()
  ui.clear()
  ui.panel("back", { width = WIDTH, height = HEIGHT, radius = "theme", glass = true, color = "widget/85" })
  if s then
    local y = draw_tiles(PAD)
    y = draw_sound(y)
    y = draw_music(y)
    if s.battery >= 0 then
      ui.text("battery", { x = PAD + 2, y = y, width = INNER, size = 12, text = tr("Battery") .. " " .. s.battery .. " %" .. (s.charging and " (" .. tr("charging") .. ")" or ""), color = "muted" })
      y = y + 22
    end
    draw_notes(y)
  end
  draw_calendar()
end

function update()
  s = status.get()
  if s then collect() end
  if holding > 0 then holding = holding - 1 else wanted = nil end
  render()
end
function open(from)
  local to = from == "top" and "top-right" or "bottom-right"
  if to ~= anchor then
    anchor = to
    ui.window(WIDTH, HEIGHT, { anchor = anchor, margin = 10, popup = "status" })
  end
  local now = clock.now()
  first, month, year, hovered = 1, now.month, now.year, nil
  update()
end

function hover(id)
  local before = hovered
  hovered = id
  render()
end
function hold(id, x)
  if id ~= "volume" then return end
  wanted, holding = math.max(0, math.min(100, (x - BAR_X) / BAR_W * 100)), 1
  status.volume(wanted)
  s.volume, s.muted = wanted, wanted < 0.5
  render()
end
function wheel(id, by)
  if id == "volume" or id == "mute" then
    hold("volume", BAR_X + ((wanted or s.volume) + by * 2) / 100 * BAR_W)
  elseif by > 0 then
    first = math.max(1, first - 1)
  elseif first + fits <= #cards then
    first = first + 1
  end
  render()
end

local function dismiss(i)
  status.dismiss(cards[i].id)
  update()
end
local LINKS = { network = "ms-settings:network-status", bluetooth = "ms-settings:bluetooth", system = "ms-settings:", allow = "ms-settings:privacy-notifications" }
function click(id, which)
  local i = tonumber(id:match("^note(%d+)$"))
  if i then
    local app = cards[i].app
    if which == "middle" then return dismiss(i) end
    dismiss(i)
    if app ~= "" and apps.info(app) then
      apps.open(app)
      ui.close()
    end
    return
  end
  i = tonumber(id:match("^x(%d+)$"))
  if i then return dismiss(i) end
  if id == "clear" then
    status.dismiss_all()
  elseif id == "mute" then
    status.mute(not s.muted)
  elseif id == "previous" or id == "play" or id == "next" then
    status[id]()
  elseif id == "bluetooth" then
    status.bluetooth(s.bluetooth ~= 1)
  elseif id == "network" and s.wifi >= 0 and s.network ~= "cable" then
    status.wifi(s.wifi ~= 1)
  elseif LINKS[id] then
    apps.open(LINKS[id])
    return ui.close()
  elseif id == "month" then
    calendar = not calendar
    store.set("calendar", not calendar and "hidden" or nil)
  elseif id == "earlier" or id == "later" then
    month = month + (id == "later" and 1 or -1)
    if month == 0 then month, year = 12, year - 1 elseif month == 13 then month, year = 1, year + 1 end
  end
  update()
end
function menu(id)
  if LINKS[id] then apps.open(LINKS[id]) end
end
function key(name)
  if name == "escape" then ui.close() end
end

ui.window(WIDTH, HEIGHT, { anchor = anchor, margin = 10, popup = "status" })
local now = clock.now()
month, year = now.month, now.year
render()
