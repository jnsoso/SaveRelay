# Changelog

## Unreleased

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
