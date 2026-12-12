<p align="center"><img src="docs/logo.png" width="96" alt=""></p>
<h1 align="center">SaveRelay</h1>
<p align="center"><b>Pass your game saves between every console and handheld you own. No USB sticks.</b></p>
<p align="center">
<a href="../../actions/workflows/build.yml"><img src="https://github.com/jnsoso/SaveRelay/actions/workflows/build.yml/badge.svg" alt="Build"></a>
<a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/jnsoso/SaveRelay?include_prereleases&label=download" alt="Download"></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-5b8cff" alt="MIT license"></a>
</p>
<p align="center">
<a href="#setup-about-10-minutes">Setup</a> ·
<a href="#features">Features</a> ·
<a href="docs/FAQ.md">FAQ & troubleshooting</a> ·
<a href="docs/API.md">API</a> ·
<a href="CONTRIBUTING.md">Contributing</a> ·
<a href="CHANGELOG.md">Changelog</a>
</p>

SaveRelay moves saves between modded consoles and emulators over your home Wi-Fi.
Upload your Wind Waker HD save from your Wii U, download it in Cemu on your Ayn Thor,
play, then send it back. Every upload is kept as a version, so you can always roll back.

| Wii U | Android (Ayn Thor etc.) |
|---|---|
| ![Wii U](docs/screenshots/wiiu-list.png) | ![Android](docs/screenshots/android.png) |

| Hub (web page on your PC) | Play time |
|---|---|
| ![Hub](docs/screenshots/hub.png) | ![Play time](docs/screenshots/hub-playtime.png) |
| **Xbox 360 (Aurora)** | |
| ![Xbox 360](docs/screenshots/xbox360.png) | |


> **About this project:** SaveRelay is a fan-made, non-commercial homebrew project. It was **vibecoded**: the idea,
> direction and testing are mine ([@jnsoso](https://github.com/jnsoso)), and the code, docs and screenshots were
> written with the help of an AI assistant (Claude by Anthropic). I'm sharing it because I think it's useful.
> It's a beta, so please report bugs, and contributions from people who know this stuff better are very welcome!

## Features
- **Send to:** when you upload, choose where the save goes: *Keep on the hub*, *Ayn Thor*, *Wii U*,
  or *Cemu on this PC* (it goes straight into Cemu's folder on your PC).
- **Sent to you:** the device you picked shows the save at the top. On Android it installs itself.
  It's skipped if you've played since, so you never lose progress.
- **Dual screen (Ayn Thor):** the selected game fills the top screen and the touch list with big
  buttons sits on the bottom. The controller works too: D-pad picks a game, A does the right thing.
- **Status for every save:** In sync / Hub is newer / This is newer / Not on hub, worked out from a
  fingerprint of the save's contents, not just dates.
- **Back up all:** one button uploads every save that's new or changed (Wii U: **+**).
- **Version history:** the last 30 versions of every save. Restore any of them on the Wii U (**R**),
  on Android (tap an older version), or from the hub page (**Send** any version to any device).
- **Play in Cemu:** after a download on Android, one tap opens the emulator.
- **Couch friendly:** the Wii U app works with the GamePad, Pro Controllers and Classic Controllers.
- **Auto-backup (Wii U plugin):** finish playing, go back to the Wii U Menu, and your save is uploaded on its own
  (only if it changed), with a small on-screen notification.
- **Play time:** the plugin records how long you play. The hub's **Play time** page shows your most-played games
  and a timeline of everything you've played and uploaded.
- **Now playing:** while you play a Wii U game, the hub page (and the Android app) shows what's on and for how long.
- **Real game icons:** taken from your own saves (Wii U and Xbox 360) and shown on the hub page and in the Android app.
- **Named saves:** call a version "Before final boss" (on the hub page, or when uploading on Android). Named saves
  are never deleted.
- **Share with a friend:** the hub makes a `.saverelay` file for any version. Your friend imports it on their hub page.
- **Both changed? It asks.** If you played on two devices since they last synced, SaveRelay notices and lets you
  choose which save to keep, instead of quietly overwriting one. Nothing is ever lost either way.
- **Play button (Android):** grabs the newest save, opens the emulator, and uploads your progress when you come back.
- **Weekly recap & milestones** on the hub's Play time page.
- **Hub on a Raspberry Pi or NAS** so your PC can stay off: [docs/RASPBERRY-PI.md](docs/RASPBERRY-PI.md).
- **Away from home:** sync your handheld from anywhere, safely, with Tailscale: [docs/AWAY-FROM-HOME.md](docs/AWAY-FROM-HOME.md).
- **Runs quietly on Windows:** optional start-with-Windows mode with no window (`Start with Windows (on-off).bat`).
- **Automatic backups before every download,** on every device.
- **Zero setup networking:** apps find the hub on your Wi-Fi by themselves.
- **Each system only sees its own saves.** Your Wii U never shows 360 saves.

| Send to (Wii U) | Dual screen (Ayn Thor) |
|---|---|
| ![Send to](docs/screenshots/wiiu-send-to.png) | ![Dual screen](docs/screenshots/android-dual-screen.png) |
| **Version history (Wii U)** | **Sent to you (Wii U)** |
| ![History](docs/screenshots/wiiu-history.png) | ![Sent to you](docs/screenshots/wiiu-sent-to-you.png) |

## How it works

```
  Wii U (Aroma) ──┐
  Xbox 360 (Aurora)┼──►  SaveRelay Hub  ◄──┬── Ayn Thor / Android (Cemu, Dolphin, PPSSPP...)
  more soon...  ──┘   (your PC, Wi-Fi)    └── any browser (history & downloads)
```

One small program, the **Hub**, runs on your PC and stores every save. Each device has a SaveRelay
app that uploads to it and downloads from it.

| Device | App | Status |
|---|---|---|
| PC (Windows / macOS / Linux) | `hub/`: the Hub | ✅ |
| Wii U with **Aroma** | `wiiu/`: `saverelay.wuhb` | ✅ (beta) |
| Wii U auto-backup | `wiiu-plugin/`: `SaveRelayAutoBackup.wps` | ✅ (beta) |
| Xbox 360 with **Aurora** | `xbox360/`: Aurora utility script | ✅ (beta) |
| Android 8+ (Ayn Thor, Odin, Retroid...) | `android/`: `SaveRelay-Android.apk` | ✅ (beta) |
| PS3 / PS4 | planned (via webMAN / GoldHEN FTP + Apollo) | 🚧 |

Saves only work between a console and an emulator **of the same console**, for example
Wii U ↔ Cemu or GameCube ↔ Dolphin. SaveRelay moves files; it doesn't convert games.

---

## Coming later

Ideas on the list (no dates, it's a hobby project):

- **Community themes**: make your own look for SaveRelay and share it with others
- **PS3 / PS4** support
- **Xbox 360 save editor** (change things inside a save, Horizon-style)
- **Play time** read from the console's own records
- **Log details** attached to bug reports

## Setup (about 10 minutes)

### 1. Start the Hub on your PC

**Windows (easiest):** download **`SaveRelay-PC.exe`** from [Releases](../../releases), put it in a
folder of its own (your saves are kept next to it), and open it. No Python needed.

- SaveRelay opens in its own window and stays in the **system tray** by the clock. Close the
  window any time; click the tray icon to bring it back.
- Right-click the tray icon for **Start with Windows**, the hub's address, and **Quit**.
- When Windows asks about the firewall, allow **Private networks**.

**macOS / Linux, or if you prefer Python:** install [Python 3](https://www.python.org/downloads/),
download `SaveRelay-Hub.zip`, unzip it and run `./start_hub.sh` (Windows: `Start SaveRelay Hub.bat`).

The hub's address (for example `192.168.1.20:8642`) is shown in the app and on its page.

### 2. Wii U (Aroma)
1. Copy `saverelay.wuhb` to `SD:/wiiu/apps/`.
2. Open **SaveRelay** from the Wii U Menu.
3. It finds the hub on its own. If it doesn't, press **−** and type the address.

| Button | Does |
|---|---|
| A | Upload / **Send to** another device |
| X | Download the hub's save (your current one is backed up first) |
| Y | Refresh |
| R | Version history (restore any older version) |
| + | Back up all new or changed saves |
| − | Hub address |

Backups go to `SD:/wiiu/saverelay/backups/`.

#### Optional: auto-backup plugin
Copy `SaveRelayAutoBackup.wps` to `SD:/wiiu/environments/aroma/plugins/` and restart. From then on, every time you
quit a game it backs up the save and logs your play time. It uses the same settings as the app, so set up the
app first. To turn it off, put `autobackup=0` in `SD:/wiiu/saverelay/config.txt`.

### 3. Xbox 360 (Aurora)
1. Copy the `SaveRelay` folder to `Hdd1:\Aurora\User\Scripts\Utility\`.
2. Keep Aurora's **FTP server** on (it's on by default). The hub uses it to fetch your saves.
3. Sign in to your profile, then press **Back → Scripts → Utility Scripts → SaveRelay**.
4. Type the hub address the first time.

Backups go to the script's `Backups` folder.
> Xbox 360 saves are tied to the profile that made them. Moving a save to a different profile or
> console usually needs re-signing (e.g. with Horizon). Backup and restore on the same profile works directly.

### 4. Android / Ayn Thor
1. Install `SaveRelay-Android.apk`.
2. **Cemu:** in Cemu, go to *Settings → General → Data storage → Choose custom root* and pick a
   folder (for example `CEMU` on your SD card). In SaveRelay, tap **Pick the Cemu folder** and choose
   the same folder.
3. **Other emulators** (Dolphin memory cards, PPSSPP, RetroArch `.srm`, ...): *Settings → Add a save
   folder*.
4. The hub is found automatically, or you can type it in Settings.

The app works with touch or the Thor's controls. On the Thor it uses both screens automatically
(you can turn that off in Settings). Backups go to a `SaveRelay backups` folder inside each emulator folder.

### 5. (Optional) Cemu on your PC
Open the hub page, scroll to **Cemu on this PC**, and paste your Cemu folder. Your Wii U and Thor can
then pick **Send to: Cemu on this PC**.

---

## The full Wind Waker trip
1. **Wii U:** select Wind Waker HD, press **A**, choose **Send to: Ayn Thor**.
2. **Thor:** open SaveRelay. The save installs itself into Cemu ("Sent to you"). Play.
3. **Thor:** when you're done, tap **Upload → Send to: Wii U**.
4. **Wii U:** open SaveRelay. Wind Waker shows **Sent to you**. Press **X** and keep playing.

SaveRelay handles the Wii U account-folder difference (`80000001` vs `80000002`) for you.

## Privacy & safety
- **Nothing leaves your home network.** No cloud, no accounts, no tracking. See [SECURITY.md](SECURITY.md).
- **Before every download, SaveRelay backs up your current save.**
- The hub keeps the last 30 versions of every save. Open the hub page and click a game to see them.
- Saves are plain `.tar` files in `hub/saverelay_data/` that 7-Zip can open.
- The hub is for your **home network only**. It has no password, so never port-forward it.
- This is beta software: keep your own backup of saves you really care about.

## Building from source
GitHub Actions tests and builds everything on each push (see `.github/workflows/build.yml`). Push a tag like
`v1.0.0-beta.1` to publish a release with all the downloads attached.

Run the tests yourself: `python -m unittest discover -s tests -v`. They cover the hub API, the Wii U save code
(compiled and run against a live hub) and the Xbox 360 script (against a fake Aurora). Android unit tests:
`cd android && ./gradlew testReleaseUnitTest`.

More detail: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

- **Wii U:** devkitPro + wut + [libmocha](https://github.com/wiiu-env/libmocha). Easiest is Docker:
  `docker build -t saverelay-wiiu wiiu && docker run --rm -v "$PWD/wiiu":/project saverelay-wiiu make`
- **Android:** open `android/` in Android Studio, or run `./gradlew assembleRelease`.
- **UI previews on a PC:** the Wii U UI is plain C, so you can render it without a console:
  `gcc -Iwiiu/source -Iwiiu/source/shared wiiu/tools/preview.c wiiu/source/{gfx,ui,fonts}.c -lm -o preview && ./preview .`

### Adding a new console or emulator
Everything talks to the same small HTTP API (documented at the top of `hub/saverelay_hub.py`):
- `GET /api/list/<platform>`: one line per game, `id|name|version|time|size|device|hash`
- `POST /api/save/<platform>/<game>?name=&device=` with a `.tar` body
- `GET /api/save/<platform>/<game>[/<version>]`

On Android, a new emulator is one more `Connector` class (`android/.../data/Connectors.kt`).
Pull requests are welcome, especially for PS3 (webMAN), PS4 (GoldHEN), 3DS (Checkpoint folders) and Switch.

## Updates

SaveRelay updates itself. When a new version comes out, the hub page shows an
**Update hub** button, and the Wii U, Android and Xbox 360 apps offer the update
the next time you open them. No need to come back to GitHub.

## Credits & thanks
SaveRelay stands on the shoulders of the homebrew community:

- **[Aroma](https://aroma.foryour.cafe/), [wut](https://github.com/devkitPro/wut), [devkitPro](https://devkitpro.org/),
  [libmocha](https://github.com/wiiu-env/libmocha), [WiiUPluginSystem](https://github.com/wiiu-env/WiiUPluginSystem)
  and [libnotifications](https://github.com/wiiu-env/libnotifications)** by the Wii U homebrew developers. The Wii U app
  and plugin are built on them.
- **[SaveMii](https://github.com/Xpl0itU/savemii)** for years of showing how Wii U save backups should work.
- **[Cemu](https://cemu.info/)**, whose save format matches the Wii U's, which is what makes Wii U ↔ Cemu syncing possible.
- **[Aurora](https://www.xboxunity.net/)** by Team Phoenix and its Lua scripting API, which powers the Xbox 360 script.
- **[Cloudpoint](https://www.gamebrew.org/wiki/Cloudpoint_3DS)** (3DS), **[NX Save Sync](https://www.gamebrew.org/wiki/NX_Save_Sync_Switch)**
  and **[uNX Save Sync](https://github.com/prodeveloper0/unss)** (Switch), and **Save Sync Vita**: other projects syncing saves
  for their consoles. If you use those systems, check them out.
- **[Inter](https://rsms.me/inter/)** by Rasmus Andersson, the typeface used across every app (SIL Open Font License).

## License
SaveRelay is MIT licensed (see `LICENSE`). It isn't affiliated with Nintendo, Microsoft, Sony or any emulator project.
Use it with your own saves.
