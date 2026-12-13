"""Adds the theme in a GitHub issue to the community gallery (themes/gallery.json).
Run by .github/workflows/themes.yml when an issue gets the "approved-theme" label.
Prints the theme's name (letters, digits and spaces only, so it's safe to use in the workflow)."""
import json
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "hub"))
import saverelay_hub as hub  # noqa: E402

theme = hub.parse_theme_code(os.environ.get("ISSUE_BODY", ""))
path = os.path.join(os.path.dirname(__file__), "..", "themes", "gallery.json")
try:
    with open(path, encoding="utf-8") as f:
        gallery = json.load(f)
except (OSError, ValueError):
    gallery = []
gallery = [t for t in gallery if str(t.get("name", "")).lower() != theme["name"].lower()] + [theme]
with open(path, "w", encoding="utf-8") as f:
    json.dump(gallery, f, indent=1)
    f.write("\n")
print(re.sub(r"[^A-Za-z0-9 ]", "", theme["name"]) or "a theme")
