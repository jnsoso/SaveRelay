-- Runs the Aurora script against a fake Aurora API and checks what it does.
--   lua tests/lua/test_aurora.lua   (from the repo root)
local script_path = arg and arg[1] or "xbox360/SaveRelay/main.lua"
SAVERELAY_RAISE = true   -- let crashes fail the tests instead of being caught by the script
local failures = 0
local function check(cond, msg)
  if cond then print("  ok   " .. msg) else print("  FAIL " .. msg); failures = failures + 1 end
end

local log, picks, buttons, FS = {}, {}, {}, {}
local function reset(p, b)
  log, picks, buttons = {}, p, b or {}
  FS = { ["X:\\Scripts\\SaveRelay\\config.txt"] = "server=10.0.0.5:8642\ndevice=xbox360\n" }
end
local function logged(pattern)
  for _, l in ipairs(log) do if l:find(pattern, 1, true) then return true end end
  return false
end

local HTTP = {
  ["/api/list/x360?device=xbox360"] = "4D5307E6|Halo 3|3|1700000000|1234|xbox-2|h|1\nAAAA0001|Hub Game|1|1700000000|99|ayn-thor|h2|0|\n",
  ["/api/devices?platform=x360&exclude=xbox360"] = "ayn-thor|Ayn Thor|1700000000|device\n",
  ["/api/history/x360/4D5307E6"] = "3|1700000000|xbox-2|1234|\n2|1690000000|xbox360|1200|before boss\n",
  ["/api/files/x360/4D5307E6?version=2"] = "#version|2|1690000000|E0000ABCDEF12345\n00000001/SaveData1|100\n",
  ["/api/files/x360/AAAA0001"] = "#version|1|1700000000|E0000ABCDEF12345\n00000001/HubSave|10\n",
  ["/api/files/x360/4D5307E6"] = "#version|3|1700000000|E0000ABCDEF12345\n00000001/SaveData1|100\n00000001/Profile|50\n",
}

FileSystem = {
  ReadFile = function(p) return FS[p] end,
  WriteFile = function(p, d) FS[p] = d; return true end,
  GetDirectories = function(p)
    p = p:gsub("%*%.%*$", ""):gsub("%*$", "")   -- a wildcard at the end lists the folder, like Aurora
    if p == "Hdd1:\\Content\\E0000ABCDEF12345\\" then return { { Name = "4D5307E6" }, { Name = "FFFE07D1" }, { Name = "415608C3" } } end
    return {}
  end,
  GetFiles = function(p)
    if p:find("4D5307E6") then return { { Name = "SaveData1" }, { Name = "Profile" } } end
    if p:find("415608C3") then return { "Save.dat" } end
    return {}
  end,
  CreateDirectory = function(p) table.insert(log, "mkdir " .. p); return true end,
  CopyDirectory = function(a, b) table.insert(log, "copydir " .. a .. " -> " .. b); return true end,
  CopyFile = function(a, b) table.insert(log, "copy " .. a .. " -> " .. b); return true end,
  DeleteFile = function() return true end,
}
Http = {
  Get = function(url, rel)
    local path = url:gsub("^http://[^/]+", "")
    table.insert(log, "GET " .. path)
    if path:find("^/api/x360/pull") then
      if CONFLICT_ONCE and not path:find("force=1", 1, true) then
        CONFLICT_ONCE = false
        return { Success = true, OutputData = "ERR CONFLICT|5|ayn-thor|1700000000\n" }
      end
      return { Success = true, OutputData = "OK 4\n" }
    end
    if path:find("^/api/file/") then return { Success = true, OutputPath = "X:\\Scripts\\SaveRelay\\" .. rel } end
    if path:find("^/api/hello") then return { Success = true, OutputData = "SAVERELAY 1\n" } end
    if path:find("^/api/ack") or path:find("^/api/names") then return { Success = true, OutputData = "OK\n" } end
    local d = HTTP[path]
    if d then return { Success = true, OutputData = d } end
    return { Success = true, OutputData = "ERR not found\n" }
  end,
}
Script = {
  GetBasePath = function() return "X:\\Scripts\\SaveRelay\\" end,
  SetStatus = function() end, SetProgress = function() end, CreateDirectory = function() end,
  ShowNotification = function(m) table.insert(log, "notify " .. m) end,
  ShowPopupList = function(title, _, items)
    table.insert(log, "popup " .. title .. " :: " .. table.concat(items, " || "))
    local k = table.remove(picks, 1)
    if not k then return { Canceled = true } end
    return { Canceled = false, Selected = { Key = k } }
  end,
  ShowMessageBox = function(title, text)
    table.insert(log, "msgbox " .. title .. " :: " .. text)
    return { Button = table.remove(buttons, 1) or 1 }
  end,
  ShowKeyboard = function() return { Canceled = false, Buffer = "10.0.0.9" } end,
}
Aurora = {
  GetIPAddress = function() return "10.0.0.20" end,
  GetDate = function() return { Year = 2023.0, Month = 11.0, Day = 15.0 } end,
  GetTime = function() return { Hour = 1.0, Minute = 0.0, Second = 0.0 } end,
}
-- Like Aurora: user slots are 1 to 4, anything else is an error.
local function slot(i) if type(i) ~= "number" or i < 1 or i > 4 then error("user index out of range, expected unsigned between 1 and 4") end end
Profile = {
  GetXUID = function(i) slot(i); return i == 1 and "E0000ABCDEF12345" or "0000000000000000" end,
  GetGamerTag = function(i) slot(i); return i == 1 and "Player" or "" end,
}
-- Like Aurora: numbers come back as decimals, not whole numbers.
Sql = { ExecuteFetchRows = function() return { { TitleId = 1297287142.0, TitleName = "Halo 3" }, { TitleId = 1096157379.0, TitleName = "Another Game" } } end }

dofile(script_path)

-- Main list: 1 Sync everything, then games (things needing you first): 2 Halo 3 (sent to you),
-- 3 Hub Game (only on the hub), 4 Another Game (only here), 5 Settings, 6 What's new...
-- A game's page: 1 Upload, 2 Send to, 3 Download the newest, 4 Older versions, 5 Back.
print("browse and upload")
reset({ 2, 1 })
main()
check(logged("> Halo 3   -   Sent to you by xbox-2"), "shows saves that were sent to this Xbox, marked")
check(logged("Hub Game   -   Only on the hub"), "lists saves that are only on the hub")
check(logged("/api/x360/pull?ip=10.0.0.20&title=4D5307E6&xuid=E0000ABCDEF12345&files=SaveData1%2CProfile"), "asks the hub to fetch the save over FTP")
check(logged("notify Uploaded Halo 3"), "tells you it worked")
check(logged("GET /api/names/x360?set=415608C3%3AAnother%20Game%3B4D5307E6%3AHalo%203"), "shares Aurora's game names with the hub")

print("names are shared once")
reset({})
FS["X:\\Scripts\\SaveRelay\\config.txt"] = "server=10.0.0.5:8642\ndevice=xbox360\nnames=2:415608C3:4D5307E6\n"
main()
check(not logged("/api/names/"), "doesn't send the same names again")

print("download")
reset({ 2, 3 })
main()
check(logged("copydir Hdd1:\\Content\\E0000ABCDEF12345\\4D5307E6\\00000001\\"), "backs up the current save first")
check(logged("copy X:\\Scripts\\SaveRelay\\Downloads\\SaveData1 -> Hdd1:\\Content\\E0000ABCDEF12345\\4D5307E6\\00000001\\SaveData1"), "puts the files in place")
check(logged("GET /api/ack/x360/4D5307E6/xbox360"), "clears the Sent to you flag")

print("cancel download")
reset({ 2, 3 }, { 2 })
main()
check(not logged("copydir"), "changes nothing when you cancel")

print("download a game that's only on the hub")
reset({ 3, 1 })
main()
check(logged("mkdir Hdd1:\\Content\\E0000ABCDEF12345\\AAAA0001\\00000001\\"), "makes the game's save folder")
check(logged("-> Hdd1:\\Content\\E0000ABCDEF12345\\AAAA0001\\00000001\\HubSave"), "writes the save")

print("send to")
reset({ 2, 2, 1 })
main()
check(logged("popup Send Halo 3 to... :: Ayn Thor || Back"), "lists the other devices")
check(logged("&target=ayn-thor"), "uploads with the chosen device as the target")
check(logged("notify Sent Halo 3 to Ayn Thor"), "says where it went")

print("older versions")
reset({ 2, 4, 2 })
main()
check(logged("before boss"), "shows version names")
check(logged("GET /api/files/x360/4D5307E6?version=2"), "asks for that version")
check(logged("&version=2"), "downloads that version's files")

print("sync everything")
reset({ 1, 3 })
main()
check(logged("popup Sync everything :: Back up all 2 saves to the hub || Get 2 new saves from the hub || Both"), "offers backing up and getting new saves")
check(logged("-> Hdd1:\\Content\\E0000ABCDEF12345\\AAAA0001\\00000001\\HubSave"), "gets the new saves")
check(logged("/api/x360/pull?ip=10.0.0.20&title=415608C3"), "backs up the rest")
check(not logged("title=4D5307E6&xuid"), "doesn't upload a save it just downloaded")
check(logged("msgbox All done"), "says how it went")

print("conflict")
reset({ 2, 1 }, { 1 })
CONFLICT_ONCE = true
main()
check(logged("msgbox Both changed"), "asks which save to keep when both changed")
check(logged("&force=1"), "uploads anyway after you choose this one")

print("settings")
reset({ 5, 1 })
main()
check(FS["X:\\Scripts\\SaveRelay\\config.txt"]:find("server=10.0.0.9:8642", 1, true) ~= nil, "saves a new hub address (adds the port)")
check(logged("notify Connected to the hub at 10.0.0.9:8642"), "checks the new address")

print("welcome")
reset({})
FS["X:\\Scripts\\SaveRelay\\config.txt"] = nil
main()
check(logged("msgbox Welcome to SaveRelay"), "explains SaveRelay on the first run")
check(logged("notify Connected to the hub at 10.0.0.9:8642"), "checks the hub before going on")

print("what's new")
HTTP["/api/whats-new?limit=8"] = "V\t1.2.0\tBig one\nG\tNew\nI\tThing\tIt does stuff.\nG\tFixed\nI\tBug\tGone.\n"
reset({ 6, 1 })
main()
check(logged("popup What's new in SaveRelay :: 1.2.0   -   Big one   (latest)"), "lists the versions")
check(logged("msgbox SaveRelay 1.2.0 :: NEW\n- Thing\n\nFIXED\n- Bug"), "shows a version's changes")

if failures > 0 then print(failures .. " FAILED"); os.exit(1) end
print("ALL PASSED")
