# SaveRelay Hub API

Every SaveRelay app talks to the hub over plain HTTP on your home network (default port **8642**).
The API is deliberately simple: console-friendly endpoints return text, one record per line,
fields separated by `|`. If you're adding a new console or emulator, this is all you need.

IDs (`platform`, `game`, `device`) may contain `A–Z a–z 0–9 _ . -`, up to 64 characters.

## Platforms
`wiiu`, `x360`, `ps3`, `ps4`, `gc`, `wii`, `psp`, `ps1`, `ps2`, `n64`, `gba`, `nds`, `snes`, `3ds`, `switch`, `retroarch`, `pc`.
A save is only ever shown to devices that play the same platform.

## Save format
A save is an uncompressed **ustar `.tar`** of the game's save folder.
- **Wii U:** the title's save folder (`user/…` and `meta/…`). Only `user/` is ever written back.
- **Xbox 360:** `00000001/<file>` (the STFS containers from `Content/<profile>/<title>/00000001`).
- **Simple folders** (one file per game): the single file at the root of the tar.

### Fingerprint
Used to show "In sync". SHA-1 over every file, sorted by path, as `path \0 data \0`.
For `wiiu`, only files under `user/` count, and `user/<8xxxxxxx>/` is rewritten to `user/*/`
(so the same save on accounts `80000001` and `80000002` matches). Implementations:
`hub/saverelay_hub.py: content_hash`, `wiiu/source/shared/saves.c: saves_content_hash`,
`android/.../data/Tar.kt: SaveHash`. All three are pinned by tests.

## Endpoints

| Method | Path | Returns |
|---|---|---|
| GET | `/api/ping` | `SAVERELAY 1` |
| GET | `/api/hello?device=&platforms=a,b&label=` | registers a device so others can "Send to" it |
| GET | `/api/list/<platform>?device=` | `game\|name\|version\|time\|size\|from_device\|fingerprint\|sent_to_you` |
| GET | `/api/devices?platform=&exclude=` | where a save can be sent: `device\|label\|last_seen\|kind` (`device` or `pc`) |
| POST | `/api/save/<platform>/<game>?name=&device=&target=&label=` | body = tar → `OK <version>` |
| GET | `/api/save/<platform>/<game>[/<version>]?device=` | the tar (passing `device` clears "sent to you") |
| GET | `/api/history/<platform>/<game>` | newest first: `version\|time\|device\|size\|label` |
| GET | `/api/versions/<platform>/<game>` | the same as JSON |
| GET | `/api/label/<platform>/<game>/<version>?text=` | name a version (empty clears). Named versions are never pruned |
| GET | `/api/ack/<platform>/<game>/<device>` | clear "sent to you" without downloading |
| GET | `/api/files/<platform>/<game>[?version=]` | `#version\|id\|time\|xuid`, then `path\|size` per file |
| GET | `/api/file/<platform>/<game>?path=[&version=]` | one file out of a save |
| GET | `/api/icon/<platform>/<game>` | PNG icon taken from the save (404 if none) |
| GET | `/api/playtime?platform=&game=&device=&start=&seconds=` | record a play session |
| GET | `/api/stats` | `platform\|game\|total_seconds\|sessions\|last_played` |
| GET | `/api/nowplaying?device=&platform=&game=&start=` | mark a game as playing (`&stop=1` clears) |
| GET | `/api/nowplaying` | `device\|label\|platform\|game\|name\|start` |
| GET | `/api/share/<platform>/<game>[/<version>]` | a `.saverelay` share file |
| POST | `/api/import` | body = `.saverelay` file → `OK <platform>/<game>/<version>` |
| GET | `/api/x360/pull?ip=&title=&xuid=&files=a,b&name=&device=` | hub fetches a 360 save from Aurora's FTP server |
| GET | `/api/games` | every game, JSON |

Errors are `ERR <message>` with a 4xx/5xx status.

### Special targets
`target=pc-cemu` writes a Wii U save straight into Cemu on the hub's PC (set the folder on the hub page).
The old Cemu save is backed up to `saverelay_data/_pc_backups/` first.

### Discovery
Send the UDP broadcast `SAVERELAY?` to port **8643**; the hub answers `SAVERELAY <http port>`.

### Share files (`.saverelay`)
A tar containing `saverelay-share.json` (`platform`, `game`, `name`, `version`, `label`, `from`) and `save.tar`.
