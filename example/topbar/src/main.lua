-- Settings
local HEIGHT = 30
local SECONDS = false     -- also show seconds
local TITLE = true        -- show the title of the window
local MUSIC = true        -- show the song that is playing

local WIDTH = screen.width()
local CLEAR = "#00000001"  -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"
local DAYS = { [0] = "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" }
local buttons = { "start", "app", "search", "quick", "bell", "clock", "music" }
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
ui.text("ring", { y = HEIGHT / 2 - 7, width = 20, size = 14, align = "center", font = FLUENT, text = utf8.char(0xEA8F), color = "text" })
ui.text("count", { y = HEIGHT / 2 - 8, size = 11, weight = 600, color = "accent" })
ui.text("battery", { y = HEIGHT / 2 - 8, size = 11, color = "muted" })
ui.text("note", { y = HEIGHT / 2 - 7, width = 16, size = 13, font = FLUENT, color = "accent" })
ui.text("song", { y = HEIGHT / 2 - 9, size = 13, color = "text" })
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

-- The symbol of the sound as it is now
local function sound_symbol(s)
  if s.volume < 0 then return 0xE767 end
  if s.muted or s.volume == 0 then return 0xE74F end
  return s.volume < 34 and 0xE993 or s.volume < 67 and 0xE994 or 0xE995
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
  local s = status.get() or { volume = -1, network = "cable", battery = -1, count = 0, title = "" }
  -- notifications
  local count = s.count > 0 and (s.count > 99 and "99+" or tostring(s.count)) or ""
  local wide_bell = 32 + (count ~= "" and ui.measure(count, 11, 600) or 0)
  x = x - wide_bell - 2
  ui.set("bell", "x", x)
  ui.set("bell", "width", wide_bell)
  ui.set("ring", "x", x + 6)
  ui.set("count", "x", x + 27)
  ui.set("count", "width", 30)
  ui.set("count", "text", count)
  -- battery
  local power = s.battery >= 0 and s.battery .. " %" or ""
  local wide_power = power ~= "" and ui.measure(power, 11) + 8 or 0
  ui.set("net", "text", utf8.char(s.network == "wifi" and 0xE701 or s.network == "cable" and 0xE839 or 0xF384))
  ui.set("sound", "text", utf8.char(sound_symbol(s)))
  ui.set("battery", "text", power)
  ui.set("battery", "width", wide_power)
  ui.set("battery", "x", x - wide_power - 4)
  ui.set("quick", "menu", s.volume >= 0 and (s.muted and tr("Turn the sound on") or tr("Mute the sound")) or "")
  x = x - 58 - wide_power
  ui.set("quick", "x", x)
  ui.set("quick", "width", 54 + wide_power)
  ui.set("net", "x", x + 6)
  ui.set("sound", "x", x + 28)
  x = x - 34
  ui.set("search", "x", x)
  ui.set("search", "width", 30)
  ui.set("lens", "x", x)
  -- music
  local song = MUSIC and s.title or ""
  if song ~= "" and s.artist ~= "" then song = s.artist .. " - " .. song end
  local wide_song = song ~= "" and math.min(240, ui.measure(song, 13)) + 38 or 0
  x = x - wide_song - 6
  for _, id in ipairs({ "music", "note", "song" }) do ui.set(id, "visible", song ~= "") end
  ui.set("music", "x", x)
  ui.set("music", "width", wide_song)
  ui.set("music", "menu", tr("Previous") .. "|" .. tr("Next"))
  ui.set("note", "x", x + 10)
  ui.set("note", "text", utf8.char(s.playing and 0xE769 or 0xE768))
  ui.set("song", "x", x + 30)
  ui.set("song", "width", wide_song - 34)
  ui.set("song", "text", song)
end

function hover(id)
  for _, b in ipairs(buttons) do ui.animate(b, "color", b == id and "hover" or CLEAR, 120) end
end

function click(id)
  if id == "start" then apps.open("start") end
  if id == "search" then apps.open("search") end
  if id == "quick" then apps.open("quick-settings") end
  if id == "clock" or id == "bell" then apps.open("notifications") end
  if id == "music" then
    status.play()
    update()
  end
  if id == "app" and window then apps.minimize(window.id) end
end

function wheel(id, by)  -- over the sound
  local s = status.get()
  if id ~= "quick" or not s or s.volume < 0 then return end
  status.volume(math.max(0, math.min(100, s.volume + by * 2)))
  update()
end

function menu(id, choice)
  if id == "quick" then status.mute(choice == tr("Mute the sound")) end
  if id == "music" then status[choice == tr("Next") and "next" or "previous"]() end
  if id ~= "app" then return update() end
  if not window then return end
  if choice == tr("Hide the window") then apps.minimize(window.id) else apps.close(window.id) end
end
