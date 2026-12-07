# Contributing to SaveRelay

Thanks for helping! Bug reports, new consoles/emulators and translations are all welcome.

Heads up: SaveRelay was built with the help of an AI assistant, so reviews from experienced homebrew developers are especially appreciated. If something looks wrong, it probably is, so please say so!

## Reporting bugs
Use the **Bug report** form on the Issues tab. The most useful things to include: which device, the app
version (shown in the corner of every app), what you expected, and what happened instead. A photo of the screen helps.

## Development setup
- **Hub:** just Python 3. Run `python hub/saverelay_hub.py --data /tmp/saverelay-dev`.
- **Tests:** `python -m unittest discover -s tests -v` (needs `gcc` and `lua5.4` for the C and Aurora tests).
- **Wii U app / plugin:** Docker is easiest. See the `Dockerfile` in `wiiu/` and `wiiu-plugin/`.
- **Wii U UI without a console:** `gcc -Iwiiu/source -Iwiiu/source/shared wiiu/tools/preview.c wiiu/source/{gfx,ui,fonts}.c -lm -o preview && ./preview .`
- **Android:** open `android/` in Android Studio. Unit tests: `./gradlew testReleaseUnitTest`.

## Adding a console or emulator
Read [docs/API.md](docs/API.md). On Android, add a `Connector` in `data/Connectors.kt`.
Keep the rule: **back up before overwriting**, and keep save files byte-for-byte unchanged.

## Pull requests
- One feature or fix per PR, with a short description of how you tested it.
- Keep the look consistent: the palette lives in `wiiu/source/ui.h`, `android/.../ui/Theme.kt` and the hub CSS.
- Add a line to `CHANGELOG.md` under "Unreleased".
