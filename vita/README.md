# SaveRelay for PS Vita

Syncs your Vita's saves with the SaveRelay Hub on your PC:

- **PSP games** (Adrenaline): `ux0:pspemu/PSP/SAVEDATA`. The same saves PPSSPP uses, so they move
  between your Vita and PPSSPP on the Thor or PC.
- **Vita games**: Vita games lock their saves to the console. With the free
  [reSavedata](https://github.com/Princess-of-Sleeping/reSavedata) plugin they're kept unlocked in
  `ux0:data/resavedata/<TITLE ID>/`, the same files Vita3K uses. SavedataPlus (`ux0:data/savegames`)
  works too.

## Install

1. Download `SaveRelay-Vita.vpk` from the latest release.
2. Copy it to your Vita and install it with VitaShell.
3. Open SaveRelay. It finds the hub on your Wi-Fi by itself (or type the address SaveRelay shows on your PC).

## Controls

| Button | |
|---|---|
| Up / Down | Choose a game |
| Cross (Circle in Japan) | Open a game: upload, download, send to another device, older versions |
| Triangle | Sync everything |
| Square | Refresh |
| L / R | PSP or Vita games |
| SELECT | Settings |
| START | Exit |

Touch works everywhere too.

Settings live in `ux0:data/SaveRelay/config.txt`, the log in `ux0:data/SaveRelay/log.txt`, and every
save is backed up to `ux0:data/SaveRelay/backups/` before a download replaces it.

## Build

With [VitaSDK](https://vitasdk.org) and vita2d installed:

    python3 vita/make_art.py          # the bubble and LiveArea pictures (needs Pillow)
    cmake -S vita -B vita/build && cmake --build vita/build

The hub client, tar and SHA-1 code are shared with the Wii U app (`wiiu/source/shared`).
