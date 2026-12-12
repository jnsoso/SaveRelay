# Changelog

## Unreleased

- **PC app has its own window.** SaveRelay opens in a real app window instead of an Edge page.
  Closing it keeps SaveRelay running by the clock; opening SaveRelay again brings the same
  window back. Updates show an "Updating SaveRelay..." screen and reopen by themselves.
- **Wii U: new look.** Bigger, easier-to-read text; the background takes on the selected
  game's colours; the highlight glides between games and the list scrolls smoothly;
  pop-ups fade in and rise into place; softer shadows and glows throughout.
- **Wii U: smoother animations.** Everything is timed by the clock now instead of by frames:
  the loading spinner turns smoothly, the progress bar glides, the green check draws itself
  with a ring and a soft ripple, and messages at the bottom slide in and fade out.
- **Wii U: HOME closes SaveRelay without freezing the console.** The screen's memory is now
  handed back whenever SaveRelay leaves the foreground, so the Wii U Menu can start.
- **PC app comes back after updating itself.** It now starts the new version before closing
  the old one.
- **Hub checks for updates every 15 minutes** when a device asks, instead of every 6 hours.
- **Thor Settings shows the real version** instead of a fixed "1.0.0-beta.1".
- **Wii U updates install by closing SaveRelay.** It can't overwrite itself while open, so the
  new version waits next to it and the auto-backup plugin swaps it in when you leave.
- **Wii U: closing with HOME.** Skips a controller shutdown step that could hang with a Pro
  Controller, shows "Closing SaveRelay...", and keeps a short exit log on the SD card.
- **Thor bottom screen now closes with the app.** Pressing home, opening recents or swiping
  SaveRelay away no longer leaves the bottom-screen controls stuck on the second display.
- **Android: one transfer at a time.** Tapping Upload/Download twice (easy on the touch
  screen) can't start two transfers, and the save list doesn't rescan mid-transfer.
- **Wii U: HOME no longer freezes on the game list.** The system HOME menu and SaveRelay's
  own "HOME closes the app" were both reacting to the same press; now only SaveRelay does.
- **Wii U: HOME during a transfer** now says it'll work once the transfer finishes, instead
  of looking frozen.

- **Wii U app is much snappier.** Frames are written straight into screen memory instead of
  one pixel at a time (about 1.3 million system calls a frame before), the game-art glow is
  worked out once per game instead of every frame, and holding the d-pad scrolls at a steady
  quick pace.

- **Downloads are checked.** After writing a save, the Wii U and Android apps read every file
  back and compare it byte for byte. If anything didn't land (for example Cemu was still open),
  you're told straight away instead of finding out in the game. Android also shows exactly
  which folder the save went into.
- **Other regions.** A save from a European copy of a game now goes into your US copy (and the
  other way round): the apps match the game by name when the ids differ, and keep one history
  on the hub.
- **Xbox 360:** downloading a save made on another profile moves it to your profile on the way,
  so the game accepts it.

- Hub: **Forget** button on each device, to clear out old or renamed ones.

- **Xbox 360 save tools** (on the hub page, like Horizon's basics): press **Inside** on any 360
  save to see the files in it and download them, and **Make it mine** to move a save to your
  profile (and console) so it loads on your 360. You can also import a 360 save file from
  anywhere - it's made yours automatically. For modded consoles (RGH/JTAG).

- **SaveRelay for Windows (`SaveRelay-PC.exe`).** The hub as a real PC app: its own window,
  a tray icon by the clock, "Start with Windows" in the tray menu, and one-click updates.
  No Python and no command window.

- **In-app updates.** The hub checks GitHub for new releases. The Wii U app, the
  Android app and the Xbox 360 script offer updates through the hub, and the hub can
  update itself from its web page.
- Official Android builds are signed with one key, so updates install over the old app.
- Release tags set the version number everywhere automatically.
- Downloading a save now replaces it exactly: old files the new save doesn't have are
  removed (after the backup), on the Wii U and in Cemu on Android.
- Wii U: the screen no longer gets stuck on "Connecting to the hub..." until you press
  a button, the app gives up on an unreachable hub after 4 seconds, and the auto-backup
  plugin never holds up the console for more than 8 seconds when you press HOME.
- Android: talks to the hub before scanning saves, finds the hub again if its address
  changes, skips big non-save files, shows the hub's actual error, and reminds you to
  close the emulator before downloading.
- Hub: shows your home-network address even with a VPN on, and accepts device names
  with spaces.
- New look: a darker, near-black theme on the Wii U, Android and the hub page.
- Friendly device names everywhere ("from Nick's Thor" instead of "from ayn-thor").
- Wii U: A is now **Sync** - it downloads, uploads or asks, whichever the game needs.
  X downloads, Y uploads, ZR refreshes.
- Download dialogs show both saves side by side (when each was saved).
- The game's art glows softly behind the details (Wii U panel, Android top screen).
- Wii U: the loading spinner keeps moving during network work; success messages pop in.
- Android: a little bounce and buzz when a save lands.
- Android: **"new save" notifications.** When your Wii U (or another device) has a newer
  save for a game you sync, or sends you one, you get "Wind Waker HD is ready". Tap it to
  jump straight to that game. Checks the hub about every 15 minutes on Wi-Fi; turn it off
  in Settings.
- Faster: the Wii U app, the auto-backup plugin and the Android app remember each save's
  fingerprint and only re-read a save when its files changed. Opening SaveRelay with
  lots of games (or big saves like Breath of the Wild) is much quicker after the first time.

## Unreleased
- Conflict protection: "Both changed" on every app, with a choice of which save to keep.
- Android: Play button (newest save, open emulator, upload after playing, play time).
- Hub: weekly recap and milestones; Docker / Raspberry Pi / NAS support.
- Docs: away-from-home guide (Tailscale), Raspberry Pi guide.

## 1.0.0-beta.1 - first public beta
**Everything is new:**
- **Hub** for Windows, macOS and Linux (Python, no installs): version history, web page, auto-discovery,
  Send to, Cemu on the PC as a destination, play time page, now playing, real game icons, named saves,
  share files, optional start-with-Windows.
- **Wii U app** (Aroma): upload / download / Send to, Sent to you, version history and restore,
  Back up all, GamePad + Pro Controller + Classic Controller, automatic backups to SD.
- **Wii U auto-backup plugin:** backs up after you play, on-screen notifications, play time, now playing.
- **Xbox 360** (Aurora script): back up and restore saves, Sent to you.
- **Android** (Ayn Thor and others): Cemu + simple save folders, dual-screen mode, auto-install of saves
  sent to the device, Send to, named saves, version restore, Play in Cemu.
