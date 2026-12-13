--[[
  SaveRelay for Xbox 360 (Aurora utility script)

  Back up your Xbox 360 saves to the SaveRelay Hub on your PC and bring them back,
  to this console or another one. Part of SaveRelay: one hub for Wii U, Xbox 360,
  Android (Ayn Thor etc.) and more.

  Install: copy this "SaveRelay" folder to  Hdd1:\Aurora\User\Scripts\Utility\
  Run:     Back button > Scripts > Utility Scripts > SaveRelay

  How uploading works: Aurora can't send big files by itself, so the script asks
  the hub to fetch the save from Aurora's built-in FTP server. Keep Aurora's FTP
  server turned on (Settings > Network > FTP Server, it's on by default).
]]

scriptTitle = "SaveRelay"
scriptAuthor = "jnsoso"
scriptVersion = 1
scriptDescription = "Sync your saves with the SaveRelay Hub (Wii U, Xbox 360, Android and more)"
scriptIcon = "icon.png"
scriptPermissions = { "http", "filesystem", "sql" }

local APP_VERSION = "1.0.0-beta.1"
local CONTENT_DRIVE = "Hdd1:"
local SKIP_TITLES = { ["FFFE07D1"] = true, ["00000000"] = true, ["FFFE07DF"] = true }

local cfg = { server = "", device = "xbox360", xuid = "" }
local base = ""

---------------------------------------------------------------- helpers

local function trim(s) return (s or ""):gsub("^%s+", ""):gsub("%s+$", "") end

local function urlencode(s)
  return (tostring(s):gsub("[^%w%-%._~]", function(c) return string.format("%%%02X", string.byte(c)) end))
end

local function split(s, sep)
  local out = {}
  for piece in (s .. sep):gmatch("(.-)" .. sep:gsub("%p", "%%%0")) do table.insert(out, piece) end
  return out
end

local function lines(s)
  local out = {}
  for l in (s or ""):gmatch("[^\r\n]+") do table.insert(out, l) end
  return out
end

-- FileSystem.Get* can return plain names or tables; handle both.
local function entry_name(e)
  if type(e) == "table" then return e.Name or e.name or e.FileName or "" end
  return tostring(e)
end

-- Aurora lists a folder like Windows does: it may want a wildcard ("folder\\*") rather than
-- the bare folder path. Try the ways that work on different Aurora versions.
local function fs_list(fn, path)
  for _, p in ipairs({ path .. "*", path .. "*.*", path }) do
    local ok, t = pcall(fn, p)
    if ok and type(t) == "table" and next(t) ~= nil then return t end
  end
  return {}
end

local function names_of(t, strip_slash)
  local out = {}
  for _, e in pairs(t) do
    local n = entry_name(e)
    if strip_slash then n = n:gsub("\\$", "") end
    n = n:match("([^\\]+)$") or n
    if n ~= "" and n ~= "." and n ~= ".." then table.insert(out, n) end
  end
  return out
end

local function list_dirs(path) return names_of(fs_list(FileSystem.GetDirectories, path), true) end
local function list_files(path) return names_of(fs_list(FileSystem.GetFiles, path), false) end

local function ago(t, now)
  t = tonumber(t) or 0
  if t <= 0 then return "unknown" end
  local d = math.max(0, now - t)
  if d < 60 then return "just now" end
  if d < 3600 then return math.floor(d / 60) .. " min ago" end
  if d < 86400 then return math.floor(d / 3600) .. " h ago" end
  local days = math.floor(d / 86400)
  return days .. (days == 1 and " day ago" or " days ago")
end

-- Unix time from Aurora's clock (good enough for "3 h ago").
local function now_unix()
  local ok, d = pcall(Aurora.GetDate)
  local ok2, t = pcall(Aurora.GetTime)
  if not ok or not ok2 or type(d) ~= "table" or type(t) ~= "table" then return os and os.time and os.time() or 0 end
  local y, m, day = d.Year or d.year, d.Month or d.month, d.Day or d.day
  local hh, mm, ss = t.Hour or t.hour or 0, t.Minute or t.minute or 0, t.Second or t.second or 0
  if not y then return 0 end
  -- days from civil (Howard Hinnant)
  y = (m <= 2) and (y - 1) or y
  local era = math.floor(y / 400)
  local yoe = y - era * 400
  local mp = (m + 9) % 12
  local doy = math.floor((153 * mp + 2) / 5) + day - 1
  local doe = yoe * 365 + math.floor(yoe / 4) - math.floor(yoe / 100) + doy
  local days = era * 146097 + doe - 719468
  return days * 86400 + hh * 3600 + mm * 60 + ss
end

local function stamp()
  local ok, d = pcall(Aurora.GetDate)
  local ok2, t = pcall(Aurora.GetTime)
  if ok and ok2 and type(d) == "table" and type(t) == "table" then
    local n = function(x) return math.floor(tonumber(x) or 0) end
    return string.format("%04d%02d%02d-%02d%02d%02d", n(d.Year), n(d.Month), n(d.Day),
      n(t.Hour), n(t.Minute), n(t.Second))
  end
  return tostring(math.random(100000, 999999))
end

-- SaveRelay keeps its own short log in its folder (log.txt), so problems are easy to find:
-- grab it over FTP from ...\Scripts\Utility\SaveRelay\log.txt. Only the newest 300 lines are kept.
local function log(msg)
  if base == "" then return end
  local ok, old = pcall(FileSystem.ReadFile, base .. "log.txt")
  local keep = {}
  if ok and type(old) == "string" then
    for l in old:gmatch("[^\n]+") do table.insert(keep, l) end
  end
  while #keep >= 300 do table.remove(keep, 1) end
  table.insert(keep, stamp() .. "  " .. tostring(msg))
  pcall(FileSystem.WriteFile, base .. "log.txt", table.concat(keep, "\n") .. "\n")
end

local function notify(msg, kind)
  log(msg)
  pcall(Script.ShowNotification, msg, kind or 0)
end

local function msgbox(title, text, ...)
  local r = Script.ShowMessageBox(title, text, ...)
  return r and r.Button or 0
end

---------------------------------------------------------------- config

local function config_path() return base .. "config.txt" end

local function load_config()
  local ok, data = pcall(FileSystem.ReadFile, config_path())
  if not ok or not data then return end
  for _, l in ipairs(lines(data)) do
    local k, v = l:match("^%s*([%w_]+)%s*=%s*(.-)%s*$")
    if k and v and cfg[k] ~= nil then cfg[k] = v end
  end
end

local function save_config()
  local text = "# SaveRelay settings\r\nserver=" .. cfg.server .. "\r\ndevice=" .. cfg.device ..
    "\r\nxuid=" .. cfg.xuid .. "\r\n"
  pcall(FileSystem.WriteFile, config_path(), text)
end

local function hub_url(path) return "http://" .. cfg.server .. path end

local function http_text(path)
  local ok, r = pcall(Http.Get, hub_url(path))
  if not ok or r == nil then return nil, "Couldn't reach the hub at " .. cfg.server end
  if not r.Success then return nil, "Couldn't reach the hub at " .. cfg.server end
  local body = r.OutputData or ""
  if body:sub(1, 4) == "ERR " then return nil, trim(body:sub(5)) end
  return body
end

---------------------------------------------------------------- what's new

-- The hub turns SaveRelay's changelog into simple tab-separated lines:
--   V<TAB>version<TAB>title    G<TAB>New    I<TAB>title<TAB>detail
local function whats_new()
  local body, err = http_text("/api/whats-new?limit=6")
  if not body then msgbox("What's new", err or "Couldn't load the list of changes.", "OK"); return end
  local versions, cur = {}, nil
  for _, l in ipairs(lines(body)) do
    local kind, a, b = l:match("^(%u)\t([^\t]*)\t?(.*)$")
    if kind == "V" then
      cur = { version = a, title = b, text = {} }
      table.insert(versions, cur)
    elseif cur and kind == "G" then
      table.insert(cur.text, (#cur.text > 0 and "\n" or "") .. a:upper())
    elseif cur and kind == "I" then
      table.insert(cur.text, "- " .. a)
    end
  end
  if #versions == 0 then msgbox("What's new", "Couldn't load the list of changes.", "OK"); return end
  while true do
    local items = {}
    for i, v in ipairs(versions) do
      table.insert(items, v.version .. (v.title ~= "" and ("   -   " .. v.title) or "") .. (i == 1 and "   (latest)" or ""))
    end
    local r = Script.ShowPopupList("What's new in SaveRelay", "Nothing here yet", items)
    if r == nil or r.Canceled then return end
    local v = versions[r.Selected.Key]
    if not v then return end
    local text = table.concat(v.text, "\n")
    if #text > 900 then text = text:sub(1, 880) .. "\n...\nMore on the hub's What's new page." end
    msgbox("SaveRelay " .. v.version, text, "OK")
  end
end

local function ask_server()
  local r = Script.ShowKeyboard("SaveRelay - Hub address",
    "Type the address shown in the SaveRelay Hub window on your PC (for example 192.168.1.20:8642).",
    cfg.server ~= "" and cfg.server or "192.168.1.", 0)
  if r == nil or r.Canceled then return false end
  local v = trim(r.Buffer or r.Text or "")
  if v == "" then return false end
  if not v:find(":") then v = v .. ":8642" end
  cfg.server = v
  save_config()
  return true
end

---------------------------------------------------------------- data

-- A title ID as 8 hex digits. Done by hand: Aurora's numbers can be decimals or out of range
-- for string.format("%X"), which then stops the whole script.
local function hex32(n)
  n = tonumber(n) or 0
  if n ~= n or n == math.huge or n == -math.huge then return "00000000" end
  n = math.floor(n % 4294967296)
  local digits, out = "0123456789ABCDEF", ""
  for _ = 1, 8 do
    local d = math.floor(n % 16)
    out = digits:sub(d + 1, d + 1) .. out
    n = math.floor(n / 16)
  end
  return out
end

local function game_names_from_db()
  local names = {}
  local ok, rows = pcall(Sql.ExecuteFetchRows, "SELECT TitleId, TitleName FROM ContentItems")
  if ok and type(rows) == "table" then
    for _, row in pairs(rows) do
      local id = row.TitleId or row.titleid
      local name = row.TitleName or row.titlename
      if id and name then
        if type(id) == "number" then id = hex32(id) end
        names[tostring(id):upper()] = name
      end
    end
  end
  return names
end

local function hub_list()
  http_text("/api/hello?device=" .. urlencode(cfg.device) .. "&platforms=x360&label=Xbox%20360")
  local body, err = http_text("/api/list/x360?device=" .. urlencode(cfg.device))
  if not body then return nil, err end
  local out = {}
  for _, l in ipairs(lines(body)) do
    local f = split(l, "|")
    if #f >= 6 then
      out[f[1]:upper()] = { name = f[2], version = tonumber(f[3]) or 0, time = tonumber(f[4]) or 0,
        size = tonumber(f[5]) or 0, device = f[6], forme = (f[8] == "1") }
    end
  end
  return out
end

-- The hard drive's name depends on the Aurora version: "Hdd1:" or Aurora's own
-- "\\Xbox360\\System\\Hdd1". Use whichever one shows this profile's saves.
local DRIVES = { "Hdd1:", "\\Xbox360\\System\\Hdd1" }

-- Profile folders in Content: 16 hex digits each.
local function content_profiles()
  for _, drive in ipairs(DRIVES) do
    local out = {}
    for _, n in ipairs(list_dirs(drive .. "\\Content\\")) do
      local u = n:upper()
      if #u == 16 and u:match("^%x+$") and u ~= "0000000000000000" then table.insert(out, u) end
    end
    if #out > 0 then CONTENT_DRIVE = drive; return out end
  end
  return {}
end

-- Saves live under the profile's offline ID (starts with E), but Aurora may hand us the
-- online one (0009..., sometimes without its leading zeros). Find the folder that's really yours.
local function resolve_xuid(raw, gamertag)
  local x = tostring(raw or ""):upper():gsub("^0X", "")
  if x:match("^%x+$") and #x < 16 then x = string.rep("0", 16 - #x) .. x end
  local folders = content_profiles()
  local have = {}
  for _, f in ipairs(folders) do have[f] = true end
  log("Profile " .. x .. "; save folders: " .. (#folders > 0 and table.concat(folders, ", ") or "none"))
  if have[x] then return x end
  if cfg.xuid ~= "" and have[cfg.xuid] then return cfg.xuid end
  local offline = {}
  for _, f in ipairs(folders) do if f:sub(1, 1) == "E" then table.insert(offline, f) end end
  if #offline == 1 then return offline[1] end
  if #offline > 1 then
    local r = Script.ShowPopupList("Which saves are " .. (gamertag ~= "" and gamertag .. "'s" or "yours") .. "?",
      "Pick your profile's save folder", offline)
    if r and not r.Canceled and offline[r.Selected.Key] then
      cfg.xuid = offline[r.Selected.Key]
      save_config()
      return cfg.xuid
    end
  end
  return x
end

local function scan_saves(xuid)
  local root, titles = nil, {}
  for _, drive in ipairs(DRIVES) do
    local r = drive .. "\\Content\\" .. xuid .. "\\"
    local t = list_dirs(r)
    log("Looked in " .. r .. ": " .. #t .. " folders")
    if #t > 0 then CONTENT_DRIVE, root, titles = drive, r, t; break end
  end
  root = root or (CONTENT_DRIVE .. "\\Content\\" .. xuid .. "\\")
  local games = {}
  for _, title in ipairs(titles) do
    local t = title:upper()
    if t:match("^%x%x%x%x%x%x%x%x$") and not SKIP_TITLES[t] then
      local savedir = root .. title .. "\\00000001\\"
      local files = list_files(savedir)
      if #files > 0 then
        table.insert(games, { title = t, dir = savedir, files = files })
      end
    end
  end
  log("Found " .. #games .. " games with saves in " .. root)
  return games
end

---------------------------------------------------------------- actions

local function upload(game, xuid, force)
  local ip = Aurora.GetIPAddress()
  if not ip or ip == "" or ip == "0.0.0.0" then
    msgbox(scriptTitle, "This Xbox isn't connected to the network.", "OK")
    return false
  end
  Script.SetStatus("Asking the hub to copy " .. game.name .. "...")
  Script.SetProgress(30)
  local path = string.format("/api/x360/pull?ip=%s&title=%s&xuid=%s&files=%s&name=%s&device=%s%s",
    urlencode(ip), game.title, xuid, urlencode(table.concat(game.files, ",")),
    urlencode(game.name ~= game.title and game.name or ""), urlencode(cfg.device), force and "&force=1" or "")
  local body, err = http_text(path)
  Script.SetProgress(100)
  if not body and err and err:sub(1, 9) == "CONFLICT|" then
    -- another device uploaded since this Xbox last synced: ask which one to keep
    local f = split(err, "|")
    local b = msgbox("Both changed", (f[3] or "Another device") .. " uploaded a different " .. game.name ..
      " save (v" .. (f[2] or "?") .. ") since this Xbox last synced.\n\nKeep this Xbox's save? " ..
      "The other one stays on the hub and can be restored from the hub page.", "Keep this one", "Cancel")
    if b == 1 then return upload(game, xuid, true) end
    return false
  end
  if not body or body:sub(1, 2) ~= "OK" then
    msgbox("Upload failed", (err or "The hub didn't accept the save.") ..
      "\n\nMake sure Aurora's FTP server is on (Settings > Network) and the hub can reach this Xbox.", "OK")
    return false
  end
  notify("Uploaded " .. game.name .. " (version " .. trim(body:sub(4)) .. ")")
  return true
end

local function download(game, xuid, hubinfo)
  local body, err = http_text("/api/files/x360/" .. game.title)
  if not body then
    msgbox("Download failed", err, "OK")
    return false
  end
  local files, from_xuid = {}, ""
  for _, l in ipairs(lines(body)) do
    local f = split(l, "|")
    if f[1] == "#version" then from_xuid = (f[4] or ""):upper()
    elseif #f >= 2 and f[1]:match("^00000001/") then
      table.insert(files, { path = f[1], name = f[1]:sub(10), size = tonumber(f[2]) or 0 })
    end
  end
  if #files == 0 then
    msgbox("Download failed", "That save on the hub has no Xbox 360 save files in it.", "OK")
    return false
  end

  local warn = ""
  if from_xuid ~= "" and from_xuid ~= xuid then
    warn = "\n\nThis save was made on a different profile. SaveRelay moves it to your profile " ..
      "as it downloads, so your game accepts it."
  end
  local b = msgbox("Download save?", "Replace your " .. game.name .. " save with version " ..
    hubinfo.version .. " from " .. hubinfo.device .. "?\n\nYour current save is backed up first." .. warn,
    "Download", "Cancel")
  if b ~= 1 then return false end

  -- 1. back up what's there now
  local target = game.dir
  if #list_files(target) > 0 then
    Script.SetStatus("Backing up your current save...")
    Script.SetProgress(10)
    local bdir = base .. "Backups\\" .. game.title .. "\\" .. stamp() .. "\\"
    FileSystem.CreateDirectory(base .. "Backups\\")
    FileSystem.CreateDirectory(base .. "Backups\\" .. game.title .. "\\")
    if not FileSystem.CopyDirectory(target, bdir, true) then
      msgbox("Download stopped", "Couldn't back up your current save, so nothing was changed.", "OK")
      return false
    end
  else
    -- game never saved on this profile: make the folders
    local root = CONTENT_DRIVE .. "\\Content\\" .. xuid .. "\\"
    FileSystem.CreateDirectory(root)
    FileSystem.CreateDirectory(root .. game.title .. "\\")
    FileSystem.CreateDirectory(target)
  end

  -- 2. download every file to a temp folder first, so a dropped connection can't leave half a save
  Script.CreateDirectory("Downloads")
  local temp = {}
  for i, f in ipairs(files) do
    Script.SetStatus("Downloading " .. f.name .. " (" .. i .. " of " .. #files .. ")")
    Script.SetProgress(20 + math.floor(60 * (i - 1) / #files))
    local rel = "Downloads\\" .. f.name
    local ok, r = pcall(Http.Get, hub_url("/api/file/x360/" .. game.title .. "?path=" .. urlencode(f.path) .. "&xuid=" .. xuid), rel)
    if not ok or r == nil or not r.Success then
      msgbox("Download failed", "Lost the connection while downloading " .. f.name .. ". Nothing was changed.", "OK")
      return false
    end
    table.insert(temp, { from = r.OutputPath or (base .. rel), to = target .. f.name })
  end

  -- 3. move them into place
  Script.SetStatus("Writing the save...")
  Script.SetProgress(90)
  for _, t in ipairs(temp) do
    if not FileSystem.CopyFile(t.from, t.to, true) then
      msgbox("Download failed", "Couldn't write " .. t.to .. ". Your old save is in the SaveRelay\\Backups folder.", "OK")
      return false
    end
    pcall(FileSystem.DeleteFile, t.from)
  end
  Script.SetProgress(100)
  http_text("/api/ack/x360/" .. game.title .. "/" .. urlencode(cfg.device))
  notify(game.name .. " is ready to play")
  return true
end

---------------------------------------------------------------- updates

local function check_update()
  local body = http_text("/api/update?target=x360&have=" .. urlencode(APP_VERSION))
  if body and body:sub(1, 7) == "UPDATE " then
    return trim(body:sub(8)):match("^([^|]+)")
  end
  return nil
end

local function install_update(version)
  Script.SetStatus("Downloading SaveRelay " .. version .. "...")
  Script.SetProgress(30)
  Script.CreateDirectory("Downloads")
  local ok, r = pcall(Http.Get, hub_url("/api/update/x360"), "Downloads\\main.lua")
  if not ok or r == nil or not r.Success then
    msgbox("Update failed", "Couldn't download the update from the hub.", "OK")
    return
  end
  local from = r.OutputPath or (base .. "Downloads\\main.lua")
  if not FileSystem.CopyFile(from, base .. "main.lua", true) then
    msgbox("Update failed", "Couldn't replace the script file.", "OK")
    return
  end
  pcall(FileSystem.DeleteFile, from)
  Script.SetProgress(100)
  msgbox("Updated!", "SaveRelay " .. version .. " is installed. Run SaveRelay again to use it.", "OK")
end

---------------------------------------------------------------- menus

local function game_menu(game, xuid, hubinfo, now)
  local items = {}
  local actions = {}
  table.insert(items, "Upload this save to the hub")
  table.insert(actions, "up")
  if hubinfo then
    table.insert(items, "Download v" .. hubinfo.version .. " from " .. hubinfo.device .. " (" .. ago(hubinfo.time, now) .. ")")
    table.insert(actions, "down")
  end
  table.insert(items, "Back")
  table.insert(actions, "back")
  local r = Script.ShowPopupList(game.name, "", items)
  if r == nil or r.Canceled then return end
  local a = actions[r.Selected.Key]
  if a == "up" then upload(game, xuid)
  elseif a == "down" then download(game, xuid, hubinfo) end
end

local function run()
  base = Script.GetBasePath()
  load_config()
  log("SaveRelay " .. APP_VERSION .. " started")

  if cfg.server == "" then
    msgbox("Welcome to SaveRelay",
      "SaveRelay keeps your saves on the SaveRelay Hub (a small program on your PC) so you can back them up " ..
      "and move them between consoles.\n\nFirst, enter the hub's address.", "Continue")
    if not ask_server() then return end
  end

  -- Aurora numbers the controller slots 1 to 4: use the first one that's signed in.
  local xuid, user = nil, nil
  for i = 1, 4 do
    local ok, x = pcall(Profile.GetXUID, i)
    if ok and x and x ~= "" and not tostring(x):match("^0+$") then xuid, user = tostring(x), i; break end
  end
  if not xuid then
    msgbox(scriptTitle, "Sign in to the profile whose saves you want to sync, then run SaveRelay again.", "OK")
    return
  end
  local gamertag = ""
  pcall(function() gamertag = Profile.GetGamerTag(user) or "" end)
  xuid = resolve_xuid(xuid, gamertag)

  local db_names = game_names_from_db()
  local new_version = check_update()
  while true do
    Script.SetStatus("Reading your saves...")
    Script.SetProgress(10)
    local games = scan_saves(xuid)
    Script.SetStatus("Connecting to the hub...")
    Script.SetProgress(60)
    local hub, err = hub_list()
    Script.SetProgress(100)
    local now = now_unix()

    for _, g in ipairs(games) do
      local h = hub and hub[g.title]
      g.name = db_names[g.title] or (h and h.name ~= g.title and h.name) or ("Game " .. g.title)
    end
    table.sort(games, function(a, b) return a.name:lower() < b.name:lower() end)

    local items, kinds = {}, {}
    for _, g in ipairs(games) do
      local h = hub and hub[g.title]
      local status
      if not hub then status = "hub offline"
      elseif h and h.forme then status = "SENT TO YOU by " .. h.device
      elseif h then status = "on hub v" .. h.version .. ", " .. ago(h.time, now)
      else status = "not on hub" end
      table.insert(items, g.name .. "   -   " .. status)
      table.insert(kinds, g)
    end
    table.insert(items, hub and ("Settings  (hub " .. cfg.server .. ")") or ("Hub offline - change address (" .. cfg.server .. ")"))
    table.insert(kinds, "settings")
    if new_version then   -- at the top, so it isn't lost below a long list of games
      table.insert(items, 1, "Update SaveRelay to " .. new_version)
      table.insert(kinds, 1, "update")
    end
    table.insert(items, "What's new")
    table.insert(kinds, "whatsnew")
    table.insert(items, "Report a problem")
    table.insert(kinds, "report")
    table.insert(items, "Exit")
    table.insert(kinds, "exit")

    local title = "SaveRelay " .. APP_VERSION .. (gamertag ~= "" and ("  -  " .. gamertag) or "")
    local r = Script.ShowPopupList(title, "No saves found", items)
    if r == nil or r.Canceled then return end
    local pick = kinds[r.Selected.Key]
    if pick == "exit" then return
    elseif pick == "update" then install_update(new_version); return
    elseif pick == "settings" then ask_server()
    elseif pick == "whatsnew" then whats_new()
    elseif pick == "report" then
      msgbox("Report a problem",
        "Found a bug? Tell us on GitHub from your phone or PC:\n\n" ..
        "github.com/jnsoso/SaveRelay/issues\n\n" ..
        "Press \"New issue\", pick \"Report a problem\" and include:\n" ..
        "Device: Xbox 360\nVersion: " .. APP_VERSION, "OK")
    elseif type(pick) == "table" then
      if not hub then
        msgbox("Hub offline", err or "Couldn't reach the hub.", "OK")
      else
        game_menu(pick, xuid, hub[pick.title], now)
      end
    end
  end
end

-- Aurora runs main(). Any crash is written to log.txt and shown as a readable message
-- instead of Aurora's "a script error has occurred".
function main()
  local ok, err = xpcall(run, function(e) return tostring(e) end)
  if not ok then
    log("ERROR " .. err)
    pcall(Script.ShowMessageBox, scriptTitle, "Something went wrong:\n\n" .. err ..
      "\n\nThe details are saved in SaveRelay's log.txt.", "OK")
    if SAVERELAY_RAISE then error(err) end   -- the tests want to see crashes
  end
end
