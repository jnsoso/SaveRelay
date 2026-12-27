#!/usr/bin/env python3
"""Stamp one version number into every part of SaveRelay.

    python3 tools/set_version.py 1.0.0-beta.2

GitHub Actions runs this automatically when you publish a release, using the
release's tag (v1.0.0-beta.2), so normally you never need to run it by hand.
"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SPOTS = [
    ("VERSION", r"^.*$", "{v}"),
    ("hub/saverelay_hub.py", r'HUB_VERSION = "[^"]*"', 'HUB_VERSION = "{v}"'),
    ("wiiu/source/main.c", r'#define APP_VERSION  "[^"]*"', '#define APP_VERSION  "v{v}"'),
    ("wiiu-plugin/source/main.cpp", r'WUPS_PLUGIN_VERSION\("[^"]*"\)', 'WUPS_PLUGIN_VERSION("v{v}")'),
    ("xbox360/SaveRelay/main.lua", r'local APP_VERSION = "[^"]*"', 'local APP_VERSION = "{v}"'),
    ("vita/source/main.c", r'#define APP_VERSION "[^"]*"', '#define APP_VERSION "{v}"'),
]

def main():
    if len(sys.argv) != 2 or not re.fullmatch(r"v?\d+\.\d+\.\d+(-[A-Za-z]+\.?\d*)?", sys.argv[1]):
        sys.exit("usage: set_version.py 1.2.3  or  1.2.3-beta.4")
    v = sys.argv[1].lstrip("v")
    for rel, pat, rep in SPOTS:
        p = ROOT / rel
        text = p.read_text(encoding="utf-8")
        new, n = re.subn(pat, rep.format(v=v), text, count=1, flags=re.M)
        if n != 1:
            sys.exit(f"couldn't find the version in {rel}")
        p.write_text(new, encoding="utf-8")
    print(f"SaveRelay version set to {v}")

if __name__ == "__main__":
    main()
