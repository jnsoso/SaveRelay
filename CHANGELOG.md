# Changelog

Newest first (there was no beta.3). Each version is split into **New**, **Improved** and **Fixed**; the hub's
"What's new" page is made from this file, so keep that shape:

    ## 1.2.3 - optional short title
    ### New
    - **Short title.** One or two sentences about it.

## 1.0.0-beta.37 - PS Vita app, and a much better Xbox 360 menu

### New
- **SaveRelay for PS Vita.** Install SaveRelay-Vita.vpk with VitaShell. It finds the hub on your Wi-Fi by itself.
  PSP saves from Adrenaline sync with PPSSPP on the Thor or PC. Vita game saves sync too with the free reSavedata
  plugin, which keeps them unlocked the way Vita3K does (the app explains how under Settings). Every game shows
  whether it's synced, changed here or newer on the hub. Open one to upload, download, send it to another device
  or pick an older version. Triangle syncs everything, and touch works everywhere.
- **Xbox 360: a page for every game.** Open a game to upload it, send it to another device (like the Thor),
  download the newest copy or pick an older version.
- **Xbox 360: Sync everything.** Back up every save on the Xbox, get everything that's new for you, or both, in one go.
- **Xbox 360: games that are only on the hub.** Saves from another Xbox or the Thor show up in the list, ready to download.
- **Real Xbox 360 game names on the Thor.** The Xbox tells the hub the names in Aurora's game list, so XenDroid+
  saves show "Killer Is Dead" instead of "Xbox 360 game 4E4D07F0".

### Improved
- **Xbox 360: you can see where each game stands.** The list shows if a save was sent to you, is newer on the hub,
  is synced or isn't backed up yet, with the ones that need you at the top.
- **Xbox 360: a friendlier first run and Settings.** The welcome screen explains SaveRelay and checks the hub
  address before going on. In Settings you can give this Xbox a name for your other devices.
- **The hub's setup steps include the PS Vita.**

## 1.0.0-beta.36 - Games grouped by console on the Thor

### New
- **Games grouped by console in the app.** On the Thor and other Android devices, the game list shows
  your games under a heading for each console when **All** is picked, on one screen or both. Tap a
  heading to fold that console away; it stays folded next time. Moving through games with the D-pad
  skips folded consoles.

## 1.0.0-beta.35 - Dolphin, PPSSPP and games grouped by console

### New
- **Dolphin on the Thor and other Android devices (GameCube and Wii).** In the app's Settings, under
  Emulators, tap **Set up** next to Dolphin. It goes through Shizuku, like XenDroid+, because Android
  hides Dolphin's folder. GameCube saves come from Dolphin's memory card folders, each game with all of
  its files, plus whole memory card files if you use those. Wii saves come with their real names and icons.
  If you moved Dolphin's folder, you can pick it under Add a save folder instead.
- **PPSSPP (PSP).** Same place: **Set up** next to PPSSPP, or pick its PSP folder. Each game brings all
  its save slots, with the name and icon from the save itself.
- **Games grouped by console on the hub.** Under **All**, the home page lists your games under a heading
  for each console, newest first. Tap a heading to fold that console away; it stays folded on that device.
- **SaveRelay in the Start menu.** The PC app adds a Start menu shortcut called just "SaveRelay", so Windows
  search finds it by that name. Nothing is put on the Desktop.

### Fixed
- **No doubled hint on the Thor's top screen.** When a game's main action is Upload or Download, that
  button isn't listed a second time.

## 1.0.0-beta.34 - A better Themes screen

### Improved
- **Themes on the Thor and other Android devices.** Themes now opens as a full page instead of a
  cramped pop-up, on the top screen, the bottom screen and in single-screen mode. The themes fill the
  screen in a grid that fits as many per row as there's room for. Pasting a theme code and choosing
  a background picture moved to two buttons in the top bar, so they only take up space when you use them.

### Fixed
- **Buttons on light themes.** Buttons in a light accent colour (like First Snow) had white text you
  could barely read. Their text is now dark.

## 1.0.0-beta.33 - RetroArch on the Thor

### New
- **RetroArch on the Thor and other Android devices.** In the app's Settings, under Emulators, add
  **RetroArch (all systems)** and pick its saves folder (usually `RetroArch/saves`). Every system's
  saves show up with the system next to the name (GBA, SNES, PS1, N64...), whether RetroArch sorts
  saves into a folder per core or not. A game's files travel together, like a Pokemon save
  and its clock file, and save states are left alone. The Play button opens RetroArch.

### Fixed
- **Send diagnostics opens GitHub.** In the PC app the button did nothing; it now opens the bug
  report in your normal web browser.

## 1.0.0-beta.32 - Send diagnostics

### New
- **Send diagnostics.** **Report a problem** at the bottom of the PC app now opens a page where you
  pick the device and say what happened, then **Send diagnostics** opens a bug report on GitHub with a
  short report already filled in: versions, your devices, how many saves you have, backups, and the
  recent activity and problems. It has no saves, passwords or personal files, and you can read all of
  it before anything is sent. **Copy report** puts it on your clipboard instead.

### Fixed
- **Buttons are easy to read everywhere.** Some buttons on the PC app's pages (like the Nightly
  backup folder suggestions and the pin) had dark text on a dark background.

## 1.0.0-beta.31 - Nightly backup

### New
- **Nightly backup.** Under **Nightly backup** on the PC app's home page, add a USB drive, an
  external disk, or your Google Drive or OneDrive folder (those upload to the cloud by themselves).
  Every night SaveRelay copies all your saves into each one, with every version, name, pin, theme and
  setting. It keeps the last 7 backups, skips nights when nothing changed, and catches up if the PC
  was off at backup time. Each folder shows when it last worked, and the home page warns you if
  backups have stopped, for example when the drive isn't plugged in.
- **Restore from a backup.** Brings back every game this PC doesn't have, with its whole history.
  Games already on the PC are never replaced. On a new PC it brings back everything, themes and
  device names included.

## 1.0.0-beta.30 - Wii U at 60 fps

### Improved
- **The Wii U app runs at 60 fps.** The faster version you tried as the "GPU test" app is now the
  normal SaveRelay app: the Wii U's graphics chip shows each frame, so it's smooth on the TV and the
  GamePad with no tearing. The separate GPU test app is gone, so you can delete
  `saverelay-gpu-test.wuhb` from `SD:/wiiu/apps`.
- **No more hiccup when you move to a new game.** The colour glow behind the selected game is
  worked out about ten times faster, so scrolling stays smooth.
- **The loading animation runs at 60 fps** while a save uploads or downloads, instead of 30.

### Fixed
- **Wii U updates install properly.** The auto-backup plugin now also finishes an update when the
  Wii U starts up, and SaveRelay only says "Updated!" once the new version is really in place.
  Otherwise it tells you to restart your Wii U. Each try is noted in
  `SD:/wiiu/saverelay/update_log.txt`, and an old half-downloaded update file is cleaned up.

## 1.0.0-beta.29 - Never lose a save

### New
- **Compare and choose when both changed.** If you played on two devices and one tries to upload
  after the other already did, the hub now keeps both saves. The game shows **Both changed** on the
  PC, and **Compare and choose** puts them side by side (who, when, and which files differ), so you can
  keep either one with a click. The one you don't keep stays in the history. The Wii U and Thor
  pop-ups point you there too.
- **Save health check.** A save that's clearly broken (every file empty or blank) is turned away
  before it can replace your good one, and the device tells you why. A save that's much smaller than
  the one before, or is missing lots of files, is still kept but gets a warning on its version.

### Fixed
- **Compare wording.** "1 file goes back to how it was" instead of "1 file go back to how they were",
  and "1 file" instead of "1 files". Files that changed but kept the same size now say so, and tiny
  differences show in bytes instead of "-0.0 KB".

## 1.0.0-beta.28 - Easier to spot pins

### Fixed
- **The pin button is easy to see.** It now says "Pin" next to the pin, and turns gold and says
  "Pinned" once a save is pinned. Before, it was a faint grey square that was easy to miss.

## 1.0.0-beta.27 - Look before you go back

### New
- **Compare before you restore.** On a game's page, press **Compare** on any older version to see
  what going back to it would change: which files go back to how they were, which come back and
  which are removed, side by side with your current save. Restore it from the same page, or cancel.
- **Pin a save.** Press the pin on any version and it's never cleared out, even after 30 newer
  ones. Naming a save still keeps it too; pinning is for when you don't want to think of a name.

## 1.0.0-beta.26 - Thanksgiving and spookier bats

### New
- **Thanksgiving has its own look.** Maple leaves and acorns tumble down, and a turkey bobs in the
  corner fanning its tail (on the Wii U it peeks over the top bar). Autumn keeps its plain leaves.

### Improved
- **Spookier Halloween bats.** Black silhouettes with pointed ears and scalloped wings, with a faint
  rim of light so they stand out, and a brighter moon behind them.

## 1.0.0-beta.25 - A tidier Themes page

### Improved
- **A tidier Themes page.** Themes are now in tabs (Built in, Seasons & holidays, Community, My themes
  and Picture), so you see one set at a time. Click a theme to use it. Remix and Copy code show up
  as small buttons when you point at a theme, instead of three big buttons on every card.

## 1.0.0-beta.24 - Holiday magic

### New
- **Every holiday gets its own animation.** St. Patrick's Day: four-leaf clovers spinning down
  with glinting gold coins. Halloween: bats flapping across a pale moon and jack-o'-lanterns
  floating up with flickering faces. Christmas: a string of twinkling coloured lights along the
  top, with snow falling. On the PC, the Thor and the Wii U.

### Improved
- **Holidays are special.** Each holiday theme shows for just two days: the day before and the
  day itself (Christmas Eve and Christmas Day, for example). The rest of the year it's the season.
- **Wii U GPU test: faster.** The GPU now shrinks the picture for the GamePad as it copies it to
  the screen, so the Wii U's processor has less to do every frame (testing the road to 60 fps).

## 1.0.0-beta.22 - Seasons & holidays

### New
- **Seasons & holidays.** Pick the "Seasons & holidays" theme and SaveRelay dresses up by itself
  through the year: snow for Christmas, fireworks for New Year's and the Fourth of July, hearts for
  Valentine's Day, falling leaves for St. Patrick's Day and Thanksgiving, glowing embers for
  Halloween, and Spring, Summer, Autumn and Winter in between. It's optional: pick it on the PC's
  Themes page, the Thor or the Wii U, and each one follows the calendar from then on. Every holiday
  and season is also a theme of its own, if you'd rather pick one yourself.
- **Four new animated backgrounds.** Fireworks, hearts, falling leaves and embers, on the PC, the
  Thor and the Wii U. Use them in your own themes too.

## 1.0.0-beta.21 - Tidy updates

### Fixed
- **No more SaveRelay.exe.old after updating.** The old version is now parked in a hidden folder
  out of sight while it closes, and cleaned up automatically a few seconds later, so nothing
  extra shows up next to SaveRelay.exe (often on your Desktop). Takes effect from the update
  after this one, because the update is always done by the version you already have.
- **Controller in the welcome tour.** The thing you're on now glows clearly when you move with
  the d-pad or stick.

## 1.0.0-beta.20 - Welcome tour

### New
- **Welcome tour.** The first time you open the PC app, a short tour walks you through everything:
  pick a theme (the whole tour changes to it live), choose what you play on, and connect each
  device with simple step-by-step cards that light up the moment it connects. Then it waits for
  your first save and celebrates when it lands. Works with mouse, keyboard or a controller, and can
  be skipped. Replay it any time from "Welcome tour" at the bottom of the hub page.
- **Easy app downloads.** Open `your-hub-address/get/android` in your phone's or Thor's browser to
  download the Android app straight from the newest release (also `/get/wiiu` and `/get/x360`).

## 1.0.0-beta.19 - Your own pictures

### New
- **Background pictures.** Put your own picture behind SaveRelay. On the PC app's Themes page, add a
  picture (PNG, JPEG, GIF or WebP) and pick "Use on this PC" or "Use on Wii U". The Thor picks one
  from its own gallery, on its Themes screen. Your theme's colours and animated background stay on
  top, and a Dim slider tints the picture in the theme's background colour so text stays easy to
  read. The Wii U downloads its picture once and keeps it on the SD card.
- **Game covers.** Games without an icon of their own (saves from the Thor, Cemu or a folder)
  now show their box art on the hub page and the Thor, found by name in libretro's thumbnail
  collection (the same art RetroArch uses). Wii U, GameCube, Wii, 3DS and PS3 have lots; Xbox 360
  only a few so far.

### Improved
- **Thor uploads new progress by itself.** Played straight from the emulator instead of with
  Play? When you come back to SaveRelay, saves you changed go up to the hub on their own (Settings,
  "Upload my progress automatically"). Saves that changed in two places still wait for you.

### Fixed
- **Desktop icons stay put when the PC app updates.** The update is downloaded to
  AppData\Local\SaveRelay\update instead of next to SaveRelay.exe, so no extra files appear on
  your Desktop and your icons don't move.

## 1.0.0-beta.18 - Code rain

### New
- **Code rain.** A new animated background: columns of glowing characters falling down the screen,
  each with a bright one leading the way. Retro Terminal uses it now (it had rain before).

## 1.0.0-beta.17 - Animated backgrounds

### New
- **Animated backgrounds.** Themes can now have a live background: drifting stars with the odd
  shooting star, soft snow, glassy bubbles, fireflies, rain or northern lights. They move the same
  way on the PC, Thor and Wii U, in the theme's own colours. Pick one under "Animated background" in
  the theme maker; it's part of the theme code, so it shares like everything else.
- **Two new built-in themes.** Northern Lights (aurora) and First Snow. Starfield, Deep Ocean,
  Forest Night and Retro Terminal now move too.

## 1.0.0-beta.16 - Wii U GPU test

### New
- **SaveRelay GPU test (Wii U).** A second Wii U app, installed next to the normal one, where the
  Wii U's graphics chip puts each frame on screen in step with the TV: no tearing. If it works
  well it becomes the normal app.

### Improved
- **Wii U cores share the work more evenly.** Each frame is cut into 12 strips instead of 6.

## 1.0.0-beta.15 - Wii U straight to screen

### Improved
- **Wii U even faster.** The TV picture is now drawn straight into the Wii U's fast screen memory
  instead of being drawn elsewhere and copied over, and nothing is drawn where it would be
  covered up anyway.

## 1.0.0-beta.14 - Wii U on three cores

### Improved
- **Much faster Wii U.** All three of the Wii U's CPU cores now draw every frame together, and
  game icons and rounded corners are worked out once instead of every frame. Settings,
  Performance numbers shows the new frame times.

### Fixed
- **Games with no save yet.** A game that made an empty save folder now says "No save yet" in
  the list, and Sync explains to play it and save once first, instead of the hub's
  "save archive contains no save files" error.

## 1.0.0-beta.13 - Smoother Wii U

### New
- **Wii U Settings menu.** A normal settings list instead of just the hub address: Hub address, Find
  hub automatically, Theme, What's new, Report a problem, Performance numbers and About.
- **Performance numbers (Wii U).** Settings, Performance numbers shows how long each frame takes, to
  help make the Wii U app smoother.

### Improved
- **Smoother Wii U.** The GamePad picture is now made on a second CPU core while the TV picture is
  copied, so each frame takes much less time.
- **Themes change instantly on the Wii U.** Your pick is saved to the SD card when you leave Themes,
  not on every press.
- **Faster hub for consoles.** The hub fetches the changelog and theme gallery in the background, so
  What's new and Themes open right away even when GitHub is slow.
- **OLED theme.** Renamed to just "OLED", with a deeper blue, and no coloured glows on any device so
  the black stays black.

## 1.0.0-beta.12 - OLED Black

### New
- **OLED Black theme.** True black for OLED screens: those pixels switch off, so it looks deep and
  saves a little battery on the Thor.

### Fixed
- **Themes page keeps your place.** Picking a theme no longer jumps you back to the top of the page.

## 1.0.0-beta.11 - Update fix

### Fixed
- **Updates find the newest version.** GitHub doesn't always list the newest release first, so
  the hub could miss a new version (beta.10). It now compares version numbers instead.

## 1.0.0-beta.10 - Themes

### New
- **Themes.** Give SaveRelay your own look on the PC, Wii U and Thor, each picking its own: 9 built-in
  themes, a theme maker on the hub (colours, background pattern, corners, live previews and a
  "Surprise me" button), short theme codes to share anywhere, and a community gallery.
- **Activity page on the hub.** Every upload, download, restore, update and problem from all your
  devices, grouped by day, with filters for each device and kind, and a search box.

### Fixed
- **PC app shows new updates by itself.** The hub now looks for a new version every 15 minutes,
  so the "Update available" banner appears without closing and reopening the app.

## 1.0.0-beta.9 - What's new everywhere

### New
- **What's new, on every device.** Every SaveRelay version and what changed, grouped into New,
  Improved and Fixed: a page on the hub (and the PC app), a screen on the Wii U (Settings, then
  +), a window on the Thor (Settings, What's new) and a list in the Xbox 360 script.
- **Xbox 360 saves go both ways.** Tested on real hardware: a 360 save played on the Thor in
  XenDroid+ and sent back loads on the Xbox 360.

### Fixed
- **Thor bottom screen opens things on the top screen.** Buttons like Get Shizuku, Open
  Shizuku and Report a problem used to open squashed on the bottom screen; now they open on top.

## 1.0.0-beta.8 - Xbox 360 on the Thor

### New
- **Xbox 360 saves on the Ayn Thor (XenDroid+).** Settings → Emulators → XenDroid+. Android 13
  hides XenDroid+'s saves from other apps, so SaveRelay reaches them through the free Shizuku app
  (open Shizuku and tap Start once after each restart).
- **The hub converts 360 saves for emulators.** It unpacks a 360 save into the files XenDroid+
  uses, and packs them back into a real 360 save, keeping your 360's profile and picture.
- **Check for updates.** A button in the Thor's Settings that checks right away.
- **Xbox 360 script keeps its own log.** A log.txt in the script's folder, and errors show as a
  readable message instead of "a script error has occurred".

### Improved
- **Wii U: the spinner keeps turning.** It keeps moving while syncing, updating and closing.
- **Wii U: crisp logo.** Its squares now line up exactly with the GamePad's pixels.
- **PC app is now just "SaveRelay.exe".** Older copies rename themselves when they update.
- **PC app page no longer flashes.** It checks quietly and only refreshes when something changed.

### Fixed
- **Xbox 360 script works on real hardware.** Fixed profile slots (1 to 4), game IDs that Aurora
  hands back as decimals, and finding your saves under your profile's offline ID.
- **No more "Failed to remove temporary directory".** That warning no longer shows after the PC
  app updates itself.
- **Icon arrowhead.** The blue arrowhead now matches the green one.

## 1.0.0-beta.7 - Report a problem

### New
- **Report a problem.** Every app points you to SaveRelay's bug report form: PC and Thor open it
  with your device and version filled in, the Wii U shows a QR code, the 360 shows the link.
- **New icon.** An "S" made of two pixel arrows: blue goes out, green comes back. Used
  everywhere, all drawn by `tools/make_icon.py`.

### Improved
- **Wii U: much faster drawing.** Moving through the list is a lot smoother.
- **Wii U: sharp game pictures.** Drawn from the full-size icon instead of a stretched small one.

## 1.0.0-beta.6 - Updates away from home

### New
- **Thor updates without the hub.** Away from home, the Android app checks GitHub directly.

## 1.0.0-beta.5 - A new look

### Improved
- **Wii U: new look.** Bigger text, the background takes on the selected game's colours, the
  highlight glides between games, smooth scrolling, and pop-ups fade in.
- **Thor: more polished.** A glow in the game's colours, an animated selection, a "done" check
  that draws itself and smoother pop-ups.
- **Hub page: a more polished look.** Softer colours, plus hover and entrance animations.

## 1.0.0-beta.4 - HOME fixed, PC app window

### New
- **PC app has its own window.** A real app window instead of an Edge page; closing it keeps
  SaveRelay running by the clock, and updates reopen by themselves.

### Improved
- **Wii U: smoother animations.** Timed by the clock: the spinner turns smoothly, the progress
  bar glides, and the green check draws itself.
- **Faster update checks.** The hub looks for updates every 15 minutes when a device asks.

### Fixed
- **Wii U: HOME no longer freezes the console.** SaveRelay hands the screen back so the Wii U
  Menu can start.
- **Thor bottom screen closes with the app.** It no longer gets stuck on the second display.
- **Thor Settings shows the real version.** Instead of a fixed "1.0.0-beta.1".

## 1.0.0-beta.2 - Updates and polish

### New
- **SaveRelay for Windows.** The hub as a PC app with a tray icon, "Start with Windows" and
  one-click updates. No Python and no command window.
- **In-app updates** on the Wii U, Android, the Xbox 360 script and the hub itself.
- **Xbox 360 save tools** on the hub page: look inside a save, download its files, and "Make it
  mine" to move it to your profile. Imported 360 saves are made yours automatically.
- **"New save" notifications** on Android, with a tap straight to the game.
- **Conflict protection.** "Both changed" on every app, with a choice of which save to keep.
- **Play button** on Android: newest save, open the emulator, upload after playing, play time.
- **Forget** button for old devices on the hub page.

### Improved
- **Downloads are checked.** The Wii U and Android apps read every file back after writing it.
- **Other regions.** A European copy's save goes into your US copy and the other way round.
- **Wii U app is much snappier.** And the auto-backup plugin never holds up HOME for long.
- **Faster opening.** With lots of games, saves are only re-read when their files changed.
- **A darker theme.** Plus friendly device names everywhere ("from Alex's Thor").

### Fixed
- **Wii U: HOME on the game list.** No more freezing there or during a transfer.
- **Android: one transfer at a time.** Even with quick double taps.
- **Downloads replace a save exactly.** Old files the new save doesn't have are removed.

## 1.0.0-beta.1 - first public beta

### New
- **Hub** for Windows, macOS and Linux: version history, web page, auto-discovery, Send to,
  Cemu on the PC, play time, now playing, real game icons, named saves and share files.
- **Wii U app** (Aroma): upload, download, Send to, version history, Back up all, and GamePad,
  Pro Controller and Classic Controller support.
- **Wii U auto-backup plugin:** backs up after you play, with notifications and play time.
- **Xbox 360** (Aurora script): back up and restore saves.
- **Android** (Ayn Thor and others): Cemu and simple save folders, dual-screen mode, and
  automatic install of saves sent to the device.
