# Changelog

## Unreleased

- **In-app updates.** The hub checks GitHub for new releases. The Wii U app, the
  Android app and the Xbox 360 script offer updates through the hub, and the hub can
  update itself from its web page.
- Official Android builds are signed with one key, so updates install over the old app.
- Release tags set the version number everywhere automatically.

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
