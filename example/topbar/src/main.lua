-- Settings
local HEIGHT = 30
local SECONDS = false     -- also show seconds
local TITLE = true        -- show the title of the window

local WIDTH = screen.width()
local CLEAR = "#00000001"  -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"
local DAYS = { [0] = "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" }
local buttons = { "start", "app", "search", "quick", "clock" }
local window = nil        -- the window in front

ui.window(WIDTH, HEIGHT, { anchor = "top", margin = 0, reserve = HEIGHT, top = true })
ui.panel("back", { width = WIDTH, height = HEIGHT, glass = true, color = "widget/70" })
ui.panel("edge", { y = HEIGHT - 1, width = WIDTH, height = 1, color = "widgetBorder" })
for _, id in ipairs(buttons) do
  ui.panel(id, { y = 3, height = HEIGHT - 6, radius = 6, color = CLEAR, button = true })
end
ui.set("start", "x", 8)
ui.set("start", "width", 34)
for i = 0, 3 do
  ui.panel("tile" .. i, { x = 18 + (i % 2) * 7.5, y = HEIGHT / 2 - 7 + (i // 2) * 7.5, width = 6.5, height = 6.5, radius = 1.5, color = "accent" })
end
ui.set("app", "x", 46)
ui.text("name", { x = 56, y = HEIGHT / 2 - 9, size = 13, weight = 600, color = "text" })
ui.text("title", { y = HEIGHT / 2 - 9, size = 13, color = "muted" })
ui.text("lens", { y = HEIGHT / 2 - 7, width = 30, size = 14, align = "center", font = FLUENT, text = utf8.char(0xE721), color = "text" })
ui.text("net", { y = HEIGHT / 2 - 7, width = 20, size = 14, align = "center", font = FLUENT, text = utf8.char(0xE774), color = "text" })
ui.text("sound", { y = HEIGHT / 2 - 7, width = 20, size = 14, align = "center", font = FLUENT, text = utf8.char(0xE767), color = "text" })
ui.text("time", { y = HEIGHT / 2 - 9, size = 13, weight = 600, align = "center", color = "text" })

-- "Document - Word" -> "Word", "Document"
local function names(w)
  local title, name = w.title:match("^(.*) %- (.-)$")
  if not title then title, name = w.title:match("^(.*) \u{2013} (.-)$") end
  if not title then title, name = "", w.title end
  for _, p in ipairs(apps.pinned()) do
    if p.exe == w.exe and p.exe ~= "" then
      if title == "" and w.title ~= p.name then title = w.title end
      return p.name, title
    end
  end
  return name, title
end

function update()
  local active, last = nil, nil
  for _, w in ipairs(apps.windows()) do
    if w.active then active = w end
    if window and w.id == window.id and not w.minimized then last = w end
  end
  window = active or last  -- opening Start or the notifications does not change the name
  local name, title = tr("Desktop"), ""
  if window then name, title = names(window) end
  local wide = math.min(260, ui.measure(name, 13, 600))
  ui.set("name", "text", name)
  ui.set("name", "width", wide)
  ui.set("app", "width", wide + 20)
  ui.set("app", "menu", window and tr("Hide the window") .. "|" .. tr("Close the window") or "")
  ui.set("title", "visible", TITLE and title ~= "")
  ui.set("title", "text", title)
  ui.set("title", "x", 56 + wide + 18)
  ui.set("title", "width", math.max(10, WIDTH / 2 - wide - 74))

  local t = clock.now()
  local text = string.format("%s %d. %d.  %d:%02d", tr(DAYS[t.wday]), t.day, t.month, t.hour, t.min)
  if SECONDS then text = text .. string.format(":%02d", t.sec) end
  local long = ui.measure(text, 13, 600) + 20
  local x = WIDTH - 8 - long
  ui.set("clock", "x", x)
  ui.set("clock", "width", long)
  ui.set("time", "x", x)
  ui.set("time", "width", long)
  ui.set("time", "text", text)
  x = x - 58
  ui.set("quick", "x", x)
  ui.set("quick", "width", 54)
  ui.set("net", "x", x + 6)
  ui.set("sound", "x", x + 28)
  x = x - 34
  ui.set("search", "x", x)
  ui.set("search", "width", 30)
  ui.set("lens", "x", x)
end

function hover(id)
  for _, b in ipairs(buttons) do ui.animate(b, "color", b == id and "hover" or CLEAR, 120) end
end

function click(id)
  if id == "start" then apps.open("start") end
  if id == "search" then apps.open("search") end
  if id == "quick" then apps.open("quick-settings") end
  if id == "clock" then apps.open("notifications") end
  if id == "app" and window then apps.minimize(window.id) end
end

function menu(_, choice)
  if not window then return end
  if choice == tr("Hide the window") then apps.minimize(window.id) else apps.close(window.id) end
end
