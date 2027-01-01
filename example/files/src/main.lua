-- Settings
local SIDE = 210                 -- width of the list of places
local DETAILS = 280              -- width of the panel with details
local ROW = 32                   -- height of a row in the list
local TILE_W, TILE_H = 122, 118  -- a cell with a large picture
local PICTURE = 72               -- the picture in it

local TOP, HEAD, FOOT = 56, 30, 34  -- toolbar, names of the columns, status
local CLEAR = "#00000001"           -- almost invisible, but it can be clicked
local FLUENT = "Segoe Fluent Icons"

local W, H = tonumber(store.get("width")) or 1000, tonumber(store.get("height")) or 640
local maximized = false
local view = store.get("view") or "list"
local sort = store.get("sort") or "name"
local descending = store.get("descending") == "true"
local hidden = store.get("hidden") == "true"

local path = nil                  -- the folder on the screen
local back, forward = {}, {}      -- the folders before and after it
local query = ""
local places = {}
local places_key = ""
local problem = nil               -- why the folder cannot be read
local loading = true
local items = {}                  -- what files.item() has returned, by number
local selected, picked = {}, 0    -- numbers of the selected items, how many there are
local cursor, anchor = 0, 0       -- the last item; where a selection with Shift begins
local scroll = 0                  -- number of the first visible line
local after = nil                 -- what to do when the folder has been read
local field = nil                 -- the text being written: search, path or rename
local typed = ""                  -- letters that look for a name
local cut = {}                    -- paths waiting to be moved
local hovered, mouse_y = nil, 0
local BIN = "recycle-bin"         -- instead of a path: what has been deleted
local tabs, tab = { {} }, 1       -- the folders and history of the tabs that are not on the screen
local details = store.get("details") == "true"
local info, info_of = nil, nil    -- what files.info() has returned and for which paths
local openers = nil               -- programs for the file in the details
local ask = nil                   -- a question above the status: { text = , { name, what to do } ... }
local progress, failed = nil, false  -- how far a long operation is; the last one did not succeed
local ARCHIVES = { zip = true, rar = true, ["7z"] = true, tar = true, gz = true, tgz = true }

local render

-- Paths
local function parent(p)
  local up = p and p:match("^(.+)\\[^\\]+$")
  return up and (#up == 2 and up .. "\\" or up)
end
local function name_of(p) return p:match("([^\\]+)$") or p end
local function same(a, b) return a and b and text.fold(a) == text.fold(b) end
local function join(folder, name) return folder:sub(-1) == "\\" and folder .. name or folder .. "\\" .. name end

local function size_text(bytes)
  local units, i = { "B", "kB", "MB", "GB", "TB" }, 1
  while bytes >= 1000 and i < #units do bytes, i = bytes / 1024, i + 1 end
  local s = (i == 1 or bytes >= 10) and string.format("%.0f", bytes) or string.format("%.1f", bytes)
  return s:gsub("%.", tr(".")) .. " " .. units[i]
end

local function item(i)
  if not items[i] then items[i] = files.item(i) end
  return items[i]
end

-- What fits on the screen
local function content_top() return TOP + (#tabs > 1 and 38 or 0) end
local function content_right() return details and W - SIDE > 560 and W - DETAILS or W end
local function content_bottom() return H - FOOT - ((ask or progress or failed) and 52 or 0) end
local function grid()
  local width, height = content_right() - SIDE - 24, content_bottom() - content_top() - (view == "list" and HEAD or 0)
  if view == "list" then return 1, math.max(1, height // ROW), width, ROW end
  local columns = math.max(1, width // TILE_W)
  return columns, math.max(1, height // TILE_H), width / columns, TILE_H
end
local function scroll_to(line)
  local columns, lines = grid()
  scroll = math.max(0, math.min(line, math.ceil(files.count() / columns) - lines))
end
local function reveal(i)
  local columns, lines = grid()
  local line = (i - 1) // columns
  if line < scroll then scroll_to(line) elseif line >= scroll + lines then scroll_to(line - lines + 1) end
end

-- Selection
local function pick_none() selected, picked = {}, 0 end
local function pick(i, on)
  if (selected[i] or false) ~= on then picked = picked + (on and 1 or -1) end
  selected[i] = on or nil
end
local function pick_only(i)
  pick_none()
  if i and i >= 1 and i <= files.count() then
    pick(i, true)
    cursor, anchor = i, i
    reveal(i)
  end
end
local function pick_range(to)
  pick_none()
  local from = anchor > 0 and anchor or 1
  for i = math.min(from, to), math.max(from, to) do pick(i, true) end
  cursor = to
  reveal(to)
end
local function chosen()  -- the paths, one on a line
  local list = {}
  for i in pairs(selected) do list[#list + 1] = i end
  table.sort(list)
  for k, i in ipairs(list) do list[k] = files.path(i) end
  return table.concat(list, "\n"), list
end

-- Reading folders
local function read()
  loading = true
  files.list(path, { query = query, sort = sort, descending = descending, hidden = hidden })
end
local function refresh(then_do)  -- the same folder again; keeps what is selected
  local keep = {}
  for i in pairs(selected) do
    if #keep < 100 then keep[#keep + 1] = files.path(i) end
  end
  after = then_do or after or { keep = keep, scroll = scroll }
  read()
end
local function show_folder(p, then_do)
  if ask then  -- the question belongs to the folder that is going away
    local cancel = ask[#ask][2]
    ask = nil
    cancel()
  end
  path, query, field, problem = p, "", nil, nil
  after = then_do or {}
  store.set("path", p)
  read()
  render()
end
local function go(p, then_do)
  if same(p, path) and query == "" then return refresh(then_do) end
  if path then back[#back + 1] = path end
  if #back > 100 then table.remove(back, 1) end
  forward = {}
  show_folder(p, then_do)
end
local function go_back()
  if #back == 0 then return end
  forward[#forward + 1] = path
  show_folder(table.remove(back), { select = path })
end
local function go_forward()
  if #forward == 0 then return end
  back[#back + 1] = path
  show_folder(table.remove(forward))
end
local function go_up()
  local up = parent(path)
  if up then go(up, { select = path }) end
end
local function show_tab(i)
  tabs[tab] = { path = path, back = back, forward = forward }
  tab = i
  back, forward = tabs[i].back, tabs[i].forward
  show_folder(tabs[i].path)
end
local function new_tab(p)
  if #tabs >= 12 then return end
  table.insert(tabs, tab + 1, { path = p or path, back = {}, forward = {} })
  show_tab(tab + 1)
end
local function close_tab(i)
  if #tabs == 1 then return ui.close() end
  if i == tab then show_tab(i < #tabs and i + 1 or i - 1) end
  table.remove(tabs, i)
  if tab > i then tab = tab - 1 end
  scroll_to(scroll)
  render()
end

function listed(_, error)
  loading, problem, items, info_of = false, error, {}, nil
  pick_none()
  cursor, anchor = 0, 0
  local todo = after or {}
  after = nil
  if todo.keep then
    for _, p in ipairs(todo.keep) do
      local i = files.find(p)
      if i then
        pick(i, true)
        cursor, anchor = i, i
      end
    end
  end
  scroll_to(todo.scroll or 0)
  if todo.select then
    local i = files.find(todo.select)
    if i then
      pick_only(i)
      if todo.rename then
        local name = item(i).name
        field = { kind = "rename", text = name, caret = #name, all = true, path = todo.select }
      end
    end
  elseif field and field.kind == "rename" and not files.find(field.path) then
    field = nil
  end
  render()
end
function changed()
  if query == "" and path then refresh() end
end

-- What Windows says about copying, moving, deleting and archives
function opened(p) go(p) end  -- a shortcut to a folder, or an unpacked archive
function conflict(count, name)
  local function with(what) return function() files.answer(what) end end
  ask = { text = count == 1 and tr("Already there:") .. " " .. name or tr("Files that are already there:") .. " " .. math.floor(count),
    { tr("Replace"), with("replace") }, { tr("Keep both"), with("both") }, { tr("Skip"), with("skip") }, { tr("Cancel"), with("cancel") } }
  render()
end
_G.progress = function(percent, error)
  progress, failed = percent, error ~= nil
  render()
end
local function question(words, button, act)
  ask = { text = words, { button, act }, { tr("Cancel"), function() end } }
end

-- Text fields
local function edit(kind, value)
  field = { kind = kind, text = value or "", caret = #(value or ""), all = value ~= nil and value ~= "" }
end
local function write(letters)
  if field.all then field.text, field.caret, field.all = "", 0, false end
  if #field.text + #letters > 1000 then return end
  field.text = field.text:sub(1, field.caret) .. letters .. field.text:sub(field.caret + 1)
  field.caret = field.caret + #letters
end
local function step(by)  -- the caret one character left or right
  return utf8.offset(field.text, by, field.caret + 1) - 1
end
local function edit_key(name)
  local t, c = field.text, field.caret
  if name == "ctrl+a" then
    field.all = t ~= ""
  elseif name == "ctrl+v" then
    ui.paste()
  elseif (name == "backspace" or name == "delete") and field.all then
    write("")
  elseif name == "backspace" then
    if c > 0 then
      field.caret = step(-1)
      field.text = t:sub(1, field.caret) .. t:sub(c + 1)
    end
  elseif name == "delete" then
    if c < #t then field.text = t:sub(1, c) .. t:sub(step(2) + 1) end
  elseif name == "left" then
    field.caret = field.all and 0 or c > 0 and step(-1) or 0
    field.all = false
  elseif name == "right" then
    field.caret = field.all and #t or c < #t and step(2) or #t
    field.all = false
  elseif name == "home" or name == "end" then
    field.caret, field.all = name == "home" and 0 or #t, false
  else
    return false
  end
  return true
end
-- The field with its caret; a long text moves so that the caret can be seen
local function draw_field(x, y, width, size)
  local value, caret = field.text, field.caret
  while caret > 0 and ui.measure(value:sub(1, caret), size) > width - 4 do
    local next = utf8.offset(value, 2)
    value, caret = value:sub(next), caret - next + 1
  end
  if field.all then
    ui.panel("marked", { x = x - 1, y = y - 1, width = math.min(width, ui.measure(field.text, size) + 2), height = size * 1.4 + 2, radius = 3, color = "accent/50" })
  end
  ui.text("written", { x = x, y = y, width = width, size = size, text = value, color = "text" })
  local before = caret > 0 and ui.measure(value:sub(1, caret), size) or 0
  if not field.all then ui.panel("caret", { x = x + before, y = y, width = 2, height = size * 1.35, color = "accent" }) end
end

-- What the user can do with files
local function open_item(i)
  local f = item(i)
  if not f then return end
  if path == BIN then
    details = true
  elseif f.folder then
    return go(f.path)
  elseif ARCHIVES[text.fold(f.name:match("%.([^.]+)$") or "")] then
    question(tr("Unpack into a new folder?") .. " " .. f.name, tr("Unpack"), function() files.extract(f.path) end)
  else
    return files.open(f.path)
  end
  render()
end
local function rename()
  if picked ~= 1 or path == BIN then return end
  local f = item((next(selected)))
  edit("rename", f.name)
  field.path = f.path
  if not f.folder then  -- the ending usually stays, so the caret waits before it
    local dot = f.name:match("^.+()%.[^.]+$")
    if dot then field.caret, field.all = dot - 1, false end
  end
end
local function rename_done()
  local from, name = field.path, field.text
  if name == name_of(from) then field = nil return end
  if files.rename(from, name) then
    field = nil
    after = { select = join(parent(from), name) }
  else
    field.wrong = true
  end
end
local function new_item(make, name)
  if path == BIN then return end
  local made = make(path, name)
  if made then
    query = ""
    refresh({ select = made, rename = true })
  end
end
local function new_folder() new_item(files.new_folder, tr("New folder")) end
local function take(moving)
  if picked == 0 or path == BIN then return end
  local paths, list = chosen()
  cut = {}
  if moving then
    files.cut(paths)
    for _, p in ipairs(list) do cut[p] = true end
  else
    files.copy(paths)
  end
end
local function paste()
  if path == BIN then return end
  files.paste(path)
  cut = {}
end
local function trash()
  if picked == 0 then return end
  local paths = chosen()
  if path ~= BIN then return files.trash(paths) end
  question(tr("Delete for good?") .. " " .. tr("Items:") .. " " .. picked, tr("Delete"), function() files.erase(paths) end)
end
local function empty_bin()
  question(tr("Delete everything in the Recycle Bin for good?"), tr("Delete"), function() files.empty_bin() end)
end
local function show_details(on)
  details = on
  store.set("details", details)
  scroll_to(scroll)
  if cursor > 0 then reveal(cursor) end
end
local function set_sort(by)
  if sort == by then descending = not descending else sort, descending = by, by == "date" or by == "size" end
  store.set("sort", sort)
  store.set("descending", descending)
  refresh()
end
local function set_view(to)
  view = to
  store.set("view", view)
  scroll_to(0)
  if cursor > 0 then reveal(cursor) end
end
local function set_hidden(on)
  hidden = on
  store.set("hidden", hidden)
  refresh()
end

-- Look
local function color_of(id)
  local n = id and tonumber(id:match("^item(%d+)$"))
  if n and selected[n] then return "selected" end
  if id == hovered then return id == "close" and "error/80" or "hover" end
  local place = id and tonumber(id:match("^place(%d+)$"))
  if place and places[place] and same(places[place].path, path) or id == "bin" and path == BIN or id == "tab" .. tab then return "selected" end
  return CLEAR
end
local function button(id, x, y, width, height, options)
  options = options or {}
  options.x, options.y, options.width, options.height = x, y, width, height
  options.radius, options.color, options.button = options.radius or 8, color_of(id), true
  ui.panel(id, options)
end
local function symbol(id, code, x, y, width, height, enabled, size)
  if enabled then button(id, x, y, width, height) end
  size = size or 15
  ui.text(id .. "?", { x = x, y = y + (height - size) / 2 - 1, width = width, size = size, align = "center", font = FLUENT, text = utf8.char(code), color = enabled and "text" or "muted/40" })
end

local function draw_places()
  ui.text("title", { x = 22, y = 18, width = SIDE - 40, size = 15, weight = 600, text = tr("Files"), color = "text" })
  local y = TOP
  for i, p in ipairs(places) do
    if p.total and not (places[i - 1] and places[i - 1].total) then
      ui.panel("line", { x = 22, y = y + 7, width = SIDE - 34, height = 1, color = "line" })
      y = y + 15
    end
    local height = p.total and 50 or 34
    if y + height > H - 50 then break end
    button("place" .. i, 12, y, SIDE - 14, height, { menu = tr("Open in a new tab") .. "|" .. tr("Properties") })
    ui.icon("picon" .. i, { x = 22, y = y + (p.total and 9 or 7), size = 20, file = p.path })
    ui.text("pname" .. i, { x = 52, y = y + 8, width = SIDE - 66, size = 13, text = p.name, color = "text" })
    if p.total then
      local used = 100 * (1 - p.free / p.total)
      ui.bar("pbar" .. i, { x = 52, y = y + 30, width = SIDE - 74, height = 4, radius = 2, value = used, color = used > 90 and "error" or "accent", track = "track" })
      ui.text("pfree" .. i, { x = 52, y = y + 35, width = SIDE - 74, size = 10, text = tr("Free:") .. " " .. size_text(p.free), color = "muted" })
    end
    y = y + height + 2
  end
  button("bin", 12, H - 44, SIDE - 14, 34, { menu = tr("Open in a new tab") .. "|" .. tr("Empty the Recycle Bin") })
  ui.text("bin?", { x = 22, y = H - 35, width = 20, size = 15, align = "center", font = FLUENT, text = utf8.char(0xE74D), color = "text" })
  ui.text("bin!", { x = 52, y = H - 36, width = SIDE - 66, size = 13, text = tr("Recycle Bin"), color = "text" })
end

-- C:\Users\Me\Downloads\Music -> Downloads > Music
local crumbs = {}
local function find_crumbs()
  crumbs = {}
  if path == BIN then
    crumbs[1] = { name = tr("Recycle Bin"), path = BIN }
    return
  end
  local start
  for _, p in ipairs(places) do
    local base = p.path:sub(-1) == "\\" and p.path or p.path .. "\\"
    if text.fold((path .. "\\"):sub(1, #base)) == text.fold(base) and (not start or #p.path > #start.path) then start = p end
  end
  local at, rest = path:sub(1, 3), path:sub(4)
  if start then at, rest = start.path, path:sub(#start.path + 1) end
  crumbs[1] = { name = start and start.name or at, path = at }
  for part in rest:gmatch("[^\\]+") do
    at = join(at, part)
    crumbs[#crumbs + 1] = { name = part, path = at }
  end
end
local function draw_toolbar()
  local x = SIDE + 10
  symbol("back", 0xE72B, x, 11, 34, 34, #back > 0)
  symbol("forward", 0xE72A, x + 36, 11, 34, 34, #forward > 0)
  symbol("up", 0xE74A, x + 72, 11, 34, 34, path ~= nil and parent(path) ~= nil)
  local right = W - 132
  symbol("min", 0xE921, right + 6, 11, 38, 34, true, 11)
  symbol("max", maximized and 0xE923 or 0xE922, right + 46, 11, 38, 34, true, 11)
  symbol("close", 0xE8BB, right + 86, 11, 38, 34, true, 11)
  local search = math.max(130, math.min(220, (W - SIDE) // 4))
  local sx = right - search
  if path == BIN then symbol("emptybin", 0xE74D, sx - 42, 11, 36, 34, files.count() > 0)
  else symbol("newfolder", 0xE8F4, sx - 42, 11, 36, 34, path ~= nil) end
  ui.panel("searchback", { x = sx, y = 11, width = search, height = 34, radius = 8, color = "control", button = true, cursor = "text", border = field and field.kind == "search" and "accent" or nil })
  ui.text("search?", { x = sx + 10, y = 20, width = 16, size = 13, font = FLUENT, text = utf8.char(0xE721), color = "muted" })
  if field and field.kind == "search" then
    draw_field(sx + 34, 19, search - 44, 13)
  else
    ui.text("search!", { x = sx + 34, y = 19, width = search - 44, size = 13, text = query ~= "" and query or tr("Search"), color = query ~= "" and "text" or "muted" })
  end
  -- the path; a click next to it lets the user write one
  local px, width = x + 114, sx - 50 - x - 114
  ui.panel("pathback", { x = px, y = 11, width = width, height = 34, radius = 8, color = "control", button = true, cursor = "text", border = field and field.kind == "path" and (field.wrong and "error" or "accent") or nil })
  if field and field.kind == "path" then return draw_field(px + 12, 19, width - 24, 13) end
  if not path then return end
  find_crumbs()
  local total, first = 0, #crumbs
  for i = #crumbs, 1, -1 do
    crumbs[i].width = math.min(ui.measure(crumbs[i].name, 13), 200) + 14
    total = total + crumbs[i].width + 14
    if total > width - 30 and i < #crumbs then break end
    first = i
  end
  local cx = px + 5
  for i = first, #crumbs do
    if i > 1 then
      ui.text("arrow" .. i, { x = cx, y = 23, width = 14, size = 9, align = "center", font = FLUENT, text = utf8.char(0xE76C), color = "muted" })
      cx = cx + 14
    end
    local w = math.min(crumbs[i].width, px + width - cx - 4)
    if w < 16 then break end
    button("crumb" .. i, cx, 15, w, 26, { radius = 6 })
    ui.text("crumb!" .. i, { x = cx + 7, y = 19, width = w - 10, size = 13, weight = i == #crumbs and 600 or 400, text = crumbs[i].name, color = "text" })
    cx = cx + w
  end
end

local function draw_tabs()
  if #tabs == 1 then return end
  local width = math.min(200, (W - SIDE - 70) / #tabs)
  for i, t in ipairs(tabs) do
    local x, p = SIDE + 10 + (i - 1) * width, i == tab and path or t.path
    button("tab" .. i, x, TOP, width - 4, 32)
    ui.text("tab!" .. i, { x = x + 12, y = TOP + 7, width = width - 46, size = 13, weight = i == tab and 600 or 400, text = p == BIN and tr("Recycle Bin") or name_of(p), color = "text" })
    symbol("shut" .. i, 0xE711, x + width - 32, TOP + 4, 24, 24, true, 9)
  end
  symbol("plus", 0xE710, SIDE + 10 + #tabs * width, TOP, 32, 32, true, 11)
end

local function item_menu(f)
  if path == BIN then return table.concat({ tr("Restore"), "-", tr("Delete for good"), "-", tr("Properties") }, "|") end
  local m = { tr("Open") }
  if picked <= 1 then m[2] = f.folder and tr("Open in a new tab") or tr("Open with...") end
  if picked <= 1 and ARCHIVES[text.fold(f.name:match("%.([^.]+)$") or "")] then m[#m + 1] = tr("Unpack") end
  for _, s in ipairs({ "-", tr("Cut"), tr("Copy"), "-" }) do m[#m + 1] = s end
  if query ~= "" then m[#m + 1] = tr("Show in its folder") end
  if picked <= 1 then m[#m + 1] = tr("Rename") end
  if query == "" then m[#m + 1] = tr("Compress to ZIP") end
  m[#m + 1] = tr("Move to the Recycle Bin")
  if picked <= 1 then
    m[#m + 1] = "-"
    m[#m + 1] = tr("Properties")
  end
  return table.concat(m, "|")
end
local function draw_name(f, i, x, y, width, align)
  if field and field.kind == "rename" and field.path == f.path then
    ui.panel("renameback", { x = x - 5, y = y - 4, width = width, height = 25, radius = 5, color = "background", border = field.wrong and "error" or "accent" })
    return draw_field(x, y, width - 12, 13)
  end
  ui.text("name" .. i, { x = x, y = y, width = width - 8, size = 13, align = align, text = f.name, color = "text", opacity = f.hidden and 0.6 or 1 })
end

local function draw_items()
  local left, top, right, bottom = SIDE + 12, content_top(), content_right(), content_bottom()
  local columns, lines, width, height = grid()
  local count = files.count()
  ui.panel("list", { x = SIDE, y = top, width = right - SIDE, height = bottom - top, color = CLEAR, button = true, cursor = "arrow",
    menu = path == BIN and table.concat({ tr("Empty the Recycle Bin"), "-", tr("Select all"), tr("Refresh") }, "|")
      or table.concat({ tr("New folder"), tr("New text file"), tr("Paste"), "-", tr("Select all"), tr("Refresh"), hidden and tr("Hide hidden files") or tr("Show hidden files"), "-", tr("Properties") }, "|") })
  local far = query ~= "" or path == BIN  -- the files come from more folders
  -- the columns: date, type or folder, size
  local cs = 84
  local ct = width > 620 and (far and 240 or 170) or 0
  local cd = width > 460 and 136 or 0
  local cn = width - cs - ct - cd - 46
  if view == "list" then
    local x = left + 40
    for _, c in ipairs({ { "name", tr("Name"), cn }, { "date", path == BIN and tr("Deleted") or tr("Modified"), cd }, { "type", far and tr("Folder") or tr("Type"), ct }, { "size", tr("Size"), cs } }) do
      if c[3] > 0 then
        button("sort-" .. c[1], x - 6, top + 2, c[3] - 4, HEAD - 6, { radius = 6 })
        ui.text("head-" .. c[1], { x = x, y = top + 6, width = c[3] - 24, size = 12, weight = sort == c[1] and 600 or 400, text = c[2], color = "muted" })
        if sort == c[1] then
          ui.text("order", { x = x + ui.measure(c[2], 12, 600) + 6, y = top + 9, width = 12, size = 9, font = FLUENT, text = utf8.char(descending and 0xE70D or 0xE70E), color = "muted" })
        end
        x = x + c[3]
      end
    end
    top = top + HEAD
  end
  for n = 1, lines * columns do
    local i = scroll * columns + n
    local f = not problem and i <= count and item(i)
    if not f then break end
    local x, y = left + (n - 1) % columns * width, top + (n - 1) // columns * height
    button("item" .. i, x, y + 1, width - (view == "list" and 0 or 4), height - 2, { cursor = "arrow", drag = path ~= BIN, double = true, menu = item_menu(f) })
    local dim = (cut[f.path] or f.hidden) and 0.5 or 1
    if view == "list" then
      ui.icon("icon" .. i, { x = x + 10, y = y + 6, size = 20, file = f.path, opacity = dim })
      local ty = y + 7
      draw_name(f, i, x + 40, ty, cn - 4)
      x = x + 40 + cn
      if cd > 0 then ui.text("date" .. i, { x = x, y = ty, width = cd - 10, size = 12, text = f.date, color = "muted" }) end
      if ct > 0 then ui.text("type" .. i, { x = x + cd, y = ty, width = ct - 14, size = 12, text = far and parent(f.origin or f.path) or f.type, color = "muted" }) end
      if not f.folder then ui.text("size" .. i, { x = x + cd + ct, y = ty, width = cs - 10, size = 12, text = size_text(f.size), color = "muted" }) end
    else
      ui.icon("icon" .. i, { x = x + (width - 4 - PICTURE) / 2, y = y + 10, size = PICTURE, file = f.path, opacity = dim })
      draw_name(f, i, x + 8, y + PICTURE + 18, width - 14, "center")
    end
  end
  local message = problem and ({ missing = tr("This folder does not exist any more."), denied = tr("Windows does not let you into this folder.") })[problem]
    or problem and tr("This folder cannot be read.")
    or count == 0 and not loading and (query ~= "" and tr("Nothing found") or path == BIN and tr("The Recycle Bin is empty") or tr("This folder is empty"))
  if message then
    ui.text("message", { x = SIDE, y = (top + bottom) / 2 - 10, width = right - SIDE, size = 14, align = "center", text = message, color = "muted" })
  end
  local all = math.ceil(count / columns)
  if all > lines and not problem then
    local space = lines * height
    local length = math.max(30, space * lines / all)
    ui.panel("track", { x = right - 14, y = top, width = 14, height = space, color = CLEAR, button = true, cursor = "arrow" })
    ui.panel("thumb", { x = right - 9, y = top + (space - length) * scroll / (all - lines), width = 4, height = length, radius = 2, color = "track" })
  end
end

local function label_button(id, words, right, y, color)
  local width = ui.measure(words, 12) + 26
  ui.panel(id, { x = right - width, y = y, width = width, height = 30, radius = 8, color = hovered == id and "hover" or "control", button = true })
  ui.text(id .. "!", { x = right - width, y = y + 7, width = width, size = 12, align = "center", text = words, color = color or "text" })
  return width + 8
end
-- Questions, long operations and errors, in place of the windows of Windows
local function draw_strip()
  if not (ask or progress or failed) then return end
  local x, y, right = SIDE + 12, content_bottom() + 4, W - 12
  ui.panel("strip", { x = x, y = y, width = right - x, height = 46, radius = 10, color = "control" })
  local edge, words = right - 8, tr("Windows could not do it with all the files.")
  if ask then
    words = ask.text
    for i = #ask, 1, -1 do edge = edge - label_button("ask" .. i, ask[i][1], edge, y + 8, i == 1 and "accent" or nil) end
  elseif progress then
    words = tr("Working...") .. (progress >= 0 and string.format(" %.0f %%", progress) or "")
    edge = edge - label_button("stop", tr("Stop"), edge, y + 8)
    if progress >= 0 then ui.bar("working", { x = x + 150, y = y + 20, width = edge - x - 166, height = 6, radius = 3, value = progress, color = "accent", track = "track" }) end
  else
    edge = edge - label_button("fine", tr("Close"), edge, y + 8)
  end
  ui.text("strip!", { x = x + 14, y = y + 14, width = edge - x - 24, size = 13, text = words, color = failed and not ask and not progress and "error" or "text" })
end

-- The panel with details
local function draw_details()
  if content_right() == W or not path then return end
  local x, y, width = W - DETAILS + 14, content_top() + 4, DETAILS - 30
  local bottom = content_bottom()
  local paths, all = chosen()
  local f = picked == 1 and item((next(selected))) or nil
  if picked == 0 then
    if path == BIN then return end
    paths, all = path, { path }
  end
  if picked > 1000 then return end
  if info_of ~= paths then info, info_of, openers = nil, paths, nil end
  -- counting a whole drive would take minutes and its size is known anyway
  local drive = picked == 0 and #path <= 3
  if not drive and not (info and info.ready) then info = files.info(paths) or info end
  if picked <= 1 then
    ui.icon("big", { x = x + (width - 128) / 2, y = y, size = 128, file = all[1] })
    y = y + 138
  end
  ui.text("dname", { x = x, y = y, width = width, size = 15, weight = 600, align = "center", text = f and f.name or picked > 1 and tr("Selected:") .. " " .. picked or name_of(path), color = "text" })
  y = y + 32
  local function line(name, value)
    if not value or value == "" or y + 20 > bottom then return end
    ui.text("d" .. name, { x = x, y = y, width = 84, size = 12, text = name, color = "muted" })
    ui.text("v" .. name, { x = x + 86, y = y, width = width - 86, size = 12, text = value, color = "text" })
    y = y + 22
  end
  line(tr("Type"), f and f.type or picked == 0 and tr("Folder"))
  line(tr("Location"), picked == 0 and parent(path) or f and parent(f.origin or f.path))
  if f and f.origin then line(tr("Deleted"), f.date) end
  if info then
    line(tr("Size"), size_text(info.size) .. (info.ready and "" or "..."))
    if info.folders > 0 or info.files ~= 1 then
      line(tr("Files inside"), string.format("%.0f", info.files))
      line(tr("Folders inside"), string.format("%.0f", info.folders - 0))
    end
    if picked <= 1 then
      line(tr("Created"), info.created)
      line(tr("Modified"), info.changed)
    end
  end
  if path == BIN then
    label_button("restore", tr("Restore"), x + width, y + 6, "accent")
    return
  end
  if info and picked <= 1 then
    for _, w in ipairs({ { "hidden", tr("Hidden") }, { "readonly", tr("Read-only") } }) do
      if y + 28 > bottom then return end
      local on = info[w[1]]
      button("set-" .. w[1], x - 6, y, width + 12, 28)
      ui.text("set!" .. w[1], { x = x, y = y + 6, width = width - 50, size = 12, text = w[2], color = "muted" })
      ui.panel("set?" .. w[1], { x = x + width - 36, y = y + 5, width = 36, height = 18, radius = 9, color = on and "accent" or "track" })
      ui.panel("set." .. w[1], { x = x + width - (on and 15 or 33), y = y + 8, width = 12, height = 12, radius = 6, color = on and "background" or "text" })
      y = y + 30
    end
  end
  if f and not f.folder then
    openers = openers or files.openers(f.path)
    if openers and y + 60 < bottom then
      ui.text("with", { x = x, y = y + 8, width = width, size = 12, weight = 600, text = tr("Open with"), color = "text" })
      y = y + 30
      for i, o in ipairs(openers) do
        if y + 64 > bottom or i > 8 then break end
        button("with" .. i, x - 6, y, width + 12, 30)
        ui.icon("with?" .. i, { x = x, y = y + 5, size = 20, file = o.icon })
        ui.text("with!" .. i, { x = x + 30, y = y + 7, width = width - 34, size = 12, text = o.name, color = "text" })
        y = y + 32
      end
      button("with0", x - 6, y, width + 12, 30)
      ui.text("with!0", { x = x + 30, y = y + 7, width = width - 34, size = 12, text = tr("Another program..."), color = "muted" })
      y = y + 32
    end
  end
  if picked <= 1 and y + 30 < bottom then
    button("more", x - 6, y, width + 12, 30)
    ui.text("more!", { x = x, y = y + 7, width = width, size = 12, text = tr("Permissions and more in Windows"), color = "muted" })
  end
end

local function draw_status()
  local count, more = files.count()
  local s = tr("Items:") .. " " .. count .. (more and "+" or "")
  if loading then s = query ~= "" and tr("Searching...") or tr("Loading...") end
  if picked > 0 then
    s = s .. "     " .. tr("Selected:") .. " " .. picked
    if picked <= 300 then
      local size = 0
      for i in pairs(selected) do size = size + item(i).size end
      if size > 0 then s = s .. " (" .. size_text(size) .. ")" end
    end
  end
  ui.text("status", { x = SIDE + 22, y = H - 25, width = W - SIDE - 170, size = 12, text = s, color = "muted" })
  symbol("view-list", 0xE8FD, W - 82, H - 31, 32, 26, true, 13)
  symbol("view-tiles", 0xF0E2, W - 48, H - 31, 32, 26, true, 13)
  symbol("details", 0xE946, W - 120, H - 31, 32, 26, true, 13)
  if details then ui.set("details?", "color", "accent") end
  ui.set("view-" .. view .. "?", "color", "accent")
end

function render()
  ui.clear()
  ui.panel("back0", { width = W, height = H, radius = maximized and 0 or "theme", glass = true, color = "widget/85" })
  draw_places()
  draw_toolbar()
  draw_tabs()
  draw_items()
  draw_details()
  draw_strip()
  draw_status()
  ui.caption(path and #crumbs > 0 and crumbs[#crumbs].name or tr("Files"))
end

-- What Frostpane calls
local function collect_places()
  local list, key = files.places(), ""
  for _, p in ipairs(list) do key = key .. p.path .. p.name .. (p.total and size_text(p.free) or "") .. "\n" end
  if key == places_key then return false end
  places, places_key = list, key
  return true
end
function update()
  typed = ""
  local new = collect_places()
  if not path and #places > 0 then show_folder(store.get("path") or places[1].path) elseif new or details then render() end
end
function open()
  update()
  if path then refresh() end
end
function close()
  if not maximized then
    store.set("width", W)
    store.set("height", H)
  end
  field, hovered, ask, failed = nil, nil, nil, false
end
function resize(w, h, full)
  W, H, maximized = w, h, full ~= nil
  scroll_to(scroll)
  render()
end

function hover(id)
  local before = hovered
  hovered = id
  for _, b in ipairs({ before or false, id or false }) do
    if b and (b:find("^ask") or b == "stop" or b == "fine" or b == "restore") then
      ui.set(b, "color", b == id and "hover" or "control")
    elseif b and b ~= "list" and b ~= "track" and b ~= "searchback" and b ~= "pathback" then ui.set(b, "color", color_of(b)) end
  end
end
function move(_, y) mouse_y = y or mouse_y end
function wheel(_, by)
  local before = scroll
  scroll_to(scroll - (by > 0 and 1 or -1) * (view == "list" and 3 or 1))
  if scroll ~= before then render() end
end

function click(id, which, with)
  local i = tonumber(id:match("^item(%d+)$"))
  local renaming = field and field.kind == "rename"
  if renaming then rename_done() end
  if which == "right" then
    if i and not selected[i] then pick_only(i) elseif id == "list" then pick_none() end
    return render()
  end
  if which == "middle" then
    local t, place = tonumber(id:match("^tab(%d+)$")), tonumber(id:match("^place(%d+)$"))
    if t then return close_tab(t) end
    if place then return new_tab(places[place].path) end
    if i and item(i).folder and path ~= BIN then return new_tab(item(i).path) end
    return
  end
  local answer = tonumber(id:match("^ask(%d)$"))
  if answer and ask then
    local act = ask[answer][2]
    ask, failed = nil, false
    act()
    return render()
  end
  if id ~= "searchback" and id ~= "pathback" then field = field and field.wrong and field or nil end
  if i then
    if with:find("ctrl") then
      pick(i, not selected[i])
      cursor, anchor = i, i
    elseif with:find("shift") then
      pick_range(i)
    else
      pick_only(i)
    end
  elseif id == "list" then
    pick_none()
  elseif id:find("^place") then
    return go(places[tonumber(id:match("%d+"))].path)
  elseif id:find("^crumb") then
    return go(crumbs[tonumber(id:match("%d+"))].path)
  elseif id:find("^sort%-") then
    set_sort(id:sub(6))
  elseif id:find("^view%-") then
    set_view(id:sub(6))
  elseif id == "back" then return go_back()
  elseif id == "forward" then return go_forward()
  elseif id == "up" then return go_up()
  elseif id == "newfolder" then new_folder()
  elseif id == "searchback" then edit("search", query)
  elseif id == "pathback" then edit("path", path ~= BIN and path or "")
  elseif id == "bin" then return go(BIN)
  elseif id == "emptybin" then empty_bin()
  elseif id == "restore" then files.restore((chosen()))
  elseif id == "stop" then files.stop()
  elseif id == "fine" then failed = false
  elseif id == "details" then show_details(not details)
  elseif id == "plus" then return new_tab()
  elseif id == "more" then files.properties(picked > 0 and select(2, chosen())[1] or path)
  elseif id:find("^tab%d") then
    local t = tonumber(id:match("%d+"))
    if t ~= tab then return show_tab(t) end
  elseif id:find("^shut") then return close_tab(tonumber(id:match("%d+")))
  elseif id:find("^set%-") and info then
    local what = id:sub(5)
    if files.set(picked > 0 and select(2, chosen())[1] or path, what, not info[what]) then info[what] = not info[what] end
  elseif id:find("^with%d") then
    local with = openers and openers[tonumber(id:match("%d+"))]
    files.open_with((chosen()), with and with.id or nil)
  elseif id == "min" then return ui.minimize()
  elseif id == "max" then return ui.maximize()
  elseif id == "close" then return ui.close()
  elseif id == "track" then
    local columns, lines = grid()
    local top = content_top() + (view == "list" and HEAD or 0)
    local all = math.ceil(files.count() / columns)
    scroll_to(math.floor((mouse_y - top) / (content_bottom() - top) * all - lines / 2))
  end
  render()
end
function double(id)
  open_item(tonumber(id:match("%d+")))
end

function menu(id, choice)
  local place = places[tonumber(id:match("^place(%d+)$"))]
  local list, all = chosen()
  local target = place and place.path or #all > 0 and all[1] or path
  if choice == tr("Open") then
    local folder = #all == 1 and item((next(selected)))
    if folder then return open_item((next(selected))) end
    for i = 1, math.min(#all, 10) do files.open(all[i]) end
  elseif choice == tr("Open in a new tab") then return new_tab(id == "bin" and BIN or target)
  elseif choice == tr("Open with...") then show_details(true)
  elseif choice == tr("Properties") then
    show_details(true)
    if place then return go(place.path) end
  elseif choice == tr("Unpack") then files.extract(target)
  elseif choice == tr("Compress to ZIP") then files.compress(list)
  elseif choice == tr("Restore") then files.restore(list)
  elseif choice == tr("Delete for good") then trash()
  elseif choice == tr("Empty the Recycle Bin") then empty_bin()
  elseif choice == tr("New text file") then new_item(files.new_file, tr("New text file"))
  elseif choice == tr("Show in its folder") then return go(parent(target), { select = target })
  elseif choice == tr("Cut") then take(true)
  elseif choice == tr("Copy") then take(false)
  elseif choice == tr("Paste") then paste()
  elseif choice == tr("Rename") then rename()
  elseif choice == tr("Move to the Recycle Bin") then files.trash(list)
  elseif choice == tr("New folder") then new_folder()
  elseif choice == tr("Refresh") then refresh()
  elseif choice == tr("Select all") then
    for i = 1, files.count() do pick(i, true) end
  elseif choice == tr("Show hidden files") or choice == tr("Hide hidden files") then set_hidden(not hidden)
  end
  render()
end

function drag(id)
  local i = tonumber(id:match("%d+"))
  if not selected[i] then
    pick_only(i)
    render()
  end
  files.drag((chosen()))
end
function drop(paths, id, with)
  local i = id and tonumber(id:match("^item(%d+)$"))
  local place = id and places[tonumber(id:match("^place(%d+)$"))]
  local to = place and place.path or i and item(i) and item(i).folder and item(i).path or path
  if not to then return end
  if to == BIN or id == "bin" then return files.trash(paths) end
  local moving, elsewhere = not with:find("ctrl"), false
  for p in paths:gmatch("[^\n]+") do
    if same(p, to) then return end
    if not same(parent(p), to) then elsewhere = true end
    if not same(p:sub(1, 1), to:sub(1, 1)) and not with:find("shift") then moving = false end
  end
  if moving and not elsewhere then return end  -- it is there already
  if moving then files.move_to(paths, to) else files.copy_to(paths, to) end
end

function input(letters)
  if field then
    write(letters)
    field.wrong = nil
    if field.kind == "search" then
      query = field.text
      after = {}
      read()
    end
  else
    typed = typed .. letters
    local i = files.next(typed, #typed > #letters and math.max(0, cursor - 1) or cursor)
    if i then pick_only(i) end
  end
  render()
end

local function field_key(name)
  local kind, before = field.kind, field.text
  if name == "escape" then
    field = nil
    if kind == "search" and query ~= "" then
      query = ""
      read()
    end
  elseif name == "enter" then
    if kind == "rename" then
      rename_done()
    elseif kind == "path" then
      local to = field.text:gsub("/", "\\"):gsub("^%s+", ""):gsub("[%s\"]+$", ""):gsub("^\"", "")
      if to:match("^%a:$") then to = to .. "\\" end
      if #to > 3 then to = to:gsub("\\+$", "") end
      if to:match("^%a:\\[^:*?\"<>|\t]*$") and not to:find("\\%.%.?\\") and not to:find("\\%.%.?$") then return go(to) end
      field.wrong = true
    else
      field = nil
      if files.count() > 0 then pick_only(1) end
    end
  elseif name == "down" and kind == "search" then
    field = nil
    pick_only(1)
  elseif edit_key(name) and field.text ~= before then
    field.wrong = nil
    if kind == "search" then
      query = field.text
      after = {}
      read()
    end
  end
  render()
end

function key(name)
  if name == "back" or name == "alt+left" then return go_back() end
  if name == "forward" or name == "alt+right" then return go_forward() end
  if name == "ctrl+t" then return new_tab() end
  if name == "ctrl+w" then return close_tab(tab) end
  if name == "ctrl+tab" then return show_tab(tab % #tabs + 1) end
  if name == "ctrl+shift+tab" then return show_tab((tab - 2) % #tabs + 1) end
  if ask then
    if name == "escape" then
      local cancel = ask[#ask][2]
      ask = nil
      cancel()
      render()
    end
    return
  end
  if field then return field_key(name) end
  if name == "backspace" or name == "alt+up" then return go_up() end
  local columns, lines = grid()
  local shift = name:match("^shift%+(.+)$")
  local by = ({ left = -1, right = 1, up = -columns, down = columns, pageup = -columns * lines, pagedown = columns * lines, home = -1e9, ["end"] = 1e9 })[shift or name]
  local count = files.count()
  if by and count > 0 then
    if view == "list" and (by == 1 or by == -1) and (shift or name):find("^[lr]") then return end
    local to = cursor == 0 and 1 or math.floor(math.max(1, math.min(count, cursor + by)))
    if shift then pick_range(to) else pick_only(to) end
  elseif name == "enter" then
    if picked == 1 then return open_item((next(selected))) end
    local _, all = chosen()
    if path ~= BIN then for i = 1, math.min(#all, 10) do files.open(all[i]) end end
  elseif name == "alt+enter" then show_details(not details)
  elseif name == "escape" then
    if picked == 0 and query ~= "" then
      query = ""
      read()
    end
    pick_none()
    cut = {}
  elseif name == "delete" then trash()
  elseif name == "f2" then rename()
  elseif name == "f5" or name == "ctrl+r" then refresh()
  elseif name == "f3" or name == "ctrl+f" then edit("search", query)
  elseif name == "f4" or name == "ctrl+l" then edit("path", path ~= BIN and path or "")
  elseif name == "ctrl+c" then take(false)
  elseif name == "ctrl+x" then take(true)
  elseif name == "ctrl+v" then paste()
  elseif name == "ctrl+h" then set_hidden(not hidden)
  elseif name == "ctrl+shift+n" then new_folder()
  elseif name == "ctrl+a" then
    for i = 1, count do pick(i, true) end
  end
  render()
end

ui.window(W, H, { app = "files", title = TOP })
render()
