# How SaveRelay is built

```
 hub/                 Python 3, standard library only. HTTP API + web page + discovery + PC Cemu delivery.
 wiiu/                Wii U app (C, devkitPro/wut + libmocha). Software-rendered UI, no extra libraries.
   source/            main.c (console glue), ui.c (all screens), gfx.c (renderer), font_data.h (Inter glyphs)
   source/shared/     tar, fingerprints, save scanning/restoring, HTTP client - shared with the plugin
   tools/preview.c    renders every Wii U screen on a PC (used for screenshots and UI work)
 wiiu-plugin/         Aroma plugin (C++, WUPS): auto-backup, play time, now playing, notifications
 xbox360/SaveRelay/    Aurora Lua utility script
 android/             Kotlin + Jetpack Compose. Connectors (Cemu, simple save folders), dual-screen support
 tests/               hub API tests, C save-logic test against a live hub, Aurora script test with a fake API
```

**Design rules**
- Every device talks to the hub, never to each other. Adding a system = one client that speaks the [API](API.md).
- Consoles get text endpoints; nothing needs a JSON parser.
- Never overwrite a save without a backup. Downloads go to a temp place first where possible.
- Saves stay byte-for-byte what the console wrote; SaveRelay only moves files.
- The Wii U UI code is plain C with no console calls, so it can be rendered and tested on a PC.
