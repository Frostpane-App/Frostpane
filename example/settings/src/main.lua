-- Settings
local SIDE = 214                 -- width of the list of pages
local TOP = 56                   -- toolbar
local SLIDER = 190               -- length of a slider
local TRIAL = 14                 -- seconds to confirm a new resolution; Windows gets the old one back after 15

local CLEAR = "#00000001"        -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"

local W, H = tonumber(store.get("width")) or 980, tonumber(store.get("height")) or 680
local maximized = false
local page = 1
local query = ""
local rows = {}                  -- what the page consists of, from top to bottom
local scroll = 0                 -- how many rows are above the window
local selected = 0               -- by the keyboard
local opened = nil               -- key of the choice that shows its options
local armed = nil                -- key of the button waiting for the second click
local secret = nil               -- { network = id, text = "" } while a password is being written
local trial = nil                -- seconds left to confirm a resolution
local flash = nil                -- key of the row the search has led to
local hovered, mouse_y = nil, 0
local now, state = settings.get(), nil  -- what settings.get() and status.get() have returned
local lists, problems = {}, {}   -- what settings.list() has returned
local fresh = {}                 -- lists already asked for since the last update()
local indexing = false           -- the search goes through all pages without reading anything
local wanted, holding = {}, 0    -- a slider stays under the mouse for a moment

local render

local function list(kind)
  if indexing then return {} end
  if not fresh[kind] then
    fresh[kind] = true
    local items, problem, busy = settings.list(kind)
    if items and not (busy and lists[kind]) then lists[kind] = items end
    problems[kind] = problem ~= "" and problem or nil
  end
  return lists[kind]
end
local function change(kind, id, value, text)
  settings.change(kind, id, value, text)
  problems[kind] = nil
end
local function size_text(bytes)
  local units, i = { "B", "kB", "MB", "GB", "TB" }, 1
  while bytes >= 1000 and i < #units do bytes, i = bytes / 1024, i + 1 end
  local s = (i == 1 or bytes >= 10) and string.format("%.0f", bytes) or string.format("%.1f", bytes)
  return s:gsub("%.", tr(".")) .. " " .. units[i]
end

-- Rows
local function add(kind, row)
  row.kind = kind
  row.height = row.height or 52
  row.key = row.key or row.name
  if row.note == "" then row.note = nil end
  rows[#rows + 1] = row
  return row
end
local function head(name) add("head", { name = name, height = 40 }) end
local function note(text) add("text", { name = text, height = 30 }) end
local function waiting(items, empty)  -- true when there is nothing to show yet
  if items and #items > 0 then return false end
  if not indexing then note(items and (empty or tr("Nothing here")) or tr("Loading...")) end
  return true
end
local function switch(glyph, name, text, value, also)  -- value = name from settings.get()
  add("switch", { glyph = glyph, name = name, note = text, on = now[value] == 1, also = also, set = function(on)
    if settings.set(value, on) then now[value] = on and 1 or 0 end
  end })
end
local function slider(glyph, name, value, least, most, text)
  add("slider", { glyph = glyph, name = name, value = now[value], min = least, max = most, text = text or tostring, set = function(to)
    if settings.set(value, to) then now[value] = to end
  end })
end
local function percent(v) return string.format("%.0f %%", v) end
-- options = { { id = , name = , on = } }; they open below the row
local function pick(glyph, name, options, set, text)
  local current = nil
  for _, o in ipairs(options or {}) do if o.on == 1 or o.on == true then current = o end end
  add("pick", { glyph = glyph, name = name, note = text, current = current and current.name or options and "" or tr("Loading...") })
  if opened ~= name then return end
  for _, o in ipairs(options or {}) do
    add("option", { key = name .. "\n" .. o.id, name = o.name, font = o.font, on = o == current, height = 34, act = function()
      for _, other in ipairs(options) do other.on = other == o end
      set(o)
    end })
  end
end
local function choose(kind, glyph, name, text, value)
  local options = list(kind)
  pick(glyph, name, options, function(o)
    change(kind, o.id, value or 1)
    if kind == "resolutions" or kind == "rates" then trial = TRIAL end
  end, text)
end
local function minutes(glyph, name, value)
  local options = {}
  local all, known = { 1, 2, 3, 5, 10, 15, 20, 30, 45, 60, 120, 180, 300, 0 }, false
  for _, m in ipairs(all) do known = known or m == now[value] end
  if not known and now[value] >= 0 then table.insert(all, 1, now[value]) end
  for i, m in ipairs(all) do
    options[i] = { id = tostring(m), on = now[value] == m, name = m == 0 and tr("Never") or m < 60 and m .. " min" or string.format("%g h", m / 60) }
  end
  pick(glyph, name, options, function(o)
    if settings.set(value, tonumber(o.id)) then now[value] = tonumber(o.id) end
  end)
end
local function info(glyph, name, text) add("info", { glyph = glyph, name = name, value = text or "", height = 42 }) end
local function link(glyph, name, text, to) add("link", { glyph = glyph, name = name, note = text, to = to }) end
-- A row with a button; `sure` = it has to be clicked twice
local function action(row) add("action", row) end

-- Pages
local function device_page(kind, glyph, title)
  choose(kind, glyph, title, nil, -1)
  for _, d in ipairs(list(kind) or {}) do
    if d.on == 1 or d.on == true then
      add("slider", { glyph = glyph, name = kind == "outputs" and tr("Volume") or tr("Microphone volume"), key = kind, value = d.value, min = 0, max = 100, text = percent, set = function(to)
        change(kind, d.id, to)
        d.value = to
      end })
    end
  end
  if indexing then add("slider", { glyph = glyph, name = kind == "outputs" and tr("Volume") or tr("Microphone volume") }) end
end
local function radio(glyph, name, kind)
  local is = state and state[kind] or -1
  if is < 0 and not indexing then return info(glyph, name, state and tr("This computer does not have it") or tr("Loading...")) end
  add("switch", { glyph = glyph, name = name, on = is == 1, set = function(on)
    status[kind](on)
    state[kind] = on and 1 or 0
  end })
end
local function wifi()
  radio(0xE701, "Wi-Fi", "wifi")
  if state and state.wifi ~= 1 then return end
  head(tr("Wi-Fi networks"))
  local all = list("wifi")
  if waiting(all, tr("No networks found")) then return end
  for _, n in ipairs(all) do
    local connected = n.on == 1
    local writing = secret and secret.network == n.id
    action({ key = "wifi" .. n.id, glyph = n.value > 66 and 0xE701 or n.value > 33 and 0xE874 or 0xE873, name = n.name, button = connected and tr("Disconnect") or not writing and tr("Connect") or nil,
      note = connected and tr("Connected") or ({ open = tr("Open network"), saved = tr("Saved"), locked = tr("Secured") })[n.note], act = function()
        if connected then return change("wifi", n.id, 0) end
        if n.note == "locked" then secret = { network = n.id, text = "" } else change("wifi", n.id, 1) end
      end })
    if writing then add("secret", { key = "secret", name = tr("Password"), height = 46 }) end
  end
end
local CAPABILITIES = {
  { "location", 0xE81D, tr("Location") }, { "webcam", 0xE722, tr("Camera") }, { "microphone", 0xE720, tr("Microphone") },
  { "userNotificationListener", 0xEA8F, tr("Reading notifications") }, { "contacts", 0xE77B, tr("Contacts") },
  { "appointments", 0xE787, tr("Calendar") }, { "email", 0xE715, tr("Email") }, { "chat", 0xE8BD, tr("Messages") },
  { "phoneCallHistory", 0xE81C, tr("Call history") }, { "userDataTasks", 0xE9D5, tr("Tasks") }, { "radios", 0xE702, tr("Wi-Fi and Bluetooth switches") },
  { "appDiagnostics", 0xE9D9, tr("Information about other apps") }, { "documentsLibrary", 0xE8A5, tr("Documents") },
  { "downloadsFolder", 0xE896, tr("Downloads") }, { "picturesLibrary", 0xEB9F, tr("Pictures") }, { "videosLibrary", 0xE714, tr("Videos") }, { "musicLibrary", 0xE8D6, tr("Music") },
}
local PAGES = {
  { id = "display", glyph = 0xE7F4, name = tr("Display"), build = function()
    for _, m in ipairs(list("brightness") or {}) do
      add("slider", { glyph = 0xE706, name = tr("Brightness") .. (#lists.brightness > 1 and " " .. m.name or ""), value = m.value, min = 0, max = 100, text = percent, set = function(to)
        change("brightness", m.id, to)
        m.value = to
      end })
    end
    if indexing then add("slider", { glyph = 0xE706, name = tr("Brightness") }) end
    choose("resolutions", 0xE7F4, tr("Resolution"), tr("Main monitor"))
    choose("rates", 0xE916, tr("Refresh rate"), tr("How many pictures a second"))
    choose("scales", 0xE8E9, tr("Scale"), tr("Size of text and windows"))
    switch(0xE7C4, tr("Show windows while moving them"), nil, "drag_windows")
  end },
  { id = "sound", glyph = 0xE767, name = tr("Sound"), build = function()
    device_page("outputs", 0xE7F5, tr("Play sound through"))
    add("switch", { glyph = 0xE74F, name = tr("Mute"), on = state and state.muted, set = function(on)
      status.mute(on)
      state.muted = on
    end })
    device_page("inputs", 0xE720, tr("Record sound from"))
    head(tr("Volume of programs"))
    local all = list("mixer")
    if waiting(all, tr("No program is playing anything")) then return end
    for _, p in ipairs(all) do
      add("slider", { key = "mixer" .. p.id, icon = p.icon, name = p.name, note = p.on ~= 1 and tr("Muted") or nil, value = p.value, min = 0, max = 100, text = percent, toggles = true, set = function(to)
        change("mixer", p.id, to)
        if to < 0 then p.on = 1 - p.on else p.value = to end
      end })
    end
  end },
  { id = "notifications", glyph = 0xEA8F, name = tr("Notifications"), build = function()
    switch(0xEA8F, tr("Notifications"), tr("From all programs"), "notifications")
    pick(0xE823, tr("How long they stay"), (function()
      local o = {}
      for i, s in ipairs({ 5, 7, 15, 30, 60, 300 }) do o[i] = { id = tostring(s), name = s < 60 and s .. " s" or s // 60 .. " min", on = now.message_time == s } end
      return o
    end)(), function(o) if settings.set("message_time", tonumber(o.id)) then now.message_time = tonumber(o.id) end end)
    head(tr("Programs that may show them"))
    local all = list("notifiers")
    if waiting(all) then return end
    for _, p in ipairs(all) do
      add("switch", { key = "notify" .. p.id, icon = p.icon, name = p.name, on = p.on == 1, set = function(on)
        change("notifiers", p.id, on)
        p.on = on and 1 or 0
      end })
    end
  end },
  { id = "power", glyph = 0xE7E8, name = tr("Power"), build = function()
    minutes(0xE7F4, tr("Turn off the screen after"), "screen_off")
    minutes(0xE708, tr("Sleep after"), "sleep")
    choose("plans", 0xE945, tr("Power plan"), tr("Performance or saving energy"))
    if state and state.battery >= 0 then info(0xE83F, tr("Battery"), state.battery .. " %" .. (state.charging and ", " .. tr("charging") or "")) end
  end },
  { id = "storage", glyph = 0xEDA2, name = tr("Storage"), build = function()
    local all = list("drives")
    if not waiting(all) then
      for _, d in ipairs(all) do
        local total = tonumber(d.id)
        add("drive", { key = "drive" .. d.icon, icon = d.icon, name = d.name, used = 100 * (1 - d.value / total), height = 62,
          note = tr("Free:") .. " " .. size_text(d.value) .. " / " .. size_text(total) })
      end
    end
    head(tr("Cleaning"))
    local bin = (list("bin") or {})[1]
    action({ glyph = 0xE74D, name = tr("Recycle Bin"), note = bin and tr("Items:") .. " " .. bin.name .. ", " .. size_text(bin.value) or nil, sure = tr("Delete for good?"),
      button = bin and bin.name ~= "0" and tr("Empty") or nil, act = function()
        change("bin", "bin", 1)
        bin.name, bin.value = "0", 0
      end })
    switch(0xE74C, tr("Clean by itself"), tr("Windows deletes temporary files it no longer needs"), "storage_sense")
  end },
  { id = "network", glyph = 0xE774, name = tr("Network"), also = "wifi internet", build = function()
    local all = list("networks")
    if not waiting(all, tr("Not connected")) then
      for _, n in ipairs(all) do
        local address, router, dns = n.note:match("^(.-)|(.-)|(.*)$")
        info(0xE839, n.name, n.on == 1 and tr("Connected") or tr("Without internet"))
        for _, line in ipairs({ { tr("IP address"), address }, { tr("Router"), router }, { "DNS", dns } }) do
          if line[2] and line[2] ~= "" then info(nil, line[1], (line[2]:gsub("\n", ", "))) end
        end
        if n.value > 0 then info(nil, tr("Speed"), string.format("%.0f Mb/s", n.value / 1e6)) end
      end
    end
    head("Wi-Fi")
    wifi()
  end },
  { id = "devices", glyph = 0xE772, name = tr("Devices"), build = function()
    radio(0xE702, "Bluetooth", "bluetooth")
    head(tr("Paired devices"))
    local all = list("bluetooth")
    if not waiting(all, tr("No paired devices")) then
      for _, d in ipairs(all) do
        action({ key = "bt" .. d.id, glyph = 0xE702, name = d.name, note = d.on == 1 and tr("Connected") or tr("Not connected"), button = tr("Remove"), sure = tr("Really remove?"), act = function() change("bluetooth", d.id, 1) end })
      end
    end
    link(0xE710, tr("Add a device"), nil, "bluetooth")
    head(tr("Printers"))
    choose("printers", 0xE749, tr("Default printer"))
    link(0xE710, tr("Add a printer"), nil, "printers")
  end },
  { id = "input", glyph = 0xE962, name = tr("Mouse and keyboard"), build = function()
    slider(0xE962, tr("Pointer speed"), "mouse", 1, 20)
    switch(0xE962, tr("Pointer acceleration"), tr("Turn it off for games"), "pointer_precision")
    slider(0xEC8F, tr("Lines per wheel step"), "wheel", 1, 20)
    slider(0xE8B0, tr("Time for a double click"), "double_click", 200, 900, function(v) return v .. " ms" end)
    switch(0xE7C9, tr("Swap the buttons"), tr("For the left hand"), "left_handed")
    switch(0xE8B0, tr("Shadow under the pointer"), nil, "pointer_shadow")
    switch(0xE8B0, tr("Hide the pointer while typing"), nil, "pointer_hide")
    switch(0xE721, tr("Ctrl shows where the pointer is"), nil, "pointer_find")
    head(tr("Keyboard"))
    slider(0xE765, tr("Delay before repeating"), "key_delay", 0, 3, function(v) return (v + 1) * 250 .. " ms" end)
    slider(0xE765, tr("Speed of repeating"), "key_speed", 0, 31)
    switch(0xE765, tr("Sticky keys"), tr("Shift, Ctrl and Alt can be pressed one after another"), "sticky_keys")
    switch(0xE767, tr("Sound of Caps Lock and Num Lock"), nil, "toggle_sounds")
  end },
  { id = "look", glyph = 0xE771, name = tr("Appearance"), build = function()
    switch(0xE708, tr("Dark apps"), tr("Windows of programs"), "dark_apps", "dark light mode")
    switch(0xE708, tr("Dark taskbar and Start"), tr("Parts of Windows itself"), "dark_windows", "dark light mode")
    switch(0xE81E, tr("Transparency"), tr("See-through menus and windows"), "transparency")
    switch(0xE916, tr("Animations"), tr("Smooth opening of windows and menus"), "animations")
    add("link", { glyph = 0xE71D, name = "Frostpane", note = tr("Plugins and themes of Frostpane"), to = "frostpane" })
    head(tr("Accent color"))
    add("colors", { key = "colors", name = tr("Accent color"), height = 92 })
    switch(0xE790, tr("Color on the taskbar and Start"), nil, "accent_windows")
    switch(0xE790, tr("Color on window titles"), nil, "accent_titles")
    head(tr("Wallpaper"))
    local all = list("wallpapers")
    if not waiting(all) then
      local columns = math.max(2, (W - SIDE - 48) // 168)
      for i = 1, #all, columns do add("pictures", { key = "pictures" .. i, from = i, columns = columns, height = 108 }) end
    end
  end },
  { id = "fonts", glyph = 0xE8D2, name = tr("Fonts"), build = function()
    local all = list("fonts")
    if waiting(all) then return end
    for _, f in ipairs(all) do add("font", { key = "font" .. f.id, name = f.name, height = 40 }) end
  end },
  { id = "apps", glyph = 0xE71D, name = tr("Apps"), also = text.fold(tr("Uninstall")), build = function()
    local all = list("programs")
    if waiting(all) then return end
    note(tr("Installed programs:") .. " " .. #all)
    for _, p in ipairs(all) do
      action({ key = "app" .. p.id, icon = p.icon, glyph = 0xE71D, name = p.name, note = p.note .. (p.value > 0 and (p.note ~= "" and "  ·  " or "") .. size_text(p.value) or ""),
        button = tr("Uninstall"), sure = tr("Really uninstall?"), act = function() change("programs", p.id, 1) end })
    end
  end },
  { id = "startup", glyph = 0xE945, name = tr("Startup"), build = function()
    note(tr("What starts by itself after you sign in."))
    local all = list("startup")
    if waiting(all) then return end
    for _, p in ipairs(all) do
      if p.note == "admin" then
        add("info", { key = "start" .. p.id, icon = p.icon, glyph = 0xE71D, name = p.name, value = (p.on == 1 and tr("On") or tr("Off")) .. ", " .. tr("for all users") })
      else
        add("switch", { key = "start" .. p.id, icon = p.icon, glyph = 0xE71D, name = p.name, on = p.on == 1, set = function(on)
          change("startup", p.id, on)
          p.on = on and 1 or 0
        end })
      end
    end
  end },
  { id = "windows", glyph = 0xE7C4, name = tr("Windows and files"), build = function()
    switch(0xE7C4, tr("Snap windows to the edges"), nil, "snap")
    switch(0xE7C4, tr("Suggest a window for the other half"), nil, "snap_suggestions")
    switch(0xE77F, tr("Clipboard history"), tr("Win+V shows what you have copied"), "clipboard_history")
    switch(0xE8A5, tr("Show file extensions"), tr("In Windows Explorer"), "extensions")
    switch(0xE7B3, tr("Show hidden files"), tr("In Windows Explorer"), "hidden_files")
  end },
  { id = "time", glyph = 0xE775, name = tr("Time and language"), build = function()
    info(0xE823, tr("Time"), now.time)
    info(0xE787, tr("Date"), now.date)
    choose("zones", 0xE774, tr("Time zone"))
    head(tr("Keyboards"))
    for _, k in ipairs(list("keyboards") or {}) do info(0xE765, k.name, k.note) end
    link(0xF2B7, tr("Language of Windows"), tr("Downloading languages and keyboards"), "regionlanguage")
  end },
  { id = "gaming", glyph = 0xE7FC, name = tr("Gaming"), build = function()
    switch(0xE7FC, tr("Game Mode"), tr("The game gets more power"), "game_mode")
    switch(0xE990, tr("Controller opens Game Bar"), nil, "game_button")
    switch(0xE714, tr("Recording games"), tr("Win+Alt+R starts and ends it"), "captures")
    switch(0xE714, tr("Record all the time"), tr("Keeps the last moments, slows down the game"), "capture_always")
    switch(0xE962, tr("Pointer acceleration"), tr("Turn it off for games"), "pointer_precision")
  end },
  { id = "privacy", glyph = 0xE72E, name = tr("Privacy"), build = function()
    local names = { antivirus = { 0xEA18, tr("Antivirus") }, firewall = { 0xE785, tr("Firewall") }, control = { 0xE7EF, tr("Questions before changes") } }
    for _, s in ipairs(list("security") or {}) do info(names[s.id][1], names[s.id][2], s.on == 1 and tr("On, all right") or tr("Needs attention")) end
    link(0xEA18, tr("Windows Security"), tr("Scanning, protection settings"), "windowsdefender")
    head(tr("What apps from the Store may use"))
    local allowed = {}
    for _, c in ipairs(list("privacy") or {}) do allowed[c.id] = c end
    for _, c in ipairs(CAPABILITIES) do
      local item = allowed[c[1]]
      if item or indexing then
        add("switch", { glyph = c[2], name = c[3], on = item and item.on == 1, set = function(on)
          change("privacy", c[1], on)
          if item then item.on = on and 1 or 0 end
        end })
      end
    end
    head(tr("Tracking"))
    switch(0xE8EC, tr("Ads based on what you do"), nil, "advertising")
    switch(0xE8EC, tr("Tips and ads based on diagnostics"), nil, "tailored")
    switch(0xE81C, tr("Remember which programs you start"), nil, "start_tracking")
  end },
  { id = "update", glyph = 0xE895, name = tr("Updates"), build = function()
    local all = list("updates")
    if not all then
      note(tr("Looking for updates..."))
    elseif all[1] and all[1].id == "error" then
      note(tr("Windows could not look for updates."))
    elseif #all == 0 then
      info(0xE73E, tr("Windows is up to date"))
    else
      head(tr("Waiting to be installed:") .. " " .. #all)
      for i, u in ipairs(all) do add("info", { key = "update" .. i, glyph = 0xE895, name = u.name, value = u.value > 0 and size_text(u.value) or "", height = 42 }) end
    end
    link(0xE896, tr("Install updates"), tr("Windows allows this only in its own window"), "windowsupdate")
    head(tr("Update history"))
    local past = list("history")
    if waiting(past) then return end
    for i, u in ipairs(past) do add("info", { key = "past" .. i, glyph = u.on == 1 and 0xE73E or 0xE711, name = u.name, value = u.note, height = 42 }) end
  end },
  { id = "about", glyph = 0xE946, name = tr("About"), build = function()
    info(0xE977, tr("Computer"), now.computer)
    info(0xE77B, tr("User"), now.user)
    info(0xE895, "Windows", now.windows)
    info(0xE950, tr("Processor"), now.processor)
    info(0xE7F4, tr("Graphics"), now.graphics)
    info(0xE964, tr("Memory"), math.floor(now.memory / 2 ^ 30 + 0.5) .. " GB")
    info(0xE950, tr("Motherboard"), now.board)
    info(0xE823, tr("Running for"), string.format("%d h %d min", now.running // 3600, now.running % 3600 // 60))
    head(tr("Only in Windows"))
    note(tr("Windows does not let other programs change these."))
    link(0xE8D7, tr("Sign-in options"), tr("PIN, password, fingerprint, face"), "signinoptions")
    link(0xE716, tr("Other users"), nil, "otherusers")
    link(0xE7AC, tr("Default apps"), tr("What opens links, photos and videos"), "defaultapps")
    link(0xF08C, tr("Night light and more monitors"), nil, "display")
    link(0xE777, tr("Recovery"), tr("Reset this computer, go back to an older version"), "recovery")
    link(0xE713, tr("Everything else"), tr("The whole Windows Settings"), "")
  end },
}

local function collect()
  rows = {}
  if query == "" then
    PAGES[page].build()
    return
  end
  local words = {}
  for word in text.fold(query):gmatch("%S+") do words[#words + 1] = word end
  local found, later = {}, {}
  indexing = true
  for i, p in ipairs(PAGES) do
    rows = {}
    p.build()
    table.insert(rows, 1, { kind = "page", key = p.id, name = p.name, glyph = p.glyph, also = p.also, height = 52 })
    for _, r in ipairs(rows) do
      if r.kind ~= "text" then
        r.glyph = r.glyph or p.glyph
        local name = text.fold(r.name)
        local all = name .. " " .. text.fold(r.note or "") .. " " .. text.fold(p.name) .. " " .. (r.also or "")
        local fits, in_name = true, true
        for _, word in ipairs(words) do
          fits = fits and all:find(word, 1, true) ~= nil
          in_name = in_name and name:find(word, 1, true) ~= nil
        end
        if fits then
          r.page, r.place = i, p.name
          local to = in_name and found or later
          to[#to + 1] = r
        end
      end
    end
  end
  indexing = false
  rows = found
  for _, r in ipairs(later) do rows[#rows + 1] = r end
  for _, r in ipairs(rows) do
    r.height = 52
    if r.kind ~= "switch" and r.kind ~= "link" then r.kind = "page" end
  end
end

-- What fits on the screen
local function space() return H - TOP - 60 - (trial and 50 or 0) end
local function last_scroll()
  local height, i = 0, #rows
  while i > 0 and height + rows[i].height <= space() do height, i = height + rows[i].height, i - 1 end
  return i
end
local function scroll_to(line) scroll = math.max(0, math.min(line, last_scroll())) end
local function visible()  -- number of the last row that fits
  local height, i = 0, scroll
  while rows[i + 1] and height + rows[i + 1].height <= space() do height, i = height + rows[i + 1].height, i + 1 end
  return i
end
local function reveal(i)
  if i <= scroll then scroll_to(i - 1) end
  while i > visible() and scroll < last_scroll() do scroll = scroll + 1 end
end
local STILL = { head = true, text = true, info = true, drive = true, font = true }
local function select(by)
  local i = selected + by
  while rows[i] and STILL[rows[i].kind] do i = i + by end
  if rows[i] then selected = i reveal(i) end
end

local function show(number, key)
  page, query, scroll, selected = number, "", 0, 0
  opened, armed, secret, flash = nil, nil, nil, key
  store.set("page", PAGES[page].id)
  collect()
  if key then
    for i, r in ipairs(rows) do if r.key == key then if r.kind == "head" then scroll_to(i - 1) else reveal(i) end end end
  end
  render()
end
local function search(words)
  query, scroll, opened, armed, secret, flash = words, 0, nil, nil, nil, nil
  collect()
  selected = query ~= "" and #rows > 0 and 1 or 0
  render()
end

-- Look
local function button(id, x, y, width, height, options)
  options = options or {}
  options.x, options.y, options.width, options.height, options.button = x, y, width, height, true
  options.radius, options.rest = options.radius or 8, options.color or CLEAR
  options.color = hovered == id and (id == "close" and "error/80" or "hover") or options.rest
  ui.panel(id, options)
end
local function symbol(id, code, x, y, width, size, color)
  ui.text(id, { x = x, y = y, width = width, size = size, align = "center", font = FLUENT, text = utf8.char(code), color = color or "text" })
end
local function label_button(id, text, right, y, color)
  local width = ui.measure(text, 12) + 28
  button(id, right - width, y, width, 30, { color = "control" })
  ui.text(id .. "!", { x = right - width, y = y + 7, width = width, size = 12, align = "center", text = text, color = color or "text" })
  return width
end
local function draw_side()
  ui.text("name", { x = 22, y = 18, width = SIDE - 30, size = 15, weight = 600, text = tr("Settings"), color = "text" })
  local height = math.min(36, (H - TOP - 12) / #PAGES)
  for i, p in ipairs(PAGES) do
    local y = TOP + (i - 1) * height
    local on = i == page and query == ""
    button("page" .. i, 12, y, SIDE - 24, height - 2, { color = on and "selected" or CLEAR })
    symbol("page?" .. i, p.glyph, 20, y + height / 2 - 9, 24, 15, on and "accent" or "text")
    ui.text("page!" .. i, { x = 52, y = y + height / 2 - 10, width = SIDE - 80, size = 13, weight = on and 600 or 400, text = p.name, color = "text" })
  end
end
local function draw_toolbar()
  local right = W - 132
  local x, width = SIDE + 24, math.min(420, right - SIDE - 40)
  button("min", right + 6, 11, 38, 34)
  symbol("min?", 0xE921, right + 6, 22, 38, 11)
  button("max", right + 46, 11, 38, 34)
  symbol("max?", maximized and 0xE923 or 0xE922, right + 46, 22, 38, 11)
  button("close", right + 86, 11, 38, 34)
  symbol("close?", 0xE8BB, right + 86, 22, 38, 11)
  ui.panel("field", { x = x, y = 11, width = width, height = 34, radius = 8, color = "control", border = query ~= "" and "accent" or nil })
  ui.text("field?", { x = x + 10, y = 20, width = 16, size = 13, font = FLUENT, text = utf8.char(0xE721), color = "muted" })
  local shown = query
  while ui.measure(shown, 13) > width - 80 do shown = shown:sub(utf8.offset(shown, 2)) end
  ui.text("query", { x = x + 34, y = 19, width = width - 44, size = 13, text = query ~= "" and shown or tr("Search all settings"), color = query ~= "" and "text" or "muted" })
  if query == "" then return end
  ui.panel("caret", { x = x + 34 + ui.measure(shown, 13), y = 19, width = 2, height = 18, color = "accent" })
  button("clear", x + width - 34, 14, 30, 28, { radius = 6 })
  symbol("clear?", 0xE711, x + width - 34, 23, 30, 10, "muted")
end

local function slider_x() return W - 24 - 66 - SLIDER end
local function draw_slider(i, r, y, right)
  local is = wanted[r.key] or r.value
  if not is then return end
  local left, part = slider_x(), math.max(0, math.min(1, (is - r.min) / (r.max - r.min)))
  ui.bar("bar" .. i, { x = left, y = y + 23, width = SLIDER, height = 6, radius = 3, value = part * 100, color = "accent", track = "track" })
  ui.panel("knob" .. i, { x = left + SLIDER * part - 8, y = y + 18, width = 16, height = 16, radius = 8, color = "text" })
  ui.panel("slide" .. i, { x = left - 8, y = y + 6, width = SLIDER + 16, height = 38, color = CLEAR, button = true, hold = true })
  ui.text("value" .. i, { x = right - 62, y = y + 17, width = 52, size = 12, align = "right", text = r.text(is), color = "muted" })
end
local function draw_switch(i, on, y, right)
  ui.panel("switch" .. i, { x = right - 54, y = y + 16, width = 40, height = 20, radius = 10, color = on and "accent" or "track" })
  ui.panel("knob" .. i, { x = right - (on and 31 or 51), y = y + 19, width = 14, height = 14, radius = 7, color = on and "background" or "text" })
end
local function swatch_at(i, x) return x + 52 + (i - 1) % 18 * 34, (i - 1) // 18 * 36 end
local DRAW = {
  head = function(_, r, x, y) ui.text("head" .. y, { x = x + 12, y = y + 14, width = W - SIDE - 60, size = 14, weight = 600, text = r.name, color = "text" }) end,
  text = function(_, r, x, y) ui.text("note" .. y, { x = x + 12, y = y + 6, width = W - SIDE - 60, size = 13, text = r.name, color = "muted" }) end,
  option = function(i, r, x, y, right)
    button("row" .. i, x + 44, y, right - x - 44, r.height - 2, { color = i == selected and "selected" or CLEAR })
    if r.on then symbol("check" .. i, 0xE73E, x + 52, y + 10, 20, 12, "accent") end
    ui.text("title" .. i, { x = x + 80, y = y + 7, width = right - x - 100, size = 13, text = r.name, color = r.on and "text" or "muted" })
  end,
  font = function(i, r, x, y, right)
    ui.text("title" .. i, { x = x + 12, y = y + 11, width = 250, size = 12, text = r.name, color = "muted" })
    ui.text("sample" .. i, { x = x + 270, y = y + 7, width = right - x - 280, size = 17, font = r.name, text = tr("The quick brown fox 123"), color = "text" })
  end,
  colors = function(_, _, x, y)
    for i, c in ipairs(list("accents") or {}) do
      local cx, cy = swatch_at(i, x)
      ui.panel("color" .. i, { x = cx, y = y + cy, width = 28, height = 28, radius = 14, color = c.id, button = true, border = hovered == "color" .. i and "text" or nil })
      if c.on == 1 or c.on == true then symbol("color?" .. i, 0xE73E, cx, y + cy + 8, 28, 12, "#FFFFFF") end
    end
  end,
  pictures = function(_, r, x, y, right)
    local width = (right - x) / r.columns
    for k = 0, r.columns - 1 do
      local w = lists.wallpapers[r.from + k]
      if not w then break end
      local id, px = "wall" .. r.from + k, x + k * width
      button(id, px + 2, y + 2, width - 4, r.height - 4, { color = (w.on == 1 or w.on == true) and "accent/35" or CLEAR, radius = 10 })
      ui.icon(id .. "?", { x = px + (width - 96) / 2, y = y + 4, size = 96, file = w.id })
    end
  end,
  drive = function(i, r, x, y, right)
    ui.icon("icon" .. i, { x = x + 12, y = y + 14, size = 24, file = r.icon })
    ui.text("title" .. i, { x = x + 52, y = y + 8, width = 300, size = 14, text = r.name, color = "text" })
    ui.text("note" .. i, { x = right - 260, y = y + 10, width = 250, size = 12, align = "right", text = r.note, color = "muted" })
    ui.bar("bar" .. i, { x = x + 52, y = y + 36, width = right - x - 62, height = 8, radius = 4, value = r.used, color = r.used > 90 and "error" or "accent", track = "track" })
  end,
  secret = function(i, _, x, y, right)
    local dots = ("•"):rep(utf8.len(secret.text) or 0)
    ui.panel("secretback", { x = x + 52, y = y + 4, width = 260, height = 34, radius = 8, color = "control", border = "accent" })
    ui.text("secret", { x = x + 64, y = y + 12, width = 236, size = 13, text = dots ~= "" and dots or tr("Password"), color = dots ~= "" and "text" or "muted" })
    ui.panel("secretcaret", { x = x + 64 + math.min(234, ui.measure(dots, 13)), y = y + 12, width = 2, height = 18, color = "accent" })
    label_button("do" .. i, tr("Connect"), x + 430, y + 6, "accent")
    label_button("cancel", tr("Cancel"), right - 10, y + 6)
  end,
}
local function draw_row(i, r, x, y, right)
  if DRAW[r.kind] then return DRAW[r.kind](i, r, x, y, right) end
  if r.kind ~= "info" then
    button("row" .. i, x, y, right - x, r.height - 2, { color = (i == selected or r.key == flash) and "selected" or CLEAR, cursor = (r.kind == "slider" or r.kind == "action") and "arrow" or nil })
  end
  local middle = y + (r.height - 2) / 2
  if r.icon and r.icon ~= "" then
    ui.icon("icon" .. i, { x = x + 12, y = middle - 12, size = 24, file = r.icon:sub(2, 2) == ":" and r.icon or nil, app = r.icon:sub(2, 2) ~= ":" and r.icon or nil })
  elseif r.glyph then
    symbol("symbol" .. i, r.glyph, x + 10, middle - 9, 28, 17, "accent")
  end
  local text = r.place and r.kind ~= "page" and r.place .. (r.note and "  ·  " .. r.note or "") or r.place or r.note
  local taken = r.kind == "slider" and SLIDER + 80 or r.kind == "info" and math.min(ui.measure(r.value, 12) + 30, (right - x) * 0.6) or r.kind == "pick" and 260 or r.kind == "action" and 150 or 64
  local width = right - x - 60 - taken
  ui.text("title" .. i, { x = x + 52, y = text and middle - 18 or middle - 10, width = width, size = r.kind == "info" and 13 or 14, text = r.name, color = "text" })
  if text then ui.text("note" .. i, { x = x + 52, y = middle + 2, width = width, size = 12, text = text, color = "muted" }) end
  if r.kind == "switch" then draw_switch(i, r.on, y, right)
  elseif r.kind == "slider" then draw_slider(i, r, y, right)
  elseif r.kind == "info" then ui.text("value" .. i, { x = right - taken, y = middle - 9, width = taken - 10, size = 12, align = "right", text = r.value, color = "muted" })
  elseif r.kind == "pick" then
    ui.text("value" .. i, { x = right - 262, y = middle - 9, width = 226, size = 13, align = "right", text = r.current, color = "muted" })
    symbol("go" .. i, opened == r.key and 0xE70E or 0xE70D, right - 32, middle - 5, 20, 11, "muted")
  elseif r.kind == "link" then symbol("go" .. i, r.to == "frostpane" and 0xE76C or 0xE8A7, right - 34, middle - 6, 20, 11, "muted")
  elseif r.kind == "page" then symbol("go" .. i, 0xE76C, right - 34, middle - 6, 20, 11, "muted")
  elseif r.kind == "action" and r.button then
    local sure = armed == r.key
    label_button("do" .. i, sure and r.sure or r.button, right - 10, middle - 15, sure and "error" or "text")
  end
end
local function draw_rows()
  local x, right = SIDE + 12, W - 24
  local title = query ~= "" and tr("Found:") .. " " .. #rows or PAGES[page].name
  ui.text("title", { x = SIDE + 24, y = TOP + 8, width = W - SIDE - 60, size = 20, weight = 600, text = title, color = "text" })
  local problem = nil
  for kind, p in pairs(problems) do if fresh[kind] then problem = p end end
  if problem then
    ui.text("problem", { x = SIDE + 24 + ui.measure(title, 20, 600) + 20, y = TOP + 15, width = W - SIDE - 80 - ui.measure(title, 20, 600), size = 12, text = problem == "admin" and tr("This needs an administrator.") or tr("Windows did not accept the change."), color = "error" })
  end
  local top = TOP + 48
  if trial then
    ui.panel("trial", { x = x, y = top, width = right - x, height = 44, radius = 8, color = "accent/25" })
    ui.text("trial!", { x = x + 16, y = top + 13, width = right - x - 260, size = 13, text = tr("Keep these display settings? Going back in") .. " " .. trial .. " s", color = "text" })
    local width = label_button("keep", tr("Keep"), right - 10, top + 7, "accent")
    label_button("back", tr("Go back"), right - 18 - width, top + 7)
    top = top + 50
  end
  local y = top
  for i = scroll + 1, visible() do
    draw_row(i, rows[i], x, y, right)
    y = y + rows[i].height
  end
  if #rows == 0 then
    ui.text("message", { x = SIDE, y = H / 2 - 10, width = W - SIDE, size = 14, align = "center", text = tr("Nothing found"), color = "muted" })
  end
  local last = last_scroll()
  if last > 0 then
    local length = math.max(30, space() * (#rows - last) / #rows)
    ui.panel("track", { x = W - 14, y = top, width = 14, height = space(), color = CLEAR, button = true, cursor = "arrow" })
    ui.panel("thumb", { x = W - 9, y = top + (space() - length) * scroll / last, width = 4, height = length, radius = 2, color = "track" })
  end
end
function render()
  ui.clear()
  ui.panel("back0", { width = W, height = H, radius = maximized and 0 or "theme", glass = true, color = "widget/85" })
  draw_side()
  draw_toolbar()
  draw_rows()
  ui.caption(tr("Settings"))
end
local function refresh()  -- the same page with the new values
  if query == "" then collect() end
  scroll_to(scroll)
  -- what the search has led to can move when the lists above and below it are read
  for i, r in ipairs(flash and rows or {}) do if r.kind == "head" and r.key == flash then scroll_to(i - 1) end end
  render()
end

-- What the user can do
local function use(i)
  local r = rows[i]
  if not r or STILL[r.kind] then return end
  if r.key ~= armed then armed = nil end
  flash = nil
  if r.kind == "page" then return show(r.page, r.key) end
  if r.kind == "link" then
    apps.open(r.to == "frostpane" and r.to or "ms-settings:" .. r.to)
  elseif r.kind == "switch" then
    r.on = not r.on
    r.set(r.on)
  elseif r.kind == "slider" then
    if r.toggles then r.set(-1) end
  elseif r.kind == "pick" then
    opened = opened ~= r.key and r.key or nil
    collect()
    if opened then
      local last = i
      while rows[last + 1] and rows[last + 1].kind == "option" do last = last + 1 end
      for k = i, last do if rows[k].on then reveal(k) end end
      reveal(math.min(last, i + 6))
      if i <= scroll then scroll_to(i - 1) end
    end
  elseif r.kind == "option" then
    opened = nil
    r.act()
  elseif r.kind == "secret" then
    settings.change("wifi", secret.network, 1, secret.text)
    secret = nil
  elseif r.kind == "action" and r.button then
    if r.sure and armed ~= r.key then
      armed = r.key
    else
      armed = nil
      r.act()
    end
  end
  refresh()
end
local function slide(i, x)
  local r = rows[i]
  if not r or r.kind ~= "slider" or not r.value then return end
  local part = math.max(0, math.min(1, (x - slider_x()) / SLIDER))
  local to = math.floor(r.min + part * (r.max - r.min) + 0.5)
  wanted[r.key], holding = to, 1
  if to ~= r.value then
    r.set(to)
    r.value = to
  end
  render()
end

local last_trial = nil
function update()
  now, state, fresh = settings.get(), status.get(), {}
  if trial then
    local second = clock.now().sec
    if second ~= last_trial then trial, last_trial = trial - 1, second end
    if trial <= 0 then trial = nil end
  end
  if holding > 0 then holding = holding - 1 else wanted = {} end
  refresh()
end
function open()
  selected, hovered, opened, armed, secret, flash = 0, nil, nil, nil, nil, nil
  query = ""
  collect()
  update()
end
function close()
  secret = nil
  if not maximized then
    store.set("width", W)
    store.set("height", H)
  end
end
function resize(w, h, full)
  W, H, maximized = w, h, full ~= nil
  refresh()
end

function hover(id)
  hovered = id
  render()
end
function move(_, y) mouse_y = y or mouse_y end
function wheel(_, by)
  flash = nil
  scroll_to(scroll - (by > 0 and 2 or -2))
  render()
end
function hold(id, x)
  local i = tonumber(id:match("^slide(%d+)$"))
  if i then slide(i, x) end
end
local function choose_from(kind, i)
  for k, item in ipairs(lists[kind]) do item.on = k == i and 1 or 0 end
  change(kind, lists[kind][i].id, 1)
  refresh()
end
function click(id, which)
  if which ~= "left" then return end
  local i = tonumber(id:match("^page(%d+)$"))
  if i then return show(i) end
  i = tonumber(id:match("^row(%d+)$"))
  if i then
    selected = 0
    if rows[i] and rows[i].kind == "action" then
      armed = nil
      return render()
    end
    return use(i)
  end
  i = tonumber(id:match("^do(%d+)$"))
  if i then return use(i) end
  i = tonumber(id:match("^color(%d+)$"))
  if i then return choose_from("accents", i) end
  i = tonumber(id:match("^wall(%d+)$"))
  if i then return choose_from("wallpapers", i) end
  if id == "clear" then return search("")
  elseif id == "keep" or id == "back" then
    settings.change("resolutions", id, 1)
    trial = nil
  elseif id == "cancel" then secret = nil return refresh()
  elseif id == "min" then return ui.minimize()
  elseif id == "max" then return ui.maximize()
  elseif id == "close" then return ui.close()
  elseif id == "track" then
    scroll_to(math.floor((mouse_y - TOP - 48) / space() * last_scroll() + 0.5))
  end
  render()
end

function input(letters)
  if secret then
    if #secret.text + #letters <= 63 then secret.text = secret.text .. letters end
    return render()
  end
  if #query + #letters > 100 then return end
  search(query .. letters)
end
function key(name)
  if secret and name == "backspace" then
    if secret.text ~= "" then secret.text = secret.text:sub(1, utf8.offset(secret.text, -1) - 1) end
  elseif secret and name == "enter" then
    for i, r in ipairs(rows) do if r.kind == "secret" then return use(i) end end
  elseif name == "escape" then
    if secret then secret = nil return refresh() end
    if opened then opened = nil return refresh() end
    if query ~= "" then return search("") end
    selected, armed = 0, nil
  elseif name == "backspace" then
    if query ~= "" then return search(query:sub(1, utf8.offset(query, -1) - 1)) end
  elseif name == "ctrl+v" then return ui.paste()
  elseif name == "down" then select(1)
  elseif name == "up" then select(-1)
  elseif name == "home" then scroll_to(0)
  elseif name == "end" then scroll_to(#rows)
  elseif name == "pagedown" then scroll_to(visible())
  elseif name == "pageup" then scroll_to(scroll - math.max(1, visible() - scroll))
  elseif name == "tab" then return show(page % #PAGES + 1)
  elseif name == "shift+tab" then return show((page - 2) % #PAGES + 1)
  elseif name == "enter" then return use(selected)
  elseif name == "left" or name == "right" then
    local r = rows[selected]
    if r and r.kind == "slider" and r.value then
      local step = math.max(1, math.floor((r.max - r.min) / 20 + 0.5))
      r.value = math.max(r.min, math.min(r.max, r.value + (name == "left" and -step or step)))
      r.set(r.value)
    end
  end
  render()
end

ui.window(W, H, { app = "settings", title = TOP })
for i, p in ipairs(PAGES) do
  if p.id == store.get("page") then page = i end
end
collect()
render()
