#!/usr/bin/env python3
"""
SaveRelay Hub - the one place all your game saves live.

    python saverelay_hub.py

Every SaveRelay app (Wii U, Xbox 360 / Aurora, Android) talks to this.
Pure Python standard library - nothing to install. Works on Windows, macOS, Linux.

Saves are kept as plain .tar files (one per version) in ./saverelay_data/, so you
can always open them with 7-Zip even without SaveRelay.

Keep the hub on your home network only. It has no password, so never port-forward it.
"""

import argparse
import ftplib
import hashlib
import html
import io
import json
import os
import re
import socket
import tarfile
import threading
import time
import urllib.request
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, quote, unquote, urlparse

HUB_VERSION = "1.0.0-beta.1"
API_VERSION = 1
DEFAULT_PORT = 8642
DISCOVERY_PORT = 8643
MAX_UPLOAD = 512 * 1024 * 1024
KEEP_VERSIONS = 30

ID_RE = re.compile(r"^[A-Za-z0-9_.\-]{1,64}$")
def device_id(name):
    """'Alex's Thor' -> 'Alexs-Thor'. Device names are typed by people, so tidy them up
    instead of rejecting them. Names that are already fine stay exactly the same."""
    if not name:
        return name
    out = re.sub(r"[^A-Za-z0-9_.-]+", "-", name.strip().replace("'", "")).strip("-.")
    return out[:64] or "device"


ACCOUNT_RE = re.compile(r"^user/(8[0-9a-fA-F]{7})(/.*)$")

PLATFORMS = {
    "wiiu": ("Wii U", "#38bdf8"),
    "x360": ("Xbox 360", "#4ade80"),
    "ps3": ("PS3", "#a78bfa"),
    "ps4": ("PS4", "#60a5fa"),
    "gc": ("GameCube", "#c084fc"),
    "wii": ("Wii", "#e2e8f0"),
    "psp": ("PSP", "#94a3b8"),
    "vita": ("PS Vita", "#818cf8"),
    "3ds": ("3DS", "#f87171"),
    "switch": ("Switch", "#fb7185"),
    "pc": ("PC", "#fbbf24"),
    "retroarch": ("RetroArch", "#f472b6"),
}

# Where official releases come from. Forks: change this to your own "user/repo".
UPDATE_REPO = "jnsoso/SaveRelay"
# How often the hub looks on GitHub for a new release by itself, so the "Update available"
# banner shows up without restarting the app (4 checks an hour, well under GitHub's limit).
UPDATE_CHECK_EVERY = 15 * 60

lock = threading.Lock()
DATA_DIR = "saverelay_data"
CONFIG = {"x360_ftp_user": "xboxftp", "x360_ftp_pass": "xboxftp", "x360_ftp_port": 21, "pc_cemu_mlc": ""}
CONFIG_PATH = ""
PC_CEMU = "pc-cemu"   # the hub itself can deliver Wii U saves straight into Cemu on this PC


# ============================================================ save fingerprints

def content_hash(tar_bytes, platform):
    """Same algorithm as the Wii U app (saves.c) and the Android app.
    Wii U saves: only files under user/, with user/<account>/ rewritten to user/*/.
    Xbox 360 saves: the files inside each save package, as <package name>/<file>, so a 360
    save and the same save unpacked by an emulator (XenDroid+, Xenia) match.
    Other systems: every file."""
    entries = save_entries(tar_bytes, platform)
    h = hashlib.sha1()
    for name, data in entries:
        h.update(name + b"\0")
        h.update(data)
        h.update(b"\0")
    return h.hexdigest(), len(entries)


def save_entries(tar_bytes, platform):
    """The save's files as a sorted [(name bytes, data)], named the way content_hash sees them."""
    entries = []
    with tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:") as t:
        for m in t.getmembers():
            if not m.isfile():
                continue
            name = m.name.lstrip("./")
            data = t.extractfile(m).read()
            if platform in ("retroarch", "gc"):
                name = name.rsplit("/", 1)[-1]           # per-core / memory card folders don't matter
            if platform == "wiiu":
                if not name.startswith("user/"):
                    continue
                mm = ACCOUNT_RE.match(name)
                if mm:
                    name = "user/*" + mm.group(2)
            if platform == "x360":
                inner = x360_inner_files(name, data)
                if inner is not None:
                    entries.extend((n.encode("utf-8"), d) for n, d in inner)
                    continue
            entries.append((name.encode("utf-8"), data))
    entries.sort(key=lambda e: e[0])
    return entries


def x360_inner_files(path, data):
    """A 360 save package's files as [(<package name>/<file>, bytes)], or None if it isn't one."""
    import stfs
    if not stfs.is_package(data):
        return None
    try:
        pkg_name = path.rstrip("/").split("/")[-1]
        return [(f"{pkg_name}/{p}", d) for p, d in stfs.unpack(data)]
    except Exception:
        return None


def stfs_title(data):
    """Xbox 360 saves are STFS containers ("CON "/"LIVE"/"PIRS").
    The game's name is stored as UTF-16BE at 0x1691, the save's name at 0x411."""
    if len(data) < 0x1711 or data[:4] not in (b"CON ", b"LIVE", b"PIRS"):
        return None, None

    def u16(off, n):
        try:
            s = data[off:off + n].decode("utf-16-be", "ignore")
            return s.split("\x00")[0].strip() or None
        except Exception:
            return None
    return u16(0x1691, 0x80), u16(0x411, 0x80)


# ============================================================ devices
# Every app says hello with its name and which systems it can play, so other
# devices can offer "Send to ayn-thor" and the hub knows where saves can go.

def devices_path():
    return os.path.join(DATA_DIR, "devices.json")


def load_devices():
    try:
        with open(devices_path(), "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def register_device(name, platforms, label):
    with lock:
        d = load_devices()
        d[name] = {"platforms": sorted(set(platforms)), "label": label or name, "seen": int(time.time())}
        with open(devices_path(), "w", encoding="utf-8") as f:
            json.dump(d, f, indent=2)


def forget_device(name):
    """Remove an old or renamed device from the list (it comes back if it says hello again)."""
    with lock:
        d = load_devices()
        if d.pop(name, None) is not None:
            with open(devices_path(), "w", encoding="utf-8") as f:
                json.dump(d, f, indent=2)


def device_label(dev, devices=None):
    """What to call a device on screen: the name it gave the hub, else its id."""
    if dev == "pc-cemu":
        return "Cemu on PC"
    d = (devices if devices is not None else load_devices()).get(dev) or {}
    label = (d.get("label") or dev or "").replace("|", "/").replace("\n", " ")
    return label[:40]


def pc_cemu_saves_dir():
    mlc = (CONFIG.get("pc_cemu_mlc") or "").strip().strip('"')
    if not mlc:
        return None
    # accept either the Cemu folder or its mlc01 folder
    for cand in (os.path.join(mlc, "usr", "save", "00050000"), os.path.join(mlc, "mlc01", "usr", "save", "00050000")):
        if os.path.isdir(os.path.dirname(os.path.dirname(cand))):
            return cand
    return None


def destinations(platform, exclude=""):
    """Places a save for `platform` can be sent to."""
    out = []
    for name, info in sorted(load_devices().items(), key=lambda kv: -kv[1].get("seen", 0)):
        if name != exclude and platform in info.get("platforms", []):
            out.append((name, info.get("label", name), info.get("seen", 0), "device"))
    if platform == "wiiu" and pc_cemu_saves_dir():
        out.insert(0, (PC_CEMU, "Cemu on this PC", int(time.time()), "pc"))
    return out


def apply_to_pc_cemu(game, data):
    """Write a Wii U save straight into Cemu's folder on the PC (backup first)."""
    root = pc_cemu_saves_dir()
    if not root:
        raise ValueError("Cemu folder on the PC isn't set up (hub page > Settings)")
    lo = game[-8:].lower()
    gdir = os.path.join(root, lo)
    # backup
    if os.path.isdir(gdir):
        files = []
        for base, _, names in os.walk(gdir):
            for n in names:
                full = os.path.join(base, n)
                with open(full, "rb") as f:
                    files.append((os.path.relpath(full, gdir).replace(os.sep, "/"), f.read()))
        if files:
            bdir = os.path.join(DATA_DIR, "_pc_backups", "wiiu", game)
            os.makedirs(bdir, exist_ok=True)
            with open(os.path.join(bdir, time.strftime("%Y%m%d-%H%M%S") + ".tar"), "wb") as f:
                f.write(build_tar(files))
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as t:
        members = [m for m in t.getmembers() if m.isfile()]
        names = [m.name.lstrip("./") for m in members]
        arc = {mm.group(1) for n in names for mm in [ACCOUNT_RE.match(n)] if mm}
        local = set()
        if os.path.isdir(os.path.join(gdir, "user")):
            local = {n for n in os.listdir(os.path.join(gdir, "user")) if re.match(r"^8[0-9a-fA-F]{7}$", n)}
        src = dst = None
        if len(arc) == 1:
            a = next(iter(arc))
            if a not in local:
                src, dst = a, (min(local) if local else "80000001")
        has_meta = os.path.isdir(os.path.join(gdir, "meta"))
        written = 0
        for m, name in zip(members, names):
            if ".." in name.split("/"):
                continue
            if name.startswith("user/"):
                if src and name.startswith(f"user/{src}/"):
                    name = f"user/{dst}/" + name[len(f"user/{src}/"):]
            elif not (name.startswith("meta/") and not has_meta):
                continue
            out = os.path.join(gdir, *name.split("/"))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as f:
                f.write(t.extractfile(m).read())
            written += 1
    return written


# ============================================================ game icons
# Real icons come from the saves themselves: Wii U saves carry meta/iconTex.tga and
# Xbox 360 saves (STFS) carry PNG thumbnails in their header.

def png_rgba(w, h, rgba):
    import struct
    import zlib
    raw = b"".join(b"\x00" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))

    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def tga_to_png(data):
    if len(data) < 18 or data[2] != 2 or data[16] not in (24, 32):
        return None
    w, h = data[12] | data[13] << 8, data[14] | data[15] << 8
    bpp = data[16] // 8
    top_down = data[17] & 0x20
    off = 18 + data[0]
    if w == 0 or h == 0 or w > 512 or h > 512 or len(data) < off + w * h * bpp:
        return None
    out = bytearray(w * h * 4)
    for y in range(h):
        sy = y if top_down else h - 1 - y
        for x in range(w):
            i = off + (sy * w + x) * bpp
            o = (y * w + x) * 4
            out[o], out[o + 1], out[o + 2] = data[i + 2], data[i + 1], data[i]
            out[o + 3] = data[i + 3] if bpp == 4 else 255
    return png_rgba(w, h, bytes(out))


def stfs_icon(data):
    import struct
    if len(data) < 0x971A or data[:4] not in (b"CON ", b"LIVE", b"PIRS"):
        return None
    for size_off, img_off in ((0x1716, 0x571A), (0x1712, 0x171A)):   # title thumbnail, then content thumbnail
        size = struct.unpack(">I", data[size_off:size_off + 4])[0]
        if 0 < size <= 0x4000:
            img = data[img_off:img_off + size]
            if img[:8] == b"\x89PNG\r\n\x1a\n":
                return img
    return None


def extract_icon(platform, tar_bytes):
    try:
        with tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:") as t:
            for m in t.getmembers():
                if not m.isfile():
                    continue
                name = m.name.lstrip("./")
                if platform == "wiiu" and name == "meta/iconTex.tga":
                    return tga_to_png(t.extractfile(m).read())
                if platform == "x360":
                    icon = stfs_icon(t.extractfile(m).read())
                    if icon:
                        return icon
    except (tarfile.TarError, OSError):
        pass
    return None


def icon_path(platform, game):
    return os.path.join(game_dir(platform, game), "icon.png")


# ============================================================ play time & activity

def stats_path():
    return os.path.join(DATA_DIR, "playtime.json")


def load_stats():
    try:
        with open(stats_path(), "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def add_playtime(platform, game, device, start, seconds):
    if seconds <= 0 or seconds > 24 * 3600:
        return
    with lock:
        st = load_stats()
        g = st.setdefault(f"{platform}/{game}", {"total": 0, "sessions": []})
        # ignore duplicates (same start from the same device)
        if any(x["start"] == start and x["device"] == device for x in g["sessions"]):
            return
        g["total"] += seconds
        g["sessions"].append({"start": start, "seconds": seconds, "device": device})
        g["sessions"] = g["sessions"][-200:]
        with open(stats_path(), "w", encoding="utf-8") as f:
            json.dump(st, f)


# What's being played right now, per device (kept in memory; old entries expire).
NOW_PLAYING = {}
NOW_PLAYING_MAX_AGE = 8 * 3600


def now_playing_list():
    now = int(time.time())
    for dev in [d for d, e in NOW_PLAYING.items() if now - e["start"] > NOW_PLAYING_MAX_AGE]:
        NOW_PLAYING.pop(dev, None)
    names = {(g["platform"], g["game"].lower()): g["name"] for g in all_games()}
    devs = load_devices()
    out = []
    for dev, e in sorted(NOW_PLAYING.items(), key=lambda kv: -kv[1]["start"]):
        name = e.get("name") or names.get((e["platform"], e["game"].lower())) or f"{PLATFORMS.get(e['platform'], (e['platform'], ''))[0]} game {e['game']}"
        out.append({"device": dev, "label": devs.get(dev, {}).get("label", dev), "platform": e["platform"],
                    "game": e["game"], "name": name, "start": e["start"]})
    return out


def fmt_duration(sec):
    sec = int(sec)
    if sec < 60:
        return "under a minute"
    h, m = sec // 3600, (sec % 3600) // 60
    if h == 0:
        return f"{m} min"
    return f"{h} h {m} min" if m else f"{h} h"


# ============================================================ updates
# The hub checks GitHub for a newer release and passes the files on to the apps over
# your home network (consoles can't do HTTPS themselves).

UPDATE = {"checked": 0, "tag": "", "version": "", "notes": "", "assets": {}, "error": ""}
UPDATE_CACHE = {}


def version_key(v):
    """'1.0.0-beta.2' -> comparable tuple. A release sorts after its betas."""
    v = v.strip().lstrip("vV")
    main, _, pre = v.partition("-")
    nums = [int(x) for x in re.findall(r"\d+", main)[:3]]
    nums += [0] * (3 - len(nums))
    if not pre:
        return tuple(nums) + (1, 0)
    pre_num = re.findall(r"\d+", pre)
    return tuple(nums) + (0, int(pre_num[0]) if pre_num else 0)


def is_newer(latest, have):
    try:
        return bool(latest) and version_key(latest) > version_key(have or "0")
    except (ValueError, IndexError):
        return False


def check_for_update(force=False, max_age=None):
    import urllib.request
    max_age = UPDATE_CHECK_EVERY if max_age is None else max_age
    if not UPDATE_REPO or (not force and time.time() - UPDATE["checked"] < max_age):
        return UPDATE
    UPDATE["checked"] = time.time()
    try:
        req = urllib.request.Request(f"https://api.github.com/repos/{UPDATE_REPO}/releases?per_page=20",
                                     headers={"Accept": "application/vnd.github+json", "User-Agent": "SaveRelay-Hub"})
        with urllib.request.urlopen(req, timeout=15) as r:
            releases = json.loads(r.read())
        # GitHub doesn't always list the newest release first (beta.10 came after beta.9 and
        # beta.8), so pick the highest version rather than the first one.
        good = [x for x in releases if not x.get("draft") and x.get("tag_name")]
        rel = max(good, key=lambda x: version_key(x["tag_name"]), default=None)
        if rel:
            UPDATE.update(tag=rel["tag_name"], version=rel["tag_name"].lstrip("vV"), notes=(rel.get("body") or "")[:2000],
                          assets={a["name"]: a["browser_download_url"] for a in rel.get("assets", [])}, error="")
    except Exception as e:                    # offline, rate limited... try again later
        UPDATE["error"] = str(e)
    return UPDATE


def update_asset(name):
    """Download (once) and return an asset from the latest release."""
    import urllib.request
    url = UPDATE["assets"].get(name)
    if not url:
        return None
    key = (UPDATE["tag"], name)
    if key not in UPDATE_CACHE:
        req = urllib.request.Request(url, headers={"User-Agent": "SaveRelay-Hub"})
        with urllib.request.urlopen(req, timeout=120) as r:
            data = r.read()
        for old in [k for k in UPDATE_CACHE if k[0] != UPDATE["tag"]]:
            del UPDATE_CACHE[old]
        UPDATE_CACHE[key] = data
    return UPDATE_CACHE[key]


# Which release file each app needs, and the file inside it (for zips).
UPDATE_TARGETS = {
    "wiiu": ("saverelay.wuhb", None),
    "wiiu-plugin": ("SaveRelayAutoBackup.wps", None),
    "android": ("SaveRelay-Android.apk", None),
    "x360": ("SaveRelay-Xbox360-Aurora.zip", "SaveRelay/main.lua"),
    "hub": ("SaveRelay-Hub.zip", "saverelay_hub.py"),
    "pc": ("SaveRelay.exe", None),
    "vita": ("SaveRelay-Vita.vpk", None),
}

# Set by the PC app: how to restart into a freshly downloaded SaveRelay.exe.
APP_RESTART = None
# Set by the PC app: bring its window to the front (used when it's started a second time).
APP_SHOW = None


def is_pc_app():
    import sys
    return bool(getattr(sys, "frozen", False))


def update_file(target):
    asset, inner = UPDATE_TARGETS[target]
    data = update_asset(asset)
    if data is None and target == "pc":
        data = update_asset("SaveRelay-PC.exe")   # releases from before the rename
    if data is None or inner is None:
        return data
    import zipfile
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        for n in z.namelist():
            if n.endswith(inner):
                return z.read(n)
    return None


def update_stage_dir():
    """Where updates are downloaded and the old SaveRelay.exe is parked until the next start."""
    base = os.environ.get("LOCALAPPDATA") or DATA_DIR
    d = os.path.join(base, "SaveRelay", "update")
    os.makedirs(d, exist_ok=True)
    return d


def hide_file(path):
    try:
        import ctypes
        ctypes.windll.kernel32.SetFileAttributesW(str(path), 0x2)    # FILE_ATTRIBUTE_HIDDEN
    except Exception:
        pass


def self_update():
    """Replace this file (or SaveRelay.exe) with the newest version and restart."""
    import sys
    if is_pc_app():
        new = update_file("pc")
        if not new or new[:2] != b"MZ":
            raise ValueError("the release has no SaveRelay.exe")
        me = sys.executable
        # The app used to be called SaveRelay-PC.exe: the update comes back as SaveRelay.exe.
        target = me
        if os.path.basename(me).lower() == "saverelay-pc.exe":
            target = os.path.join(os.path.dirname(me), "SaveRelay.exe")
        try:
            os.remove(me + ".old")
        except OSError:
            pass
        # Download and swap via a folder out of sight, so the only file that ever appears next
        # to SaveRelay.exe (often the Desktop) is SaveRelay.exe itself: no extra icons popping
        # up and shuffling the icons around it.
        stage = update_stage_dir()
        new_path = os.path.join(stage, "SaveRelay.exe.new")
        old_path = os.path.join(stage, "SaveRelay.old.exe")
        try:
            os.remove(old_path)
        except OSError:
            pass
        with open(new_path, "wb") as f:
            f.write(new)
        try:
            os.replace(me, old_path)         # Windows lets a running .exe be moved (same drive)
        except OSError:
            try:                             # the saves folder is next to the app, so same drive
                alt = os.path.join(DATA_DIR, ".update")
                os.makedirs(alt, exist_ok=True)
                hide_file(alt)
                old_path = os.path.join(alt, "SaveRelay.old.exe")
                try:
                    os.remove(old_path)
                except OSError:
                    pass
                os.replace(me, old_path)
            except OSError:
                os.replace(me, me + ".old")  # last resort: next to it, hidden, removed on next start
                hide_file(me + ".old")
        try:
            os.replace(new_path, target)
        except OSError:
            import shutil
            shutil.copyfile(new_path, target)
            os.remove(new_path)
        if APP_RESTART:
            threading.Thread(target=lambda: (time.sleep(1.5), APP_RESTART(target)), daemon=True).start()
        return
    new = update_file("hub")
    if not new or b"SaveRelay Hub" not in new:
        raise ValueError("the release has no hub file")
    me = os.path.abspath(__file__)
    with open(me + ".old", "wb") as f, open(me, "rb") as cur:
        f.write(cur.read())
    with open(me + ".new", "wb") as f:
        f.write(new)
    os.replace(me + ".new", me)
    # helper modules that ship next to the hub (e.g. stfs.py for the Xbox 360 tools)
    import zipfile
    with zipfile.ZipFile(io.BytesIO(update_asset(UPDATE_TARGETS["hub"][0]))) as z:
        for n in z.namelist():
            base = os.path.basename(n)
            if base.endswith(".py") and base not in ("saverelay_hub.py", "saverelay_app.py"):
                with open(os.path.join(os.path.dirname(me), base), "wb") as f:
                    f.write(z.read(n))

    def restart():
        time.sleep(1.5)
        os.execv(sys.executable, [sys.executable] + sys.argv)
    threading.Thread(target=restart, daemon=True).start()


def update_loop():
    while True:
        check_for_update()
        # Download new files ahead of time so consoles don't wait on GitHub.
        if is_newer(UPDATE["version"], HUB_VERSION):
            for asset, _ in UPDATE_TARGETS.values():
                try:
                    update_asset(asset)
                except Exception:
                    pass
        time.sleep(600)


# ============================================================ nightly backup
# Every night SaveRelay copies all your saves (every version, names, pins, themes and settings)
# into a zip in each folder you chose: a USB drive, an external disk, or a Google Drive /
# OneDrive folder on this PC (those sync up to the cloud by themselves).

BACKUP_SUBDIR = "SaveRelay Backups"
BACKUP_PREFIX = "SaveRelay-backup-"
BACKUP_SKIP_DIRS = {"covers", "__pycache__"}          # downloaded again by themselves


def backup_settings():
    b = CONFIG.setdefault("backup", {})
    b.setdefault("dirs", [])
    b.setdefault("hour", 3)
    b.setdefault("keep", 7)
    b.setdefault("log", {})
    return b


def backup_files():
    """Every file worth keeping in the data folder, as (full path, name inside the zip)."""
    out = []
    for root, dirs, files in os.walk(DATA_DIR):
        dirs[:] = sorted(d for d in dirs if d not in BACKUP_SKIP_DIRS)
        for name in sorted(files):
            if name.endswith((".tmp", ".part")):
                continue
            full = os.path.join(root, name)
            out.append((full, os.path.relpath(full, DATA_DIR).replace(os.sep, "/")))
    return out


BACKUP_NOT_CHANGES = {"hub_config.json", "activity.jsonl"}   # the backup itself writes to these


def backup_fingerprint(files):
    h = hashlib.sha1()
    for full, rel in files:
        if rel in BACKUP_NOT_CHANGES:
            continue
        try:
            st = os.stat(full)
        except OSError:
            continue
        h.update(f"{rel}|{st.st_size}|{int(st.st_mtime)}\n".encode("utf-8"))
    return h.hexdigest()


def backup_list(dest):
    """Backups in a folder, newest first: [(file name, full path, size, time)]."""
    d = os.path.join(dest, BACKUP_SUBDIR)
    try:
        names = [n for n in os.listdir(d) if n.startswith(BACKUP_PREFIX) and n.endswith(".zip")]
    except OSError:
        return []
    out = []
    for n in names:
        p = os.path.join(d, n)
        try:
            st = os.stat(p)
        except OSError:
            continue
        out.append((n, p, st.st_size, int(st.st_mtime)))
    return sorted(out, key=lambda x: x[0], reverse=True)


BACKUP_LOCK = threading.Lock()


def run_backup(dest, force=False):
    """Back up into one folder. Returns (ok, message). Skips the copy when nothing changed."""
    b = backup_settings()
    log = b["log"].setdefault(dest, {})
    with BACKUP_LOCK:
        now = int(time.time())
        if not os.path.isdir(dest):
            log.update(at=now, ok=False, msg="Folder not found. Is the drive plugged in?")
            save_config()
            return False, log["msg"]
        files = backup_files()
        fp = backup_fingerprint(files)
        existing = backup_list(dest)
        if not force and existing and log.get("fp") == fp:
            log.update(at=now, ok=True, msg="Nothing changed since the last backup", last_ok=now)
            save_config()
            return True, log["msg"]
        d = os.path.join(dest, BACKUP_SUBDIR)
        name = BACKUP_PREFIX + time.strftime("%Y-%m-%d_%H%M", time.localtime(now)) + ".zip"
        part = os.path.join(d, name + ".part")
        try:
            os.makedirs(d, exist_ok=True)
            with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED) as z:
                for full, rel in files:
                    try:
                        z.write(full, rel)
                    except OSError:
                        pass                      # a file that vanished mid-backup
            os.replace(part, os.path.join(d, name))
        except OSError as e:
            try:
                os.remove(part)
            except OSError:
                pass
            log.update(at=now, ok=False, msg=f"Couldn't write the backup: {e.strerror or e}")
            save_config()
            log_event("error", f"Backup to {dest} failed: {e}")
            return False, log["msg"]
        for old in backup_list(dest)[max(1, int(b.get("keep", 7))):]:   # keep the newest few
            try:
                os.remove(old[1])
            except OSError:
                pass
        games = sum(1 for _, rel in files if rel.endswith("/meta.json"))
        log.update(at=now, ok=True, last_ok=now, fp=fp, file=name,
                   msg=f"Backed up {games} game{'s' * (games != 1)}")
        save_config()
        log_event("info", f"Backed up your saves to {dest}")
        return True, log["msg"]


def backup_due(dest, now=None):
    """Due once a day at the chosen hour, or as soon as the PC is on if a night was missed."""
    b = backup_settings()
    now = now or time.time()
    last = b["log"].get(dest, {}).get("last_ok", 0)
    age = now - last
    hour = time.localtime(now).tm_hour
    return age > 36 * 3600 or (age > 20 * 3600 and hour >= int(b.get("hour", 3)))


def backup_loop():
    time.sleep(60)
    while True:
        for dest in list(backup_settings()["dirs"]):
            if backup_due(dest):
                try:
                    run_backup(dest)
                except Exception as e:           # never let a backup problem stop the hub
                    log_event("error", f"Backup to {dest} failed: {e}")
        time.sleep(600)


def backup_suggestions():
    """Folders worth offering on this PC: USB/external drives, Google Drive and OneDrive."""
    out = []
    if os.name == "nt":
        try:
            import ctypes
            sysdrive = os.environ.get("SystemDrive", "C:").upper()[:1]
            for letter in "DEFGHIJKLMNOPQRSTUVWXYZ":
                root = f"{letter}:\\"
                if letter == sysdrive or not os.path.exists(root):
                    continue
                kind = ctypes.windll.kernel32.GetDriveTypeW(root)
                if os.path.isdir(os.path.join(root, "My Drive")):
                    out.append((os.path.join(root, "My Drive"), "Google Drive"))
                elif kind == 2:
                    out.append((root, f"USB drive ({letter}:)"))
                elif kind == 3:
                    out.append((root, f"Drive {letter}:"))
        except Exception:
            pass
    home = os.path.expanduser("~")
    for p, label in ((os.path.join(home, "Google Drive"), "Google Drive"),
                     (os.path.join(home, "My Drive"), "Google Drive"),
                     (os.environ.get("OneDrive", ""), "OneDrive")):
        if p and os.path.isdir(p) and p not in [o[0] for o in out]:
            out.append((p, label))
    return out


def restore_from_backup(zip_path):
    """Bring back every game this PC doesn't have, with its whole history. Games already here
    are left alone, so nothing on this PC is ever replaced. On an empty hub (a new PC) the
    settings, themes and device names come back too. Returns the number of games restored."""
    restored = 0
    with zipfile.ZipFile(zip_path) as z:
        names = z.namelist()
        games = sorted({tuple(n.split("/")[:2]) for n in names if n.count("/") == 2 and n.endswith("/meta.json")})
        fresh = not all_games()
        for plat, game in games:
            if not (ID_RE.match(plat) and ID_RE.match(game)):
                continue
            if os.path.exists(os.path.join(game_dir(plat, game), "meta.json")):
                continue
            d = game_dir(plat, game)
            os.makedirs(d, exist_ok=True)
            prefix = f"{plat}/{game}/"
            for n in names:
                if n.startswith(prefix) and not n.endswith("/"):
                    leaf = n[len(prefix):]
                    if "/" in leaf or leaf.startswith(".") or not leaf:
                        continue
                    with z.open(n) as src, open(os.path.join(d, leaf), "wb") as out:
                        out.write(src.read())
            restored += 1
        if fresh and "hub_config.json" in names:
            try:
                old = json.loads(z.read("hub_config.json").decode("utf-8"))
                old.pop("backup", None)                 # keep this PC's backup choices
                for k, v in old.items():
                    CONFIG.setdefault(k, v)
                save_config()
            except (ValueError, KeyError):
                pass
        if fresh and "devices.json" in names and not os.path.exists(os.path.join(DATA_DIR, "devices.json")):
            with open(os.path.join(DATA_DIR, "devices.json"), "wb") as out:
                out.write(z.read("devices.json"))
    return restored


def render_backup_section():
    b = backup_settings()
    rows = []
    for dest in b["dirs"]:
        log = b["log"].get(dest, {})
        last = log.get("last_ok")
        if log.get("at") and not log.get("ok"):
            state = f'<span style="color:#f87171">&#9888; {html.escape(log.get("msg", ""))}</span>'
        elif last:
            state = f'<span style="color:#34d399">&#10003; Last backup {ago(last)}</span>'
        else:
            state = '<span class="meta">Not backed up yet. The first one runs tonight, or press Back up now.</span>'
        q = quote(dest, safe="")
        rows.append(f"""<div class="row" style="padding:12px 14px"><div class="grow"><div class="name trunc">{html.escape(dest)}</div>
<div class="meta">{state}</div></div>
<form method="post" action="/backup" style="display:inline"><input type="hidden" name="act" value="now"><input type="hidden" name="dir" value="{html.escape(dest, quote=True)}">
<button class="btn p" style="cursor:pointer">Back up now</button></form>
<a class="btn" href="/backup/restore?dir={q}">Restore</a>
<form method="post" action="/backup" style="display:inline"><input type="hidden" name="act" value="remove"><input type="hidden" name="dir" value="{html.escape(dest, quote=True)}">
<button class="btn" style="cursor:pointer" title="Stop backing up here (the backups already there stay)">&#10005;</button></form></div>""")
    sugg = [(p, l) for p, l in backup_suggestions() if p not in b["dirs"]]
    chips = "".join(f"""<form method="post" action="/backup" style="display:inline"><input type="hidden" name="act" value="add">
<input type="hidden" name="dir" value="{html.escape(p, quote=True)}"><button class="btn" style="cursor:pointer" title="{html.escape(p, quote=True)}">+ {html.escape(l)}</button></form> """
                    for p, l in sugg)
    hours = "".join(f'<option value="{h}"{" selected" if h == int(b["hour"]) else ""}>{(h % 12) or 12} {"AM" if h < 12 else "PM"}</option>'
                    for h in range(24))
    return f"""<h2 id="backup" style="font-size:20px;margin:34px 0 12px">Nightly backup</h2>
<div class="card"><div class="meta" style="margin-bottom:12px">Every night SaveRelay copies all your saves, with every version,
into each folder below: a USB drive, an external disk, or your <b>Google Drive</b> or <b>OneDrive</b> folder (those upload to the
cloud by themselves). It keeps the last {int(b["keep"])} backups and skips nights when nothing changed. If this PC is off at
backup time, it catches up the next time it's on.</div>
<div class="list" style="margin-bottom:12px">{''.join(rows) or '<div class="empty" style="padding:18px">No backup folder yet. Add one below.</div>'}</div>
{('<div style="margin-bottom:10px">' + chips + '</div>') if chips else ''}
<form method="post" action="/backup" style="display:flex;gap:10px;flex-wrap:wrap"><input type="hidden" name="act" value="add">
<input name="dir" placeholder="Or paste a folder, like E:\\ or G:\\My Drive" style="flex:1;min-width:220px;background:var(--s2);border:1px solid var(--b);
border-radius:12px;padding:11px 14px;color:var(--t);font:inherit"><button class="btn p" style="cursor:pointer">Add folder</button></form>
<form method="post" action="/backup" style="margin-top:12px" class="meta"><input type="hidden" name="act" value="hour">Back up every night at
<select name="hour" class="btn" style="color:var(--t)" onchange="this.form.submit()">{hours}</select></form></div>"""


def render_restore(dest, addr, notice=""):
    items = backup_list(dest)
    rows = "".join(f"""<div class="row" style="padding:12px 14px"><div class="grow"><div class="name">{html.escape(n[len(BACKUP_PREFIX):-4].replace("_", " "))}</div>
<div class="meta">{ago(t)} &middot; {size / 1024 / 1024:.1f} MB</div></div>
<form method="post" action="/backup/restore" onsubmit="return confirm('Bring back the games from this backup that this PC doesn\'t have?')">
<input type="hidden" name="file" value="{html.escape(p, quote=True)}"><input type="hidden" name="dir" value="{html.escape(dest, quote=True)}">
<button class="btn p" style="cursor:pointer">Restore</button></form></div>""" for n, p, size, t in items)
    note = f'<div class="card" style="border-color:#34d399;margin-bottom:14px">{html.escape(notice)}</div>' if notice else ""
    body = note + f"""<a class="back" href="/">&larr; All saves</a>
<h2 style="font-size:22px;margin:4px 0 6px">Restore from a backup</h2>
<p class="meta" style="margin:0 0 16px">From <b>{html.escape(dest)}</b>. Restoring brings back every game this PC doesn't have, with its whole
history, names and pins. Games already on this PC are left as they are, so nothing here is replaced. On a new PC, it brings back
everything, including your themes and device names.</p>
<div class="list">{rows or '<div class="empty">No backups in this folder yet.</div>'}</div>"""
    return page("Restore - SaveRelay Hub", body, addr)


# ============================================================ storage

def game_dir(platform, game):
    return os.path.join(DATA_DIR, platform, game)


def load_meta(platform, game):
    path = os.path.join(game_dir(platform, game), "meta.json")
    if not os.path.exists(path):
        return {"name": game, "versions": []}
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def save_meta(platform, game, meta):
    d = game_dir(platform, game)
    os.makedirs(d, exist_ok=True)
    for dev in meta.pop("_settled", []):
        try:
            os.remove(os.path.join(d, f"waiting-{dev}.tar"))
        except OSError:
            pass
    tmp = os.path.join(d, "meta.json.tmp")
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)
    os.replace(tmp, os.path.join(d, "meta.json"))


def read_version(platform, game, version=None):
    meta = load_meta(platform, game)
    if not meta["versions"]:
        return None, None
    if version is None:
        v = meta["versions"][-1]
    else:
        v = next((v for v in meta["versions"] if v["id"] == version), None)
        if not v:
            return None, None
    with open(os.path.join(game_dir(platform, game), f"{v['id']}.tar"), "rb") as f:
        return v, f.read()


def store_save(platform, game, data, name="", device="", extra=None, target="", label="", check_conflict=False,
               always_new=False):
    try:
        chash, nfiles = content_hash(data, platform)
    except tarfile.TarError as e:
        raise ValueError(f"upload is not a valid tar: {e}")
    if nfiles == 0:
        raise ValueError("save archive contains no save files")
    problem = save_problem(data, platform)
    if problem:
        raise Unhealthy(f"This save looks broken ({problem}), so it wasn't uploaded. "
                        "The save already on the hub is safe.")

    with lock:
        meta = load_meta(platform, game)
        if name:
            meta["name"] = name
        if meta["versions"] and meta["versions"][-1].get("hash") == chash and not always_new:
            if target:
                meta.setdefault("inbox", {})[target] = meta["versions"][-1]["id"]
            mark_synced(meta, device, meta["versions"][-1])
            save_meta(platform, game, meta)
            return meta["versions"][-1]["id"], False     # identical to latest
        # Both changed? Someone else uploaded since this device last synced, and this upload
        # isn't based on it. The app asks the player which one to keep.
        if check_conflict and device and meta["versions"]:
            latest = meta["versions"][-1]
            base = meta.get("synced", {}).get(device, {}).get("id", 0)
            if latest["device"] != device and latest["id"] > base:
                park_waiting(platform, game, meta, device, data, chash, nfiles)
                save_meta(platform, game, meta)
                raise Conflict(latest)
        vid = (meta["versions"][-1]["id"] + 1) if meta["versions"] else 1
        d = game_dir(platform, game)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, f"{vid}.tar"), "wb") as f:
            f.write(data)
        entry = {"id": vid, "time": int(time.time()), "device": device or "unknown",
                 "size": len(data), "hash": chash, "files": nfiles}
        if platform == "x360":
            entry["hv"] = 2
        if label:
            entry["label"] = label[:60]
        if extra:
            entry.update(extra)
        warn = save_warning(meta["versions"][-1] if meta["versions"] else None, entry)
        if warn:
            entry["warn"] = warn
        meta["versions"].append(entry)
        mark_synced(meta, device, entry)
        if target:
            meta.setdefault("inbox", {})[target] = vid
        # Keep the newest KEEP_VERSIONS plus every version you pinned or gave a name ("before final boss").
        unnamed = [v for v in meta["versions"][:-1] if not kept_forever(v)]
        while len(meta["versions"]) - sum(1 for v in meta["versions"] if kept_forever(v)) > KEEP_VERSIONS and unnamed:
            old = unnamed.pop(0)
            meta["versions"].remove(old)
            try:
                os.remove(os.path.join(d, f"{old['id']}.tar"))
            except OSError:
                pass
        save_meta(platform, game, meta)
        icon = extract_icon(platform, data)
        if icon:
            with open(icon_path(platform, game), "wb") as f:
                f.write(icon)
        return vid, True


def kept_forever(v):
    """Pinned and named versions are never cleared out."""
    return bool(v.get("pinned") or v.get("label"))


def set_pinned(platform, game, vid, on):
    with lock:
        meta = load_meta(platform, game)
        v = next((v for v in meta["versions"] if v["id"] == vid), None)
        if not v:
            return False
        if on:
            v["pinned"] = True
        else:
            v.pop("pinned", None)
        save_meta(platform, game, meta)
    return True


def compare_versions(platform, game, vid):
    """What restoring version vid would change, compared with the latest version.
    (latest, old, rows) with rows = [(status, name, size now, size in vid)], status is
    "changed", "new" (only in vid, restoring brings it back), "gone" (only now, restoring
    removes it) or "same". None if either version is missing."""
    cur, cur_data = read_version(platform, game)
    old, old_data = read_version(platform, game, vid)
    if not cur or not old:
        return None
    return cur, old, diff_saves(platform, cur_data, old_data)


def diff_saves(platform, cur_data, old_data):
    now = dict(save_entries(cur_data, platform))
    then = dict(save_entries(old_data, platform))
    rows = []
    for name in sorted(set(now) | set(then)):
        a, b = now.get(name), then.get(name)
        status = "new" if a is None else "gone" if b is None else "same" if a == b else "changed"
        rows.append((status, name.decode("utf-8", "replace"), len(a) if a is not None else -1,
                     len(b) if b is not None else -1))
    order = {"changed": 0, "new": 1, "gone": 2, "same": 3}
    rows.sort(key=lambda r: (order[r[0]], r[1]))
    return rows


def list_platform(platform):
    out = []
    pdir = os.path.join(DATA_DIR, platform)
    if not os.path.isdir(pdir):
        return out
    for game in sorted(os.listdir(pdir)):
        if ID_RE.match(game):
            meta = load_meta(platform, game)
            if meta["versions"]:
                out.append((game, meta))
    return out


# ============================================================ game covers
# Box art for games that have no icon of their own (saves from the Thor, Cemu or a folder),
# looked up by name in the libretro-thumbnails collection, the same art RetroArch shows. The
# hub fetches each cover once and keeps it next to the game (cover.png); nothing is bundled.

COVER_SYSTEMS = {"wiiu": "Nintendo - Wii U", "x360": "Microsoft - Xbox 360", "gc": "Nintendo - GameCube",
                 "wii": "Nintendo - Wii", "3ds": "Nintendo - Nintendo 3DS", "ps3": "Sony - PlayStation 3"}
COVER_SERVER = "https://thumbnails.libretro.com"
COVER_REGIONS = ["USA", "World", "Europe", "Australia", "Japan"]
COVER_RETRY = 7 * 86400     # a game with no cover is looked up again after a week
_COVER_LISTS = {}           # system -> (time, [file names])


def cover_path(platform, game):
    return os.path.join(game_dir(platform, game), "cover.png")


def cover_key(name):
    """'Legend of Zelda, The - The Wind Waker HD (USA)' and 'The Legend of Zelda: The Wind Waker HD'
    both become 'thelegendofzeldathewindwakerhd'."""
    n = re.sub(r"\s*[\(\[][^\)\]]*[\)\]]", "", name or "").replace("™", "").replace("®", "")
    n = re.sub(r"^(.*?), (The|A|An)\b", r"\2 \1", n.strip())
    n = n.lower().replace("&", " and ").replace("_", " ")
    n = re.sub(r"\band\b", "", n)
    return re.sub(r"[^a-z0-9]", "", n)


def cover_pick(name, files):
    """The best file for a game name, or None: same title, the most likely region first."""
    want = cover_key(name)
    if not want:
        return None
    hits = [f for f in files if cover_key(f.rsplit(".", 1)[0]) == want]

    def rank(f):
        tags = " ".join(re.findall(r"\(([^)]*)\)", f))
        reg = next((i for i, r in enumerate(COVER_REGIONS) if r in tags), len(COVER_REGIONS))
        return (reg, "Rev" in tags or "Beta" in tags or "Demo" in tags, len(f))
    return min(hits, key=rank) if hits else None


def cover_list(system):
    """Every box-art file name libretro has for a system (cached for a week)."""
    t, files = _COVER_LISTS.get(system, (0, None))
    if files is not None and time.time() - t < COVER_RETRY:
        return files
    url = f"{COVER_SERVER}/{quote(system)}/Named_Boxarts/"
    req = urllib.request.Request(url, headers={"User-Agent": f"SaveRelayHub/{HUB_VERSION}"})
    with urllib.request.urlopen(req, timeout=20) as r:
        page = r.read().decode("utf-8", "ignore")
    files = sorted({unquote(h) for h in re.findall(r'href="([^"?/][^"]*?\.png)"', page)})
    _COVER_LISTS[system] = (time.time(), files)
    return files


def fetch_cover(platform, game, name):
    """Find and keep a cover for one game. True if it got one."""
    system = COVER_SYSTEMS.get(platform)
    if not system or not name or name == game:
        return False
    f = cover_pick(name, cover_list(system))
    if not f:
        return False
    req = urllib.request.Request(f"{COVER_SERVER}/{quote(system)}/Named_Boxarts/{quote(f)}",
                                 headers={"User-Agent": f"SaveRelayHub/{HUB_VERSION}"})
    with urllib.request.urlopen(req, timeout=20) as r:
        data = r.read(8 * 1024 * 1024)
    if not data.startswith(b"\x89PNG"):
        return False
    path = cover_path(platform, game)
    with open(path + ".tmp", "wb") as out:
        out.write(data)
    os.replace(path + ".tmp", path)
    return True


def covers_pass():
    """Look for covers for games that have neither an icon nor a cover yet."""
    if CONFIG.get("covers") is False:
        return
    tried = CONFIG.setdefault("cover_tried", {})
    for platform in COVER_SYSTEMS:
        for game, meta in list_platform(platform):
            key = f"{platform}/{game}"
            if (os.path.exists(icon_path(platform, game)) or os.path.exists(cover_path(platform, game))
                    or time.time() - tried.get(key, 0) < COVER_RETRY):
                continue
            try:
                fetch_cover(platform, game, meta.get("name"))
            except Exception as e:      # offline, or libretro is down: try again next week
                print(f"  [covers] {key}: {e}")
            tried[key] = int(time.time())
            save_config()


def covers_loop():
    time.sleep(20)
    while True:
        try:
            covers_pass()
        except Exception as e:
            print(f"  [covers] {e}")
        time.sleep(30 * 60)


def game_art(platform, game):
    """The game's own icon if it has one, else its cover (or None)."""
    for p in (icon_path(platform, game), cover_path(platform, game)):
        if os.path.exists(p):
            return p
    return None


def mark_synced(meta, device, version):
    """Remember which version a device has, so we can tell when two devices both changed a save."""
    if device and device not in ("unknown", "shared"):
        meta.setdefault("synced", {})[device] = {"id": version["id"], "hash": version.get("hash", "")}
        if meta.get("waiting", {}).pop(device, None) is not None:   # its "both changed" save is settled now
            meta.setdefault("_settled", []).append(device)


def set_synced(platform, game, device, version):
    with lock:
        meta = load_meta(platform, game)
        mark_synced(meta, device, version)
        save_meta(platform, game, meta)


class Unhealthy(ValueError):
    """The upload looks broken, so it isn't stored and the good save on the hub stays the latest."""


def save_problem(tar_bytes, platform):
    """Why a save is clearly broken, or "". Only for sure cases, so a real save is never turned away:
    every file empty, or every byte of every file the same blank value (0x00 or 0xFF), which is what a
    save looks like when it was never written or the card/SD read failed."""
    entries = save_entries(tar_bytes, platform)
    datas = [d for _, d in entries]
    if not any(datas):
        return "every file in it is empty"
    if all(d.count(0) == len(d) for d in datas) or all(d.count(255) == len(d) for d in datas):
        return "every file in it is blank (all zeros), so it was probably never written"
    return ""


def save_warning(prev, entry):
    """A note when a save looks unusual next to the one before, or "". It's still stored."""
    if not prev:
        return ""
    if prev.get("files", 0) >= 4 and entry["files"] * 2 < prev["files"]:
        return f"Has {entry['files']} files, the one before had {prev['files']}. Some may be missing."
    if prev.get("size", 0) >= 16384 and entry["size"] * 4 < prev["size"]:
        return (f"Much smaller than the one before ({entry['size'] / 1024:.0f} KB, was "
                f"{prev['size'] / 1024:.0f} KB). Check it loads before you rely on it.")
    return ""


def waiting_path(platform, game, device):
    return os.path.join(game_dir(platform, game), f"waiting-{device}.tar")


def park_waiting(platform, game, meta, device, data, chash, nfiles):
    """Keep a device's save that clashed with a newer one, so you can compare and pick on the PC."""
    d = game_dir(platform, game)
    os.makedirs(d, exist_ok=True)
    with open(waiting_path(platform, game, device), "wb") as f:
        f.write(data)
    meta.setdefault("waiting", {})[device] = {"time": int(time.time()), "size": len(data), "hash": chash,
                                              "files": nfiles, "against": meta["versions"][-1]["id"]}


def read_waiting(platform, game, device):
    meta = load_meta(platform, game)
    w = meta.get("waiting", {}).get(device)
    if not w:
        return None, None
    try:
        with open(waiting_path(platform, game, device), "rb") as f:
            return w, f.read()
    except OSError:
        return None, None


def drop_waiting(platform, game, device):
    with lock:
        meta = load_meta(platform, game)
        if meta.get("waiting", {}).pop(device, None) is not None:
            save_meta(platform, game, meta)
    try:
        os.remove(waiting_path(platform, game, device))
    except OSError:
        pass


class Conflict(Exception):
    def __init__(self, latest):
        super().__init__("both changed")
        self.latest = latest


def clear_inbox(platform, game, device):
    with lock:
        meta = load_meta(platform, game)
        if meta.get("inbox", {}).pop(device, None) is not None:
            save_meta(platform, game, meta)


def all_games():
    result = []
    if not os.path.isdir(DATA_DIR):
        return result
    for platform in sorted(os.listdir(DATA_DIR)):
        if not ID_RE.match(platform):
            continue
        for game, meta in list_platform(platform):
            result.append({"platform": platform, "game": game, "name": meta["name"],
                           "latest": meta["versions"][-1], "version_count": len(meta["versions"]),
                           "waiting": len(meta.get("waiting", {}))})
    return result


def both_badge(g):
    return '<span class="badge" style="--c:#f87171">Both changed</span> ' if g.get("waiting") else ""


def tar_members(data):
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as t:
        return [(m.name, m.size) for m in t.getmembers() if m.isfile()]


def tar_extract_one(data, path):
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as t:
        for m in t.getmembers():
            if m.isfile() and m.name == path:
                return t.extractfile(m).read()
    return None


def build_tar(files):
    """files: list of (path_in_tar, bytes)"""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as t:
        for path, data in files:
            ti = tarfile.TarInfo(path)
            ti.size = len(data)
            ti.mode = 0o644
            t.addfile(ti, io.BytesIO(data))
    return buf.getvalue()


# ============================================================ Xbox 360 (Aurora FTP)

def x360_pull(ip, title, xuid, files, name, device, force=True, target=""):
    """Aurora can't upload big binary files itself, so the script asks the hub to
    fetch them from the console's built-in FTP server."""
    if not re.match(r"^\d{1,3}(\.\d{1,3}){3}$", ip):
        raise ValueError("bad console IP")
    if not re.match(r"^[0-9A-Fa-f]{8}$", title) or not re.match(r"^[0-9A-Fa-f]{16}$", xuid):
        raise ValueError("bad title or profile id")
    title, xuid = title.upper(), xuid.upper()
    remote_dir = f"/Hdd1/Content/{xuid}/{title}/00000001"
    got = []
    ftp = ftplib.FTP()
    ftp.connect(ip, int(CONFIG["x360_ftp_port"]), timeout=20)
    try:
        ftp.login(CONFIG["x360_ftp_user"], CONFIG["x360_ftp_pass"])
        ftp.cwd(remote_dir)
        wanted = [f for f in files if f and "/" not in f and "\\" not in f and ".." not in f]
        if not wanted:
            wanted = [n for n in ftp.nlst() if n not in (".", "..")]
        for fname in wanted:
            bio = io.BytesIO()
            ftp.retrbinary(f"RETR {fname}", bio.write)
            got.append((f"00000001/{fname}", bio.getvalue()))
    finally:
        try:
            ftp.quit()
        except Exception:
            ftp.close()
    if not got:
        raise ValueError("no save files found on the console")
    if not name:
        for _, data in got:
            t, _ = stfs_title(data)
            if t:
                name = t
                break
    return store_save("x360", title, build_tar(got), name or known_name("x360", title) or title, device, {"xuid": xuid},
                      target=target, check_conflict=not force)


# ============================================================ web page

CSS = """
:root{--bg:#07080a;--s1:#101216;--s2:#181b21;--b:#22262e;--t:#f2f4f8;--m:#8a919e;--f:#525865;--a:#5b8cff;--g:#34d399;
  --ease:cubic-bezier(.2,.8,.2,1)}
*{box-sizing:border-box}
html{background:var(--bg)}
body{margin:0;min-height:100vh;color:var(--t);font:16px/1.5 "Segoe UI Variable","Segoe UI",Inter,system-ui,-apple-system,Roboto,sans-serif;
  background:radial-gradient(1100px 520px at 12% -8%,#5b8cff22,transparent 60%),
             radial-gradient(900px 480px at 100% 0%,#34d39914,transparent 55%),var(--bg);background-attachment:fixed;
  -webkit-font-smoothing:antialiased}
a{color:inherit;text-decoration:none}.wrap{max-width:1100px;margin:0 auto;padding:30px 28px 70px}
::selection{background:#5b8cff55}
header{display:flex;align-items:center;gap:14px;margin-bottom:28px;animation:rise .5s var(--ease) both}
.logo{width:46px;height:46px;border-radius:14px;background:linear-gradient(180deg,#161a36,#07080f);display:grid;place-items:center;
  border:1px solid #ffffff14;box-shadow:0 8px 24px #5b8cff30}
h1{font-size:29px;margin:0;font-weight:700;letter-spacing:-.02em}.sub{color:var(--f);font-weight:500;font-size:16px}
.pill{margin-left:auto;display:flex;align-items:center;gap:10px;background:#101216cc;backdrop-filter:blur(10px);
  border:1px solid var(--b);padding:9px 15px;border-radius:99px;font-size:14px}
.dot{width:9px;height:9px;border-radius:50%;background:var(--g)}
.live{animation:pulse 1.6s ease-in-out infinite}@keyframes pulse{0%,100%{box-shadow:0 0 0 0 #34d39988}50%{box-shadow:0 0 0 6px #34d39900}}
@keyframes rise{from{opacity:0;transform:translateY(10px)}to{opacity:1;transform:none}}
.stats{display:grid;grid-template-columns:repeat(3,1fr);gap:14px;margin-bottom:24px}
.stat{position:relative;overflow:hidden;background:linear-gradient(160deg,#151820,#0f1115);border:1px solid var(--b);border-radius:18px;
  padding:18px 20px;animation:rise .5s var(--ease) both;transition:transform .2s var(--ease),border-color .2s}
.stat:nth-child(2){animation-delay:.05s}.stat:nth-child(3){animation-delay:.1s}
.stat::after{content:"";position:absolute;inset:auto -30% -60% auto;width:140px;height:140px;border-radius:50%;
  background:radial-gradient(#5b8cff26,transparent 70%)}
.stat:hover{transform:translateY(-2px);border-color:#2e3440}
.stat b{display:block;font-size:30px;letter-spacing:-.02em}.stat span{color:var(--m);font-size:14px}
.tabs{display:flex;gap:8px;margin-bottom:16px;flex-wrap:wrap}
.grp{margin-bottom:18px}.grp-h{all:unset;box-sizing:border-box;display:flex;align-items:center;gap:10px;width:100%;cursor:pointer;
padding:6px 4px 10px;color:var(--t)}.grp-h:focus-visible{outline:2px solid var(--a);border-radius:10px}
.grp-dot{width:10px;height:10px;border-radius:99px;background:var(--c);box-shadow:0 0 10px var(--c)}
.grp-n{font-size:17px;font-weight:700}.grp-chev{margin-left:auto;color:var(--m);transition:transform .2s}
.grp.shut .grp-chev{transform:rotate(-90deg)}.grp.shut .list{display:none}
.grp.solo .grp-h{display:none}.grp.solo.shut .list{display:flex}
.tab{padding:8px 15px;border-radius:99px;background:var(--s1);border:1px solid var(--b);color:var(--m);font-size:14px;cursor:pointer;
  transition:background .2s,color .2s,border-color .2s}
.tab:hover{color:var(--t);border-color:#2e3440}
.tab.on{background:var(--a);border-color:var(--a);color:#fff;box-shadow:0 6px 18px #5b8cff40}
.list{display:flex;flex-direction:column;gap:8px}
.row{position:relative;display:flex;align-items:center;gap:16px;background:#101216e6;border:1px solid var(--b);border-radius:18px;padding:14px 16px;
  animation:rise .45s var(--ease) both;transition:transform .18s var(--ease),background .18s,border-color .18s,box-shadow .18s}
.list .row:nth-child(2){animation-delay:.03s}.list .row:nth-child(3){animation-delay:.06s}.list .row:nth-child(4){animation-delay:.09s}
.list .row:nth-child(5){animation-delay:.12s}.list .row:nth-child(n+6){animation-delay:.15s}
.row::before{content:"";position:absolute;left:6px;top:22%;bottom:22%;width:3px;border-radius:3px;background:var(--a);opacity:0;
  transform:scaleY(.4);transition:opacity .18s,transform .18s var(--ease)}
.row:hover{background:var(--s2);border-color:#5b8cff66;transform:translateY(-1px);box-shadow:0 10px 30px #00000059,0 0 0 1px #5b8cff22}
.row:hover::before{opacity:1;transform:none}
.tile{width:48px;height:48px;border-radius:12px;display:grid;place-items:center;font-weight:700;flex:none;
  box-shadow:0 4px 14px #00000066;transition:transform .2s var(--ease)}
.row:hover .tile{transform:scale(1.07)}
.name{font-weight:600}.meta{color:var(--m);font-size:14px}
.badge{font-size:12px;font-weight:600;padding:4px 10px;border-radius:99px;background:color-mix(in srgb,var(--c) 18%,transparent);color:var(--c)}
.grow{flex:1;min-width:0}.trunc{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
button.btn{color:var(--t);font-family:inherit}button.btn.p{color:#fff}
.btn{padding:9px 15px;border-radius:12px;background:var(--s2);border:1px solid var(--b);font-weight:600;font-size:14px;white-space:nowrap;
  cursor:pointer;transition:transform .15s var(--ease),background .15s,border-color .15s,box-shadow .15s}
.btn:hover{border-color:#3a4150;transform:translateY(-1px)}.btn:active{transform:translateY(0) scale(.98)}
.btn.p{background:linear-gradient(180deg,#6a97ff,#5282f5);border-color:#5b8cff;color:#fff;box-shadow:0 6px 18px #5b8cff40}
.btn.p:hover{box-shadow:0 8px 24px #5b8cff59}
:focus-visible{outline:2px solid var(--a);outline-offset:2px}
.empty{background:var(--s1);border:1px dashed var(--b);border-radius:18px;padding:44px;text-align:center;color:var(--m);animation:rise .5s var(--ease) both}
.card{background:#101216eb;border:1px solid var(--b);border-radius:20px;padding:24px;animation:rise .5s var(--ease) both;
  box-shadow:0 18px 50px #00000040}
table{width:100%;border-collapse:collapse}td,th{text-align:left;padding:12px 10px;border-bottom:1px solid var(--b)}
th{color:var(--f);font-size:12px;letter-spacing:.06em;font-weight:600}tr{transition:background .15s}tbody tr:hover{background:#ffffff06}
.back{color:var(--m);font-size:14px;display:inline-block;margin-bottom:14px;transition:color .15s}.back:hover{color:var(--t)}
code{background:var(--s2);padding:2px 7px;border-radius:7px;font-size:14px}
@media(max-width:640px){.stats{grid-template-columns:1fr 1fr}.hide-sm{display:none}}
@media(prefers-reduced-motion:reduce){*,*::before,*::after{animation:none!important;transition:none!important}}
"""

# The SaveRelay icon: an "S" made of two pixel arrows (blue out, green back); see tools/make_icon.py.
LOGO_SVG = ('<svg width="30" height="30" viewBox="-1.5 0 16 16" xmlns="http://www.w3.org/2000/svg">'
            '<rect x="8" y="0" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="8" y="1" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="9" y="1" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="2" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="3" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="4" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="5" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="6" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="7" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="8" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="9" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="10" y="2" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="0" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="2" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="3" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="4" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="5" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="6" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="7" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="8" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="9" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="10" y="3" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="0" y="4" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="4" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="8" y="4" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="9" y="4" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="0" y="5" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="5" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="8" y="5" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="0" y="6" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="6" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="1" y="7" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="2" y="7" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="3" y="7" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="4" y="7" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="5" y="7" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="6" y="7" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="7" y="7" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="8" y="7" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="9" y="7" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="8" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="3" y="8" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="4" y="8" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="5" y="8" width=".86" height=".86" rx=".18" fill="#7FA3FF"/><rect x="6" y="8" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="7" y="8" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="8" y="8" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="9" y="8" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="10" y="8" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="10" y="9" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="11" y="9" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="10" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="10" y="10" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="11" y="10" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="1" y="11" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="11" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="10" y="11" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="11" y="11" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="0" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="1" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="3" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="4" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="5" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="6" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="7" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="8" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="9" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="10" y="12" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="0" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="1" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="3" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="4" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="5" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="6" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="7" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="8" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="9" y="13" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="1" y="14" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="14" width=".86" height=".86" rx=".18" fill="#4FDCAB"/><rect x="2" y="15" width=".86" height=".86" rx=".18" fill="#4FDCAB"/></svg>')

TILE_COLORS = ["#34456b", "#4a3a6b", "#2c5a4e", "#6a4a36", "#325a6b", "#5c3a55", "#4f5a2f"]


def tile_color(gid):
    h = 5381
    for ch in gid:
        h = (h * 33 + ord(ch)) & 0xFFFFFFFF
    return TILE_COLORS[h % len(TILE_COLORS)]


def initials(name):
    words = [w for w in re.split(r"[^A-Za-z0-9']+", name) if w and w.lower() not in ("the", "of")]
    return "".join(w[0].upper() for w in words[:2]) or "?"


def tile_html(platform, game, name, size=48, radius=12, font=16):
    if game_art(platform, game):
        return (f'<img class="tile" src="/api/icon/{quote(platform)}/{quote(game)}" alt="" '
                f'style="width:{size}px;height:{size}px;border-radius:{radius}px;object-fit:cover">')
    return (f'<div class="tile" style="width:{size}px;height:{size}px;border-radius:{radius}px;font-size:{font}px;'
            f'background:{tile_color(game)}">{html.escape(initials(name))}</div>')


def ago(t):
    d = max(0, int(time.time()) - int(t))
    if d < 60:
        return "just now"
    if d < 3600:
        return f"{d // 60} min ago"
    if d < 86400:
        return f"{d // 3600} h ago"
    if d < 86400 * 7:
        n = d // 86400
        return f"{n} day{'s' if n != 1 else ''} ago"
    return time.strftime("%b %d, %Y", time.localtime(t))


def page(title, body, addr):
    t = pc_theme()
    out = theme_page(_page(title, body, addr), t)
    pic = pc_background_html(t)
    return out.replace('<body><div class="wrap">', '<body>' + pic + '<div class="wrap">', 1) if pic else out


def _page(title, body, addr):
    return f"""<!DOCTYPE html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>{html.escape(title)}</title>
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 26 26'%3E%3Crect width='26' height='26' rx='7' fill='%235b8cff'/%3E%3Cpath d='M5 9h15l-4-4M21 17H6l4 4' stroke='white' stroke-width='2.6' fill='none' stroke-linecap='round'/%3E%3C/svg%3E">
<style>{CSS}</style></head><body><div class="wrap">
<header><div class="logo">{LOGO_SVG}</div><h1>SaveRelay <span class="sub">Hub</span></h1>
<nav style="display:flex;gap:6px;margin-left:18px"><a class="tab" href="/">Saves</a><a class="tab" href="/stats">Play time</a><a class="tab" href="/activity">Activity</a><a class="tab" href="/themes">Themes</a><a class="tab" href="/whats-new">What's new</a></nav>
<div class="pill"><span class="dot"></span>Running at {html.escape(addr)}</div></header>
{body}<p class="meta" style="margin-top:40px;text-align:center">SaveRelay Hub {HUB_VERSION} &middot; <a href="/report" style="text-decoration:underline">Report a problem</a> &middot; <a href="/welcome" style="text-decoration:underline">Welcome tour</a></p></div></body></html>"""


# ------------------------------------------------------------ what's new (from CHANGELOG.md)

_CHANGELOG = {"t": 0, "text": ""}
CATEGORY_STYLE = {   # heading -> (colour, tag on each change)
    "new": ("#34d399", "NEW"), "improved": ("#5b8cff", "IMPROVED"), "fixed": ("#fbbf24", "FIXED"),
    "removed": ("#f87171", "REMOVED"),
}


def in_background(fn):
    """Run fn on its own thread, so a slow internet never makes a page (or a console) wait."""
    threading.Thread(target=fn, daemon=True).start()


def _fetch_changelog():
    import urllib.request
    try:
        req = urllib.request.Request(f"https://raw.githubusercontent.com/{UPDATE_REPO}/main/CHANGELOG.md",
                                     headers={"User-Agent": "SaveRelay-Hub"})
        with urllib.request.urlopen(req, timeout=10) as r:
            text = r.read().decode("utf-8", "replace")
        if "## " in text:
            _CHANGELOG["text"] = text
    except Exception:
        pass


def changelog_text():
    """The changelog: the newest from GitHub (refreshed in the background at most every 30
    minutes), else the copy that came with this version of the hub. Never waits on the internet."""
    import sys
    if time.time() - _CHANGELOG["t"] > 1800:
        _CHANGELOG["t"] = time.time()
        in_background(_fetch_changelog)
    if not _CHANGELOG["text"]:
        here = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
        for path in (os.path.join(here, "CHANGELOG.md"), os.path.join(here, "..", "CHANGELOG.md")):
            try:
                with open(path, encoding="utf-8") as f:
                    _CHANGELOG["text"] = f.read()
                break
            except OSError:
                pass
    return _CHANGELOG["text"]


def parse_changelog(text):
    """[{version, title, groups: [(heading, [(title, detail)])]}], newest first."""
    versions, cur, group, item = [], None, None, None

    def flush_item():
        nonlocal item
        if item is not None and group is not None:
            body = " ".join(x.strip() for x in item).strip()
            m = re.match(r"^\*\*(.+?)\*\*[:.]?\s*(.*)$", body)
            group[1].append((m.group(1).rstrip(".:"), m.group(2)) if m else (body, ""))
        item = None

    for line in text.splitlines():
        if line.startswith("## "):
            flush_item()
            name, _, title = line[3:].strip().partition(" - ")
            cur = {"version": name.strip(), "title": title.strip(), "groups": []}
            versions.append(cur)
            group = None
        elif cur is None:
            continue
        elif line.startswith("### "):
            flush_item()
            group = (line[4:].strip(), [])
            cur["groups"].append(group)
        elif line.startswith("- "):
            flush_item()
            if group is None:
                group = ("Changes", [])
                cur["groups"].append(group)
            item = [line[2:]]
        elif line.startswith("  ") and item is not None:
            item.append(line)
        elif not line.strip():
            flush_item()
    flush_item()
    return [v for v in versions if any(items for _, items in v["groups"])]


def _md(text):
    """Just enough markdown for change notes: **bold** and `code`."""
    t = html.escape(text)
    t = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", t)
    return re.sub(r"`(.+?)`", r"<code>\1</code>", t)


WHATS_NEW_CSS = """
.wn{display:grid;grid-template-columns:210px 1fr;gap:26px;align-items:start}
.wn-side{position:sticky;top:20px;background:var(--s1);border:1px solid var(--b);border-radius:18px;padding:10px}
.wn-side .h{font-size:11px;letter-spacing:.12em;color:var(--m);padding:8px 12px 6px}
.wn-side a{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:9px 12px;border-radius:11px;color:var(--t);font-size:14px;text-decoration:none}
.wn-side a:hover{background:var(--s2)}
.wn-side a.on{background:linear-gradient(90deg,rgba(91,140,255,.22),rgba(52,211,153,.10));font-weight:600}
.wn-side a small{color:var(--m);font-size:11px;font-weight:400}
.wn-head{display:flex;justify-content:space-between;align-items:flex-end;gap:20px;margin:6px 0 22px;flex-wrap:wrap}
.wn-head h2{font-size:30px;margin:0;letter-spacing:-.02em}
.wn-head p{margin:6px 0 0;color:var(--m)}
.wn-search{background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:11px 14px;color:var(--t);font:inherit;width:280px}
.wn-search:focus{outline:none;border-color:#5b8cff}
.wn-card{background:var(--s1);border:1px solid var(--b);border-radius:20px;overflow:hidden;margin-bottom:22px;scroll-margin-top:20px;animation:rise .5s var(--ease) both}
.wn-top{padding:22px 26px;display:flex;justify-content:space-between;align-items:center;gap:14px;
  background:linear-gradient(120deg,rgba(91,140,255,.30),rgba(52,211,153,.16) 70%,transparent);border-bottom:1px solid var(--b)}
.wn-top h3{margin:0;font-size:23px;letter-spacing:-.01em;display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.wn-top .t{color:var(--m);font-size:14px;margin-top:4px}
.wn-badge{font-size:11px;font-weight:700;letter-spacing:.08em;padding:4px 9px;border-radius:999px;background:#34d399;color:#06281c}
.wn-badge.soon{background:#fbbf24;color:#2c1d00}
.wn-count{font-size:12px;color:var(--t);background:rgba(255,255,255,.08);border:1px solid var(--b);padding:6px 12px;border-radius:999px;white-space:nowrap}
.wn-body{padding:8px 26px 18px}
.wn-group{margin-top:18px}
.wn-gh{display:flex;align-items:center;gap:12px;margin-bottom:6px}
.wn-gh span{font-size:12px;font-weight:700;letter-spacing:.08em;padding:5px 11px;border-radius:999px;
  color:var(--c);background:color-mix(in srgb,var(--c) 14%,transparent);border:1px solid color-mix(in srgb,var(--c) 30%,transparent)}
.wn-gh i{flex:1;height:1px;background:linear-gradient(90deg,color-mix(in srgb,var(--c) 40%,transparent),transparent)}
.wn-item{display:grid;grid-template-columns:auto 1fr;gap:4px 12px;padding:10px 0}
.wn-tag{font-size:10px;font-weight:700;letter-spacing:.07em;padding:3px 7px;border-radius:6px;margin-top:2px;
  color:var(--c);background:color-mix(in srgb,var(--c) 14%,transparent);align-self:start;text-align:center;width:78px;box-sizing:border-box}
.wn-item b.ti{font-size:15px}
.wn-item p{grid-column:2;margin:2px 0 0;color:var(--m);font-size:14px;line-height:1.55;border-left:2px solid color-mix(in srgb,var(--c) 45%,transparent);padding-left:12px}
.wn-item code{background:var(--s2);padding:1px 6px;border-radius:6px;font-size:13px}
.wn-empty{display:none;color:var(--m);text-align:center;padding:40px}
@media (max-width:820px){.wn{grid-template-columns:1fr}.wn-side{position:static;display:flex;overflow-x:auto;gap:4px}
  .wn-side .h{display:none}.wn-side a{white-space:nowrap}.wn-search{width:100%}}
"""

WHATS_NEW_JS = """(()=>{const s=document.getElementById('wns'),cards=[...document.querySelectorAll('.wn-card')];
s.oninput=()=>{const q=s.value.trim().toLowerCase();let any=false;
for(const c of cards){let shown=0;for(const g of c.querySelectorAll('.wn-group')){let n=0;
for(const it of g.querySelectorAll('.wn-item')){const ok=!q||it.textContent.toLowerCase().includes(q);it.style.display=ok?'':'none';if(ok)n++}
g.style.display=n?'':'none';shown+=n}c.style.display=shown?'':'none';if(shown)any=true}
document.getElementById('wne').style.display=any?'none':'block';mark()};
const links=[...document.querySelectorAll('.wn-side a')];
function mark(){let cur=cards.find(c=>c.style.display!=='none');for(const c of cards)if(c.style.display!=='none'&&c.getBoundingClientRect().top<160)cur=c;
links.forEach(a=>a.classList.toggle('on',!!cur&&a.dataset.v===cur.id))}
addEventListener('scroll',mark,{passive:true});mark()})()"""


ASCII_FOLD = {"\u2192": "->", "\u2190": "<-", "\u2014": " - ", "\u2013": "-", "\u2018": "'", "\u2019": "'",
              "\u201c": '"', "\u201d": '"', "\u2026": "...", "\u00a0": " "}


def whats_new_text(limit=6):
    """The changelog for the consoles, in a form that's easy to read in C or Lua: one line per
    thing, tab-separated, plain ASCII (the Wii U's font has nothing else).
        V<TAB>version<TAB>title     G<TAB>New     I<TAB>title<TAB>detail
    Only released versions; newest first."""
    def clean(s):
        s = "".join(ASCII_FOLD.get(ch, ch) for ch in s)
        s = s.replace("**", "").replace("`", "").replace("\t", " ")
        return s.encode("ascii", "ignore").decode()
    out = []
    versions = [v for v in parse_changelog(changelog_text()) if v["version"][:1].isdigit()][:limit]
    for v in versions:
        out.append(f"V\t{clean(v['version'])}\t{clean(v['title'])}")
        for cat, items in v["groups"]:
            if not items:
                continue
            out.append(f"G\t{clean(cat)}")
            out += [f"I\t{clean(t)}\t{clean(d)}" for t, d in items]
    return "\n".join(out) + "\n"


def render_whats_new(addr):
    versions = parse_changelog(changelog_text())
    released = [v for v in versions if v["version"][:1].isdigit()]
    latest = released[0]["version"] if released else ""
    side, cards = [], []
    for v in versions:
        vid = "v-" + re.sub(r"[^A-Za-z0-9]+", "-", v["version"]).strip("-").lower()
        n = sum(len(items) for _, items in v["groups"])
        soon = v["version"].lower() == "unreleased"
        label = "Coming next" if soon else v["version"]
        mark = " <small>latest</small>" if v["version"] == latest else (" <small>soon</small>" if soon else "")
        side.append(f'<a href="#{vid}" data-v="{vid}"><span>{html.escape(label)}</span>{mark}</a>')
        badge = ('<span class="wn-badge">LATEST</span>' if v["version"] == latest
                 else '<span class="wn-badge soon">IN PROGRESS</span>' if soon else "")
        heading = "Coming next" if soon else ("Version " + html.escape(v["version"])
                                               if v["version"][:1].isdigit() else html.escape(v["version"]))
        groups = []
        for cat, items in v["groups"]:
            if not items:
                continue
            colour, tag = CATEGORY_STYLE.get(cat.lower(), ("#a5adbd", "CHANGED"))
            rows = "".join(
                f'<div class="wn-item"><span class="wn-tag">{tag}</span><b class="ti">{_md(t)}</b>'
                + (f"<p>{_md(d)}</p>" if d else "") + "</div>" for t, d in items)
            groups.append(f'<div class="wn-group" style="--c:{colour}"><div class="wn-gh"><span>&#9679;&nbsp; '
                          f'{html.escape(cat.upper())}&nbsp; {len(items)}</span><i></i></div>{rows}</div>')
        title = html.escape(v["title"]) if v["title"] else ("Not released yet" if soon else "SaveRelay changes")
        cards.append(
            f'<section class="wn-card" id="{vid}"><div class="wn-top"><div><h3>{heading} {badge}</h3>'
            f'<div class="t">{title}</div></div><div class="wn-count">{n} change{"" if n == 1 else "s"}</div></div>'
            f'<div class="wn-body">{"".join(groups)}</div></section>')
    if not cards:
        cards.append("<div class=\"empty\">The list of changes isn't available right now.</div>")
    body = (f"<style>{WHATS_NEW_CSS}</style>"
            '<div class="wn-head"><div><h2>What\'s new</h2><p>Every SaveRelay update and what changed, newest first.</p></div>'
            '<input class="wn-search" id="wns" placeholder="Search the changes..." autocomplete="off"></div>'
            f'<div class="wn"><nav class="wn-side"><div class="h">VERSIONS</div>{"".join(side)}</nav>'
            f'<div>{"".join(cards)}<div class="wn-empty" id="wne">Nothing matches that search.</div></div></div>'
            f"<script>{WHATS_NEW_JS}</script>")
    return page("What's new - SaveRelay Hub", body, addr)


def played(g):
    st = load_stats().get(f"{g['platform']}/{g['game']}")
    return f" &middot; {fmt_duration(st['total'])} played" if st and st["total"] >= 60 else ""


def waiting(g):
    meta = load_meta(g["platform"], g["game"])
    devs = load_devices()
    who = [devs.get(d, {}).get("label", d) for d, v in meta.get("inbox", {}).items() if v == g["latest"]["id"]]
    if not who:
        return ""
    return f' &middot; <span style="color:#5b8cff">waiting on {html.escape(", ".join(who))}</span>'


def now_playing_html():
    items = now_playing_list()
    if not items:
        return ""
    cards = []
    for e in items:
        mins = max(0, int(time.time()) - e["start"])
        cards.append(f"""<a class="row" href="/game/{quote(e['platform'])}/{quote(e['game'])}" style="border-color:#34d39955;background:linear-gradient(90deg,#34d39914,var(--s1) 60%)">
{tile_html(e['platform'], e['game'], e['name'], 56, 14, 18)}
<div class="grow"><div class="meta" style="color:#34d399;font-weight:600;display:flex;align-items:center;gap:8px">
<span class="dot live"></span>NOW PLAYING ON {html.escape(e['label'].upper())}</div>
<div class="name trunc" style="font-size:18px;margin-top:2px">{html.escape(e['name'])}</div></div>
<div style="text-align:right"><b>{fmt_duration(mins) if mins >= 60 else "just started"}</b><div class="meta">so far</div></div></a>""")
    return '<div class="list" style="margin-bottom:22px">' + "".join(cards) + "</div>"


def update_banner():
    u = UPDATE
    if not is_newer(u["version"], HUB_VERSION):
        return ""
    if is_pc_app():
        can_self = "SaveRelay.exe" in u["assets"] or "SaveRelay-PC.exe" in u["assets"]
    else:
        can_self = "SaveRelay-Hub.zip" in u["assets"]
    btn = ('<form method="post" action="/update-hub" style="margin:0"><button class="btn p" style="cursor:pointer">Update now</button></form>'
           if can_self else f'<a class="btn p" href="https://github.com/{UPDATE_REPO}/releases/latest">Download</a>')
    return (f'<div class="card" style="display:flex;gap:16px;align-items:center;margin-bottom:18px;border-color:#5b8cff">'
            f'<div class="grow"><b>SaveRelay {html.escape(u["version"])} is available</b> '
            f'<span class="meta">(you have {HUB_VERSION})</span><div class="meta">Your consoles and Android devices will offer '
            f'the update the next time you open SaveRelay on them. '
            f'<a href="https://github.com/{UPDATE_REPO}/releases/latest" style="color:#5b8cff">What\'s new</a></div></div>{btn}</div>')


def backup_banner():
    b = backup_settings()
    stale = [d for d in b["dirs"] if time.time() - b["log"].get(d, {}).get("last_ok", 0) > 3 * 86400
             and b["log"].get(d, {}).get("at")]
    if not stale:
        return ""
    return (f'<div class="card" style="border-color:#fbbf24;margin-bottom:16px">&#9888; <b>Your saves haven\'t been backed up in a while.</b> '
            f'<span class="meta">{html.escape(stale[0])}: {html.escape(b["log"][stale[0]].get("msg", ""))}</span> '
            f'<a class="btn" style="margin-left:8px" href="#backup">Check it</a></div>')


HUB_STARTED = time.time()
REPORT_ISSUE_URL = "https://github.com/{repo}/issues/new?template=bug_report.yml"


def diagnostics_text():
    """A plain-text summary that helps explain a problem: versions, devices, what's stored, the
    recent activity and errors. No saves, passwords, or names of people, and the user sees all of it
    before anything leaves the PC."""
    import platform as _pf
    import sys as _sys
    lines = [f"SaveRelay Hub {HUB_VERSION} ({'PC app' if is_pc_app() else 'Python hub'})",
             f"Windows/OS: {_pf.platform()}",
             f"Python: {_sys.version.split()[0]}",
             f"Running for: {int((time.time() - HUB_STARTED) // 60)} min",
             f"Set up: {time.strftime('%Y-%m-%d', time.localtime(CONFIG['first_setup']))}" if CONFIG.get("first_setup") else "Set up: unknown",
             f"Latest release seen: {UPDATE.get('version') or 'not checked yet'}" + (f" (check failed: {UPDATE['error']})" if UPDATE.get("error") else ""),
             ""]
    devs = load_devices()
    lines.append(f"Devices ({len(devs)}):")
    for name, d in sorted(devs.items(), key=lambda x: -x[1].get("seen", 0)):
        lines.append(f"  - {d.get('label', name)} [{', '.join(d.get('platforms', []))}] last seen {ago(d.get('seen', 0))}"
                     + (f", app {d['version']}" if d.get("version") else ""))
    games = all_games()
    by_plat = {}
    for g in games:
        by_plat[g["platform"]] = by_plat.get(g["platform"], 0) + 1
    lines += ["", f"Games on the hub: {len(games)}" + (" (" + ", ".join(f"{p}: {n}" for p, n in sorted(by_plat.items())) + ")" if by_plat else ""),
              f"Save versions kept: {sum(g['version_count'] for g in games)}",
              f"Both changed, waiting: {sum(1 for g in games if g.get('waiting'))}"]
    b = backup_settings()
    lines += ["", f"Nightly backup: {len(b['dirs'])} folder(s), at {int(b['hour'])}:00"]
    for dest in b["dirs"]:
        log = b["log"].get(dest, {})
        kind = "OneDrive" if "onedrive" in dest.lower() else "Google Drive" if "drive" in dest.lower() and "my drive" in dest.lower() else "folder"
        lines.append(f"  - {kind}: {'ok' if log.get('ok') else 'PROBLEM'} - {log.get('msg', 'not run yet')}"
                     + (f", last good {ago(log['last_ok'])}" if log.get("last_ok") else ""))
    lines += ["", f"Cemu on this PC: {'set' if CONFIG.get('pc_cemu_mlc') else 'not set'}", ""]
    events = load_activity(200)
    errors = [e for e in events if e.get("kind") == "error"][:15]
    lines.append(f"Recent problems ({len(errors)}):")
    for e in errors:
        lines.append(f"  {time.strftime('%m-%d %H:%M', time.localtime(e['t']))} {e.get('text', '')}")
    lines += ["", "Recent activity:"]
    for e in events[:25]:
        lines.append(f"  {time.strftime('%m-%d %H:%M', time.localtime(e['t']))} [{e.get('kind', '')}] {e.get('text', '')}")
    text = "\n".join(lines)
    # never let a home folder's user name or a file path to it slip out
    home = os.path.expanduser("~")
    if home and len(home) > 3:
        text = text.replace(home, "~")
    return text


def render_report(addr, device=""):
    text = diagnostics_text()
    devs = load_devices()
    opts = '<option value="PC app">PC app</option>' + "".join(
        f'<option value="{html.escape(d.get("label", n), quote=True)}"{" selected" if n == device else ""}>{html.escape(d.get("label", n))}</option>'
        for n, d in sorted(devs.items()))
    url = REPORT_ISSUE_URL.format(repo=UPDATE_REPO)
    body = f"""<a class="back" href="/">&larr; All saves</a>
<h2 style="font-size:22px;margin:4px 0 6px">Report a problem</h2>
<p class="meta" style="margin:0 0 16px">Tell us what went wrong. The report below goes with it, so we can see what SaveRelay was doing.
It has versions, your devices, how many saves you have and the recent activity. It has <b>no saves, no passwords and
no personal files</b>. Read it first if you like: nothing is sent until you press the button, and you can edit it on GitHub before posting.</p>
<div class="card"><div style="display:flex;gap:10px;flex-wrap:wrap;margin-bottom:12px">
<label class="meta" style="flex:1;min-width:200px">Which device?<br><select id="rdev" class="btn" style="color:var(--t);width:100%;margin-top:6px">{opts}</select></label>
<label class="meta" style="flex:2;min-width:240px">What happened?<br><input id="rwhat" placeholder="e.g. the Wii U said the upload failed" style="width:100%;margin-top:6px;
background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:10px 14px;color:var(--t);font:inherit"></label></div>
<details style="margin-bottom:14px"><summary class="meta" style="cursor:pointer">See the report ({len(text.splitlines())} lines)</summary>
<pre id="rtext" style="white-space:pre-wrap;font-size:12px;background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:12px;max-height:360px;overflow:auto">{html.escape(text)}</pre></details>
<div style="display:flex;gap:10px;flex-wrap:wrap"><button class="btn p" id="rsend" style="cursor:pointer">Send diagnostics</button>
<button class="btn" id="rcopy" style="cursor:pointer">Copy report</button><span id="rmsg" class="meta" style="align-self:center"></span></div>
<p class="meta" style="margin:12px 0 0">Send diagnostics opens a new bug report on GitHub with all of this filled in. You'll need to be signed in to GitHub to post it.</p></div>
<script>(()=>{{const t=document.getElementById('rtext').textContent,m=document.getElementById('rmsg');
document.getElementById('rcopy').onclick=async()=>{{try{{await navigator.clipboard.writeText(t);m.textContent='Copied'}}catch(e){{m.textContent='Couldn\'t copy'}}}};
document.getElementById('rsend').onclick=()=>{{let log=t;const max=5500;if(log.length>max)log=log.slice(0,max)+'\n(cut short to fit; press Copy report and paste the rest)';
const q=new URLSearchParams({{device:document.getElementById('rdev').value,version:'{HUB_VERSION}',
what:document.getElementById('rwhat').value,extra:'Diagnostics:\n```\n'+log+'\n```'}});
const link='{url}&'+q.toString();
fetch('/report/open',{{method:'POST',body:link}}).then(r=>r.text()).then(t=>{{if(t.startsWith('OK'))m.textContent='Opened GitHub in your browser';
else{{window.open(link,'_blank','noopener');m.textContent='Opened GitHub'}}}}).catch(()=>{{window.open(link,'_blank','noopener')}})}}}})()</script>"""
    return page("Report a problem - SaveRelay Hub", body, addr)


def render_index(addr):
    games = sorted(all_games(), key=lambda g: -g["latest"]["time"])
    platforms = sorted({g["platform"] for g in games})
    devices = {g["latest"]["device"] for g in games}
    total = sum(g["version_count"] for g in games)
    stats = (f'<div class="stats"><div class="stat"><b>{len(games)}</b><span>games backed up</span></div>'
             f'<div class="stat"><b>{total}</b><span>save versions kept</span></div>'
             f'<div class="stat"><b>{len(devices)}</b><span>devices synced</span></div></div>')
    tabs = '<div class="tabs"><span class="tab on" data-p="all">All</span>' + "".join(
        f'<span class="tab" data-p="{p}">{html.escape(PLATFORMS.get(p, (p, ""))[0])}</span>' for p in platforms) + "</div>"
    rows = []
    for g in games:
        pname, pcol = PLATFORMS.get(g["platform"], (g["platform"], "#94a3b8"))
        l = g["latest"]
        link = f"/game/{quote(g['platform'])}/{quote(g['game'])}"
        rows.append(f"""<a class="row" data-p="{g['platform']}" href="{link}">
{tile_html(g['platform'], g['game'], g['name'])}
<div class="grow"><div class="name trunc">{html.escape(g['name'])}</div>
<div class="meta">v{l['id']} &middot; {ago(l['time'])} from {html.escape(device_label(l['device']))}{played(g)}{waiting(g)}</div></div>
{both_badge(g)}<span class="badge" style="--c:{pcol}">{html.escape(pname)}</span>
<span class="btn hide-sm">History</span></a>""")
    if rows and len(platforms) > 1:
        # Grouped by console, the console you used most recently first. Tap a heading to fold it.
        order, groups = [], {}
        for g, row in zip(games, rows):
            if g["platform"] not in groups:
                order.append(g["platform"]); groups[g["platform"]] = []
            groups[g["platform"]].append(row)
        parts = []
        for p in order:
            pname, pcol = PLATFORMS.get(p, (p, "#94a3b8"))
            n = len(groups[p])
            parts.append(f'<section class="grp" data-p="{html.escape(p)}"><button class="grp-h" type="button" style="--c:{pcol}">'
                         f'<span class="grp-dot"></span><span class="grp-n">{html.escape(pname)}</span>'
                         f'<span class="meta">{n} game{"" if n == 1 else "s"}</span><span class="grp-chev">&#9662;</span></button>'
                         f'<div class="list">' + "".join(groups[p]) + "</div></section>")
        listing = "".join(parts)
    elif rows:
        listing = '<div class="list">' + "".join(rows) + "</div>"
    else:
        listing = ('<div class="empty"><b>No saves yet.</b><br>Open SaveRelay on a console or your Android '
                   f'device and upload a save. Use hub address <code>{html.escape(addr)}</code>.</div>')
    devs = load_devices()
    dev_rows = "".join(
        f'<div class="row" style="padding:10px 14px"><div class="grow"><div class="name">{html.escape(i.get("label", n))}</div>'
        f'<div class="meta">{html.escape(n)} &middot; plays {", ".join(html.escape(PLATFORMS.get(p, (p, ""))[0]) for p in i.get("platforms", []))}</div></div>'
        f'<span class="meta">seen {ago(i.get("seen", 0))}</span>'
        f'<form method="post" action="/forget-device/{quote(n)}" style="margin:0" '
        f'onsubmit="return confirm(\'Remove {html.escape(i.get("label", n), quote=True)} ({html.escape(n, quote=True)}) from this list? '
        f'It comes back by itself if it connects again. Saves are not touched.\')">'
        f'<button class="btn" style="cursor:pointer;padding:6px 10px" title="Remove from this list">Forget</button></form></div>'
        for n, i in sorted(devs.items(), key=lambda kv: -kv[1].get("seen", 0)))
    cemu_val = html.escape(CONFIG.get("pc_cemu_mlc", ""))
    cemu_ok = pc_cemu_saves_dir()
    cemu_state = ('<span class="badge" style="--c:#34d399">connected</span>' if cemu_ok else
                  ('<span class="badge" style="--c:#f87171">folder not found</span>' if cemu_val else ""))
    settings = f"""<h2 style="font-size:20px;margin:34px 0 12px">Got a save from a friend?</h2>
<div class="card" style="display:flex;gap:14px;align-items:center;flex-wrap:wrap"><div class="grow meta">Import a <code>.saverelay</code> file,
or an <b>Xbox 360 save</b> from anywhere (it's made yours automatically). It's added as a new version. Then send it to your device from the game's page.</div>
<label class="btn p" style="cursor:pointer">Choose file<input type="file" id="imp" hidden></label>
<span id="impmsg" class="meta"></span></div>
<script>document.getElementById('imp').onchange=async e=>{{const f=e.target.files[0];if(!f)return;
const m=document.getElementById('impmsg');m.textContent='Importing...';
const buf=await f.arrayBuffer();const head=new TextDecoder().decode(buf.slice(0,4));
const is360=['CON ','LIVE','PIRS'].includes(head);
const r=await fetch(is360?'/api/import-360?name='+encodeURIComponent(f.name):'/api/import',{{method:'POST',body:buf}});const t=await r.text();
if(t.startsWith('OK ')){{const p=t.slice(3).trim().split('/');location.href='/game/'+p[0]+'/'+p[1]}}else m.textContent=t.replace('ERR ','')}}</script>
<h2 style="font-size:20px;margin:34px 0 12px">Devices</h2>
<div class="list">{dev_rows or '<div class="empty">No devices yet. Open SaveRelay on a console or phone.</div>'}</div>
<h2 style="font-size:20px;margin:34px 0 12px">Cemu on this PC</h2>
<form class="card" method="post" action="/settings">
<div class="meta" style="margin-bottom:10px">Paste your Cemu folder (the one with <code>mlc01</code> inside). Then your Wii U and Thor can choose
<b>Send to: Cemu on this PC</b> and the save goes straight into Cemu. Your old Cemu save is backed up first. {cemu_state}</div>
<div style="display:flex;gap:10px"><input name="pc_cemu_mlc" value="{cemu_val}" placeholder="C:\\Users\\you\\AppData\\Roaming\\Cemu"
style="flex:1;background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:11px 14px;color:var(--t);font:inherit">
<button class="btn p" style="cursor:pointer">Save</button></div></form>""" + render_backup_section()
    script = """<script>document.querySelectorAll('.tab').forEach(t=>t.onclick=()=>{
document.querySelectorAll('.tab').forEach(x=>x.classList.toggle('on',x===t));
document.querySelectorAll('.row[data-p]').forEach(r=>r.style.display=(t.dataset.p=='all'||r.dataset.p==t.dataset.p)?'':'none');
document.querySelectorAll('.grp').forEach(g=>{g.style.display=(t.dataset.p=='all'||g.dataset.p==t.dataset.p)?'':'none';
g.classList.toggle('solo',t.dataset.p!='all')})});
// folded console groups are remembered on this device
(()=>{let shut=[];try{shut=JSON.parse(localStorage.getItem('sr_fold')||'[]')}catch(e){}
document.querySelectorAll('.grp').forEach(g=>{if(shut.includes(g.dataset.p))g.classList.add('shut');
g.querySelector('.grp-h').onclick=()=>{g.classList.toggle('shut');
shut=[...document.querySelectorAll('.grp.shut')].map(x=>x.dataset.p);try{localStorage.setItem('sr_fold',JSON.stringify(shut))}catch(e){}}})})();
// Keep the page fresh without flashing: check quietly every 20 seconds and only reload
// when something on it actually changed (and you're not typing), keeping your place.
(()=>{try{const y=sessionStorage.getItem('sr_y');if(y!==null){sessionStorage.removeItem('sr_y');scrollTo(0,+y)}}catch(e){}
const strip=h=>h.replace(/\\d+ (min|h|d|day|days|hour|hours|minutes?) ago|just now/g,'');let last=null;
setInterval(async()=>{const a=document.activeElement;if(a&&(a.tagName==='INPUT'||a.tagName==='TEXTAREA'))return;
try{const t=strip(await (await fetch(location.href,{cache:'no-store'})).text());
if(last!==null&&t!==last){try{sessionStorage.setItem('sr_y',scrollY)}catch(e){}location.reload()}last=t}catch(e){}},20000)})()</script>"""
    return page("SaveRelay Hub", update_banner() + backup_banner() + now_playing_html() + stats + tabs + listing + settings + script, addr)


def render_game(platform, game, addr, notice=""):
    meta = load_meta(platform, game)
    dests = [("", "Just make it the latest")] + [(n, l) for n, l, _, _ in destinations(platform)]
    opts = "".join(f'<option value="{html.escape(n)}">{html.escape(l)}</option>' for n, l in dests)
    pname, pcol = PLATFORMS.get(platform, (platform, "#94a3b8"))
    rows = []
    for v in reversed(meta["versions"]):
        when = time.strftime("%Y-%m-%d %H:%M", time.localtime(v["time"]))
        dl = f"/api/save/{quote(platform)}/{quote(game)}/{v['id']}"
        latest = ' <span class="badge" style="--c:#34d399">latest</span>' if v is meta["versions"][-1] else ""
        lab = v.get("label", "")
        name_form = (f"<form method='post' action='/label/{quote(platform)}/{quote(game)}/{v['id']}' style='margin-top:6px'>"
                     f"<input name='text' value='{html.escape(lab, quote=True)}' placeholder='Name this save...' maxlength='60' "
                     f"style='background:transparent;border:1px dashed var(--b);border-radius:8px;padding:4px 8px;color:"
                     f"{'#fbbf24' if lab else 'var(--m)'};font:inherit;font-size:13px;width:180px'></form>")
        share = f"/api/share/{quote(platform)}/{quote(game)}/{v['id']}"
        pinned = bool(v.get("pinned"))
        pin = (f"<form method='post' action='/pin/{quote(platform)}/{quote(game)}/{v['id']}' style='display:inline'>"
               f"<input type='hidden' name='on' value='{0 if pinned else 1}'>"
               f"<button class='btn pin{' on' if pinned else ''}' title='{'Unpin' if pinned else 'Pin: never clear this version out'}'"
               f" aria-label='{'Unpin' if pinned else 'Pin'} v{v['id']}' style='cursor:pointer'>&#128204; {'Pinned' if pinned else 'Pin'}</button></form>")
        pin_badge = ' <span class="badge" style="--c:#fbbf24">pinned</span>' if pinned else ""
        compare = ("" if v is meta["versions"][-1] else
                   f" <a class='btn' href='/compare/{quote(platform)}/{quote(game)}/{v['id']}' "
                   f"title='See what restoring this version would change'>Compare</a>")
        rows.append(f"<tr><td><b>v{v['id']}</b>{latest}{pin_badge}{name_form}</td><td>{when}<div class='meta'>{ago(v['time'])}</div></td>"
                    f"<td class='hide-sm'>{html.escape(device_label(v['device']))}</td><td class='hide-sm'>{v.get('files', '?')} file{'' if v.get('files') == 1 else 's'}, "
                    f"{v['size'] / 1024:.0f} KB{warn_html(v)}</td><td style='white-space:nowrap'>"
                    f"<form method='post' action='/send/{quote(platform)}/{quote(game)}/{v['id']}' style='display:inline-flex;gap:6px'>"
                    f"<select name='target' class='btn' style='color:var(--t)'>{opts}</select>"
                    f"<button class='btn p' style='cursor:pointer'>Send</button></form>{compare} {pin} "
                    f"<a class='btn' href='{dl}' title='Download .tar'>&darr;</a> "
                    f"<a class='btn' href='{share}' title='Share file for a friend'>Share</a>"
                    + (f" <a class='btn' href='/x360/{quote(game)}/{v['id']}' title='Look inside, make it yours'>Inside</a>"
                       if platform == "x360" else "") + "</td></tr>")
    note = f'<div class="card" style="border-color:#34d399;margin-bottom:14px">{html.escape(notice)}</div>' if notice else ""
    note += waiting_banner(platform, game, meta)
    body = note + f"""<a class="back" href="/">&larr; All saves</a>
<div class="card"><div style="display:flex;gap:16px;align-items:center;margin-bottom:18px">
{tile_html(platform, game, meta['name'], 64, 16, 22)}
<div class="grow"><div class="name" style="font-size:22px">{html.escape(meta['name'])}</div>
<div class="meta">{html.escape(game)} &nbsp; <span class="badge" style="--c:{pcol}">{html.escape(pname)}</span></div></div></div>
<table><tr><th>VERSION</th><th>UPLOADED</th><th class="hide-sm">FROM</th><th class="hide-sm">SIZE</th><th></th></tr>
{''.join(rows) or '<tr><td colspan=5>No versions.</td></tr>'}</table>
<p class="meta" style="margin-top:16px"><b>Name a save</b> (like "before final boss") by typing under its version and pressing Enter.
<b>Pin</b> (&#128204;) a version to keep it without naming it. Named and pinned saves are kept forever.
<b>Compare</b> shows what going back to an older version would change before you do it. <b>Share</b> makes a file a friend can import into their own hub.<br><b>Roll back or send:</b> pick where a version should go and press Send.
It becomes the latest version and that device sees it as "Sent to you". The hub keeps the last {KEEP_VERSIONS} versions.</p></div>"""
    style = "<style>.btn.pin.on{border-color:#fbbf24;color:#fbbf24!important}</style>"
    return page(f"{meta['name']} - SaveRelay Hub", style + body, addr)


def files_text(n):
    return "? files" if n is None else ("1 file" if n == 1 else f"{n} files")


def warn_html(v):
    w = v.get("warn")
    return (f'<div style="color:#fbbf24;font-size:13px;margin-top:4px">&#9888; {html.escape(w)}</div>' if w else "")


def waiting_banner(platform, game, meta):
    out = []
    latest = meta["versions"][-1] if meta["versions"] else None
    for dev, w in sorted(meta.get("waiting", {}).items()):
        if not latest:
            break
        out.append(f"""<div class="card" style="border-color:#f87171;margin-bottom:14px"><b>&#9888; Both changed</b>
<p style="margin:6px 0 12px">{html.escape(device_label(dev))} tried to upload its save {ago(w['time'])}, but
{html.escape(device_label(latest['device']))} had already uploaded a different one (v{latest['id']}, {ago(latest['time'])}).
Nothing was lost: both saves are here. Compare them and pick the one to keep.</p>
<a class="btn p" href="/compare/{quote(platform)}/{quote(game)}/waiting/{quote(dev)}">Compare and choose</a></div>""")
    return "".join(out)


def render_waiting(platform, game, device, addr):
    meta = load_meta(platform, game)
    w, wdata = read_waiting(platform, game, device)
    cur, cur_data = read_version(platform, game)
    if not w or not cur:
        return None
    rows = diff_saves(platform, cur_data, wdata)
    looks = {"changed": ("Different", "#fbbf24"), "new": ("Only theirs", "#34d399"),
             "gone": ("Only on hub", "#f87171"), "same": ("Same", "#94a3b8")}
    count = {k: sum(1 for r in rows if r[0] == k) for k in looks}

    def size(n):
        return "&mdash;" if n < 0 else (f"{n} B" if n < 1024 else f"{n / 1024:.1f} KB")

    def side(title, who, t, nfiles, nbytes, newer):
        when = time.strftime("%Y-%m-%d %H:%M", time.localtime(t))
        tag = ' <span class="badge" style="--c:#34d399">newer</span>' if newer else ""
        return (f'<div class="card" style="flex:1;min-width:220px"><div class="meta">{title}</div>'
                f'<div class="name" style="font-size:20px;margin:4px 0">{html.escape(device_label(who))}{tag}</div>'
                f'<div>{when} <span class="meta">({ago(t)})</span></div>'
                f'<div class="meta">{files_text(nfiles)}, {nbytes / 1024:.0f} KB</div></div>')

    trs = []
    for status, fname, a, b in rows:
        label, col = looks[status]
        note = ' <span class="meta">(same size, different contents)</span>' if status == "changed" and a == b else ""
        trs.append(f'<tr{" class=same" if status == "same" else ""}><td><span class="badge" style="--c:{col}">{label}</span></td>'
                   f'<td style="word-break:break-all">{html.escape(fname)}</td><td>{size(a)}</td><td>{size(b)}{note}</td></tr>')
    same_toggle = (f'<label class="meta" style="display:block;margin-top:10px;cursor:pointer"><input type="checkbox" '
                   f'onchange="document.querySelectorAll(\'tr.same\').forEach(r=>r.style.display=this.checked?\'\':\'none\')"> '
                   f'Show the {count["same"]} matching file{"s" * (count["same"] != 1)}</label>') if count["same"] else ""
    dev_l, hub_l = html.escape(device_label(device)), html.escape(device_label(cur["device"]))
    act = f"/resolve/{quote(platform)}/{quote(game)}/{quote(device)}"
    body = f"""<a class="back" href="/game/{quote(platform)}/{quote(game)}">&larr; {html.escape(meta['name'])}</a>
<h2 style="font-size:22px;margin:4px 0 6px">Both changed: which one do you keep?</h2>
<p class="meta" style="margin:0 0 16px">You played on both since they last synced, so the saves went different ways.
Whichever you don't keep stays in the history, so you can still get it back.</p>
<div style="display:flex;gap:14px;flex-wrap:wrap;margin-bottom:14px">
{side("ON THE HUB NOW (v%d)" % cur["id"], cur["device"], cur["time"], cur.get("files"), cur["size"], cur["time"] >= w["time"])}
{side("WAITING", device, w["time"], w.get("files"), w["size"], w["time"] > cur["time"])}</div>
<div class="card"><table><tr><th></th><th>FILE</th><th>{hub_l.upper()}</th><th>{dev_l.upper()}</th></tr>{''.join(trs)}</table>{same_toggle}
<div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:18px">
<form method="post" action="{act}"><input type="hidden" name="keep" value="waiting"><button class="btn p" style="cursor:pointer">Keep {dev_l}'s</button></form>
<form method="post" action="{act}"><input type="hidden" name="keep" value="hub"><button class="btn" style="cursor:pointer">Keep {hub_l}'s</button></form></div>
<p class="meta" style="margin-top:10px">Keeping {dev_l}'s makes it the latest, and your other devices download it next.
Keeping {hub_l}'s means {dev_l} should download it next time.</p></div>
<style>tr.same{{display:none}}</style>"""
    return page(f"Both changed - {meta['name']} - SaveRelay Hub", body, addr)


def resolve_waiting(platform, game, device, keep):
    """Settle a "both changed": keep the waiting save (it becomes the latest) or the hub's."""
    w, data = read_waiting(platform, game, device)
    if not w:
        return None
    if keep == "waiting":
        vid, _ = store_save(platform, game, data, "", device, always_new=True)
    else:
        vid = None
    drop_waiting(platform, game, device)
    gn = game_title(platform, game)
    log_event("send", f"Both changed: kept {device_label(device)}'s {gn}" if vid else
              f"Both changed: kept the hub's {gn}, not {device_label(device)}'s", "", platform, game, gn)
    return vid if vid else 0


def render_compare(platform, game, vid, addr):
    res = compare_versions(platform, game, vid)
    if not res:
        return None
    cur, old, rows = res
    meta = load_meta(platform, game)
    name = meta["name"]
    looks = {"changed": ("Changed", "#fbbf24"), "new": ("Comes back", "#34d399"),
             "gone": ("Removed", "#f87171"), "same": ("Same", "#94a3b8")}
    count = {k: sum(1 for r in rows if r[0] == k) for k in looks}

    def size(n):
        return "&mdash;" if n < 0 else (f"{n} B" if n < 1024 else f"{n / 1024:.1f} KB")

    def side(v, title):
        when = time.strftime("%Y-%m-%d %H:%M", time.localtime(v["time"]))
        lab = f'<div style="color:#fbbf24;margin-top:4px">&ldquo;{html.escape(v["label"])}&rdquo;</div>' if v.get("label") else ""
        return (f'<div class="card" style="flex:1;min-width:220px"><div class="meta">{title}</div>'
                f'<div class="name" style="font-size:20px;margin:4px 0">v{v["id"]}</div>'
                f'<div>{when} <span class="meta">({ago(v["time"])})</span></div>'
                f'<div class="meta">From {html.escape(device_label(v["device"]))} &middot; {files_text(v.get("files"))}, '
                f'{v["size"] / 1024:.0f} KB</div>{lab}{warn_html(v)}</div>')

    if cur["id"] == old["id"] or not any(r[0] != "same" for r in rows):
        summary = "This version is the same as your current save. Restoring it wouldn't change anything."
    else:
        bits = []
        if count["changed"]:
            bits.append("1 file goes back to how it was" if count["changed"] == 1
                        else f'{count["changed"]} files go back to how they were')
        if count["new"]:
            bits.append("1 file comes back" if count["new"] == 1 else f'{count["new"]} files come back')
        if count["gone"]:
            bits.append("1 file that only your current save has is removed" if count["gone"] == 1
                        else f'{count["gone"]} files that only your current save has are removed')
        summary = "Restoring v%d: %s. Your current save (v%d) stays in the history, so you can always come back to it." % (
            old["id"], "; ".join(bits), cur["id"])
    trs = []
    for status, fname, a, b in rows:
        label, col = looks[status]
        delta = ""
        if status == "changed" and a != b:
            dd = b - a
            delta = f' <span class="meta">({"+" if dd > 0 else "-"}{size(abs(dd))})</span>'
        elif status == "changed":
            delta = ' <span class="meta">(same size, different contents)</span>'
        trs.append(f'<tr{" class=same" if status == "same" else ""}><td><span class="badge" style="--c:{col}">{label}</span></td>'
                   f'<td style="word-break:break-all">{html.escape(fname)}</td><td>{size(a)}</td><td>{size(b)}{delta}</td></tr>')
    dests = [("", "Just make it the latest")] + [(n, l) for n, l, _, _ in destinations(platform)]
    opts = "".join(f'<option value="{html.escape(n)}">{html.escape(l)}</option>' for n, l in dests)
    same_toggle = (f'<label class="meta" style="display:block;margin-top:10px;cursor:pointer"><input type="checkbox" '
                   f'onchange="document.querySelectorAll(\'tr.same\').forEach(r=>r.style.display=this.checked?\'\':\'none\')"> '
                   f'Show the {count["same"]} unchanged file{"s" * (count["same"] != 1)}</label>') if count["same"] else ""
    body = f"""<a class="back" href="/game/{quote(platform)}/{quote(game)}">&larr; {html.escape(name)}</a>
<h2 style="font-size:22px;margin:4px 0 16px">Before you go back</h2>
<div style="display:flex;gap:14px;flex-wrap:wrap;margin-bottom:14px">{side(cur, "YOUR SAVE NOW")}{side(old, "GOING BACK TO")}</div>
<div class="card"><p style="margin:0 0 14px">{html.escape(summary)}</p>
<table><tr><th></th><th>FILE</th><th>NOW</th><th>IN v{old['id']}</th></tr>{''.join(trs)}</table>{same_toggle}
<form method="post" action="/send/{quote(platform)}/{quote(game)}/{old['id']}" style="display:flex;gap:8px;flex-wrap:wrap;margin-top:18px">
<select name="target" class="btn" style="color:var(--t)">{opts}</select>
<button class="btn p" style="cursor:pointer">Restore v{old['id']}</button>
<a class="btn" href="/game/{quote(platform)}/{quote(game)}">Cancel</a></form></div>
<style>tr.same{{display:none}}</style>"""
    return page(f"Compare - {name} - SaveRelay Hub", body, addr)


# ============================================================ Xbox 360 save tools

def x360_known_owner():
    """Your profile IDs and console ID, learned from saves your 360 uploaded."""
    import stfs
    from collections import Counter
    xuids, consoles = Counter(), Counter()
    for g in all_games():
        if g["platform"] != "x360":
            continue
        for v in load_meta("x360", g["game"])["versions"]:
            if v.get("xuid") and v.get("device") not in ("shared", "x360-tools"):
                xuids[v["xuid"].upper()] += 1
        try:
            _, data = read_version("x360", g["game"])
            for _, pkg in x360_packages(data):
                if pkg.profile_id in xuids:
                    consoles[pkg.console_id] += 1
        except Exception:
            pass
    return [x for x, _ in xuids.most_common()], (consoles.most_common(1)[0][0] if consoles else "")


def x360_packages(tar_data):
    """(path in the save, stfs.Package) for each 360 save package in a stored version."""
    import stfs
    out = []
    with tarfile.open(fileobj=io.BytesIO(tar_data), mode="r:") as t:
        for m in t.getmembers():
            if m.isfile():
                data = t.extractfile(m).read()
                if stfs.is_package(data):
                    try:
                        out.append((m.name, stfs.Package(data)))
                    except stfs.StfsError:
                        pass
    return out


def render_x360(game, vid, addr, notice=""):
    v, data = read_version("x360", game, vid)
    if not v:
        return None
    meta = load_meta("x360", game)
    xuids, console = x360_known_owner()
    cards = []
    for path, pkg in x360_packages(data):
        mine = pkg.profile_id in xuids
        owner = ('<span class="badge" style="--c:#34d399">your profile</span>' if mine else
                 '<span class="badge" style="--c:#fbbf24">someone else\'s profile</span>')
        check = ('' if pkg.header_hash_ok() else ' <span class="badge" style="--c:#f87171">checksum wrong</span>')
        rows = []
        try:
            files = pkg.files()
        except Exception:
            files = []
        for f in files:
            if f["dir"]:
                continue
            link = f"/x360-file/{quote(game)}/{vid}?pkg={quote(path)}&path={quote(f['path'])}"
            rows.append(f"<tr><td>{html.escape(f['path'])}</td><td>{f['size'] / 1024:.1f} KB</td>"
                        f"<td><a class='btn' href='{link}'>&darr; Download</a></td></tr>")
        opts = "".join(f"<option value='{x}'>{x}</option>" for x in xuids)
        mine_form = (f"""<form method="post" action="/x360-mine/{quote(game)}/{vid}" style="margin-top:16px;display:flex;gap:10px;flex-wrap:wrap;align-items:center">
<input type="hidden" name="pkg" value="{html.escape(path, quote=True)}">
<span class="meta">Profile</span>
<input name="profile" list="xuids" value="{xuids[0] if xuids else ''}" placeholder="16-digit profile ID (E000...)" maxlength="16"
 style="background:var(--s2);border:1px solid var(--b);border-radius:10px;padding:8px 10px;color:var(--t);font:inherit;width:200px">
<datalist id="xuids">{opts}</datalist>
<span class="meta">Console</span>
<input name="console" value="{console}" placeholder="10-digit console ID (optional)" maxlength="10"
 style="background:var(--s2);border:1px solid var(--b);border-radius:10px;padding:8px 10px;color:var(--t);font:inherit;width:170px">
<button class="btn p" style="cursor:pointer">Make it mine</button></form>""")
        cards.append(f"""<div class="card" style="margin-bottom:14px">
<div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap"><b style="font-size:18px">{html.escape(pkg.display_name or path)}</b>{owner}{check}</div>
<div class="meta" style="margin:4px 0 12px">{html.escape(pkg.magic)} package &middot; title {pkg.title_id} &middot; profile {pkg.profile_id} &middot; console {pkg.console_id}</div>
<table><tr><th>FILE INSIDE</th><th>SIZE</th><th></th></tr>{''.join(rows) or '<tr><td colspan=3>No files.</td></tr>'}</table>
{mine_form}</div>""")
    note = f'<div class="card" style="border-color:#34d399;margin-bottom:14px">{html.escape(notice)}</div>' if notice else ""
    body = note + f"""<a class="back" href="/game/x360/{quote(game)}">&larr; {html.escape(meta['name'])}</a>
<h2 style="font-size:22px;margin:4px 0 16px">Inside version {vid}</h2>
{''.join(cards) or '<div class="card">No Xbox 360 save packages in this version.</div>'}
<p class="meta"><b>Make it mine</b> puts your profile (and console) ID into the save and fixes its checksum, so a save from a
friend or the internet loads on your 360. It's saved as a new version; the original stays here. Works on modded consoles
(RGH/JTAG, like yours with Aurora) - they don't check Microsoft's signature on saves. Then open SaveRelay on the 360 to download it.</p>"""
    return page(f"Inside {meta['name']} - SaveRelay Hub", body, addr)


def x360_make_mine(game, vid, pkg_path, profile, console=""):
    import stfs
    v, data = read_version("x360", game, vid)
    if not v:
        raise ValueError("no such version")
    profile = profile.strip().upper()
    console = console.strip().upper()
    if not re.match(r"^[0-9A-F]{16}$", profile):
        raise ValueError("the profile ID must be 16 hex digits (like E0000123456789AB)")
    if console and not re.match(r"^[0-9A-F]{10}$", console):
        raise ValueError("the console ID must be 10 hex digits")
    files = []
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as t:
        for m in t.getmembers():
            if m.isfile():
                b = t.extractfile(m).read()
                if m.name == pkg_path:
                    b = stfs.Package(b).set_owner(profile_id=profile, console_id=console or None)
                files.append((m.name, b))
    label = f"Made yours (from v{vid})"
    return store_save("x360", game, build_tar(files), "", "x360-tools", {"xuid": profile}, label=label,
                      always_new=True)


def x360_import(filename, data, profile=""):
    """A raw 360 save file (e.g. downloaded from the internet): make it yours and add it."""
    import stfs
    pkg = stfs.Package(data)
    xuids, console = x360_known_owner()
    profile = (profile or (xuids[0] if xuids else "")).upper()
    if profile:
        data = pkg.set_owner(profile_id=profile, console_id=console or None)
        pkg = stfs.Package(data)
    name = re.sub(r"[^A-Za-z0-9_.-]", "_", os.path.basename(filename or "save"))[:40] or "save"
    vid, _ = store_save("x360", pkg.title_id, build_tar([(f"00000001/{name}", data)]), pkg.title_name or pkg.title_id,
                        "shared", {"xuid": profile} if profile else None,
                        label=("Imported" + (", made yours" if profile else ""))[:60], always_new=True)
    return pkg.title_id, vid


# ------------------------------------------------------------ 360 saves for emulators
# XenDroid+ and Xenia keep a 360 save unpacked: content/<profile>/<title>/00000001/<save name>/<files>.
# The hub stores the real package; these turn one into the other.

def x360_unpack(tar_data):
    """A stored 360 save as the files an emulator wants: [(<save name>/<file>, bytes)]."""
    out = []
    with tarfile.open(fileobj=io.BytesIO(tar_data), mode="r:") as t:
        for m in t.getmembers():
            if m.isfile():
                inner = x360_inner_files(m.name, t.extractfile(m).read())
                if inner:
                    out.extend(inner)
    return out


def x360_repack(game, unpacked):
    """Files from an emulator ([(<save name>/<file>, bytes)]) back into 360 save packages.
    Uses the 360's own copy of each save as the template when the hub has one, so the save
    keeps its header (profile, console, picture); otherwise makes a new one for your profile."""
    import stfs
    groups = {}
    for path, data in unpacked:
        parts = path.strip("/").split("/", 1)
        if len(parts) == 2 and parts[0] and parts[1]:
            groups.setdefault(parts[0], []).append((parts[1], data))
    if not groups:
        raise ValueError("no save files in the upload")
    templates = {}
    _, latest = read_version("x360", game)
    if latest:
        for path, pkg in x360_packages(latest):
            templates[path.rstrip("/").split("/")[-1]] = pkg
    xuids, console = x360_known_owner()
    donor = next(iter(templates.values()), None)
    out = []
    for name, files in sorted(groups.items()):
        tpl = templates.get(name)
        if tpl is not None and sorted(stfs.unpack(tpl)) == sorted(files):
            out.append((f"00000001/{name}", bytes(tpl.data)))       # unchanged: keep it exactly
            continue
        if tpl is None and donor is not None:
            pkg = stfs.build(files, template=donor)                  # same game, another save
        else:
            pkg = stfs.build(files, template=tpl, title_id=game, profile_id=xuids[0] if xuids else None,
                             console_id=console or None, display_name=name)
        out.append((f"00000001/{name}", pkg))
    return build_tar(out)


_x360_hashes_fixed = False


def x360_fix_hashes():
    """Older hubs fingerprinted 360 saves by the package bytes; now it's the files inside.
    Recompute once so saves match what emulators report."""
    global _x360_hashes_fixed
    if _x360_hashes_fixed:
        return
    _x360_hashes_fixed = True
    for game, meta in list_platform("x360"):
        changed = False
        for v in meta["versions"]:
            if v.get("hv") == 2:
                continue
            try:
                with open(os.path.join(game_dir("x360", game), f"{v['id']}.tar"), "rb") as f:
                    v["hash"], _ = content_hash(f.read(), "x360")
                v["hv"] = 2
                changed = True
            except (OSError, tarfile.TarError):
                pass
        if changed:
            with lock:
                fresh = load_meta("x360", game)
                byid = {v["id"]: v for v in meta["versions"]}
                for v in fresh["versions"]:
                    if v["id"] in byid and byid[v["id"]].get("hv") == 2:
                        v["hash"], v["hv"] = byid[v["id"]]["hash"], 2
                save_meta("x360", game, fresh)


def weekly_recap():
    """This week at a glance: play time, most played, saves synced."""
    now = int(time.time())
    week = now - 7 * 86400
    names = {(g["platform"], g["game"]): g["name"] for g in all_games()}
    per_game, total, sessions = {}, 0, 0
    for key, g in load_stats().items():
        plat, _, game = key.partition("/")
        for x in g["sessions"]:
            if x["start"] + x["seconds"] >= week:
                per_game[(plat, game)] = per_game.get((plat, game), 0) + x["seconds"]
                total += x["seconds"]
                sessions += 1
    uploads = sum(1 for g in all_games() for v in load_meta(g["platform"], g["game"])["versions"] if v["time"] >= week)
    if not total and not uploads:
        return ""
    top = max(per_game.items(), key=lambda kv: kv[1]) if per_game else None
    top_html = ""
    if top:
        (plat, game), secs = top
        name = names.get((plat, game), game)
        top_html = (f'<div style="display:flex;gap:12px;align-items:center">{tile_html(plat, game, name, 44, 11, 15)}'
                    f'<div><div class="meta">Most played</div><b>{html.escape(name)}</b></div></div>')
    # milestones: crossing 10 / 25 / 50 / 100 hours in a game
    badges = []
    for key, g in load_stats().items():
        plat, _, game = key.partition("/")
        for h in (100, 50, 25, 10):
            if g["total"] >= h * 3600:
                badges.append(f'<span class="badge" style="--c:#fbbf24">{h} h in {html.escape(names.get((plat, game), game))}</span>')
                break
    return f"""<div class="card" style="margin-bottom:22px;background:linear-gradient(135deg,#5b8cff22,var(--s1) 55%)">
<div class="meta" style="font-weight:600;letter-spacing:.06em;margin-bottom:12px">THIS WEEK</div>
<div style="display:flex;gap:36px;flex-wrap:wrap;align-items:center">
<div><b style="font-size:26px">{fmt_duration(total) if total else "0 min"}</b><div class="meta">played</div></div>
<div><b style="font-size:26px">{sessions}</b><div class="meta">session{'s' if sessions != 1 else ''}</div></div>
<div><b style="font-size:26px">{uploads}</b><div class="meta">save{'s' if uploads != 1 else ''} synced</div></div>
{top_html}</div>
{('<div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:14px">' + "".join(badges[:6]) + "</div>") if badges else ""}</div>"""


def render_stats(addr):
    st = load_stats()
    names = {(g["platform"], g["game"]): g["name"] for g in all_games()}
    games = []
    for key, g in st.items():
        plat, _, game = key.partition("/")
        last = max((x["start"] + x["seconds"] for x in g["sessions"]), default=0)
        games.append((g["total"], plat, game, names.get((plat, game), game), len(g["sessions"]), last))
    games.sort(reverse=True)
    total = sum(g[0] for g in games)
    top = games[0][0] if games else 1
    bars = []
    for secs, plat, game, name, n, last in games[:25]:
        pname, pcol = PLATFORMS.get(plat, (plat, "#94a3b8"))
        pct = max(3, int(100 * secs / top))
        bars.append(f"""<a class="row" href="/game/{quote(plat)}/{quote(game)}">{tile_html(plat, game, name, 44, 11, 15)}
<div class="grow"><div style="display:flex;justify-content:space-between;gap:10px"><span class="name trunc">{html.escape(name)}</span>
<b style="white-space:nowrap">{fmt_duration(secs)}</b></div>
<div style="height:8px;border-radius:4px;background:var(--s2);margin:8px 0 6px"><div style="height:8px;border-radius:4px;width:{pct}%;background:{pcol}"></div></div>
<div class="meta">{n} session{'s' if n != 1 else ''} &middot; last played {ago(last)} &middot; {html.escape(pname)}</div></div></a>""")
    # recent activity: play sessions + uploads, newest first
    events = []
    for key, g in st.items():
        plat, _, game = key.partition("/")
        for x in g["sessions"]:
            events.append((x["start"] + x["seconds"], f"Played <b>{html.escape(names.get((plat, game), game))}</b> for {fmt_duration(x['seconds'])}", x["device"]))
    for g in all_games():
        for v in load_meta(g["platform"], g["game"])["versions"]:
            what = f"Uploaded <b>{html.escape(g['name'])}</b> v{v['id']}"
            if v.get("label"):
                what += f' <span style="color:#fbbf24">"{html.escape(v["label"])}"</span>'
            events.append((v["time"], what, v["device"]))
    events.sort(reverse=True)
    feed = "".join(f'<div class="row" style="padding:10px 14px"><div class="grow">{w}</div>'
                   f'<span class="meta" style="white-space:nowrap">{html.escape(device_label(d))} &middot; {ago(t)}</span></div>' for t, w, d in events[:20])
    body = now_playing_html() + weekly_recap() + f"""<div class="stats"><div class="stat"><b>{fmt_duration(total) if total else "0 h"}</b><span>played in total</span></div>
<div class="stat"><b>{len(games)}</b><span>games tracked</span></div>
<div class="stat"><b>{sum(g[4] for g in games)}</b><span>play sessions</span></div></div>
<h2 style="font-size:20px;margin:6px 0 12px">Most played</h2>
<div class="list">{''.join(bars) or '<div class="empty">No play time yet. Install the SaveRelay auto-backup plugin on your Wii U and it records how long you play.</div>'}</div>
<h2 style="font-size:20px;margin:34px 0 12px">Recent activity</h2><div class="list">{feed or '<div class="empty">Nothing yet.</div>'}</div>"""
    return page("Play time - SaveRelay Hub", body, addr)


# ============================================================ themes
# A theme is a handful of colours, a background pattern and a corner style. Each device picks
# its own. Themes travel as a short code ("SR1-...") that can be pasted anywhere, and the
# community gallery lives in themes/gallery.json on GitHub.

THEME_KEYS = ["bg", "surface", "surface2", "border", "text", "muted", "faint", "accent", "accent2"]
THEME_PATTERNS = ["none", "dots", "grid", "scanlines", "stars", "diagonal"]
THEME_CORNERS = ["sharp", "normal", "round"]
# Animated backgrounds ("live wallpapers"). Built-in effects drawn in the theme's own colours, the
# same on the PC, Thor and Wii U, so a theme code stays short and can't carry anything harmful.
THEME_EFFECTS = ["none", "stars", "snow", "bubbles", "fireflies", "rain", "aurora", "code", "fireworks", "hearts", "leaves", "embers", "clovers", "spooky", "festive", "harvest"]
HEX_RE = re.compile(r"^#?([0-9a-fA-F]{6})$")


def _t(name, author, colours, pattern="none", corners="normal", effect="none"):
    return dict(zip(THEME_KEYS, ["#" + c for c in colours.split()]), name=name, author=author,
                pattern=pattern, corners=corners, effect=effect)


BUILTIN_THEMES = [
    _t("SaveRelay", "SaveRelay", "07080a 101216 181b21 22262e f2f4f8 8a919e 525865 5b8cff 34d399"),
    # true black, so OLED screens switch those pixels off: deep, sharp, and easy on the battery
    _t("OLED", "SaveRelay", "000000 0a0a0a 141414 1c1c1c f5f5f7 8e8e93 48484a 3d7eff 34d399"),
    _t("Midnight Arcade", "SaveRelay", "0b0618 150d2b 1e1440 2e2158 f5f0ff a99bd1 6b5f8f ff4fd8 4fe3ff", "grid"),
    _t("Retro Terminal", "SaveRelay", "030a05 07140b 0c1f12 143a20 b6ffc8 5fbf7a 357a48 39ff6a a8ff3e", "scanlines", "sharp", "code"),
    _t("Deep Ocean", "SaveRelay", "03101a 06192a 0a2338 123450 e8f6ff 8cb3cc 4f7287 2ec4ff 5effc4", "dots", "round", "bubbles"),
    _t("Sunset Drive", "SaveRelay", "140a0f 23121a 2f1822 43222f fff3ec d1a99a 8a6458 ff7a45 ffc145", "diagonal", "round"),
    _t("Starfield", "SaveRelay", "05060d 0d0f1d 141729 22263f eef0ff 9196b8 565a7a 8f7bff ffd166", "none", "normal", "stars"),
    _t("Northern Lights", "SaveRelay", "040a10 0a1520 101d2b 1a2b3d eaf6ff 8fa8bd 566b7e 3ee6a8 9b7bff", "none", "round", "aurora"),
    _t("First Snow", "SaveRelay", "0a0e16 121826 1a2234 26304a f0f5ff 9aa6c2 5f6a85 8ec5ff e6f0ff", "none", "round", "snow"),
    _t("Forest Night", "SaveRelay", "070d09 0f1912 16241a 223527 eef7ef 92a896 56685a 7ed957 f2c14e", "dots", "normal", "fireflies"),
    _t("Bubblegum", "SaveRelay", "1a0b16 2a1224 381830 4d2343 fff0fa d6a3c6 8f6383 ff8ad8 8ad8ff", "dots", "round"),
    _t("Paper", "SaveRelay", "f4f1ea ffffff ece7dc d8d1c2 1f1d1a 6b655a 9c9586 3b6cf6 16a36a"),
]
DEFAULT_THEME = BUILTIN_THEMES[0]

# Holidays and seasons. "Seasons & holidays" (AUTO_THEME) follows the calendar: it is whichever of
# these fits today, so picking it once keeps the PC, Thor and Wii U in season all year.
SEASON_THEMES = [
    _t("Christmas", "SaveRelay", "0a1410 10201a 172b23 22392f f4fbf6 9fb8aa 5e7a6b e5383b f4d35e", "none", "round", "festive"),
    _t("New Year's", "SaveRelay", "07060f 0f0d1c 17142a 241f3d f7f3ff a49dc4 655e85 ffd166 b388ff", "none", "normal", "fireworks"),
    _t("Valentine's Day", "SaveRelay", "1a0a12 26101c 331626 4a1f37 fff0f6 d9a3bd 8f6177 ff4d8d ffb3c7", "none", "round", "hearts"),
    _t("St. Patrick's Day", "SaveRelay", "06120a 0c1d12 12281a 1c3a26 ecfff1 95c4a2 587a62 3ddc84 ffd166", "dots", "round", "clovers"),
    _t("Fourth of July", "SaveRelay", "070b18 0d1426 141d35 1f2a4a f3f6ff 9ba7c9 5d6889 ff4d5a 4d8dff", "none", "normal", "fireworks"),
    _t("Halloween", "SaveRelay", "0d0710 180d1c 221327 331c3a fff1e6 c9a9b8 7d6378 ff7a1a a259ff", "none", "sharp", "spooky"),
    _t("Thanksgiving", "SaveRelay", "140c06 20140b 2b1b10 3d2717 fff5e8 d3b08e 8c6f55 e07a2e f2b134", "none", "round", "harvest"),
    _t("Spring", "SaveRelay", "0f0b10 1a1420 241b2b 33273c fdf3fa cfb4c8 86708a ff8fc7 9be89b", "none", "round", "leaves"),
    _t("Summer", "SaveRelay", "120b10 1f121a 2a1824 3d2333 fff4ea d9b2a4 8e6b66 ff9f45 ff5e7a", "none", "round", "fireflies"),
    _t("Autumn", "SaveRelay", "120d08 1d150d 271c12 38291b fbf1e4 cbb193 85705a e8743b d9a441", "none", "normal", "leaves"),
    _t("Winter", "SaveRelay", "070c14 0e1622 152031 1f2d44 eef6ff 98aac4 5a6b85 7cc4ff c9e6ff", "none", "round", "snow"),
]
AUTO_THEME = "Seasons & holidays"


def season_theme(day=None):
    """Today's holiday theme (or else the season's), named AUTO_THEME with the holiday as its author."""
    import datetime
    d = day or datetime.date.today()
    md = (d.month, d.day)
    nov1 = datetime.date(d.year, 11, 1)
    thanks = nov1 + datetime.timedelta(days=(3 - nov1.weekday()) % 7 + 21)     # 4th Thursday of November
    # holidays are special: just the day itself and the day before
    if md in ((12, 31), (1, 1)):
        pick = "New Year's"
    elif md in ((2, 13), (2, 14)):
        pick = "Valentine's Day"
    elif md in ((3, 16), (3, 17)):
        pick = "St. Patrick's Day"
    elif md in ((7, 3), (7, 4)):
        pick = "Fourth of July"
    elif md in ((10, 30), (10, 31)):
        pick = "Halloween"
    elif thanks - datetime.timedelta(days=1) <= d <= thanks:
        pick = "Thanksgiving"
    elif md in ((12, 24), (12, 25)):
        pick = "Christmas"
    elif (3, 20) <= md <= (6, 20):
        pick = "Spring"
    elif (6, 21) <= md <= (9, 21):
        pick = "Summer"
    elif (9, 22) <= md <= (12, 20):
        pick = "Autumn"
    else:
        pick = "Winter"
    t = next(x for x in SEASON_THEMES if x["name"] == pick)
    return dict(t, name=AUTO_THEME, author=pick)



def _rgb(h):
    h = h.lstrip("#")
    return [int(h[i:i + 2], 16) for i in (0, 2, 4)]


def _mix(a, b, t):
    return "#" + "".join(f"{round(x + (y - x) * t):02x}" for x, y in zip(_rgb(a), _rgb(b)))


def _ascii(s, n):
    return "".join(ch for ch in str(s or "") if 32 <= ord(ch) < 127).strip()[:n]


def clean_theme(t):
    """Check a theme from outside (a code, the gallery, a form) and fill in what's missing."""
    if not isinstance(t, dict):
        raise ValueError("not a theme")
    out = {}
    for k in ("bg", "surface", "text", "accent"):
        m = HEX_RE.match(str(t.get(k, "")))
        if not m:
            raise ValueError(f"missing colour: {k}")
        out[k] = "#" + m.group(1).lower()
    derived = {"surface2": _mix(out["surface"], out["text"], .06), "border": _mix(out["surface"], out["text"], .12),
               "muted": _mix(out["text"], out["bg"], .42), "faint": _mix(out["text"], out["bg"], .65),
               "accent2": out["accent"]}
    for k, d in derived.items():
        m = HEX_RE.match(str(t.get(k, "")))
        out[k] = "#" + m.group(1).lower() if m else d
    out["name"] = _ascii(t.get("name"), 24) or "My theme"
    out["author"] = _ascii(t.get("author"), 20) or "someone"
    out["pattern"] = t.get("pattern") if t.get("pattern") in THEME_PATTERNS else "none"
    out["corners"] = t.get("corners") if t.get("corners") in THEME_CORNERS else "normal"
    out["effect"] = t.get("effect") if t.get("effect") in THEME_EFFECTS else "none"
    return out


def theme_code(t):
    """A short code for sharing: 9 colours, pattern + corners, then the name and author."""
    import base64
    raw = bytes.fromhex("".join(t[k].lstrip("#") for k in THEME_KEYS))
    raw += bytes([THEME_PATTERNS.index(t["pattern"]) * 3 + THEME_CORNERS.index(t["corners"])])
    raw += t["name"].encode("ascii", "ignore") + b"\0" + t["author"].encode("ascii", "ignore")
    if t.get("effect", "none") != "none":     # older apps read this as part of the author and drop it
        raw += b"\0" + bytes([THEME_EFFECTS.index(t["effect"])])
    return "SR1-" + base64.urlsafe_b64encode(raw).decode().rstrip("=")


def parse_theme_code(code):
    import base64
    code = re.sub(r"\s+", "", str(code or ""))
    m = re.search(r"SR1-([A-Za-z0-9_-]+)", code)
    if not m:
        raise ValueError("that isn't a SaveRelay theme code (they start with SR1-)")
    raw = m.group(1)
    try:
        b = base64.urlsafe_b64decode(raw + "=" * (-len(raw) % 4))
        if len(b) < 28 or b[27] >= len(THEME_PATTERNS) * 3:
            raise ValueError("too short")
        name, _, rest = b[28:].decode("ascii", "ignore").partition("\0")
        author, _, extra = rest.partition("\0")
        effect = THEME_EFFECTS[ord(extra[0])] if extra and ord(extra[0]) < len(THEME_EFFECTS) else "none"
        cols = b[:27].hex()
        return clean_theme(dict(zip(THEME_KEYS, ["#" + cols[i * 6:i * 6 + 6] for i in range(9)]), name=name,
                                author=author, pattern=THEME_PATTERNS[b[27] // 3], corners=THEME_CORNERS[b[27] % 3],
                                effect=effect))
    except (ValueError, TypeError) as e:
        raise ValueError(f"that theme code is damaged ({e})")


_GALLERY = {"t": 0, "themes": []}


def _fetch_gallery():
    import urllib.request
    if True:
        try:
            req = urllib.request.Request(f"https://raw.githubusercontent.com/{UPDATE_REPO}/main/themes/gallery.json",
                                         headers={"User-Agent": "SaveRelay-Hub"})
            with urllib.request.urlopen(req, timeout=6) as r:
                items = json.loads(r.read().decode("utf-8"))
            good = []
            for x in items if isinstance(items, list) else []:
                try:
                    good.append(clean_theme(x))
                except ValueError:
                    pass
            _GALLERY["themes"] = good
        except Exception:
            pass


def gallery_themes():
    """The community gallery (themes/gallery.json on GitHub), refreshed in the background at most
    every 30 minutes. Never waits on the internet: a console asking for themes gets them at once."""
    if time.time() - _GALLERY["t"] > 1800:
        _GALLERY["t"] = time.time()
        in_background(_fetch_gallery)
    return _GALLERY["themes"]


def my_themes_path():
    return os.path.join(DATA_DIR, "my_themes.json")


def my_themes():
    try:
        with open(my_themes_path(), encoding="utf-8") as f:
            return [clean_theme(x) for x in json.load(f)]
    except (OSError, ValueError, TypeError):
        return []


def save_my_theme(t):
    with lock:
        mine = [x for x in my_themes() if x["name"].lower() != t["name"].lower()] + [t]
        os.makedirs(DATA_DIR, exist_ok=True)
        with open(my_themes_path(), "w", encoding="utf-8") as f:
            json.dump(mine[-50:], f, indent=1)


def delete_my_theme(name):
    with lock:
        mine = [x for x in my_themes() if x["name"].lower() != name.lower()]
        with open(my_themes_path(), "w", encoding="utf-8") as f:
            json.dump(mine, f, indent=1)


def all_themes():
    """(source, theme) for every theme a device can pick: built in, the gallery, then mine."""
    seen, out = set(), []
    for src, items in (("builtin", BUILTIN_THEMES), ("season", [season_theme()] + SEASON_THEMES),
                       ("gallery", gallery_themes()), ("mine", my_themes())):
        for t in items:
            key = (t["name"].lower(), src == "mine")
            if key not in seen:
                seen.add(key)
                out.append((src, t))
    return out


def pc_theme():
    try:
        t = clean_theme(CONFIG.get("pc_theme")) if CONFIG.get("pc_theme") else DEFAULT_THEME
    except ValueError:
        return DEFAULT_THEME
    return season_theme() if t["name"] == AUTO_THEME else t


# The hub page is drawn in SaveRelay's own colours; a theme swaps them for its own.
THEME_SWAP = {"07080a": "bg", "07080f": "bg", "101216": "surface", "0f1115": "surface", "151820": "surface2",
              "161a36": "surface2", "181b21": "surface2", "22262e": "border", "2e3440": "border", "3a4150": "border",
              "f2f4f8": "text", "8a919e": "muted", "525865": "faint", "5b8cff": "accent", "6a97ff": "accent",
              "5282f5": "accent", "34d399": "accent2"}


def pattern_css(t, selector):
    c = t["accent"] + ("33" if t["pattern"] == "stars" else "1c")
    p = t["pattern"]
    bg = {
        "dots": f"background-image:radial-gradient({c} 1.2px,transparent 1.8px);background-size:22px 22px",
        "grid": f"background-image:linear-gradient({c} 1px,transparent 1px),linear-gradient(90deg,{c} 1px,transparent 1px);background-size:34px 34px",
        "scanlines": f"background-image:repeating-linear-gradient(0deg,{c} 0 1px,transparent 1px 4px)",
        "diagonal": f"background-image:repeating-linear-gradient(45deg,{c} 0 2px,transparent 2px 16px)",
        "stars": (f"background-image:radial-gradient({c} 1px,transparent 1.6px),radial-gradient({c} 1.5px,transparent 2px),"
                  f"radial-gradient({t['accent2']}40 1px,transparent 1.6px);background-size:90px 110px,170px 150px,230px 210px;"
                  "background-position:0 0,40px 60px,120px 30px"),
    }.get(p)
    if not bg:
        return ""
    return f"{selector}{{content:'';position:fixed;inset:0;pointer-events:none;z-index:0;{bg}}}"


# The animated backgrounds, drawn on a <canvas>. srFx(canvas, effect, [accent, accent2, text]).
# The same effects (same speeds and counts per screen area) are drawn on the Thor and Wii U.
FX_JS = r"""
function srFx(cv,fx,col){if(!cv||!fx||fx==='none')return()=>{};const g=cv.getContext('2d');let on=true;
if(matchMedia('(prefers-reduced-motion: reduce)').matches)return()=>{};
const rnd=i=>{let x=Math.sin(i*127.1+311.7)*43758.5453;return x-Math.floor(x)};
const rgba=(h,a)=>{const n=parseInt(h.slice(1),16);return`rgba(${n>>16},${n>>8&255},${n&255},${Math.max(0,Math.min(1,a))})`};
const wrap=(v,m)=>(v%m+m)%m;
if(fx==='aurora')cv.style.filter='blur(8px)';
let W=0,H=0,D=1;function fit(){D=Math.min(2,devicePixelRatio||1);const r=cv.getBoundingClientRect();
 if(r.width*D!==W||r.height*D!==H){W=cv.width=Math.max(1,r.width*D);H=cv.height=Math.max(1,r.height*D)}}
function dot(x,y,r,c,a){const gr=g.createRadialGradient(x,y,0,x,y,r);gr.addColorStop(0,rgba(c,a));gr.addColorStop(.35,rgba(c,a*.45));
 gr.addColorStop(1,rgba(c,0));g.fillStyle=gr;g.fillRect(x-r,y-r,2*r,2*r)}
const t0=performance.now();
function draw(){if(!on){g.clearRect(0,0,W,H);return}fit();const t=(performance.now()-t0)/1000;g.clearRect(0,0,W,H);
 const area=W*H/(D*D),n=k=>Math.max(5,Math.round(area/k));
 const E=(cx,cy,rx,ry)=>{g.moveTo(cx+rx,cy);g.ellipse(cx,cy,rx,ry,0,0,6.2832)},
  PG=p=>{g.moveTo(p[0][0],p[0][1]);for(let k=1;k<p.length;k++)g.lineTo(p[k][0],p[k][1]);g.closePath()};
 if(fx==='stars'){for(let i=0,N=n(3200);i<N;i++){const z=.25+rnd(i)*.75,x=wrap(rnd(i+1)*W-t*10*z*D,W),y=rnd(i+2)*H,
   tw=.55+.45*Math.sin(t*(1.5+2*rnd(i+3))+i),c=i%6?col[2]:col[1],s=(.7+1.1*z)*D;
   g.fillStyle=rgba(c,(.2+.6*z)*tw);g.fillRect(x-s/2,y-s/2,s,s);if(rnd(i+4)>.93)dot(x,y,6*z*D,c,.35*tw)}
  const k=Math.floor(t/6),p=t/6-k;if(rnd(k*7+1)>.35&&p<.14){const q=p/.14,x0=rnd(k*7+2)*W*.7+W*.15,y0=rnd(k*7+3)*H*.35,
   L=170*D,x=x0+q*240*D,y=y0+q*110*D,gr=g.createLinearGradient(x,y,x-L,y-L*.46);gr.addColorStop(0,rgba(col[2],.9*(1-q)));gr.addColorStop(1,rgba(col[2],0));
   g.strokeStyle=gr;g.lineWidth=1.6*D;g.beginPath();g.moveTo(x,y);g.lineTo(x-L,y-L*.46);g.stroke()}}
 else if(fx==='snow'||fx==='festive'){for(let i=0,N=n(4200);i<N;i++){const z=.25+rnd(i)*.75,y=wrap(rnd(i+2)*(H+30)+t*(14+34*z)*D,H+30)-15,
   x=wrap(rnd(i+1)*W+Math.sin(t*(.4+.6*rnd(i+3))+i)*22*D*z+t*6*D,W),r=(.8+2.6*z)*D;
   if(z>.8)dot(x,y,r*2.4,col[2],.55*z);else{g.fillStyle=rgba(col[2],.2+.55*z);g.beginPath();g.arc(x,y,r,0,7);g.fill()}}}
 else if(fx==='bubbles'){for(let i=0,N=n(15000);i<N;i++){const z=.3+rnd(i)*.7,r=(5+22*z)*D,y=H+r-wrap(rnd(i+2)*(H+2*r)+t*(12+26*z)*D,H+2*r),
   x=rnd(i+1)*W+Math.sin(t*(.6+.5*rnd(i+3))+i*1.7)*16*D,c=i%3?col[0]:col[1];
   const gr=g.createRadialGradient(x,y,r*.2,x,y,r);gr.addColorStop(0,rgba(c,.02));gr.addColorStop(.85,rgba(c,.10*z));gr.addColorStop(1,rgba(c,.42*z));
   g.fillStyle=gr;g.beginPath();g.arc(x,y,r,0,7);g.fill();
   g.strokeStyle=rgba(col[2],.35*z);g.lineWidth=1.4*D;g.beginPath();g.arc(x,y,r*.68,3.5,4.3);g.stroke()}}
 else if(fx==='fireflies'){for(let i=0,N=n(13000);i<N;i++){const x=(rnd(i+1)+.07*Math.sin(t*.21+i)+.04*Math.sin(t*.53+i*2))*W,
   y=(rnd(i+2)+.07*Math.cos(t*.17+i*3)+.04*Math.sin(t*.41+i))*H,a=Math.pow(.5+.5*Math.sin(t*(.9+rnd(i+3))+i*2),2);
   dot(x,y,16*D,col[1],.55*a);g.fillStyle=rgba('#ffffff',.7*a);g.fillRect(x-D,y-D,2*D,2*D)}}
 else if(fx==='rain'){g.lineWidth=1.2*D;for(let i=0,N=n(3800);i<N;i++){const z=.35+rnd(i)*.65,L=(16+26*z)*D,y=wrap(rnd(i+2)*(H+L)+t*(380+420*z)*D,H+L)-L,
   x=wrap(rnd(i+1)*W-y*.16,W),gr=g.createLinearGradient(x,y,x-L*.16,y+L);gr.addColorStop(0,rgba(col[0],0));gr.addColorStop(1,rgba(col[0],.1+.4*z));
   g.strokeStyle=gr;g.beginPath();g.moveTo(x,y);g.lineTo(x-L*.16,y+L);g.stroke()}}
 else if(fx==='code'){const cw=16*D,ch=17*D,G='0123456789ABCDEF<>=+*:;#$%&',hd=col[2];g.font=`bold ${14*D}px ui-monospace,Consolas,monospace`;
  g.textAlign='center';g.textBaseline='middle';for(let i=0,nc=Math.ceil(W/cw);i<nc;i++){if(rnd(i+3)<.3)continue;
   const sp=(55+120*rnd(i))*D,L=8+Math.floor(16*rnd(i+1)),P=H+L*ch,hy=wrap(rnd(i+2)*P+t*sp,P),x=i*cw+cw/2,st=Math.floor(t*(3+5*rnd(i+4)));
   for(let k=0;k<L;k++){const y=hy-k*ch;if(y<-ch||y>H+ch)continue;const q=Math.imul(i*73+k*31+1,2654435761)^Math.imul(st+k*7,40503);
    g.fillStyle=k?rgba(col[0],.75*Math.pow(1-k/L,1.4)):rgba(hd,.95);g.fillText(G[(q>>>3)%G.length],x,y)}}}
 else if(fx==='aurora'){g.globalCompositeOperation='lighter';const S=5*D;
  for(let b=0;b<3;b++){const c=b===1?col[1]:col[0],L=H*(.28+.08*b),gr=g.createLinearGradient(0,0,0,L);
   gr.addColorStop(0,rgba(c,0));gr.addColorStop(.15,rgba(c,.95));gr.addColorStop(.45,rgba(c,.32));gr.addColorStop(1,rgba(c,0));g.fillStyle=gr;
   for(let x=0;x<W;x+=S){const u=x/W,y=H*(.08+.08*b+.07*Math.sin(u*5.5*(1+b*.35)+t*.22*(1+b*.25)+b*2)+.025*Math.sin(u*19+t*.6+b)),
    a=Math.max(0,.55+.3*Math.sin(u*7+t*.4+b*1.3)+.2*Math.sin(u*23-t*.8+b))*(.7+.3*Math.sin(t*.3+b));
    if(a<.02)continue;g.globalAlpha=Math.min(1,a)*.8;g.fillRect(x,y,S+.5,L)}}
  g.globalAlpha=1;g.globalCompositeOperation='source-over'}
 else if(fx==='clovers'){const Q=Math.PI/2;
  for(let i=0,N=n(11000);i<N;i++){const z=.3+rnd(i)*.7,s=(9+11*z)*D,y=wrap(rnd(i+2)*(H+60*D)+t*(16+26*z)*D,H+60*D)-30*D,
   x=wrap(rnd(i+1)*W+Math.sin(t*(.4+.5*rnd(i+3))+i)*30*D*z+t*6*D,W),a=.3+.5*z;
   if(i%6===0){const tw=.5+.5*Math.sin(t*3+i);dot(x,y,s*1.6,col[1],.3*tw);g.fillStyle=rgba(col[1],a+.15);g.beginPath();g.arc(x,y,s*.5,0,6.2832);g.fill();
    g.strokeStyle=rgba(col[2],.35*a);g.lineWidth=1.2*D;g.beginPath();g.arc(x,y,s*.34,0,6.2832);g.stroke();
    if(tw>.85){g.fillStyle=rgba('#ffffff',(tw-.85)*5);g.fillRect(x-s*.5,y-s*.62-.6*D,s*.45,1.2*D);g.fillRect(x-s*.28-.6*D,y-s*.85,1.2*D,s*.45)}continue}
   g.save();g.translate(x,y);g.rotate(t*(.5+.8*rnd(i+4))*(i%2?1:-1)+i);g.scale(s,s);g.fillStyle=rgba(col[0],a);g.beginPath();
   for(let k=0;k<4;k++){const c=Math.cos(k*Q),sn=Math.sin(k*Q),P=(u,v)=>[u*c-v*sn,u*sn+v*c];
    for(const v of [.21,-.21]){const q=P(.52,v);E(q[0],q[1],.25,.25)}PG([[0,0],P(.5,-.46),P(.5,.46)])}
   PG([[-.04,0],[.04,0],[.3,.95],[.22,.97]]);
   g.fill();g.restore()}}
 else if(fx==='spooky'){dot(W*.84,H*.2,170*D,col[2],.14);g.fillStyle=rgba(col[2],.28);g.beginPath();g.arc(W*.84,H*.2,50*D,0,6.2832);g.fill();
  for(let i=0,N=Math.max(3,Math.round(area/150000));i<N;i++){const z=.4+rnd(i+50)*.6,r=(16+14*z)*D,y=H+2*r-wrap(rnd(i+52)*(H+4*r)+t*(8+8*z)*D,H+4*r),
   x=rnd(i+51)*W+Math.sin(t*.5+i*2.1)*20*D,fk=.75+.25*Math.sin(t*9+i*3)*Math.sin(t*5.3+i);
   dot(x,y,r*3,col[0],.22*fk);g.save();g.translate(x,y);g.scale(r,r);
   g.fillStyle=rgba(col[0],.75+.2*z);g.beginPath();E(-.42,0,.52,.8);E(.42,0,.52,.8);E(0,0,.56,.85);g.fill();
   g.fillStyle='rgba(76,140,60,.9)';g.fillRect(-.08,-1.02,.16,.3);
   g.fillStyle=rgba('#ffd54a',.85*fk);g.beginPath();PG([[-.45,-.12],[-.3,-.4],[-.15,-.12]]);PG([[.15,-.12],[.3,-.4],[.45,-.12]]);
   PG([[-.08,.06],[0,-.08],[.08,.06]]);PG([[-.55,.2],[.55,.2],[.4,.5],[.2,.38],[0,.55],[-.2,.38],[-.4,.5]]);g.fill();g.restore()}
  for(let i=0,N=Math.max(4,Math.round(area/60000));i<N;i++){const z=.35+rnd(i+60)*.65,w=(18+22*z)*D,dir=i%2?1:-1,
   x=wrap(rnd(i+61)*(W+200*D)+dir*t*(40+50*z)*D,W+200*D)-100*D,y=(.08+.5*rnd(i+62))*H+Math.sin(t*(.7+.5*rnd(i+63))+i)*25*D,
   f=Math.sin(t*(7+4*rnd(i+64))+i),R=[[.08,-.12],[.3,-.3],[.6,-.4],[1,-.22],[.82,-.02],[.74,.14],[.58,0],[.48,.2],[.32,.04],[.2,.18],[.08,.1]].map(p=>[p[0],p[1]+f*.55*p[0]]);
   g.save();g.translate(x,y);g.scale(w,w);g.beginPath();
   PG(R);PG(R.map(p=>[-p[0],p[1]]).reverse());E(0,.04,.13,.24);E(0,-.2,.1,.1);PG([[-.11,-.24],[-.08,-.42],[-.03,-.26]]);PG([[.03,-.26],[.08,-.42],[.11,-.24]]);
   g.lineJoin='round';g.lineWidth=.06;g.strokeStyle=rgba(col[2],.22);g.stroke();g.fillStyle='rgba(8,6,10,.94)';g.fill();g.restore()}}
 else if(fx==='harvest'){const M=[[0,-1],[.15,-.6],[.4,-.75],[.33,-.35],[.8,-.45],[.58,-.1],[.95,.15],[.48,.2],[.55,.5],[.12,.32],[.05,.35],[.05,.95]],
   ML=M.concat(M.slice(1).reverse().map(p=>[-p[0],p[1]]));
  for(let i=0,N=n(9000);i<N;i++){const z=.3+rnd(i)*.7,s=(8+10*z)*D,y=wrap(rnd(i+2)*(H+60*D)+t*(18+28*z)*D,H+60*D)-30*D,
   x=wrap(rnd(i+1)*W+Math.sin(t*(.5+.6*rnd(i+3))+i)*40*D*z+t*8*D,W),a=.35+.5*z;
   g.save();g.translate(x,y);g.rotate(t*(.7+1.1*rnd(i+4))*(i%2?1:-1)+i);g.scale(s,s);
   if(i%4===3){g.fillStyle=rgba('#c8894a',a+.1);g.beginPath();E(0,.15,.42,.55);g.fill();
    g.fillStyle=rgba('#6b4226',a+.15);g.beginPath();E(0,-.25,.52,.32);g.fill();g.fillRect(-.06,-.62,.12,.2)}
   else{g.fillStyle=rgba(i%3?col[0]:col[1],a);g.beginPath();PG(ML);g.fill()}
   g.restore()}
  const R=46*D,sp=1+.06*Math.sin(t*2.2);g.save();g.translate(90*D,H-100*D+Math.sin(t*1.6)*3*D);g.scale(R,R);
  for(let k=0;k<7;k++){const an=-Math.PI/2+(k-3)*.38*sp;g.fillStyle=rgba(k%2?col[1]:col[0],.95);g.beginPath();
   g.ellipse(Math.cos(an)*.9,-.1+Math.sin(an)*.9,.26,.6,an+Math.PI/2,0,6.2832);g.fill()}
  g.fillStyle='#7a4a2a';g.beginPath();E(0,.15,.55,.6);g.fill();g.fillStyle='#9a6238';g.beginPath();E(0,-.45,.25,.25);g.fill();
  g.fillStyle='#1a1a1a';g.beginPath();E(-.09,-.5,.05,.05);E(.09,-.5,.05,.05);g.fill();
  g.fillStyle='#f5a623';g.beginPath();PG([[-.07,-.38],[.07,-.38],[0,-.24]]);g.fill();g.fillStyle='#d7263d';g.beginPath();E(.07,-.22,.06,.12);g.fill();
  g.restore()}
 else if(fx==='fireworks'){g.globalCompositeOperation='lighter';const P=2.6;
  for(let j=0;j<5;j++){const tt=t+j*P/5,k=Math.floor(tt/P),p=tt/P-k,s=(k%97)*13+j*7,x0=(.12+.76*rnd(s+1))*W,y0=(.1+.35*rnd(s+2))*H,c=(k+j)%2?col[0]:col[1];
   if(p<.2){const q=p/.2;dot(x0,H-(H-y0)*(1-(1-q)*(1-q)),5*D,col[2],.7);continue}
   const e=(p-.2)/.8,f=Math.pow(1-e,1.6),ex=1-(1-e)*(1-e)*(1-e);
   for(let i=0;i<32;i++){const a=i/32*6.283+rnd(s+i+3)*.3,r=(60+55*rnd(s+i+40))*D*ex,x=x0+Math.cos(a)*r,y=y0+Math.sin(a)*r+38*D*e*e,cc=i%5?c:col[2];
    dot(x,y,6*D,cc,.85*f);g.fillStyle=rgba(cc,.95*f);g.fillRect(x-D,y-D,2*D,2*D)}}
  g.globalCompositeOperation='source-over'}
 else if(fx==='hearts'){for(let i=0,N=n(16000);i<N;i++){const z=.35+rnd(i)*.65,s=(6+12*z)*D,y=H+s-wrap(rnd(i+2)*(H+2*s)+t*(10+22*z)*D,H+2*s),
   x=rnd(i+1)*W+Math.sin(t*(.5+.5*rnd(i+3))+i*1.3)*18*D,c=i%3?col[0]:col[1];
   if(z>.85)dot(x,y,s*2.2,c,.25*z);g.fillStyle=rgba(c,.2+.45*z);g.beginPath();g.moveTo(x,y+s*.55);
   g.bezierCurveTo(x-s*1.1,y-s*.15,x-s*.45,y-s*.95,x,y-s*.35);g.bezierCurveTo(x+s*.45,y-s*.95,x+s*1.1,y-s*.15,x,y+s*.55);g.fill()}}
 else if(fx==='leaves'){for(let i=0,N=n(9000);i<N;i++){const z=.3+rnd(i)*.7,s=(5+9*z)*D,y=wrap(rnd(i+2)*(H+40*D)+t*(18+30*z)*D,H+40*D)-20*D,
   x=wrap(rnd(i+1)*W+Math.sin(t*(.5+.6*rnd(i+3))+i)*40*D*z+t*10*D,W),rt=t*(.8+1.2*rnd(i+4))+i,fl=.45+.55*Math.abs(Math.cos(t*(1+rnd(i+5))+i)),c=i%3?col[0]:col[1];
   g.save();g.translate(x,y);g.rotate(rt);g.scale(1,fl);g.fillStyle=rgba(c,.3+.5*z);g.beginPath();g.moveTo(-s,0);
   g.quadraticCurveTo(0,-s*.9,s,0);g.quadraticCurveTo(0,s*.9,-s,0);g.fill();g.restore()}}
 else if(fx==='embers'){g.globalCompositeOperation='lighter';for(let i=0,N=n(9000);i<N;i++){const z=.3+rnd(i)*.7,
   y=H+10*D-wrap(rnd(i+2)*(H+20*D)+t*(25+45*z)*D,H+20*D),x=rnd(i+1)*W+Math.sin(t*(.7+.8*rnd(i+3))+i*2.3)*(20+20*z)*D,
   fk=.6+.4*Math.sin(t*(6+6*rnd(i+4))+i),a=(.45+.55*z)*fk*(.35+.65*Math.min(1,Math.max(0,y/H))),c=i%4?col[0]:col[1],s=(1.5+1.5*z)*D;
   dot(x,y,(6+10*z)*D,c,.6*a);g.fillStyle=rgba(col[2],.9*a);g.fillRect(x-s/2,y-s/2,s,s)}g.globalCompositeOperation='source-over'}
 if(fx==='festive'){const P=220*D,sag=26*D,y0=14*D,LC=[col[0],col[1],'#4dabff','#3ddc84'];g.strokeStyle=rgba(col[2],.22);g.lineWidth=1.5*D;
  for(let j=0;j*P<W;j++){g.beginPath();for(let s=0;s<=16;s++){const u=s/16,x=j*P+u*P,y=y0+sag*Math.sin(Math.PI*u);s?g.lineTo(x,y):g.moveTo(x,y)}g.stroke()}
  for(let k=0,N=Math.ceil(W/(40*D));k<N;k++){const x=k*40*D+20*D,y=y0+sag*Math.sin(Math.PI*(x%P)/P)+7*D,
   tw=.55+.45*Math.sin(t*2.2+k*1.9)*Math.sin(t*.7+k*.3),c=LC[k%4];dot(x,y,16*D,c,.5*tw);
   g.fillStyle=rgba(c,.65+.35*tw);g.beginPath();E(x,y,4*D,5.6*D);g.fill();g.fillStyle=rgba(col[2],.35);g.fillRect(x-1.5*D,y-7.5*D,3*D,3*D)}}
 requestAnimationFrame(draw)}
requestAnimationFrame(draw);return()=>{on=false}}
"""


def fx_html(t, cls, style, wrap=True):
    """A canvas playing the theme's animated background (nothing if it has none). wrap=False when
    it goes inside something already marked <!--noswap-->."""
    if t.get("effect", "none") == "none":
        return ""
    h = (f'<script>if(!window.srFx){{{FX_JS};window.srFx=srFx}}</script>'
         f'<canvas class="{cls}" style="{style}"></canvas><script>(()=>{{const c=document.currentScript.previousElementSibling;'
         f'srFx(c,{json.dumps(t["effect"])},{json.dumps([t["accent"], t["accent2"], t["text"]])})}})()</script>')
    return f"<!--noswap-->{h}<!--/noswap-->" if wrap else h


def theme_page(html_text, t):
    """Put a theme on a finished hub page. Bits marked <!--noswap-->...<!--/noswap--> are left alone."""
    if t == DEFAULT_THEME:
        return html_text
    parts = re.split(r"(<!--noswap-->.*?<!--/noswap-->)", html_text, flags=re.S)
    pat = re.compile("#(" + "|".join(THEME_SWAP) + ")", re.I)
    for i, part in enumerate(parts):
        if not part.startswith("<!--noswap-->"):
            parts[i] = pat.sub(lambda m: t[THEME_SWAP[m.group(1).lower()]], part)
    extra = pattern_css(t, "body::before") + ".wrap{position:relative;z-index:1}"
    fx = ""
    if t.get("effect", "none") != "none":
        fx = fx_html(t, "sr-fx", "position:fixed;inset:0;width:100vw;height:100vh;pointer-events:none;z-index:0")
    if t["bg"] == "#000000":    # true black (OLED): no glows or coloured light anywhere
        extra += ("body{background:var(--bg)!important}.stat::after{display:none}.stat{background:var(--s1)!important}"
                  ".logo,.tab.on,.btn.p,.btn.p:hover,.row:hover,.th-card.on{box-shadow:none!important}"
                  ".th-hero{background:var(--s1)!important}")
    if t["corners"] == "sharp":
        extra += ".row,.card,.stat,.tab,.btn,.empty,.tile,.pill,.wn-card,.wn-side,.ac-row,.ac-chip,input{border-radius:5px!important}"
    elif t["corners"] == "round":
        extra += ".row,.card,.stat,.empty,.wn-card,.wn-side,.ac-row{border-radius:28px!important}.btn{border-radius:99px!important}"
    out = "".join(parts).replace("</head>", f"<style>{extra}</style></head>", 1)
    return out.replace("</body>", fx + "</body>", 1) if fx else out


def theme_preview_html(t, h=150):
    """A little picture of SaveRelay in this theme: header, a few saves and a button."""
    rad = {"sharp": 3, "normal": 9, "round": 16}[t["corners"]]
    pat = pattern_css(t, ".pv-pat::before").replace("position:fixed", "position:absolute")
    rows = "".join(
        f'<div style="display:flex;align-items:center;gap:8px;background:{t["surface"]};border:1px solid {t["border"]};'
        f'border-radius:{rad}px;padding:6px 8px;{"outline:2px solid " + t["accent"] + ";" if i == 0 else ""}">'
        f'<span style="width:18px;height:18px;border-radius:{max(2, rad // 2)}px;background:{c}"></span>'
        f'<span style="flex:1;height:6px;border-radius:3px;background:{t["text"]};opacity:.85"></span>'
        f'<span style="width:26px;height:5px;border-radius:3px;background:{t["muted"]}"></span></div>'
        for i, c in enumerate([t["accent"], t["accent2"], t["surface2"]]))
    return (f'<!--noswap--><div class="pv-pat" style="position:relative;overflow:hidden;height:{h}px;background:{t["bg"]};'
            f'border-radius:{rad + 4}px;padding:10px;display:flex;flex-direction:column;gap:6px">'
            f'<style>{pat}</style>'
            + fx_html(t, "pv-fx", "position:absolute;inset:0;width:100%;height:100%;pointer-events:none", wrap=False) +
            f'<div style="position:relative;display:flex;align-items:center;gap:6px;margin-bottom:2px">'
            f'<span style="width:14px;height:14px;border-radius:4px;background:{t["accent"]}"></span>'
            f'<span style="width:60px;height:7px;border-radius:3px;background:{t["text"]}"></span>'
            f'<span style="margin-left:auto;width:34px;height:12px;border-radius:99px;background:{t["accent"]}"></span></div>'
            f'<div style="position:relative;display:flex;flex-direction:column;gap:5px">{rows}</div></div><!--/noswap-->')


THEMES_CSS = """
.th-hero{display:flex;gap:18px;align-items:center;flex-wrap:wrap;margin:4px 0 6px}
.th-hero h2{margin:0;font-size:30px}.th-hero p{margin:4px 0 0;color:var(--m)}
.th-hero .btn{margin-left:auto}
.th-tabs{display:flex;gap:4px;flex-wrap:wrap;margin:16px 0 20px;padding:5px;background:var(--s1);border:1px solid var(--b);border-radius:99px;width:fit-content;max-width:100%}
.th-tabs button{background:none;border:0;color:var(--m);font:inherit;font-weight:600;font-size:14px;padding:8px 16px;border-radius:99px;cursor:pointer;transition:background .15s,color .15s}
.th-tabs button:hover{color:var(--t)}.th-tabs button.on{background:#5b8cff;color:#fff}
.th-tabs i{font-style:normal;opacity:.6;margin-left:5px;font-size:12px}
.th-pane{animation:rise .35s var(--ease) both}
.th-sub{color:var(--m);margin:0 0 16px}
.th-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:14px}
.th-card{background:var(--s1);border:1px solid var(--b);border-radius:18px;padding:10px;display:flex;flex-direction:column;gap:8px;
  transition:transform .18s var(--ease),border-color .18s}
.th-card:hover{transform:translateY(-2px);border-color:#5b8cff66}
.th-card.on{border-color:#5b8cff;box-shadow:0 0 0 2px #5b8cff55}
.th-pick{margin:0}
.th-pv{all:unset;display:block;width:100%;cursor:pointer;position:relative;border-radius:14px}
.th-pv::after{content:"Use on this PC";position:absolute;left:50%;top:50%;transform:translate(-50%,-50%) scale(.92);opacity:0;
  background:#000b;color:#fff;font-weight:700;font-size:13px;padding:7px 14px;border-radius:99px;transition:all .18s;pointer-events:none;white-space:nowrap}
.th-pv:hover::after,.th-pv:focus-visible::after{opacity:1;transform:translate(-50%,-50%)}
.th-card.on .th-pv::after{content:"In use"}
.th-row{display:flex;align-items:center;gap:6px;padding:0 4px}.th-txt{flex:1;min-width:0}
.th-name{font-weight:700;display:flex;gap:8px;align-items:center;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.th-by{color:var(--m);font-size:13px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.th-mini{display:flex;gap:2px;opacity:0;transition:opacity .15s}.th-card:hover .th-mini,.th-card:focus-within .th-mini{opacity:1}
.th-mini form{margin:0}
.th-ic{all:unset;cursor:pointer;width:30px;height:30px;border-radius:9px;display:grid;place-items:center;color:var(--m)}
.th-ic:hover,.th-ic:focus-visible{background:var(--s2);color:var(--t)}.th-ic svg{width:16px;height:16px}
.th-badge{font-size:10px;font-weight:700;letter-spacing:.06em;padding:2px 7px;border-radius:99px;background:#34d39926;color:#34d399;flex:none}
.th-import{display:flex;gap:8px;flex-wrap:wrap;margin:0 0 18px}
.th-import input{background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:10px 13px;color:var(--t);font:inherit;width:280px}
button.btn{color:var(--t);font:inherit;font-weight:600;font-size:14px}button.btn.p{color:#fff}
.th-note{background:var(--s1);border:1px solid var(--b);border-radius:14px;padding:12px 16px;margin:0 0 16px}
.th-sec{font-size:20px;margin:0 0 6px}
"""


# Picking a theme reloads the page in its colours; this keeps you at the same spot on it.
THEMES_JS = """(()=>{try{const y=sessionStorage.getItem('sr_th_y');if(y!==null){sessionStorage.removeItem('sr_th_y');
scrollTo(0,+y);requestAnimationFrame(()=>scrollTo(0,+y))}}catch(e){}
for(const f of document.querySelectorAll('form'))f.addEventListener('submit',()=>{try{sessionStorage.setItem('sr_th_y',scrollY)}catch(e){}});
// one section at a time: the tab you were on, else the one with the theme in use
const tabs=[...document.querySelectorAll('.th-tabs button')],panes=[...document.querySelectorAll('.th-pane')],has=k=>tabs.some(b=>b.dataset.t===k);
function show(k){tabs.forEach(b=>b.classList.toggle('on',b.dataset.t===k));panes.forEach(p=>p.hidden=p.dataset.p!==k);try{sessionStorage.setItem('sr_th_tab',k)}catch(e){}}
tabs.forEach(b=>b.onclick=()=>{show(b.dataset.t);history.replaceState(null,'','#'+b.dataset.t)});
let k=({seasons:'season'})[location.hash.slice(1)]||location.hash.slice(1);
if(!has(k))try{k=sessionStorage.getItem('sr_th_tab')}catch(e){}
if(!has(k)){const on=document.querySelector('.th-pane .th-card.on');k=on?on.closest('.th-pane').dataset.p:'builtin'}
show(k)})()"""


TH_ICONS = {
    "remix": '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 20h9"/><path d="M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4z"/></svg>',
    "copy": '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="9" y="9" width="12" height="12" rx="2"/><path d="M5 15H4a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1h10a1 1 0 0 1 1 1v1"/></svg>',
    "done": '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5l4.5 4.5L19 7.5"/></svg>',
    "delete": '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3"/></svg>',
}


def render_themes(addr, notice=""):
    cur = pc_theme()
    sections = {"builtin": [], "season": [], "gallery": [], "mine": []}
    for src, t in all_themes():
        code = theme_code(t)
        on = t == cur
        # click a theme to use it; remix, copy (and delete, for yours) wait quietly until you point at it
        mini = (f'<a class="th-ic" href="/themes/make?code={code}" title="Remix">{TH_ICONS["remix"]}</a>'
                f'<button class="th-ic" title="Copy code" onclick="navigator.clipboard.writeText(\'{code}\');'
                f'this.innerHTML=this.dataset.ok;this.title=\'Copied!\'" data-ok=\'{TH_ICONS["done"]}\'>{TH_ICONS["copy"]}</button>')
        if src == "mine":
            mini += (f'<form method="post" action="/themes/delete" onsubmit="return confirm(\'Delete this theme?\')">'
                     f'<input type="hidden" name="name" value="{html.escape(t["name"])}">'
                     f'<button class="th-ic" title="Delete">{TH_ICONS["delete"]}</button></form>')
        by = ("Right now: " if t["name"] == AUTO_THEME else "by ") + t["author"]
        sections[src].append(
            f'<div class="th-card{" on" if on else ""}"><form class="th-pick" method="post" action="/themes/use">'
            f'<input type="hidden" name="code" value="{code}"><button class="th-pv" title="Use on this PC">{theme_preview_html(t, 130)}</button></form>'
            f'<div class="th-row"><div class="th-txt"><div class="th-name">{html.escape(t["name"])}'
            f'{"<span class=th-badge>IN USE</span>" if on else ""}</div><div class="th-by">{html.escape(by)}</div></div>'
            f'<div class="th-mini">{mini}</div></div></div>')
    hero = ('<div class="th-hero"><div><h2>Themes</h2><p>Click a theme to use it on this PC. The Wii U and Thor pick their own on '
            'their Themes screens.</p></div><a class="btn p" href="/themes/make" style="font-size:15px;padding:11px 18px">Make your own</a></div>')
    note = f'<div class="th-note">{html.escape(notice)}</div>' if notice else ""
    gal = "".join(sections["gallery"]) or ('<div class="empty" style="grid-column:1/-1">No community themes yet. '
                                           'Make one and press "Submit to gallery" to be the first!</div>')
    mine = "".join(sections["mine"]) or ('<div class="empty" style="grid-column:1/-1">Themes you make or paste in show up here, '
                                         'and on your Wii U and Thor too.</div>')
    tabs = [("builtin", "Built in", len(sections["builtin"])), ("season", "Seasons &amp; holidays", len(sections["season"])),
            ("gallery", "Community", len(sections["gallery"])), ("mine", "My themes", len(sections["mine"])), ("pictures", "Picture", 0)]
    bar = '<div class="th-tabs">' + "".join(
        f'<button type="button" data-t="{k}">{label}{f"<i>{n}</i>" if n else ""}</button>' for k, label, n in tabs) + "</div>"
    pane = lambda k, inner: f'<section class="th-pane" data-p="{k}">{inner}</section>'
    body = (f"<style>{THEMES_CSS}</style>{hero}{note}{bar}"
            + pane("builtin", f'<div class="th-grid">{"".join(sections["builtin"])}</div>')
            + pane("season", '<p class="th-sub">Pick <b>Seasons &amp; holidays</b> and SaveRelay dresses up by itself: lights and snow '
                             'at Christmas, fireworks at New Year, hearts, clovers, bats and jack-o\'-lanterns on their days, '
                             'and the season the rest of the year.</p>'
                             f'<div class="th-grid">{"".join(sections["season"])}</div>')
            + pane("gallery", f'<p class="th-sub">Shared by SaveRelay players.</p><div class="th-grid">{gal}</div>')
            + pane("mine", '<form class="th-import" method="post" action="/themes/save"><input name="code" '
                           'placeholder="Paste a theme code (SR1-...)" required><button class="btn" style="cursor:pointer">Add</button></form>'
                           f'<div class="th-grid">{mine}</div>')
            + pane("pictures", render_backgrounds())
            + f"<script>{THEMES_JS}</script>")
    return page("Themes - SaveRelay Hub", body, addr)


MAKER_CSS = """
.mk{display:grid;grid-template-columns:360px 1fr;gap:22px;align-items:start}
.mk-panel{background:var(--s1);border:1px solid var(--b);border-radius:20px;padding:20px;position:sticky;top:16px}
.mk-panel h3{margin:18px 0 8px;font-size:13px;letter-spacing:.1em;color:var(--m)}.mk-panel h3:first-child{margin-top:0}
.mk-row{display:flex;align-items:center;gap:12px;margin:6px 0}
.mk-row label{flex:1}
.mk-row input[type=color]{width:46px;height:34px;border:1px solid var(--b);border-radius:10px;background:none;padding:2px;cursor:pointer}
.mk-in{width:100%;background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:10px 12px;color:var(--t);font:inherit;margin:4px 0}
.mk-opts{display:flex;gap:6px;flex-wrap:wrap}
.mk-opt{background:var(--s2);border:1px solid var(--b);color:var(--m);border-radius:99px;padding:6px 12px;font:inherit;font-size:13px;cursor:pointer}
.mk-opt.on{background:#5b8cff;border-color:#5b8cff;color:#fff}
.mk-btns{display:flex;flex-direction:column;gap:8px;margin-top:18px}
.mk-btns .btn{text-align:center;cursor:pointer;font:inherit;font-weight:600;color:var(--t)}.mk-btns .btn.p{color:#fff}
.mk-warn{color:#fbbf24;font-size:13px;min-height:18px;margin-top:6px}
.mk-stage{display:flex;flex-direction:column;gap:18px}
.mk-cap{font-size:12px;letter-spacing:.1em;color:var(--m);margin:0 0 6px}
details summary{cursor:pointer;color:var(--m);font-size:14px;margin-top:10px}
@media (max-width:900px){.mk{grid-template-columns:1fr}.mk-panel{position:static}}
"""

# The previews are plain HTML drawn with CSS variables, so they change as you pick colours.
MAKER_PREVIEWS = """<!--noswap--><div class="mk-stage" id="stage">
<div><p class="mk-cap">PC APP</p>
<div class="pv pc"><div class="pv-bg"><canvas class="pv-fx"></canvas></div><div class="pv-in">
 <div class="pv-head"><span class="pv-logo"></span><b>SaveRelay</b><span class="pv-dim">Hub</span>
  <span class="pv-tab on">Saves</span><span class="pv-tab">Play time</span><span class="pv-tab">Activity</span><span class="pv-pill"><i></i>Running</span></div>
 <div class="pv-stats"><div><b>24</b><span>games backed up</span></div><div><b>3</b><span>devices</span></div><div><b>118</b><span>versions</span></div></div>
 <div class="pv-list"><div class="pv-row sel"><span class="pv-tile a"></span><div><b>Super Kart Racing</b><span>v7 &middot; 2 h ago from Wii U</span></div><span class="pv-chip">Wii U</span></div>
 <div class="pv-row"><span class="pv-tile b"></span><div><b>Hero Quest HD</b><span>v3 &middot; yesterday from Thor</span></div><span class="pv-chip">Wii U</span></div>
 <div class="pv-row"><span class="pv-tile c"></span><div><b>Space Shooter 2</b><span>v1 &middot; 3 days ago from Xbox 360</span></div><span class="pv-chip">Xbox 360</span></div></div>
 <div style="display:flex;gap:8px;margin-top:10px"><span class="pv-btn p">Update now</span><span class="pv-btn">History</span></div>
</div></div></div>
<div style="display:grid;grid-template-columns:1.6fr 1fr;gap:18px">
<div><p class="mk-cap">WII U</p><div class="pv tv"><div class="pv-bg"><canvas class="pv-fx"></canvas></div><div class="pv-in">
 <div class="pv-head"><span class="pv-logo"></span><b>SaveRelay</b><span class="pv-dim">for Wii U</span><span class="pv-pill"><i></i>Hub connected</span></div>
 <div style="display:grid;grid-template-columns:1.2fr 1fr;gap:10px">
  <div class="pv-list"><div class="pv-row sel"><span class="pv-tile a"></span><div><b>Super Kart Racing</b><span>In sync</span></div></div>
  <div class="pv-row"><span class="pv-tile b"></span><div><b>Hero Quest HD</b><span>Newer on hub</span></div></div>
  <div class="pv-row"><span class="pv-tile c"></span><div><b>Puzzle Land</b><span>Not on hub</span></div></div></div>
  <div class="pv-panel"><span class="pv-tile a big"></span><b>Super Kart Racing</b><span>Saved 2 h ago</span><span class="pv-btn p" style="margin-top:auto">A&nbsp; Sync</span></div>
 </div></div></div></div>
<div><p class="mk-cap">AYN THOR</p><div class="pv thor"><div class="pv-bg"><canvas class="pv-fx"></canvas></div><div class="pv-in">
 <div class="pv-head"><span class="pv-logo"></span><b>SaveRelay</b></div>
 <div class="pv-panel" style="min-height:70px"><span class="pv-tile a"></span><b>Super Kart Racing</b><span>v7 from Wii U</span></div>
 <div class="pv-split"></div>
 <div class="pv-list"><div class="pv-row sel"><span class="pv-tile a"></span><div><b>Super Kart</b><span>In sync</span></div></div>
 <div class="pv-row"><span class="pv-tile b"></span><div><b>Hero Quest</b><span>Newer</span></div></div></div>
 <div style="display:flex;gap:6px;margin-top:8px"><span class="pv-btn p">Play</span><span class="pv-btn">Upload</span></div>
</div></div></div></div></div>
<style>
.pv{position:relative;overflow:hidden;border-radius:calc(var(--r) + 6px);background:var(--bg);color:var(--text);border:1px solid #ffffff14;
  box-shadow:0 20px 50px #0007;font-size:13px}
.pv.tv{aspect-ratio:16/9}.pv.thor{aspect-ratio:9/14}
.pv-bg{position:absolute;inset:0;background:radial-gradient(500px 240px at 10% -10%,color-mix(in srgb,var(--accent) 22%,transparent),transparent 60%)}
.pv-bg::before{content:"";position:absolute;inset:0;background-image:var(--pat);background-size:var(--patsize);background-position:var(--patpos)}
.pv-fx{position:absolute;inset:0;width:100%;height:100%}
.pv-in{position:relative;padding:16px;display:flex;flex-direction:column;gap:10px;height:100%;box-sizing:border-box}
.pv-head{display:flex;align-items:center;gap:8px}.pv-head b{font-size:16px}
.pv-logo{width:22px;height:22px;border-radius:calc(var(--r) * .5);background:linear-gradient(135deg,var(--accent),var(--accent2))}
.pv-dim{color:var(--faint)}
.pv-tab{padding:4px 10px;border-radius:99px;background:var(--surface);border:1px solid var(--border);color:var(--muted);font-size:12px}
.pv-tab.on{background:var(--accent);border-color:var(--accent);color:#fff}
.pv-tab:first-of-type{margin-left:10px}
.pv-pill{margin-left:auto;display:flex;gap:6px;align-items:center;background:var(--surface);border:1px solid var(--border);border-radius:99px;padding:4px 10px;font-size:12px}
.pv-pill i{width:7px;height:7px;border-radius:50%;background:var(--accent2)}
.pv-stats{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
.pv-stats div{background:var(--surface);border:1px solid var(--border);border-radius:var(--r);padding:10px}
.pv-stats b{display:block;font-size:20px}.pv-stats span,.pv-row span,.pv-panel span{color:var(--muted);font-size:11px}
.pv-list{display:flex;flex-direction:column;gap:6px}
.pv-row{display:flex;align-items:center;gap:10px;background:var(--surface);border:1px solid var(--border);border-radius:var(--r);padding:8px 10px}
.pv-row div{flex:1;display:flex;flex-direction:column;min-width:0}.pv-row b{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.pv-row.sel{border-color:var(--accent);box-shadow:0 0 0 1px var(--accent);background:var(--surface2)}
.pv-tile{width:28px;height:28px;border-radius:calc(var(--r) * .6);flex:none}
.pv-tile.a{background:linear-gradient(135deg,var(--accent),color-mix(in srgb,var(--accent) 50%,#000))}
.pv-tile.b{background:linear-gradient(135deg,var(--accent2),color-mix(in srgb,var(--accent2) 50%,#000))}
.pv-tile.c{background:var(--surface2);border:1px solid var(--border)}
.pv-tile.big{width:54px;height:54px}
.pv-chip{margin-left:auto;font-size:11px;color:var(--accent2)!important;background:color-mix(in srgb,var(--accent2) 15%,transparent);padding:3px 8px;border-radius:99px}
.pv-panel{background:var(--surface);border:1px solid var(--border);border-radius:var(--r);padding:12px;display:flex;flex-direction:column;gap:6px}
.pv-btn{background:var(--surface2);border:1px solid var(--border);border-radius:calc(var(--r) * .8);padding:6px 12px;font-weight:600;font-size:12px;text-align:center}
.pv-btn.p{background:var(--accent);border-color:var(--accent);color:#fff}
.pv-split{height:2px;background:#000;margin:0 -16px;opacity:.6}
</style><!--/noswap-->"""

MAKER_JS = r"""
const K=['bg','surface','surface2','border','text','muted','faint','accent','accent2'];
const AUTO=['surface2','border','muted','faint'];
let th=Object.assign({},START),touched=new Set(START.custom||[]);
const $=s=>document.querySelector(s);
const rgb=h=>[1,3,5].map(i=>parseInt(h.slice(i,i+2),16));
const hex=a=>'#'+a.map(x=>Math.max(0,Math.min(255,Math.round(x))).toString(16).padStart(2,'0')).join('');
const mix=(a,b,t)=>hex(rgb(a).map((x,i)=>x+(rgb(b)[i]-x)*t));
const lum=h=>{const c=rgb(h).map(v=>{v/=255;return v<=.03928?v/12.92:Math.pow((v+.055)/1.055,2.4)});return .2126*c[0]+.7152*c[1]+.0722*c[2]};
const contrast=(a,b)=>{const x=lum(a),y=lum(b);return (Math.max(x,y)+.05)/(Math.min(x,y)+.05)};
function derive(){if(!touched.has('surface2'))th.surface2=mix(th.surface,th.text,.06);if(!touched.has('border'))th.border=mix(th.surface,th.text,.12);
 if(!touched.has('muted'))th.muted=mix(th.text,th.bg,.42);if(!touched.has('faint'))th.faint=mix(th.text,th.bg,.65)}
function pat(){const c=th.accent+(th.pattern==='stars'?'33':'1c'),p=th.pattern;
 if(p==='dots')return[`radial-gradient(${c} 1.2px,transparent 1.8px)`,'22px 22px','0 0'];
 if(p==='grid')return[`linear-gradient(${c} 1px,transparent 1px),linear-gradient(90deg,${c} 1px,transparent 1px)`,'34px 34px','0 0'];
 if(p==='scanlines')return[`repeating-linear-gradient(0deg,${c} 0 1px,transparent 1px 4px)`,'auto','0 0'];
 if(p==='diagonal')return[`repeating-linear-gradient(45deg,${c} 0 2px,transparent 2px 16px)`,'auto','0 0'];
 if(p==='stars')return[`radial-gradient(${c} 1px,transparent 1.6px),radial-gradient(${c} 1.5px,transparent 2px),radial-gradient(${th.accent2}40 1px,transparent 1.6px)`,'90px 110px,170px 150px,230px 210px','0 0,40px 60px,120px 30px'];
 return['none','auto','0 0']}
function paint(){derive();const st=$('#stage');for(const k of K){st.style.setProperty('--'+k,th[k]);const i=$('#c-'+k);if(i&&i.value!==th[k])i.value=th[k]}
 const [p,s,o]=pat();st.style.setProperty('--pat',p);st.style.setProperty('--patsize',s);st.style.setProperty('--patpos',o);
 st.style.setProperty('--r',{sharp:'4px',normal:'12px',round:'20px'}[th.corners]);
 for(const b of document.querySelectorAll('.mk-opt'))b.classList.toggle('on',th[b.dataset.k]===b.dataset.v);
 const w=[];if(contrast(th.text,th.surface)<4.5)w.push('Text may be hard to read on the cards.');
 if(contrast(th.accent,'#ffffff')<2.2)w.push('White text on the accent colour may be hard to read.');$('#warn').textContent=w.join(' ');
 $('#code').value=code();fxPlay()}
function ascii(s,n){return(s||'').replace(/[^\x20-\x7e]/g,'').trim().slice(0,n)}
const PATS=['none','dots','grid','scanlines','stars','diagonal'],CORN=['sharp','normal','round'],FXS=EFFECTS;
let fxStop=[],fxKey='';
function fxPlay(){const k=[th.effect,th.accent,th.accent2,th.text].join();if(k===fxKey)return;fxKey=k;fxStop.forEach(f=>f());
 fxStop=[...document.querySelectorAll('.pv-fx')].map(c=>srFx(c,th.effect,[th.accent,th.accent2,th.text]))}
function code(){th.name=ascii($('#name').value,24)||'My theme';th.author=ascii($('#author').value,20)||'someone';
 let b='';for(const k of K)for(const v of rgb(th[k]))b+=String.fromCharCode(v);
 b+=String.fromCharCode(PATS.indexOf(th.pattern)*3+CORN.indexOf(th.corners))+th.name+'\0'+th.author;
 if(th.effect&&th.effect!=='none')b+='\0'+String.fromCharCode(FXS.indexOf(th.effect));
 return 'SR1-'+btoa(b).replace(/\+/g,'-').replace(/\//g,'_').replace(/=+$/,'')}
for(const k of K){const i=$('#c-'+k);if(i)i.oninput=()=>{th[k]=i.value;if(AUTO.includes(k))touched.add(k);paint()}}
for(const b of document.querySelectorAll('.mk-opt'))b.onclick=()=>{th[b.dataset.k]=b.dataset.v;paint()};
$('#name').oninput=paint;$('#author').oninput=paint;
$('#reset').onclick=()=>{touched.clear();paint()};
const A=['Neon','Cosmic','Velvet','Midnight','Pixel','Turbo','Frosty','Lava','Lunar','Electric','Retro','Hyper','Dusty','Candy','Shadow','Golden','Arctic','Jungle'];
const B=['Arcade','Drive','Lagoon','Circuit','Dream','Garden','Orbit','Rush','Haze','Glow','Station','Valley','Wave','Night','Fizz','Comet','Bay','Byte'];
const hsl=(h,s,l)=>{s/=100;l/=100;const f=n=>{const k=(n+h/30)%12,a=s*Math.min(l,1-l);return l-a*Math.max(-1,Math.min(k-3,9-k,1))};return hex([f(0),f(8),f(4)].map(x=>x*255))};
$('#surprise').onclick=()=>{const r=n=>Math.floor(Math.random()*n),h=r(360),h2=(h+60+r(240))%360,light=Math.random()<.15;
 Object.assign(th,light?{bg:hsl(h,30,94),surface:hsl(h,40,99),text:hsl(h,25,12)}:{bg:hsl(h,35,4+r(4)),surface:hsl(h,30,9+r(4)),text:hsl(h,30,94)});
 th.accent=hsl(h2,75+r(25),light?45:55+r(12));th.accent2=hsl((h2+90+r(180))%360,70+r(30),light?40:58+r(10));
 th.pattern=['none','dots','grid','scanlines','stars','diagonal'][r(6)];th.corners=['sharp','normal','round'][r(3)];
 th.effect=Math.random()<.5?'none':FXS[1+r(FXS.length-1)];
 touched.clear();$('#name').value=A[r(A.length)]+' '+B[r(B.length)];paint()};
$('#copy').onclick=e=>{navigator.clipboard.writeText(code());e.target.textContent='Copied!';setTimeout(()=>e.target.textContent='Copy theme code',1500)};
$('#submit').onclick=()=>{const c=code();window.open(SUBMIT+'&title='+encodeURIComponent('Theme: '+th.name)+'&code='+encodeURIComponent(c),'_blank')};
for(const f of document.querySelectorAll('form.mk-send'))f.onsubmit=()=>{f.querySelector('input[name=code]').value=code()};
paint();
"""


# ============================================================ background pictures
# Your own picture behind SaveRelay, under the theme's animated background. Pictures live on the
# hub (saverelay_data/backgrounds/<id>.<ext>); each device picks one, and how much it's dimmed
# (CONFIG["backgrounds"][device] = {"pic": id, "dim": 0..85}). The PC app shows the file itself.
# The Wii U can't open JPEG or PNG, so the hub page's own browser also makes a 1280x720 copy of
# each picture as plain RGB (<id>.wiiu), which the Wii U downloads once and keeps on its SD card.
# The Thor picks pictures from its own gallery instead.

BG_TYPES = {b"\x89PNG": "png", b"\xff\xd8\xff": "jpg", b"GIF8": "gif", b"RIFF": "webp"}
BG_MIME = {"png": "image/png", "jpg": "image/jpeg", "gif": "image/gif", "webp": "image/webp"}
BG_MAX = 25 * 1024 * 1024
BG_WIIU_W, BG_WIIU_H = 1280, 720
BG_ID_RE = re.compile(r"^[0-9a-f]{12}$")
BG_DIM_DEFAULT = 40


def bg_dir():
    return os.path.join(DATA_DIR, "backgrounds")


def bg_type(data):
    for magic, ext in BG_TYPES.items():
        if data.startswith(magic) and (ext != "webp" or data[8:12] == b"WEBP"):
            return ext
    return None


def bg_pictures():
    """Every picture on the hub, newest first: [(id, ext, has_wiiu_copy)]."""
    try:
        names = os.listdir(bg_dir())
    except OSError:
        return []
    out = []
    for n in names:
        pid, _, ext = n.partition(".")
        if BG_ID_RE.match(pid) and ext in BG_MIME:
            out.append((os.path.getmtime(os.path.join(bg_dir(), n)), pid, ext, (pid + ".wiiu") in names))
    return [(pid, ext, w) for _, pid, ext, w in sorted(out, reverse=True)]


def bg_file(pid):
    for p, ext, _ in bg_pictures():
        if p == pid:
            return os.path.join(bg_dir(), f"{pid}.{ext}"), ext
    return None, None


def bg_add(data):
    """Keep a picture someone uploaded. Returns its id."""
    ext = bg_type(data or b"")
    if not ext:
        raise ValueError("that isn't a picture SaveRelay can use (PNG, JPEG, GIF or WebP)")
    pid = hashlib.sha1(data).hexdigest()[:12]
    os.makedirs(bg_dir(), exist_ok=True)
    path = os.path.join(bg_dir(), f"{pid}.{ext}")
    if not os.path.exists(path):
        with open(path + ".tmp", "wb") as f:
            f.write(data)
        os.replace(path + ".tmp", path)
    return pid


def bg_add_wiiu(pid, rgb):
    """The Wii U copy of a picture: exactly 1280x720 pixels of RGB, made by the hub page."""
    if not bg_file(pid)[0] or len(rgb or b"") != BG_WIIU_W * BG_WIIU_H * 3:
        raise ValueError("bad Wii U picture")
    path = os.path.join(bg_dir(), pid + ".wiiu")
    with open(path + ".tmp", "wb") as f:
        f.write(rgb)
    os.replace(path + ".tmp", path)


def bg_delete(pid):
    with lock:
        for n in (f"{pid}.{e}" for e in list(BG_MIME) + ["wiiu"]):
            try:
                os.remove(os.path.join(bg_dir(), n))
            except OSError:
                pass
        chosen = CONFIG.get("backgrounds") or {}
        for dev in [d for d, v in chosen.items() if v.get("pic") == pid]:
            chosen.pop(dev)
        save_config()


def bg_choice(dev):
    """(picture id or None, dim) for a device ("pc" is the PC app)."""
    c = (CONFIG.get("backgrounds") or {}).get(dev) or {}
    pid = c.get("pic")
    dim = c.get("dim", BG_DIM_DEFAULT)
    dim = max(0, min(85, int(dim))) if isinstance(dim, (int, float)) else BG_DIM_DEFAULT
    return (pid if pid and bg_file(pid)[0] else None), dim


def bg_set(dev, pid=None, dim=None):
    with lock:
        chosen = CONFIG.setdefault("backgrounds", {})
        old_pid, old_dim = bg_choice(dev)
        pid = old_pid if pid is None else (pid or None)
        dim = old_dim if dim is None else max(0, min(85, int(dim)))
        if pid:
            chosen[dev] = {"pic": pid, "dim": dim}
        else:
            chosen.pop(dev, None)
        save_config()


def bg_wiiu_reply(dev, have=""):
    """What a Wii U gets from /api/background: NONE, SAME, or a header line and the pixels."""
    pid, dim = bg_choice(dev)
    path = os.path.join(bg_dir(), f"{pid}.wiiu") if pid else None
    if not path or not os.path.exists(path):
        return b"NONE\n"
    tag = f"{pid}-{dim}"
    if have == tag:
        return b"SAME\n"
    with open(path, "rb") as f:
        return f"BG {tag} {dim} {BG_WIIU_W} {BG_WIIU_H}\n".encode() + f.read()


def bg_targets():
    """Who can have a picture from this page: the PC app, then each Wii U (newest first)."""
    out = [("pc", "This PC")]
    for name, info in sorted(load_devices().items(), key=lambda kv: -kv[1].get("seen", 0)):
        if "wiiu" in info.get("platforms", []) and name != PC_CEMU:
            out.append((name, info.get("label") or name))
    return out


def pc_background_html(t):
    """The PC app's picture, behind everything on every hub page (tinted in the theme's background colour)."""
    pid, dim = bg_choice("pc")
    if not pid:
        return ""
    return (f'<!--noswap--><div style="position:fixed;inset:0;z-index:0;pointer-events:none;'
            f'background:url(/backgrounds/{pid}) center/cover no-repeat"></div>'
            f'<div style="position:fixed;inset:0;z-index:0;pointer-events:none;background:{t["bg"]};opacity:{dim / 100:.2f}"></div>'
            f'<style>.wrap{{position:relative;z-index:1}}</style><!--/noswap-->')


BG_CSS = """
.bg-devs{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:14px;margin-bottom:16px}
.bg-dev{background:var(--s1);border:1px solid var(--b);border-radius:18px;padding:12px;display:flex;gap:14px;align-items:center}
.bg-thumb{width:128px;height:72px;border-radius:10px;background:var(--s2) center/cover no-repeat;flex:none;border:1px solid var(--b);
  display:flex;align-items:center;justify-content:center;color:var(--m);font-size:12px}
.bg-dev form{margin:0}.bg-dev label{display:flex;align-items:center;gap:8px;color:var(--m);font-size:13px;margin:6px 0}
.bg-dev input[type=range]{width:120px;accent-color:#5b8cff}
.bg-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(240px,1fr));gap:16px}
.bg-card{background:var(--s1);border:1px solid var(--b);border-radius:18px;padding:12px;display:flex;flex-direction:column;gap:10px;
  animation:rise .45s var(--ease) both}
.bg-card .bg-thumb{width:100%;height:auto;aspect-ratio:16/9}
.bg-add{border:2px dashed var(--b);border-radius:18px;display:flex;flex-direction:column;align-items:center;justify-content:center;
  gap:8px;min-height:180px;cursor:pointer;color:var(--m);text-align:center;padding:12px}
.bg-add:hover{border-color:#5b8cff;color:var(--t)}
"""

# Adding a picture: send the file, then make the Wii U copy in this browser and send that too.
# Pictures whose Wii U copy is missing (data-need) get one when the page opens.
BG_JS = """(()=>{const W=1280,H=720,st=document.getElementById('bg-status');
async function wiiu(id,src){const im=await createImageBitmap(src instanceof Blob?src:await (await fetch('/backgrounds/'+id)).blob());
 const c=document.createElement('canvas');c.width=W;c.height=H;const g=c.getContext('2d');
 const s=Math.max(W/im.width,H/im.height),w=im.width*s,h=im.height*s;g.drawImage(im,(W-w)/2,(H-h)/2,w,h);
 const d=g.getImageData(0,0,W,H).data,rgb=new Uint8Array(W*H*3);for(let i=0,j=0;i<d.length;i+=4){rgb[j++]=d[i];rgb[j++]=d[i+1];rgb[j++]=d[i+2]}
 const r=await fetch('/api/backgrounds/'+id+'/wiiu',{method:'POST',body:rgb});if(!r.ok)throw new Error(await r.text())}
const f=document.getElementById('bg-file');if(f)f.onchange=async()=>{const file=f.files[0];if(!file)return;
 try{st.textContent='Adding '+file.name+'...';const r=await fetch('/api/backgrounds',{method:'POST',body:file});
  const t=(await r.text()).trim();if(!t.startsWith('OK '))throw new Error(t.replace(/^ERR /,''));
  st.textContent='Making the Wii U copy...';await wiiu(t.slice(3),file);
  try{sessionStorage.setItem('sr_th_y',scrollY)}catch(e){}location.href='/themes?notice='+encodeURIComponent('Added your picture. Pick where to use it below.')}
 catch(e){st.textContent='Could not add that picture: '+e.message}};
for(const el of document.querySelectorAll('[data-need]'))wiiu(el.dataset.need).catch(()=>{});
for(const r of document.querySelectorAll('.bg-dim')){const o=r.parentElement.querySelector('output');r.oninput=()=>o.textContent=r.value+'%';
 r.onchange=()=>{try{sessionStorage.setItem('sr_th_y',scrollY)}catch(e){}r.form.submit()}}})()"""


def render_backgrounds():
    pics = bg_pictures()
    targets = bg_targets()
    devs = []
    for dev, label in targets:
        pid, dim = bg_choice(dev)
        thumb = (f'<div class="bg-thumb" style="background-image:url(/backgrounds/{pid})"></div>' if pid
                 else '<div class="bg-thumb">No picture</div>')
        ctl = ""
        if pid:
            ctl = (f'<form method="post" action="/themes/background"><input type="hidden" name="device" value="{html.escape(dev)}">'
                   f'<label>Dim <input class="bg-dim" type="range" name="dim" min="0" max="85" step="5" value="{dim}"><output>{dim}%</output></label></form>'
                   f'<form method="post" action="/themes/background"><input type="hidden" name="device" value="{html.escape(dev)}">'
                   f'<input type="hidden" name="pic" value="none"><button class="btn" style="cursor:pointer">Remove</button></form>')
        devs.append(f'<div class="bg-dev">{thumb}<div><div class="th-name">{html.escape(label)}</div>'
                    f'<div class="th-by">{"Wii U" if dev != "pc" else "The PC app"}</div>{ctl}</div></div>')
    cards = []
    for pid, ext, has_wiiu in pics:
        acts = ""
        for dev, label in targets:
            on = bg_choice(dev)[0] == pid
            name = "this PC" if dev == "pc" else (label if len(targets) > 2 else "Wii U")
            acts += (f'<form method="post" action="/themes/background"><input type="hidden" name="device" value="{html.escape(dev)}">'
                     f'<input type="hidden" name="pic" value="{pid}"><button class="btn{"" if on else " p"}" style="cursor:pointer">'
                     f'{"On " + html.escape(name) if on else "Use on " + html.escape(name)}</button></form>')
        acts += (f'<form method="post" action="/themes/background-delete" onsubmit="return confirm(\'Delete this picture?\')">'
                 f'<input type="hidden" name="pic" value="{pid}"><button class="btn" style="cursor:pointer">Delete</button></form>')
        need = "" if has_wiiu else f' data-need="{pid}"'
        cards.append(f'<div class="bg-card"{need}><div class="bg-thumb" style="background-image:url(/backgrounds/{pid})"></div>'
                     f'<div class="th-acts">{acts}</div></div>')
    cards.append('<label class="bg-add"><span style="font-size:34px;line-height:1">+</span><b>Add a picture</b>'
                 '<span style="font-size:13px">PNG, JPEG, GIF or WebP. A wide one (16:9) looks best.</span>'
                 '<input id="bg-file" type="file" accept="image/png,image/jpeg,image/gif,image/webp" hidden></label>')
    return (f"<style>{BG_CSS}</style>"
            '<h2 class="th-sec" id="pictures">Background picture</h2><p class="th-sub">Put your own picture behind SaveRelay. '
            "Your theme's colours and animated background stay on top, and Dim keeps the text easy to read. "
            "The Thor picks its picture from its own gallery, on its Themes screen.</p>"
            f'<div class="bg-devs">{"".join(devs)}</div><div class="th-sub" id="bg-status"></div>'
            f'<div class="bg-grid">{"".join(cards)}</div><script>{BG_JS}</script>')


def render_theme_maker(addr, start=None):
    t = start or DEFAULT_THEME
    data = dict(t)
    labels = [("bg", "Background"), ("surface", "Cards"), ("accent", "Accent"), ("accent2", "Second accent"), ("text", "Text")]
    adv = [("surface2", "Selected card"), ("border", "Borders"), ("muted", "Soft text"), ("faint", "Faint text")]
    row = lambda k, l: f'<div class="mk-row"><label for="c-{k}">{l}</label><input type="color" id="c-{k}" value="{t[k]}"></div>'
    opts = lambda key, vals: '<div class="mk-opts">' + "".join(
        f'<button type="button" class="mk-opt" data-k="{key}" data-v="{v}">{v.capitalize()}</button>' for v in vals) + "</div>"
    submit = f"https://github.com/{UPDATE_REPO}/issues/new?template=theme.yml"
    panel = (f'<div class="mk-panel"><h3>NAME</h3><input class="mk-in" id="name" maxlength="24" value="{html.escape(t["name"] if start else "")}" placeholder="My awesome theme">'
             f'<input class="mk-in" id="author" maxlength="20" value="{html.escape(t["author"] if start else "")}" placeholder="Your name">'
             f'<h3>COLOURS</h3>{"".join(row(k, l) for k, l in labels)}'
             f'<details><summary>More colours</summary>{"".join(row(k, l) for k, l in adv)}'
             f'<button type="button" class="mk-opt" id="reset" style="margin-top:6px">Work these out for me</button></details>'
             f'<h3>BACKGROUND PATTERN</h3>{opts("pattern", THEME_PATTERNS)}'
             f'<h3>ANIMATED BACKGROUND</h3>{opts("effect", THEME_EFFECTS)}'
             f'<h3>CORNERS</h3>{opts("corners", THEME_CORNERS)}<div class="mk-warn" id="warn"></div>'
             f'<div class="mk-btns"><button type="button" class="btn" id="surprise" style="font-size:16px">&#127922; Surprise me</button>'
             f'<form class="mk-send" method="post" action="/themes/save"><input type="hidden" name="code"><button class="btn p" style="width:100%">Save to my themes</button></form>'
             f'<form class="mk-send" method="post" action="/themes/use"><input type="hidden" name="code"><button class="btn" style="width:100%">Use on this PC</button></form>'
             f'<button type="button" class="btn" id="copy">Copy theme code</button>'
             f'<button type="button" class="btn" id="submit">Submit to the gallery</button>'
             f'<input class="mk-in" id="code" readonly style="font-size:12px;color:var(--m)" onclick="this.select()"></div></div>')
    head = ('<div style="margin:6px 0 18px"><h2 style="font-size:30px;margin:0">Make a theme</h2>'
            '<p class="meta" style="margin:6px 0 0">Pick colours, a pattern and corners, and watch SaveRelay change. '
            'Then save it, use it, or share it with everyone.</p></div>')
    body = (f"<style>{MAKER_CSS}</style>{head}<div class='mk'>{panel}<div>{MAKER_PREVIEWS}</div></div>"
            f"<!--noswap--><script>{FX_JS}const EFFECTS={json.dumps(THEME_EFFECTS)};"
            f"const START={json.dumps(data)};const SUBMIT={json.dumps(submit)};{MAKER_JS}</script><!--/noswap-->")
    return page("Make a theme - SaveRelay Hub", body, addr)


def themes_text():
    """Every theme for the consoles: one tab-separated line each.
       T  source  name  author  bg surface surface2 border text muted faint accent accent2  pattern  corners  effect"""
    return "".join("\t".join(["T", "builtin" if src == "season" else src, t["name"], t["author"]] + [t[k].lstrip("#") for k in THEME_KEYS] +
                             [t["pattern"], t["corners"], t.get("effect", "none")]) + "\n" for src, t in all_themes())


# ============================================================ activity log
# Everything that happens, from every device: uploads, downloads, restores, updates and
# problems. Kept in saverelay_data/activity.jsonl (the newest 1000 events).

ACTIVITY_KEEP = 1000
activity_lock = threading.Lock()
# kind -> (colour, icon, label for the filter chips)
ACTIVITY_KINDS = {
    "upload": ("#5b8cff", "&#8593;", "Uploads"),
    "download": ("#34d399", "&#8595;", "Downloads"),
    "send": ("#a78bfa", "&#10148;", "Sent"),
    "update": ("#22d3ee", "&#10227;", "Updates"),
    "conflict": ("#fbbf24", "!", "Problems"),
    "error": ("#f87171", "&#10005;", "Problems"),
    "info": ("#8a919e", "&#8226;", "Other"),
}


def activity_path():
    return os.path.join(DATA_DIR, "activity.jsonl")


def game_title(platform, game):
    try:
        n = load_meta(platform, game).get("name")
        if n and n != game:
            return n
    except Exception:
        pass
    return known_name(platform, game) or game


# ------------------------------------------------------------ game names
# Consoles tell the hub the names of every game they have, saved or not (the Xbox 360 reads
# them from Aurora's game list). Then an emulator save that carries no name, like XenDroid+'s
# "4E4D07F0", still shows up as "Killer Is Dead" on the Thor.

NAMES_FILE = "game_names.json"
_names_cache = None


def _names():
    global _names_cache
    if _names_cache is None:
        try:
            with open(os.path.join(DATA_DIR, NAMES_FILE), encoding="utf-8") as f:
                _names_cache = json.load(f)
        except (OSError, ValueError):
            _names_cache = {}
    return _names_cache


def known_name(platform, game):
    return _names().get(platform, {}).get(str(game).upper(), "")


def learn_names(platform, pairs):
    """pairs: [(id, name)]. Returns how many were new or changed."""
    changed = 0
    with lock:
        table = _names().setdefault(platform, {})
        for gid, name in pairs:
            gid, name = str(gid).upper()[:32], " ".join(str(name).split())[:80]
            if not ID_RE.match(gid) or not name or name.upper() == gid or table.get(gid) == name:
                continue
            table[gid] = name
            changed += 1
        if changed:
            try:
                tmp = os.path.join(DATA_DIR, NAMES_FILE + ".part")
                with open(tmp, "w", encoding="utf-8") as f:
                    json.dump(_names(), f, ensure_ascii=False, indent=0)
                os.replace(tmp, os.path.join(DATA_DIR, NAMES_FILE))
            except OSError:
                pass
    return changed


def log_event(kind, text, device="", platform="", game="", gname=""):
    """Add one line to the activity log. Never lets a logging problem break the request.
    gname: the game's name inside text, shown in bold."""
    try:
        e = {"t": int(time.time()), "kind": kind if kind in ACTIVITY_KINDS else "info", "text": str(text)[:300],
             "device": device or "", "platform": platform or "", "game": game or "", "gname": gname or ""}
        with activity_lock:
            os.makedirs(DATA_DIR, exist_ok=True)
            with open(activity_path(), "a", encoding="utf-8") as f:
                f.write(json.dumps(e) + "\n")
            # trim now and then, not on every write
            if os.path.getsize(activity_path()) > 400 * 1024:
                with open(activity_path(), encoding="utf-8") as f:
                    lines = f.readlines()[-ACTIVITY_KEEP:]
                with open(activity_path(), "w", encoding="utf-8") as f:
                    f.writelines(lines)
    except Exception:
        pass


def load_activity(limit=ACTIVITY_KEEP):
    out = []
    try:
        with open(activity_path(), encoding="utf-8") as f:
            for line in f.readlines()[-limit:]:
                try:
                    out.append(json.loads(line))
                except ValueError:
                    pass
    except OSError:
        pass
    return out[::-1]   # newest first


ACTIVITY_CSS = """
.ac-bar{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin:4px 0 18px}
.ac-chip{background:var(--s1);border:1px solid var(--b);color:var(--m);border-radius:999px;padding:7px 14px;font:inherit;font-size:13px;cursor:pointer}
.ac-chip.on{background:#5b8cff;border-color:#5b8cff;color:#fff}
.ac-search{margin-left:auto;background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:9px 13px;color:var(--t);font:inherit;width:240px}
.ac-day{font-size:12px;letter-spacing:.1em;color:var(--m);margin:22px 0 8px;font-weight:600}
.ac-row{display:flex;gap:14px;align-items:center;padding:12px 16px;background:var(--s1);border:1px solid var(--b);border-radius:14px;margin-bottom:8px}
.ac-ic{width:34px;height:34px;border-radius:50%;display:flex;align-items:center;justify-content:center;font-weight:700;flex:none;
  color:var(--c);background:color-mix(in srgb,var(--c) 16%,transparent)}
.ac-row .tx{flex:1;min-width:0}
.ac-row .mt{color:var(--m);font-size:13px;margin-top:2px}
.ac-tm{color:var(--m);font-size:13px;white-space:nowrap}
.ac-row.err{border-color:color-mix(in srgb,#f87171 45%,var(--b))}
.ac-empty{color:var(--m);text-align:center;padding:40px}
@media (max-width:700px){.ac-search{width:100%;margin-left:0}}
"""

ACTIVITY_JS = """(()=>{let dev='all',kind='all';const s=document.getElementById('acs');
function apply(){const q=s.value.trim().toLowerCase();let any=false;
for(const d of document.querySelectorAll('.ac-dayblock')){let n=0;for(const r of d.querySelectorAll('.ac-row')){
const ok=(dev==='all'||r.dataset.dev===dev)&&(kind==='all'||r.dataset.k===kind)&&(!q||r.textContent.toLowerCase().includes(q));
r.style.display=ok?'':'none';if(ok)n++}d.style.display=n?'':'none';if(n)any=true}
document.getElementById('ace').style.display=any?'none':'block'}
for(const c of document.querySelectorAll('.ac-chip'))c.onclick=()=>{const g=c.dataset.g;
for(const x of document.querySelectorAll('.ac-chip[data-g="'+g+'"]'))x.classList.toggle('on',x===c);
if(g==='dev')dev=c.dataset.v;else kind=c.dataset.v;apply()};s.oninput=apply;
let last=null;setInterval(async()=>{if(document.activeElement===s)return;try{const t=await (await fetch('/api/activity-count',{cache:'no-store'})).text();
if(last!==null&&t!==last)location.reload();last=t}catch(e){}},15000)})()"""


def render_activity(addr):
    events = load_activity()
    devs = load_devices()
    by_day, order = {}, []
    today = time.strftime("%Y-%m-%d")
    yesterday = time.strftime("%Y-%m-%d", time.localtime(time.time() - 86400))
    for e in events:
        day = time.strftime("%Y-%m-%d", time.localtime(e["t"]))
        if day not in by_day:
            by_day[day] = []
            order.append(day)
        by_day[day].append(e)
    blocks = []
    for day in order:
        label = "TODAY" if day == today else "YESTERDAY" if day == yesterday else \
            time.strftime("%A %d %B", time.strptime(day, "%Y-%m-%d")).upper()
        rows = []
        for e in by_day[day]:
            col, icon, _ = ACTIVITY_KINDS.get(e["kind"], ACTIVITY_KINDS["info"])
            group = "problem" if e["kind"] in ("error", "conflict") else e["kind"]
            who = device_label(e["device"], devs) if e["device"] else "Hub"
            plat = PLATFORMS.get(e["platform"], (e["platform"],))[0] if e.get("platform") else ""
            when = time.strftime("%I:%M %p", time.localtime(e["t"])).lstrip("0")
            text = html.escape(e["text"])
            for name in {e.get("gname", "")} - {""}:
                text = text.replace(html.escape(name), f"<b>{html.escape(name)}</b>")
            rows.append(f'<div class="ac-row{" err" if group == "problem" else ""}" data-dev="{html.escape(e["device"] or "hub")}" '
                        f'data-k="{group}" style="--c:{col}"><div class="ac-ic">{icon}</div><div class="tx"><div>{text}</div>'
                        f'<div class="mt">{html.escape(who)}{(" &middot; " + html.escape(plat)) if plat and plat != who else ""}</div></div>'
                        f'<div class="ac-tm">{when}</div></div>')
        blocks.append(f'<div class="ac-dayblock"><div class="ac-day">{label}</div>{"".join(rows)}</div>')
    seen = []
    for e in events:
        d = e["device"] or "hub"
        if d not in seen:
            seen.append(d)
    dev_chips = '<button class="ac-chip on" data-g="dev" data-v="all">All devices</button>' + "".join(
        f'<button class="ac-chip" data-g="dev" data-v="{html.escape(d)}">{html.escape(device_label(d, devs) if d != "hub" else "Hub")}</button>'
        for d in seen)
    kinds = [("all", "Everything"), ("upload", "Uploads"), ("download", "Downloads"), ("send", "Sent"),
             ("update", "Updates"), ("problem", "Problems")]
    kind_chips = "".join(f'<button class="ac-chip{" on" if k == "all" else ""}" data-g="kind" data-v="{k}">{l}</button>' for k, l in kinds)
    problems = sum(1 for e in events if e["kind"] in ("error", "conflict") and time.time() - e["t"] < 7 * 86400)
    head = ('<div class="wn-head" style="display:flex;justify-content:space-between;align-items:flex-end;gap:20px;flex-wrap:wrap;margin:6px 0 14px">'
            '<div><h2 style="font-size:30px;margin:0">Activity</h2><p class="meta" style="margin:6px 0 0">Everything your devices did with '
            f'SaveRelay, newest first.{f" <b style=color:#f87171>{problems} problem" + ("s" if problems != 1 else "") + " this week.</b>" if problems else ""}</p></div>'
            '<input class="ac-search" id="acs" placeholder="Search the activity..." autocomplete="off"></div>')
    body = (f"<style>{ACTIVITY_CSS}</style>{head}<div class='ac-bar'>{kind_chips}</div><div class='ac-bar'>{dev_chips}</div>"
            + ("".join(blocks) if blocks else "")
            + f'<div class="ac-empty" id="ace" style="display:{"none" if blocks else "block"}">'
            + ("Nothing matches." if blocks else "Nothing yet. Uploads, downloads and problems from all your devices show up here.")
            + f"</div><script>{ACTIVITY_JS}</script>")
    return page("Activity - SaveRelay Hub", body, addr)


# ============================================================ HTTP

# ------------------------------------------------------------ welcome tour (first start of the PC app)

GET_FILES = {"wiiu": "saverelay.wuhb", "x360": "SaveRelay-Xbox360-Aurora.zip",
             "android": "SaveRelay-Android.apk", "plugin": "SaveRelayAutoBackup.wps", "vita": "SaveRelay-Vita.vpk"}


def welcome_status():
    games = sorted(all_games(), key=lambda g: -g["latest"]["time"])
    g = games[0] if games else None
    latest = None
    if g:
        latest = {"name": g["name"], "platform": g["platform"], "game": g["game"],
                  "pname": PLATFORMS.get(g["platform"], (g["platform"], ""))[0],
                  "device": device_label(g["latest"]["device"]), "art": bool(game_art(g["platform"], g["game"]))}
    devs = [{"id": n, "label": i.get("label", n), "platforms": i.get("platforms", []), "seen": i.get("seen", 0)}
            for n, i in load_devices().items()]
    return {"devices": devs, "games": len(games), "latest": latest, "cemu": bool(pc_cemu_saves_dir())}


WELCOME_CSS = r"""
:root{--bg:#07080a;--s1:#101216;--s2:#181b21;--b:#22262e;--t:#f2f4f8;--m:#8a919e;--f:#525865;--a:#5b8cff;--g:#34d399;
  --r:16px;--ease:cubic-bezier(.2,.8,.2,1)}
*{box-sizing:border-box}html,body{margin:0;height:100%}
body{color:var(--t);background:var(--bg);font:16px/1.5 "Segoe UI Variable","Segoe UI",Inter,system-ui,sans-serif;
  -webkit-font-smoothing:antialiased;overflow:hidden;transition:background-color .6s,color .4s;user-select:none}
a{color:inherit}button{font:inherit;color:inherit}
#glow{position:fixed;inset:-25%;pointer-events:none;transition:opacity .6s;
  background:radial-gradient(800px 520px at 22% 12%,color-mix(in srgb,var(--a) 24%,transparent),transparent 62%),
             radial-gradient(700px 520px at 88% 92%,color-mix(in srgb,var(--g) 16%,transparent),transparent 62%);
  animation:drift 22s ease-in-out infinite alternate}
@keyframes drift{to{transform:translate(4%,-3%) scale(1.06)}}
#fx,#cf{position:fixed;inset:0;width:100vw;height:100vh;pointer-events:none}#cf{z-index:50}
.top{position:fixed;top:0;left:0;right:0;height:72px;display:flex;align-items:center;gap:14px;padding:0 28px;z-index:5}
.top .mark{display:flex;align-items:center;gap:10px;font-weight:700;letter-spacing:-.01em;opacity:0;transition:opacity .5s}
.top .mark.show{opacity:1}.top .mark svg{width:26px;height:26px}
#dots{position:absolute;left:50%;transform:translateX(-50%);display:flex;gap:8px}
#dots i{width:8px;height:8px;border-radius:99px;background:var(--b);transition:all .45s var(--ease)}
#dots i.done{background:color-mix(in srgb,var(--a) 55%,var(--b))}#dots i.on{width:28px;background:var(--a)}
.ghost{margin-left:auto;background:none;border:0;color:var(--m);cursor:pointer;padding:8px 10px;border-radius:10px;font-size:14px}
.ghost:hover,.ghost:focus-visible{color:var(--t);background:color-mix(in srgb,var(--t) 7%,transparent)}
.ghost+.ghost{margin-left:0}.ghost svg{width:18px;height:18px;vertical-align:-4px}
#stage{position:fixed;inset:72px 0 92px 0}
.step{position:absolute;inset:0;overflow-y:auto;display:flex;padding:10px 28px 30px;opacity:0;pointer-events:none;visibility:hidden;
  transition:opacity .45s var(--ease),transform .6s var(--ease),visibility 0s .6s}
.step>.in{margin:auto;width:100%;max-width:980px;text-align:center}
.step.on{opacity:1;pointer-events:auto;visibility:visible;transform:none;transition:opacity .45s var(--ease),transform .6s var(--ease)}
.step.from-r{transform:translateX(70px);transition:none;visibility:visible}.step.from-l{transform:translateX(-70px);transition:none;visibility:visible}
.step.to-l{transform:translateX(-70px)}.step.to-r{transform:translateX(70px)}
.step.on .rise{animation:rise .7s var(--ease) both}.step.on .rise.d1{animation-delay:.08s}.step.on .rise.d2{animation-delay:.16s}
.step.on .rise.d3{animation-delay:.24s}.step.on .rise.d4{animation-delay:.32s}
@keyframes rise{from{opacity:0;transform:translateY(16px)}to{opacity:1;transform:none}}
h1{font-size:clamp(38px,5.4vw,62px);line-height:1.05;margin:26px 0 14px;font-weight:750;letter-spacing:-.035em}
h2{font-size:clamp(28px,3.4vw,40px);line-height:1.1;margin:0 0 10px;font-weight:720;letter-spacing:-.03em}
.lead{color:var(--m);font-size:18px;max-width:620px;margin:0 auto 30px}
.grad{background:linear-gradient(90deg,var(--a),var(--g));-webkit-background-clip:text;background-clip:text;color:transparent}
.small{color:var(--f);font-size:13px}
.big{display:inline-flex;align-items:center;gap:10px;border:0;cursor:pointer;border-radius:99px;padding:16px 30px;font-size:17px;font-weight:650;
  color:#fff;background:linear-gradient(135deg,var(--a),color-mix(in srgb,var(--a) 70%,var(--g)));
  box-shadow:0 10px 34px color-mix(in srgb,var(--a) 45%,transparent),inset 0 1px 0 #ffffff40;transition:transform .2s var(--ease),box-shadow .2s}
.big:hover,.big:focus-visible{transform:translateY(-2px) scale(1.02);box-shadow:0 14px 44px color-mix(in srgb,var(--a) 60%,transparent),inset 0 1px 0 #ffffff40}
.big:active{transform:scale(.98)}.big svg{width:20px;height:20px;transition:transform .2s}.big:hover svg{transform:translateX(3px)}
:focus-visible,.pf{outline:3px solid var(--a)!important;outline-offset:4px}
.pf.th,.pf.tile{transform:translateY(-3px)}.pf.big{transform:translateY(-2px) scale(1.04)}
.hero-logo{width:132px;height:132px;margin:0 auto;border-radius:34px;display:grid;place-items:center;position:relative;
  background:linear-gradient(180deg,#161a36,#07080f);border:1px solid #ffffff14;box-shadow:0 20px 60px color-mix(in srgb,var(--a) 40%,transparent)}
.hero-logo svg{width:92px;height:92px;overflow:visible}
.hero-logo svg rect{transform-box:fill-box;transform-origin:center;opacity:0}
.step.on .hero-logo svg rect{animation:px .9s var(--ease) both}
@keyframes px{from{opacity:0;transform:translate(var(--dx),var(--dy)) scale(.2)}60%{opacity:1}to{opacity:1;transform:none}}
.hero-logo::after{content:"";position:absolute;inset:-1px;border-radius:inherit;pointer-events:none;
  background:linear-gradient(115deg,transparent 35%,#ffffff2e 50%,transparent 65%) -200% 0/250% 100% no-repeat}
.step.on .hero-logo::after{animation:shine 1.4s 1.5s var(--ease) both}@keyframes shine{to{background-position:200% 0}}
.relay{height:34px;margin:0 auto 34px;position:relative;max-width:420px}
.relay span{position:absolute;left:0;right:0;display:inline-flex;justify-content:center;align-items:center;gap:10px;color:var(--m);font-weight:600;
  opacity:0;transform:translateY(10px);transition:all .6s var(--ease)}
.relay span.on{opacity:1;transform:none}.relay b{color:var(--t)}.relay em{font-style:normal;color:var(--a)}
.themes{display:grid;grid-template-columns:repeat(auto-fill,minmax(200px,1fr));gap:14px;text-align:left}
.th{cursor:pointer;border-radius:calc(var(--r) + 4px);padding:8px;background:color-mix(in srgb,var(--s1) 85%,transparent);border:1px solid var(--b);
  transition:transform .25s var(--ease),border-color .25s,box-shadow .25s}
.th:hover,.th:focus-visible{transform:translateY(-3px)}
.th.on{border-color:var(--a);box-shadow:0 0 0 3px color-mix(in srgb,var(--a) 35%,transparent),0 14px 40px color-mix(in srgb,var(--a) 25%,transparent)}
.pv{height:104px;border-radius:12px;padding:10px;display:flex;flex-direction:column;gap:6px;position:relative;overflow:hidden}
.pv .hd{display:flex;gap:6px;align-items:center;margin-bottom:2px}.pv .hd i{display:block;border-radius:4px}
.pv .rw{display:flex;align-items:center;gap:7px;border-radius:7px;padding:5px 7px}.pv .rw i{display:block;border-radius:3px}
.th .nm{display:flex;align-items:center;justify-content:space-between;padding:9px 6px 3px;font-weight:600;font-size:15px}
.th .fxn{font-size:11px;font-weight:600;color:var(--m);background:var(--s2);border-radius:99px;padding:2px 8px}
.th .ck{width:20px;height:20px;border-radius:99px;background:var(--a);display:none;place-items:center}.th.on .ck{display:grid}
.th .ck svg,.tile .ck svg{width:12px;height:12px}
.tiles{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:14px}
.tile{position:relative;cursor:pointer;text-align:left;border-radius:calc(var(--r) + 4px);padding:20px;background:color-mix(in srgb,var(--s1) 88%,transparent);
  border:1px solid var(--b);transition:transform .25s var(--ease),border-color .25s,box-shadow .25s,background .25s;min-height:150px;display:flex;flex-direction:column}
.tile:hover,.tile:focus-visible{transform:translateY(-3px);border-color:color-mix(in srgb,var(--a) 45%,var(--b))}
.tile .ic{width:52px;height:52px;border-radius:15px;display:grid;place-items:center;background:var(--s2);color:var(--m);margin-bottom:14px;transition:all .3s}
.tile .ic svg{width:30px;height:30px}.tile b{font-size:17px}.tile span{color:var(--m);font-size:13px;margin-top:3px}
.tile .ck{position:absolute;top:14px;right:14px;width:24px;height:24px;border-radius:99px;border:2px solid var(--b);display:grid;place-items:center;transition:all .3s var(--ease)}
.tile .ck svg{opacity:0;transform:scale(.4);transition:all .3s var(--ease)}
.tile.on{border-color:var(--a);background:color-mix(in srgb,var(--a) 10%,var(--s1));box-shadow:0 12px 36px color-mix(in srgb,var(--a) 22%,transparent)}
.tile.on .ic{background:var(--a);color:#fff}.tile.on .ck{background:var(--a);border-color:var(--a)}.tile.on .ck svg{opacity:1;transform:none}
.tile.soon{cursor:default;opacity:.5;min-height:0;padding:14px 16px;flex-direction:row;align-items:center;gap:12px}
.tile.soon:hover{transform:none;border-color:var(--b)}.tile.soon .ic{width:38px;height:38px;margin:0;border-radius:11px}.tile.soon .ic svg{width:22px;height:22px}
.tag{margin-left:auto;font-size:11px;font-weight:700;text-transform:uppercase;letter-spacing:.06em;color:var(--m);border:1px solid var(--b);border-radius:99px;padding:2px 8px}
.soonrow{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:14px;margin-top:14px}
.addr{display:inline-flex;align-items:center;gap:16px;padding:14px 16px 14px 22px;border-radius:calc(var(--r) + 4px);margin:0 auto 26px;
  background:color-mix(in srgb,var(--s1) 90%,transparent);border:1px solid var(--b)}
.addr small{display:block;color:var(--m);font-size:12px;text-align:left}.addr code{font:600 24px/1.2 ui-monospace,"Cascadia Code",Consolas,monospace;letter-spacing:.01em}
.pill-btn{border:1px solid var(--b);background:var(--s2);border-radius:99px;padding:9px 16px;cursor:pointer;font-weight:600;font-size:14px;transition:all .2s}
.pill-btn:hover,.pill-btn:focus-visible{border-color:var(--a)}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(290px,1fr));gap:16px;text-align:left}
.cc{border-radius:calc(var(--r) + 6px);padding:22px;background:color-mix(in srgb,var(--s1) 92%,transparent);border:1px solid var(--b);transition:border-color .4s,box-shadow .4s}
.cc.ok{border-color:var(--g);box-shadow:0 0 0 3px color-mix(in srgb,var(--g) 22%,transparent)}
.cc .hd{display:flex;align-items:center;gap:12px;margin-bottom:14px}.cc .hd .ic{width:42px;height:42px;border-radius:12px;display:grid;place-items:center;background:var(--s2);color:var(--a)}
.cc .hd .ic svg{width:24px;height:24px}.cc .hd b{font-size:18px}
.cc ol{margin:0 0 16px;padding:0;list-style:none;counter-reset:s}.cc li{counter-increment:s;position:relative;padding:0 0 12px 36px;color:var(--m);font-size:15px}
.cc li::before{content:counter(s);position:absolute;left:0;top:-1px;width:24px;height:24px;border-radius:99px;background:var(--s2);color:var(--t);font-weight:700;font-size:12px;line-height:24px;text-align:center}
.cc li b,.cc li code{color:var(--t)}.cc code{font-family:ui-monospace,Consolas,monospace;font-size:13px;background:var(--s2);padding:1px 6px;border-radius:6px}
.dl{display:inline-flex;align-items:center;gap:8px;text-decoration:none;font-weight:600;font-size:14px;color:var(--a);border:1px solid color-mix(in srgb,var(--a) 40%,var(--b));
  border-radius:99px;padding:6px 14px;margin-top:6px;transition:all .2s}.dl:hover{background:color-mix(in srgb,var(--a) 14%,transparent)}.dl svg{width:16px;height:16px}
.st{display:flex;align-items:center;gap:10px;font-weight:600;font-size:14px;color:var(--m);padding-top:14px;border-top:1px solid var(--b)}
.st i{width:10px;height:10px;border-radius:99px;background:var(--m);animation:pulse 1.6s ease-in-out infinite}
.cc.ok .st{color:var(--g)}.cc.ok .st i{background:var(--g);animation:pop .5s var(--ease)}
@keyframes pulse{50%{opacity:.25;transform:scale(.7)}}@keyframes pop{0%{transform:scale(.2)}70%{transform:scale(1.6)}100%{transform:scale(1)}}
.cemu{display:flex;gap:8px;margin-bottom:12px}.cemu input{flex:1;min-width:0;background:var(--s2);border:1px solid var(--b);border-radius:12px;padding:10px 12px;color:var(--t);font:inherit;font-size:14px;user-select:text}
.wait{width:220px;height:120px;margin:10px auto 26px;position:relative}
.wait .dv{position:absolute;top:30px;width:60px;height:60px;border-radius:18px;background:var(--s1);border:1px solid var(--b);display:grid;place-items:center;color:var(--a)}
.wait .dv svg{width:32px;height:32px}.wait .dv.l{left:0}.wait .dv.r{right:0;color:var(--g)}
.wait .dot{position:absolute;top:56px;left:70px;width:8px;height:8px;border-radius:99px;background:var(--a);animation:fly 1.8s var(--ease) infinite}
.wait .dot:nth-child(4){animation-delay:.3s}.wait .dot:nth-child(5){animation-delay:.6s}
@keyframes fly{0%{transform:translateX(0);opacity:0}20%{opacity:1}80%{opacity:1}100%{transform:translateX(72px);opacity:0;background:var(--g)}}
.game{display:inline-flex;align-items:center;gap:18px;text-align:left;padding:18px 26px 18px 18px;border-radius:calc(var(--r) + 8px);margin:6px auto 26px;
  background:color-mix(in srgb,var(--s1) 92%,transparent);border:1px solid var(--g);box-shadow:0 18px 50px color-mix(in srgb,var(--g) 22%,transparent);animation:rise .7s var(--ease) both}
.game img,.game .gi{width:84px;height:84px;border-radius:18px;object-fit:cover;background:var(--s2);display:grid;place-items:center;font-weight:700;font-size:26px}
.game b{font-size:21px;display:block}.game span{color:var(--m)}
.feats{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:16px;text-align:left;margin-bottom:10px}
.feat{border-radius:calc(var(--r) + 6px);padding:24px;background:color-mix(in srgb,var(--s1) 92%,transparent);border:1px solid var(--b)}
.feat .ic{width:48px;height:48px;border-radius:14px;display:grid;place-items:center;margin-bottom:16px;color:#fff;
  background:linear-gradient(135deg,var(--a),var(--g));box-shadow:0 10px 26px color-mix(in srgb,var(--a) 35%,transparent)}
.feat .ic svg{width:26px;height:26px}.feat b{font-size:18px;display:block;margin-bottom:6px}.feat p{margin:0;color:var(--m);font-size:15px}
.chips{display:flex;flex-wrap:wrap;gap:10px;justify-content:center;margin:0 0 34px}
.chip{display:inline-flex;align-items:center;gap:8px;padding:9px 16px;border-radius:99px;background:color-mix(in srgb,var(--s1) 92%,transparent);border:1px solid var(--b);font-weight:600;font-size:14px}
.chip i{width:8px;height:8px;border-radius:99px;background:var(--g)}.chip.no i{background:var(--f)}
.done-ring{width:120px;height:120px;margin:0 auto 6px;border-radius:99px;display:grid;place-items:center;color:#fff;
  background:linear-gradient(135deg,var(--a),var(--g));box-shadow:0 20px 60px color-mix(in srgb,var(--g) 40%,transparent)}
.done-ring svg{width:60px;height:60px;stroke-dasharray:40;stroke-dashoffset:40}.step.on .done-ring svg{animation:draw .7s .35s var(--ease) forwards}
.step.on .done-ring{animation:popin .7s var(--ease) both}@keyframes draw{to{stroke-dashoffset:0}}@keyframes popin{from{transform:scale(.3);opacity:0}}
.bot{position:fixed;left:0;right:0;bottom:0;height:92px;display:flex;align-items:center;gap:12px;padding:0 28px;z-index:5;transition:opacity .4s,transform .4s var(--ease)}
.bot.hide{opacity:0;transform:translateY(20px);pointer-events:none}
.bot .back{background:none;border:1px solid var(--b);border-radius:99px;padding:12px 22px;cursor:pointer;font-weight:600;color:var(--m);transition:all .2s}
.bot .back:hover,.bot .back:focus-visible{color:var(--t);border-color:var(--m)}.bot .back.gone{visibility:hidden}
.bot .hint{margin:0 auto;color:var(--f);font-size:13px;display:flex;gap:16px}.bot .hint kbd{font-weight:600;font-size:11px;line-height:1;border:1px solid var(--b);border-radius:6px;padding:3px 6px;color:var(--m);margin-right:5px}
.bot .big{padding:13px 26px;font-size:16px}
body.bye #stage,body.bye .top,body.bye .bot{transition:all .45s var(--ease);opacity:0;transform:scale(.98)}
@media (max-width:700px){.bot .hint{visibility:hidden}.top{padding:0 16px}.step{padding:10px 16px 24px}}
@media (prefers-reduced-motion:reduce){*,*::before,*::after{animation-duration:.01ms!important;animation-delay:0s!important;transition-duration:.01ms!important}
  .hero-logo svg rect{opacity:1}}
"""

WELCOME_HTML = r"""<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Welcome to SaveRelay</title><style>__CSS__</style></head><body>
<div id="glow"></div><canvas id="fx"></canvas><canvas id="cf"></canvas>
<div class="top"><div class="mark" id="mark">__LOGO__SaveRelay</div><div id="dots"></div>
<button class="ghost" id="snd" title="Sounds on or off" aria-label="Sounds on or off"></button><button class="ghost" id="skip">Skip tour</button></div>
<main id="stage">
<section class="step"><div class="in">
  <div class="hero-logo" id="hero">__LOGO__</div>
  <h1 class="rise d1">Welcome to <span class="grad">SaveRelay</span></h1>
  <p class="lead rise d2">Your game saves on every console and emulator you own. Over your own Wi&#8209;Fi, no cables, no cloud.</p>
  <div class="relay rise d3" id="relay"></div>
  <div class="rise d4"><button class="big" data-next>Get started <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12h14M13 6l6 6-6 6"/></svg></button>
  <p class="small" style="margin-top:22px">About 5 minutes &middot; free and fan-made &middot; vibecoded with AI</p></div>
</div></section>
<section class="step"><div class="in">
  <h2 class="rise">Make it yours</h2>
  <p class="lead rise d1">Pick a look. Your Wii U and Thor can use it too, and you can make your own later on the Themes page.</p>
  <div class="themes rise d2" id="themes"></div>
</div></section>
<section class="step"><div class="in">
  <h2 class="rise">What do you play on?</h2>
  <p class="lead rise d1">Pick everything you want your saves on. You can add more any time.</p>
  <div class="tiles rise d2" id="kinds"></div>
  <div class="soonrow rise d3" id="soon"></div>
</div></section>
<section class="step"><div class="in">
  <h2 class="rise">Let's connect them</h2>
  <p class="lead rise d1">Follow the steps on each one. It lights up here the moment it connects.</p>
  <div class="addr rise d2"><div><small>This PC's address</small><code id="addr">__ADDR__</code></div><button class="pill-btn" id="copy">Copy</button></div>
  <p class="small rise d2" style="margin:-14px 0 26px">Devices find it on their own. You only type it in if one asks.</p>
  <div class="cards rise d3" id="cards"></div>
</div></section>
<section class="step"><div class="in" id="first"></div></section>
<section class="step"><div class="in">
  <h2 class="rise">Your saves are safe here</h2>
  <p class="lead rise d1">SaveRelay is built so a sync can never cost you a save.</p>
  <div class="feats">
    <div class="feat rise d2"><div class="ic"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 12a9 9 0 1 0 3-6.7L3 8"/><path d="M3 3v5h5M12 7v5l3 2"/></svg></div>
      <b>Rewind any save</b><p>The last __KEEP__ versions of every game are kept. Open a game on the hub page to go back to any of them.</p></div>
    <div class="feat rise d3"><div class="ic"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3l8 3v6c0 4.5-3.4 8.3-8 9-4.6-.7-8-4.5-8-9V6z"/><path d="M9 12l2 2 4-4"/></svg></div>
      <b>Backed up first</b><p>Before a save is replaced on any device, the one already there is backed up.</p></div>
    <div class="feat rise d4"><div class="ic"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3 11l9-7 9 7v9a1 1 0 0 1-1 1h-5v-6H9v6H4a1 1 0 0 1-1-1z"/></svg></div>
      <b>Stays in your home</b><p>Saves travel over your own Wi&#8209;Fi and live on this PC. They are never uploaded anywhere.</p></div>
  </div>
</div></section>
<section class="step"><div class="in">
  <div class="done-ring"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5l4.5 4.5L19 7.5"/></svg></div>
  <h1 class="rise d1">You're all set</h1>
  <p class="lead rise d2">SaveRelay keeps running by the clock on your taskbar, so your devices can always reach it.</p>
  <div class="chips rise d3" id="sum"></div>
  <div class="rise d4"><button class="big" id="finish">Open SaveRelay <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12h14M13 6l6 6-6 6"/></svg></button>
  <p class="small" style="margin-top:22px">You can replay this tour any time from the bottom of the hub page.</p></div>
</div></section>
</main>
<div class="bot hide" id="bot"><button class="back" id="back">Back</button>
<div class="hint"><span><kbd>Enter</kbd>Next</span><span><kbd>A</kbd><kbd>B</kbd>Controller works too</span></div>
<button class="big" id="next"></button></div>
<script>__FXJS__</script>
<script type="application/json" id="wz">__DATA__</script>
<script>__JS__</script></body></html>"""

WELCOME_JS = r"""(()=>{
const D=JSON.parse(document.getElementById('wz').textContent);
const $=s=>document.querySelector(s),$$=(s,r=document)=>[...r.querySelectorAll(s)];
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const reduce=matchMedia('(prefers-reduced-motion: reduce)').matches;
const steps=$$('.step');let cur=0;
const I={
 wiiu:'<rect x="2" y="6" width="20" height="12" rx="4"/><rect x="7" y="9" width="10" height="6" rx="1"/><circle cx="4.6" cy="10" r=".7"/><circle cx="19.4" cy="14" r=".7"/>',
 x360:'<circle cx="12" cy="12" r="8.5"/><path d="M8.5 8.5l7 7M15.5 8.5l-7 7"/>',
 android:'<rect x="1.5" y="5" width="21" height="14" rx="3.5"/><rect x="7" y="7.5" width="10" height="9" rx="1"/><path d="M3.8 12h2.4M5 10.8v2.4"/><circle cx="19" cy="10.8" r=".7"/><circle cx="19" cy="13.4" r=".7"/>',
 cemu:'<rect x="3" y="4" width="18" height="12" rx="2"/><path d="M8 20h8M12 16v4"/>',
 vita:'<path d="M6 6.5h12a4.5 4.5 0 0 1 0 11H6a4.5 4.5 0 0 1 0-11z"/><rect x="7.5" y="9" width="9" height="6" rx=".8"/><path d="M3.6 11.2h1.8M4.5 10.3v1.8"/><circle cx="19.6" cy="11" r=".6"/><circle cx="19.6" cy="13.4" r=".6"/>',
 pad:'<path d="M7 8h10a4.5 4.5 0 0 1 4.5 4.5v1.2a3 3 0 0 1-5.5 1.7L14.8 14H9.2L8 15.4a3 3 0 0 1-5.5-1.7v-1.2A4.5 4.5 0 0 1 7 8z"/><path d="M8 10.5v3M6.5 12h3"/><circle cx="16" cy="11" r=".6"/><circle cx="17.6" cy="12.7" r=".6"/>'};
const ico=(k,sw)=>`<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="${sw||1.8}" stroke-linecap="round" stroke-linejoin="round">${I[k]}</svg>`;
const CK='<svg viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="3.4" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12.5l4.5 4.5L19 7.5"/></svg>';
const DL='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 4v11M7 10l5 5 5-5M5 20h14"/></svg>';
const store=(k,v)=>{try{if(v===undefined)return localStorage.getItem(k);localStorage.setItem(k,v)}catch(e){return null}};

// ---- sound: soft little chimes, made on the fly (no files)
let snd=store('sr_wz_snd')!=='0',ac=null;
function tone(f,d,v,type,when){if(!snd)return;try{ac=ac||new(window.AudioContext||window.webkitAudioContext)();
 const t=ac.currentTime+(when||0),o=ac.createOscillator(),g=ac.createGain();o.type=type||'sine';o.frequency.setValueAtTime(f,t);
 g.gain.setValueAtTime(0,t);g.gain.linearRampToValueAtTime(v||.045,t+.012);g.gain.exponentialRampToValueAtTime(.0001,t+(d||.14));
 o.connect(g).connect(ac.destination);o.start(t);o.stop(t+(d||.14)+.03)}catch(e){}}
const sfx={next:()=>{tone(660,.1);tone(990,.16,.035,'sine',.07)},back:()=>{tone(620,.1);tone(440,.14,.03,'sine',.06)},
 pick:()=>tone(1046,.09,.03,'triangle'),unpick:()=>tone(700,.08,.025,'triangle'),
 ok:()=>[523,659,784,1047].forEach((f,i)=>tone(f,.3,.04,'sine',i*.085))};
const SON='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 9v6h4l5 4V5L8 9z"/><path d="M16.5 8.5a5 5 0 0 1 0 7M19 6a8.5 8.5 0 0 1 0 12"/></svg>';
const SOFF='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 9v6h4l5 4V5L8 9z"/><path d="M17 9.5l5 5M22 9.5l-5 5"/></svg>';
function sndBtn(){$('#snd').innerHTML=snd?SON:SOFF}sndBtn();
$('#snd').onclick=()=>{snd=!snd;store('sr_wz_snd',snd?'1':'0');sndBtn();if(snd)sfx.pick()};

// ---- themes: the whole tour changes as you pick one
const V={bg:'--bg',surface:'--s1',surface2:'--s2',border:'--b',text:'--t',muted:'--m',faint:'--f',accent:'--a',accent2:'--g'};
let fxStop=()=>{};
function applyTheme(t,save){const r=document.documentElement.style;for(const k in V)r.setProperty(V[k],t[k]);
 r.setProperty('--r',{sharp:'6px',normal:'16px',round:'26px'}[t.corners]||'16px');
 fxStop();const old=$('#fx'),cv=document.createElement('canvas');cv.id='fx';old.replaceWith(cv);
 fxStop=window.srFx?srFx(cv,t.effect,[t.accent,t.accent2,t.text]):()=>{};
 $$('.th').forEach(c=>{const on=c.dataset.n===t.name;c.classList.toggle('on',on);c.setAttribute('aria-checked',on)});
 if(save)fetch('/themes/use',{method:'POST',body:new URLSearchParams({code:t.code})}).catch(()=>{})}
const FXN={stars:'Stars',snow:'Snow',bubbles:'Bubbles',fireflies:'Fireflies',rain:'Rain',aurora:'Aurora',code:'Code rain',fireworks:'Fireworks',hearts:'Hearts',leaves:'Leaves',embers:'Embers',clovers:'Clovers',spooky:'Spooky',festive:'Festive lights',harvest:'Harvest'};
$('#themes').innerHTML=D.themes.map((t,i)=>{const rad={sharp:3,normal:8,round:14}[t.corners];
 const row=(c,o)=>`<div class="rw" style="background:${t.surface};border:1px solid ${t.border};border-radius:${rad}px;${o?'outline:2px solid '+t.accent+';':''}"><i style="width:16px;height:16px;background:${c}"></i><i style="flex:1;height:5px;background:${t.text};opacity:.85"></i><i style="width:22px;height:4px;background:${t.muted}"></i></div>`;
 return `<div class="th" role="radio" tabindex="0" data-i="${i}" data-n="${esc(t.name)}"><div class="pv" style="background:${t.bg}">
 <div class="hd"><i style="width:13px;height:13px;background:${t.accent}"></i><i style="width:54px;height:6px;background:${t.text}"></i><i style="margin-left:auto;width:30px;height:11px;border-radius:99px;background:${t.accent}"></i></div>
 ${row(t.accent,1)}${row(t.accent2)}${row(t.surface2)}</div>
 <div class="nm"><span>${esc(t.name)}</span>${t.effect!=='none'?`<span class="fxn">${FXN[t.effect]||t.effect}</span>`:'<span class="ck">'+CK+'</span>'}</div></div>`}).join('');
$$('.th').forEach(c=>{c.onclick=()=>{const t=D.themes[+c.dataset.i];if(c.classList.contains('on'))return;applyTheme(t,true);sfx.pick()};
 c.onkeydown=e=>{if(e.key===' '||e.key==='Enter'){e.preventDefault();c.click()}}});
applyTheme(D.themes.find(t=>t.name===D.theme)||D.themes[0],false);

// ---- the hero: pixels of the logo fly in, then the relay line cycles
$$('#hero rect').forEach((r,i)=>{const a=Math.random()*Math.PI*2,d=8+Math.random()*10;
 r.style.setProperty('--dx',Math.cos(a)*d+'px');r.style.setProperty('--dy',Math.sin(a)*d+'px');r.style.animationDelay=(i*12)+'ms'});
const RL=[['Wii U','Ayn Thor'],['Xbox 360','your PC'],['Cemu','Wii U'],['Thor','Wii U']];
$('#relay').innerHTML=RL.map(p=>`<span><b>${p[0]}</b><em>&#8644;</em><b>${p[1]}</b></span>`).join('');
let rl=0;const rls=$$('#relay span');rls[0].classList.add('on');
setInterval(()=>{if(cur)return;rls[rl].classList.remove('on');rl=(rl+1)%rls.length;rls[rl].classList.add('on')},2400);

// ---- what do you play on
const KINDS=[{k:'wiiu',n:'Wii U',s:'With Aroma'},{k:'x360',n:'Xbox 360',s:'With Aurora'},
 {k:'android',n:'Ayn Thor & Android',s:'Cemu, Dolphin, PPSSPP, RetroArch and more'},{k:'vita',n:'PS Vita',s:'PSP and Vita saves'},
 {k:'cemu',n:'Cemu on this PC',s:'Saves go straight into Cemu'}];
let picked=new Set(JSON.parse(store('sr_wz_picked')||'[]'));
$('#kinds').innerHTML=KINDS.map(x=>`<div class="tile" role="checkbox" tabindex="0" data-k="${x.k}"><span class="ck">${CK}</span><div class="ic">${ico(x.k)}</div><b>${x.n}</b><span>${x.s}</span></div>`).join('');
$('#soon').innerHTML=['PS3','PS4','3DS','Switch'].map(n=>`<div class="tile soon"><div class="ic">${ico('pad')}</div><b style="font-size:15px">${n}</b><span class="tag">Soon</span></div>`).join('');
function paintKinds(){$$('#kinds .tile').forEach(t=>{const on=picked.has(t.dataset.k);t.classList.toggle('on',on);t.setAttribute('aria-checked',on)});render()}
$$('#kinds .tile').forEach(t=>{t.onclick=()=>{const k=t.dataset.k;picked.has(k)?(picked.delete(k),sfx.unpick()):(picked.add(k),sfx.pick());
 store('sr_wz_picked',JSON.stringify([...picked]));paintKinds()};t.onkeydown=e=>{if(e.key===' '||e.key==='Enter'){e.preventDefault();t.click()}}});

// ---- connect: one card per pick, each lights up when its device says hello
const CARD={
 wiiu:{n:'Wii U',steps:['Download <b>saverelay.wuhb</b>.','Copy it to <code>SD:/wiiu/apps/</code> on your Wii U\u2019s SD card.','Open <b>SaveRelay</b> from the Wii U Menu. It finds this PC by itself.'],dl:'wiiu'},
 x360:{n:'Xbox 360',steps:['Download the Aurora script and unzip it.','Copy the <b>SaveRelay</b> folder to <code>Hdd1:\\Aurora\\User\\Scripts\\Utility\\</code> (FileZilla works great).','In Aurora press <b>Back</b>, then <b>Scripts \u2192 Utility Scripts \u2192 SaveRelay</b>, and type the address above.'],dl:'x360'},
 android:{n:'Ayn Thor & Android',steps:[`On the device, open its browser and go to <code>${esc(D.addr)}/get/android</code> to download the app.`,'Install and open <b>SaveRelay</b>. It finds this PC by itself.','Pick your emulator folders, like Cemu, and you\u2019re done.'],dl:'android'},
 vita:{n:'PS Vita',steps:['Download <b>SaveRelay-Vita.vpk</b>.','Copy it to your Vita (VitaShell\u2019s FTP or USB works) and install it with VitaShell.','Open <b>SaveRelay</b> on the Vita. It finds this PC by itself.'],dl:'vita'},
 cemu:{n:'Cemu on this PC',cemu:1}};
function cards(){const ks=KINDS.map(x=>x.k).filter(k=>picked.has(k));
 $('#cards').innerHTML=ks.map(k=>{const c=CARD[k];return `<div class="cc" data-k="${k}"><div class="hd"><div class="ic">${ico(k)}</div><b>${c.n}</b></div>`+
 (c.cemu?`<p class="small" style="color:var(--m);font-size:15px;margin:0 0 12px">Paste your Cemu folder (the one with <code>mlc01</code> inside). Then your Wii U and Thor can send saves straight into Cemu.</p>
 <div class="cemu"><input id="cemu" placeholder="C:\\Users\\you\\AppData\\Roaming\\Cemu" value="${esc(D.cemu_path)}" spellcheck="false"><button class="pill-btn" id="cemusave">Save</button></div>`
 :`<ol>${c.steps.map(s=>`<li>${s}</li>`).join('')}</ol><a class="dl" href="/get/${c.dl}" target="_blank" rel="noopener">${DL}Download</a>`)+
 `<div class="st" style="margin-top:16px"><i></i><span>${c.cemu?'Waiting for the folder':'Waiting for it to connect'}</span></div></div>`}).join('');
 const b=$('#cemusave');if(b)b.onclick=async()=>{b.textContent='Saving...';try{await fetch('/settings',{method:'POST',body:new URLSearchParams({pc_cemu_mlc:$('#cemu').value})})}catch(e){}
  b.textContent='Save';poll()};lit.clear();paintStatus()}
$('#copy').onclick=()=>{const done=()=>{$('#copy').textContent='Copied!';sfx.pick();setTimeout(()=>$('#copy').textContent='Copy',1600)};
 try{navigator.clipboard.writeText(D.addr).then(done,()=>{})}catch(e){}};

// ---- live status from the hub
let S={devices:[],games:0,latest:null,cemu:false},lit=new Set(),gamesAtStart=null;
const kindOf=d=>d.label==='Wii U'?'wiiu':d.label==='Xbox 360'||(d.platforms.length===1&&d.platforms[0]==='x360')?'x360':'android';
function have(k){return k==='cemu'?S.cemu:S.devices.some(d=>kindOf(d)===k)}
function paintStatus(){$$('#cards .cc').forEach(c=>{const k=c.dataset.k,ok=have(k);
 if(ok&&!lit.has(k)){lit.add(k);c.classList.add('ok');const d=S.devices.find(d=>kindOf(d)===k);
  c.querySelector('.st span').textContent=k==='cemu'?'Cemu found':'Connected'+(d&&d.label&&d.label!==CARD[k].n?' \u2014 '+d.label:'');
  if(cur===3)sfx.ok()}})}
async function poll(){try{const r=await fetch('/welcome/status',{cache:'no-store'});S=await r.json();
 if(gamesAtStart===null)gamesAtStart=S.games;paintStatus();if(cur===4)first();render()}catch(e){}}
setInterval(poll,2500);poll();

// ---- your first save
let firstShown='';
function first(){const g=S.latest,key=g?g.platform+'/'+g.game+'/'+S.games:'none';if(key===firstShown)return;firstShown=key;
 if(!g){$('#first').innerHTML=`<h2 class="rise">Send your first save</h2>
 <p class="lead rise d1">Open SaveRelay on any device you connected and upload a save. On the Wii U, pick a game and press <b>A</b>. It pops up here the moment it lands.</p>
 <div class="wait rise d2"><div class="dv l">${ico('pad',1.8)}</div><div class="dv r">${ico('cemu',1.8)}</div><span class="dot"></span><span class="dot"></span><span class="dot"></span></div>
 <p class="small rise d3">No rush. You can also do this later and continue now.</p>`;return}
 const art=g.art?`<img src="/api/icon/${encodeURIComponent(g.platform)}/${encodeURIComponent(g.game)}" alt="">`:`<div class="gi">${esc(g.name.slice(0,1))}</div>`;
 const fresh=gamesAtStart!==null&&S.games>gamesAtStart;
 $('#first').innerHTML=`<h2 class="rise">${fresh||!gamesAtStart?'Your first save is safe':'Your saves are already here'}</h2>
 <p class="lead rise d1">${fresh||!gamesAtStart?'It\u2019s on this PC now, ready to send to any of your other devices.':`${S.games} game${S.games===1?' is':'s are'} backed up. Here\u2019s the newest one.`}</p>
 <div class="game"><div>${art}</div><div><b>${esc(g.name)}</b><span>${esc(g.pname)} &middot; from ${esc(g.device)}</span></div></div>
 <p class="small rise d2">Open it on the hub page any time to send it somewhere or rewind it.</p>`;
 if(fresh){confetti();sfx.ok()}}

// ---- the summary
function summary(){const ks=KINDS.map(x=>x.k).filter(k=>picked.has(k)||have(k));
 $('#sum').innerHTML=ks.map(k=>`<span class="chip${have(k)?'':' no'}"><i></i>${esc(CARD[k].n)}${have(k)?'':' &middot; finish later'}</span>`).join('')+
 `<span class="chip"><i style="background:var(--a)"></i>${esc(($$('.th.on')[0]||{}).dataset?.n||'Theme')} theme</span>`}

// ---- confetti, in the theme's colours
function confetti(){if(reduce)return;const c=$('#cf'),g=c.getContext('2d'),dp=devicePixelRatio||1,W=c.width=innerWidth*dp,H=c.height=innerHeight*dp;
 const cs=getComputedStyle(document.documentElement),cols=['--a','--g','--t'].map(v=>cs.getPropertyValue(v).trim());
 const P=[...Array(170)].map((_,i)=>({x:W*(i%2?.3:.7),y:H*.62,vx:(Math.random()-.5)*W*.016+(i%2?W*.004:-W*.004),vy:-(Math.random()*H*.02+H*.01),
  r:Math.random()*6,vr:(Math.random()-.5)*.35,s:(Math.random()*7+5)*dp,c:cols[Math.random()*3|0],w:Math.random()*6}));
 let t=0;(function f(){g.clearRect(0,0,W,H);for(const p of P){p.vy+=H*.00055;p.vx*=.985;p.x+=p.vx;p.y+=p.vy;p.r+=p.vr;
  g.save();g.translate(p.x,p.y);g.rotate(p.r);g.scale(1,Math.cos(t*.1+p.w));g.fillStyle=p.c;g.globalAlpha=Math.max(0,1-t/210);g.fillRect(-p.s/2,-p.s/4,p.s,p.s/2);g.restore()}
  if(++t<210)requestAnimationFrame(f);else g.clearRect(0,0,W,H)})()}

// ---- moving between steps
const NEXT=['','Continue','Continue','Continue','Continue','Continue',''];
function render(){$('#dots').innerHTML=steps.map((_,i)=>`<i class="${i===cur?'on':i<cur?'done':''}"></i>`).join('');
 $('#bot').classList.toggle('hide',cur===0||cur===steps.length-1);$('#mark').classList.toggle('show',cur>0);
 $('#back').classList.toggle('gone',cur===0);let n=NEXT[cur];
 if(cur===2&&!picked.size)n='Skip for now';if(cur===3&&[...picked].some(k=>!have(k)))n='Finish later';
 if(cur===4&&!S.latest)n='Do this later';$('#next').firstChild.textContent=n+' '}
$('#next').insertBefore(document.createTextNode('Continue '),$('#next').firstChild);
$('#next').insertAdjacentHTML('beforeend','<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M5 12h14M13 6l6 6-6 6"/></svg>');
function enter(n){if(n===3)cards();if(n===4){firstShown='';first()}if(n===6){summary();setTimeout(()=>{confetti();sfx.ok()},350)}
 setTimeout(()=>{const f=steps[n].querySelector('.big,.th.on,.tile,input,.pill-btn');if(f&&n!==0){if(usingPad)padMark(f);f.focus({preventScroll:true})}},450)}
function go(n){n=Math.max(0,Math.min(steps.length-1,n));if(n===3&&!picked.size)n=cur<3?4:2;if(n===cur)return;
 const d=n>cur?1:-1,a=steps[cur],b=steps[n];a.className='step '+(d>0?'to-l':'to-r');b.className='step '+(d>0?'from-r':'from-l');
 b.scrollTop=0;void b.offsetWidth;b.className='step on';cur=n;(d>0?sfx.next:sfx.back)();render();enter(n)}
$$('[data-next]').forEach(b=>b.onclick=()=>go(cur+1));$('#next').onclick=()=>go(cur+1);$('#back').onclick=()=>go(cur-1);
async function finish(){try{await fetch('/welcome/done',{method:'POST'})}catch(e){}document.body.classList.add('bye');setTimeout(()=>location.href='/',reduce?0:420)}
$('#finish').onclick=finish;$('#skip').onclick=finish;
document.addEventListener('keydown',e=>{const tag=(document.activeElement||{}).tagName;if(tag==='INPUT')return;
 if(e.key==='Enter'&&(tag==='BODY'||!tag)){e.preventDefault();cur===steps.length-1?finish():go(cur+1)}
 else if(e.key==='Escape'&&cur>0)go(cur-1)});

// ---- controller: stick or d-pad moves, A picks, B goes back
let prev={};
function padMark(el){$$('.pf').forEach(x=>x.classList.remove('pf'));if(el)el.classList.add('pf')}
let usingPad=false;addEventListener('mousemove',()=>{usingPad=false;padMark(null)});addEventListener('focusin',e=>{if(!e.target.classList.contains('pf'))$$('.pf').forEach(x=>x.classList.remove('pf'))});
function pad(){const ps=navigator.getGamepads?[...navigator.getGamepads()].filter(Boolean):[];
 if(ps.length){const p=ps[0],bt=i=>!!(p.buttons[i]&&p.buttons[i].pressed),ax=p.axes||[];
  const now={a:bt(0),b:bt(1),start:bt(9),l:bt(14)||ax[0]<-.6,r:bt(15)||ax[0]>.6,u:bt(12)||ax[1]<-.6,d:bt(13)||ax[1]>.6};
  const hit=k=>now[k]&&!prev[k];if(Object.keys(now).some(hit))usingPad=true;
  if(hit('l')||hit('r')||hit('u')||hit('d')){const f=[...$$('button,a[href],[tabindex="0"],input',steps[cur]),...$$('#bot:not(.hide) button:not(.gone)')]
   .filter(el=>el.offsetParent);const i=f.indexOf(document.activeElement);const step=(hit('r')||hit('d'))?1:-1;
   const el=f[i<0?0:Math.max(0,Math.min(f.length-1,i+step))];if(el){padMark(el);el.focus();el.scrollIntoView({block:'nearest',behavior:'smooth'});tone(880,.05,.02,'triangle')}}
  if(hit('a')){const a=document.activeElement;a&&a!==document.body?a.click():(cur===steps.length-1?finish():go(cur+1))}
  if(hit('start'))cur===steps.length-1?finish():go(cur+1);
  if(hit('b')&&cur>0)go(cur-1);prev=now}
 requestAnimationFrame(pad)}
requestAnimationFrame(pad);
steps[0].className='step on';paintKinds();
})()"""


def render_welcome(addr):
    cur = pc_theme()
    themes = []
    for t in BUILTIN_THEMES:
        themes.append(dict(t, code=theme_code(t)))
    if cur["name"] not in {t["name"] for t in themes}:
        themes.insert(0, dict(cur, code=theme_code(cur)))
    data = {"themes": themes, "theme": cur["name"], "addr": addr, "cemu_path": CONFIG.get("pc_cemu_mlc", "")}
    logo = LOGO_SVG
    return (WELCOME_HTML.replace("__CSS__", WELCOME_CSS).replace("__LOGO__", logo)
            .replace("__ADDR__", html.escape(addr)).replace("__KEEP__", str(KEEP_VERSIONS))
            .replace("__FXJS__", FX_JS + ";window.srFx=srFx")
            .replace("__DATA__", json.dumps(data).replace("</", "<\\/"))
            .replace("__JS__", WELCOME_JS))


def get_file_url(kind):
    """Where /get/<kind> sends you: the file in the newest release, or the releases page."""
    name = GET_FILES.get(kind)
    if name and UPDATE_REPO:
        check_for_update()
        if UPDATE["assets"].get(name):
            return UPDATE["assets"][name]
    return f"https://github.com/{UPDATE_REPO}/releases"


class Handler(BaseHTTPRequestHandler):
    server_version = f"SaveRelayHub/{HUB_VERSION}"
    protocol_version = "HTTP/1.0"     # simplest possible for console clients

    def log_message(self, fmt, *args):
        print(f"  [{self.client_address[0]}] {fmt % args}")

    def send(self, code, body, ctype="text/plain; charset=utf-8", extra=None):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def err(self, code, msg):
        return self.send(code, f"ERR {msg}\n")

    def parts(self):
        u = urlparse(self.path)
        return [x for x in u.path.split("/") if x], parse_qs(u.query)

    def ids_ok(self, *ids):
        if all(ID_RE.match(i) for i in ids):
            return True
        self.err(400, "bad id")
        return False

    @property
    def addr(self):
        return f"{self.server.public_ip}:{self.server.server_port}"

    def do_GET(self):
        p, q = self.parts()
        qv = lambda k, d="": (device_id if k in ("device", "exclude", "target") else str)(q.get(k, [d])[0])
        version = int(qv("version")) if qv("version").isdigit() else None

        if not p:
            # the very first time the PC app opens (nothing set up yet), start with the welcome tour
            if (is_pc_app() and not CONFIG.get("welcomed") and self.client_address[0] in ("127.0.0.1", "::1")
                    and not load_devices() and not all_games()):
                return self.send(302, "", extra={"Location": "/welcome"})
            return self.send(200, render_index(self.addr), "text/html; charset=utf-8")
        if p == ["welcome"]:
            return self.send(200, render_welcome(self.addr), "text/html; charset=utf-8")
        if p == ["welcome", "status"]:
            return self.send(200, json.dumps(welcome_status()), "application/json", {"Cache-Control": "no-store"})
        if p[0] == "get" and len(p) == 2 and p[1] in GET_FILES:
            return self.send(302, "", extra={"Location": get_file_url(p[1])})
        if p == ["stats"]:
            return self.send(200, render_stats(self.addr), "text/html; charset=utf-8")
        if p == ["whats-new"]:
            return self.send(200, render_whats_new(self.addr), "text/html; charset=utf-8")
        if p == ["activity"]:
            return self.send(200, render_activity(self.addr), "text/html; charset=utf-8")
        if p == ["themes"]:
            return self.send(200, render_themes(self.addr, qv("notice")[:200]), "text/html; charset=utf-8")
        if p == ["themes", "make"]:
            try:
                start = parse_theme_code(qv("code")) if qv("code") else None
            except ValueError:
                start = None
            return self.send(200, render_theme_maker(self.addr, start), "text/html; charset=utf-8")
        if p[0] == "backgrounds" and len(p) == 2:
            path, ext = bg_file(p[1]) if BG_ID_RE.match(p[1]) else (None, None)
            if not path:
                return self.err(404, "no such picture")
            with open(path, "rb") as f:
                return self.send(200, f.read(), BG_MIME[ext], {"Cache-Control": "max-age=31536000, immutable"})
        if p[0] == "game" and len(p) == 3 and self.ids_ok(p[1], p[2]):
            return self.send(200, render_game(p[1], p[2], self.addr), "text/html; charset=utf-8")
        if p == ["report"]:
            return self.send(200, render_report(self.addr, qv("device")), "text/html; charset=utf-8")
        if p == ["api", "diagnostics"]:
            return self.send(200, diagnostics_text() + "\n")
        if p == ["backup", "restore"]:
            dest = qv("dir")
            if dest not in backup_settings()["dirs"]:
                return self.err(404, "not a backup folder")
            return self.send(200, render_restore(dest, self.addr), "text/html; charset=utf-8")
        if p[0] == "compare" and len(p) == 5 and p[3] == "waiting" and self.ids_ok(p[1], p[2]) and ID_RE.match(p[4]):
            body = render_waiting(p[1], p[2], p[4], self.addr)
            if not body:
                return self.send(303, b"", "text/plain", {"Location": f"/game/{quote(p[1])}/{quote(p[2])}"})
            return self.send(200, body, "text/html; charset=utf-8")
        if p[0] == "compare" and len(p) == 4 and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            body = render_compare(p[1], p[2], int(p[3]), self.addr)
            if not body:
                return self.err(404, "no such version")
            return self.send(200, body, "text/html; charset=utf-8")
        if p[0] == "x360" and len(p) == 3 and self.ids_ok("x360", p[1]) and p[2].isdigit():
            body = render_x360(p[1], int(p[2]), self.addr, qv("done"))
            return self.send(200, body, "text/html; charset=utf-8") if body else self.err(404, "no such version")
        if p[0] == "x360-file" and len(p) == 3 and self.ids_ok("x360", p[1]) and p[2].isdigit():
            _, data = read_version("x360", p[1], int(p[2]))
            pkg = next((k for n, k in x360_packages(data or b"") if n == qv("pkg")), None) if data else None
            if not pkg:
                return self.err(404, "no such save")
            try:
                blob = pkg.extract(qv("path"))
            except ValueError as e:
                return self.err(404, str(e))
            fname = re.sub(r"[^A-Za-z0-9_.-]", "_", qv("path").rsplit("/", 1)[-1]) or "file.bin"
            return self.send(200, blob, "application/octet-stream",
                             {"Content-Disposition": f'attachment; filename="{fname}"'})
        if p[0] != "api":
            return self.err(404, "not found")
        p = p[1:]

        if p == ["ping"]:
            return self.send(200, f"SAVERELAY {API_VERSION}\n")

        # the Activity page asks this to know when to refresh
        if p == ["activity-count"]:
            try:
                return self.send(200, str(os.path.getsize(activity_path())))
            except OSError:
                return self.send(200, "0")

        # a device reports something that happened on its side (e.g. "Restored Halo 3"):
        #   /api/log?device=..&kind=download|error|info&text=..&platform=..&game=..
        if p == ["log"]:
            plat, game = qv("platform"), qv("game")
            if (plat and not ID_RE.match(plat)) or (game and not ID_RE.match(game)):
                return self.err(400, "bad id")
            gname = game_title(plat, game) if plat and game else ""
            log_event(qv("kind") if qv("kind") in ("download", "error", "info") else "info", qv("text")[:200],
                      qv("device")[:40], plat, game, gname)
            return self.send(200, "OK\n")

        # this device's background picture (Wii U):  /api/background?device=..&have=<tag>  (see bg_wiiu_reply)
        if p == ["background"]:
            return self.send(200, bg_wiiu_reply(qv("device"), str(q.get("have", [""])[0])[:40]), "application/octet-stream")

        # every theme a console can pick (see themes_text)
        if p == ["themes"]:
            return self.send(200, themes_text())

        # What's new, for the consoles:  /api/whats-new?limit=6  (see whats_new_text)
        if p == ["whats-new"]:
            limit = int(qv("limit")) if qv("limit").isdigit() else 6
            return self.send(200, whats_new_text(max(1, min(limit, 20))))

        # The PC app was opened again: show the window that's already running.
        # Only this PC itself may ask, so nothing on the network can pop windows up.
        if p == ["app", "show"]:
            if self.client_address[0] not in ("127.0.0.1", "::1") or not APP_SHOW:
                return self.err(404, "not found")
            APP_SHOW()
            return self.send(200, "OK\n")

        # update check:  /api/update?target=wiiu&have=1.0.0-beta.1  ->  "UPDATE <version>|<size>" or "OK <latest>"
        if p == ["update"]:
            target = qv("target")
            if target not in UPDATE_TARGETS:
                return self.err(400, "unknown target")
            # A device asking is a good moment to look again - but at most every 15 minutes,
            # so a room full of consoles can't run into GitHub's request limit.
            check_for_update(max_age=15 * 60)
            if is_newer(UPDATE["version"], qv("have")) and UPDATE_TARGETS[target][0] in UPDATE["assets"]:
                return self.send(200, f"UPDATE {UPDATE['version']}|{UPDATE['notes'].splitlines()[0][:100] if UPDATE['notes'] else ''}\n")
            return self.send(200, f"OK {UPDATE['version'] or qv('have')}\n")

        # the update file itself, fetched from GitHub by the hub
        if len(p) == 2 and p[0] == "update" and p[1] in UPDATE_TARGETS:
            names = {"wiiu": "Wii U app", "wiiu-plugin": "Wii U auto-backup plugin", "android": "Android app",
                     "x360": "Xbox 360 script", "hub": "hub", "pc": "PC app", "vita": "PS Vita app"}
            try:
                data = update_file(p[1])
            except Exception as e:
                log_event("error", f"Couldn't download the {names.get(p[1], p[1])} update: {e}", qv("device"))
                return self.err(502, f"couldn't download the update: {e}")
            if not data:
                return self.err(404, "no update file in the latest release")
            log_event("update", f"Sent SaveRelay {UPDATE['version']} to the {names.get(p[1], p[1])}", qv("device"))
            return self.send(200, data, "application/octet-stream")
        if p == ["games"]:
            return self.send(200, json.dumps(all_games()), "application/json")

        # text list for consoles:  game|name|version|time|size|device|hash|sent_to_you|your_last_synced_hash
        if len(p) == 2 and p[0] == "list" and self.ids_ok(p[1]):
            if p[1] == "x360":
                x360_fix_hashes()
            me = qv("device")
            lines = []
            devs = load_devices()
            for game, meta in list_platform(p[1]):
                l = meta["versions"][-1]
                name = meta["name"].replace("|", "/").replace("\n", " ")
                mine = "1" if me and meta.get("inbox", {}).get(me) == l["id"] else "0"
                base = meta.get("synced", {}).get(me, {}).get("hash", "") if me else ""
                lines.append(f"{game}|{name}|{l['id']}|{l['time']}|{l['size']}|{device_label(l['device'], devs)}|{l.get('hash', '')}|{mine}|{base}")
            return self.send(200, "".join(x + "\n" for x in lines))

        # game names a console knows:  /api/names/x360?set=4D5307E6:Killer%20Is%20Dead;...  (set is optional)
        # answers id|name lines for every name the hub knows for that system
        if len(p) == 2 and p[0] == "names" and self.ids_ok(p[1]):
            pairs = [x.split(":", 1) for x in qv("set").split(";") if ":" in x]
            if pairs:
                learn_names(p[1], pairs)
            table = dict(_names().get(p[1], {}))
            for game, meta in list_platform(p[1]):
                if meta.get("name") and meta["name"] != game:
                    table.setdefault(game.upper(), meta["name"])
            return self.send(200, "".join(f"{k}|{v.replace('|', '/')}\n" for k, v in sorted(table.items())))

        # apps say hello:  /api/hello?device=ayn-thor&platforms=wiiu,gc&label=Ayn%20Thor
        if p == ["hello"]:
            dev = qv("device")
            if not ID_RE.match(dev or "-bad-"):
                return self.err(400, "bad device name")
            plats = [x for x in qv("platforms").split(",") if ID_RE.match(x)]
            register_device(dev, plats, qv("label")[:40])
            return self.send(200, f"SAVERELAY {API_VERSION}\n")

        # version history as text (newest first):  id|time|device|size|label
        if len(p) == 3 and p[0] == "history" and self.ids_ok(p[1], p[2]):
            meta = load_meta(p[1], p[2])
            return self.send(200, "".join(
                f"{v['id']}|{v['time']}|{device_label(v['device'])}|{v['size']}|{v.get('label', '').replace('|', '/')}\n"
                for v in reversed(meta["versions"])))

        # the game's real icon (from the save itself), PNG
        if len(p) == 3 and p[0] == "icon" and self.ids_ok(p[1], p[2]):
            ip = game_art(p[1], p[2])      # its own icon, else its cover
            if not ip:
                return self.err(404, "no icon")
            with open(ip, "rb") as f:
                return self.send(200, f.read(), "image/png", {"Cache-Control": "max-age=3600"})

        # name a version:  /api/label/wiiu/<game>/<version>?text=before%20final%20boss  (empty text clears)
        if len(p) == 4 and p[0] == "label" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            with lock:
                meta = load_meta(p[1], p[2])
                v = next((v for v in meta["versions"] if v["id"] == int(p[3])), None)
                if not v:
                    return self.err(404, "no such version")
                text = qv("text").strip()[:60]
                if text:
                    v["label"] = text
                else:
                    v.pop("label", None)
                save_meta(p[1], p[2], meta)
            return self.send(200, "OK\n")

        # pin a version so it's never cleared out:  /api/pin/wiiu/<game>/<version>?on=1   (on=0 unpins)
        if len(p) == 4 and p[0] == "pin" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            if not set_pinned(p[1], p[2], int(p[3]), qv("on") != "0"):
                return self.err(404, "no such version")
            return self.send(200, "OK\n")

        # restore preview:  /api/compare/wiiu/<game>/<version>
        # first line: current id|old id, then one line per file: status|name|size now|size then
        # (status changed/new/gone/same; size -1 = not there)
        if len(p) == 4 and p[0] == "compare" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            res = compare_versions(p[1], p[2], int(p[3]))
            if not res:
                return self.err(404, "no such version")
            cur, old, rows = res
            return self.send(200, f"{cur['id']}|{old['id']}\n" + "".join(
                f"{st}|{n.replace('|', '/')}|{a}|{b}\n" for st, n, a, b in rows))

        # now playing:  /api/nowplaying?device=wiiu&platform=wiiu&game=<id>&start=<unix>   (&stop=1 to clear)
        # with no device: list of what's playing,  device|label|platform|game|name|start
        if p == ["nowplaying"]:
            dev = qv("device")
            if not dev:
                return self.send(200, "".join(
                    f"{e['device']}|{e['label']}|{e['platform']}|{e['game']}|{e['name'].replace('|', '/')}|{e['start']}\n"
                    for e in now_playing_list()))
            if not ID_RE.match(dev):
                return self.err(400, "bad device")
            if qv("stop"):
                NOW_PLAYING.pop(dev, None)
            else:
                if not (ID_RE.match(qv("platform", "-")) and ID_RE.match(qv("game", "-"))):
                    return self.err(400, "bad id")
                start = int(qv("start")) if qv("start").isdigit() else int(time.time())
                NOW_PLAYING[dev] = {"platform": qv("platform"), "game": qv("game"), "start": start,
                                    "name": qv("name")[:100]}
            return self.send(200, "OK\n")

        # play time:  /api/playtime?platform=wiiu&game=...&device=wiiu&start=<unix>&seconds=1234
        if p == ["playtime"]:
            NOW_PLAYING.pop(qv("device"), None)   # the session is over
            if not (ID_RE.match(qv("platform", "-")) and ID_RE.match(qv("game", "-")) and ID_RE.match(qv("device", "-"))):
                return self.err(400, "bad id")
            try:
                add_playtime(qv("platform"), qv("game"), qv("device"), int(qv("start")), int(qv("seconds")))
            except ValueError:
                return self.err(400, "bad numbers")
            return self.send(200, "OK\n")

        # play time per game as text:  platform|game|total_seconds|sessions|last_played
        if p == ["stats"]:
            rows = []
            for key, g in load_stats().items():
                plat, _, game = key.partition("/")
                last = max((x["start"] + x["seconds"] for x in g["sessions"]), default=0)
                rows.append(f"{plat}|{game}|{g['total']}|{len(g['sessions'])}|{last}")
            return self.send(200, "".join(r + "\n" for r in rows))

        # a share file for a friend: a .saverelay file anyone can import into their own hub
        if len(p) in (3, 4) and p[0] == "share" and self.ids_ok(p[1], p[2]):
            v, data = read_version(p[1], p[2], int(p[3]) if len(p) == 4 and p[3].isdigit() else None)
            if not v:
                return self.err(404, "no save on hub")
            meta = load_meta(p[1], p[2])
            info = json.dumps({"saverelay": 1, "platform": p[1], "game": p[2], "name": meta["name"],
                               "version": v["id"], "label": v.get("label", ""), "from": v["device"]}).encode()
            share = build_tar([("saverelay-share.json", info), ("save.tar", data)])
            safe = re.sub(r"[^A-Za-z0-9]+", "-", meta["name"]).strip("-")[:40] or p[2]
            return self.send(200, share, "application/octet-stream",
                             {"Content-Disposition": f'attachment; filename="{safe}.saverelay"'})



        # where can a save go?   name|label|last_seen|kind
        if p == ["devices"]:
            rows = destinations(qv("platform"), qv("exclude"))
            return self.send(200, "".join(f"{n}|{l.replace('|', '/')}|{t}|{k}\n" for n, l, t, k in rows))

        # "I installed it" - clears the Sent to you flag
        if len(p) == 4 and p[0] == "ack" and self.ids_ok(p[1], p[2], p[3]):
            clear_inbox(p[1], p[2], p[3])
            if p[1] == "x360":      # the Aurora script calls this once a save is written
                gn = game_title(p[1], p[2])
                log_event("download", f"Restored {gn} on the console", p[3], p[1], p[2], gn)
            return self.send(200, "OK\n")

        if len(p) == 3 and p[0] == "versions" and self.ids_ok(p[1], p[2]):
            meta = load_meta(p[1], p[2])
            devs = load_devices()
            for v in meta.get("versions", []):
                v["device"] = device_label(v.get("device", ""), devs)
            return self.send(200, json.dumps(meta), "application/json")

        if p[0] == "save" and len(p) in (3, 4) and self.ids_ok(p[1], p[2]):
            if p[1] == "x360":
                x360_fix_hashes()
            if len(p) == 4:
                if not p[3].isdigit():
                    return self.err(400, "bad version")
                version = int(p[3])
            v, data = read_version(p[1], p[2], version)
            if not v:
                return self.err(404, "no save on hub")
            if p[1] == "x360" and qv("layout") == "unpacked":
                data = build_tar(x360_unpack(data))      # for XenDroid+ / Xenia
            if qv("device") and ID_RE.match(qv("device")):
                clear_inbox(p[1], p[2], qv("device"))
                set_synced(p[1], p[2], qv("device"), v)
                gn = game_title(p[1], p[2])
                log_event("download", f"Downloaded {gn} (v{v['id']})", qv("device"), p[1], p[2], gn)
            return self.send(200, data, "application/x-tar", {
                "X-Save-Version": str(v["id"]), "X-Save-Time": str(v["time"]),
                "X-Save-Hash": v.get("hash", ""),
                "Content-Disposition": f'attachment; filename="{p[2]}_v{v["id"]}.tar"'})

        # list files in a save:  path|size   (used by the Aurora script)
        if len(p) == 3 and p[0] == "files" and self.ids_ok(p[1], p[2]):
            v, data = read_version(p[1], p[2], version)
            if not v:
                return self.err(404, "no save on hub")
            extra = f"#version|{v['id']}|{v['time']}|{v.get('xuid', '')}\n"
            return self.send(200, extra + "".join(f"{n}|{s}\n" for n, s in tar_members(data)))

        # one file out of a save (used by the Aurora script)
        if len(p) == 3 and p[0] == "file" and self.ids_ok(p[1], p[2]):
            v, data = read_version(p[1], p[2], version)
            if not v:
                return self.err(404, "no save on hub")
            one = tar_extract_one(data, qv("path"))
            if one is None:
                return self.err(404, "no such file in save")
            # Xbox 360: a save from another profile is moved to the profile asking for it,
            # so the game accepts it (the version on the hub is left as it was).
            want = qv("xuid").upper()
            if p[1] == "x360" and re.match(r"^[0-9A-F]{16}$", want):
                import stfs
                if stfs.is_package(one):
                    try:
                        pkg = stfs.Package(one)
                        if pkg.profile_id != want:
                            one = pkg.set_owner(profile_id=want)
                    except stfs.StfsError:
                        pass
            return self.send(200, one, "application/octet-stream")

        # Aurora: "please fetch my save over FTP"
        if p == ["x360", "pull"]:
            files = [f for f in qv("files").split(",") if f]
            try:
                target = qv("target")
                if target and not ID_RE.match(target):
                    return self.err(400, "bad target")
                vid, new = x360_pull(qv("ip"), qv("title"), qv("xuid"), files, qv("name"),
                                     qv("device", "xbox360"), force=bool(qv("force")), target=target)
            except Conflict as c:
                l = c.latest
                gn = game_title("x360", qv("title").upper())
                log_event("conflict", f"Both changed: {gn} was also changed on {device_label(l['device'])}",
                          qv("device", "xbox360"), "x360", qv("title").upper(), gn)
                return self.send(409, f"ERR CONFLICT|{l['id']}|{device_label(l['device'])}|{l['time']}\n")
            except (OSError, ftplib.Error, ValueError, EOFError) as e:
                log_event("error", f"Couldn't fetch a save from the Xbox 360: {e}", qv("device", "xbox360"), "x360")
                return self.err(502, f"couldn't fetch from the Xbox: {e}")
            print(f"  stored x360/{qv('title').upper()} v{vid}" + ("" if new else " (unchanged)"))
            gn = game_title("x360", qv("title").upper())
            to = dict((n, l) for n, l, _, _ in destinations("x360")).get(target, "") if target else ""
            log_event("send" if to else "upload", (f"Sent {gn} (v{vid}) to {to}" if to else
                      f"Uploaded {gn} (v{vid})" + ("" if new else ", same as before")),
                      qv("device", "xbox360"), "x360", qv("title").upper(), gn)
            return self.send(200, f"OK {vid}\n")

        return self.err(404, "not found")

    def read_body(self, limit):
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return None
        if length <= 0 or length > limit:
            return None
        chunks, got = [], 0
        while got < length:
            c = self.rfile.read(min(1 << 16, length - got))
            if not c:
                return None
            chunks.append(c)
            got += len(c)
        return b"".join(chunks)

    def do_POST(self):
        p, q = self.parts()
        if p == ["welcome", "done"]:
            CONFIG["welcomed"] = 1
            save_config()
            return self.send(200, "OK\n")
        if len(p) == 2 and p[0] == "forget-device" and ID_RE.match(p[1]):
            log_event("info", f"Forgot the device {device_label(p[1])}")
            forget_device(p[1])
            self.send_response(303)
            self.send_header("Location", "/")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if len(p) == 3 and p[0] == "x360-mine" and self.ids_ok("x360", p[1]) and p[2].isdigit():
            form = parse_qs((self.read_body(4096) or b"").decode("utf-8", "ignore"))
            try:
                vid, _ = x360_make_mine(p[1], int(p[2]), form.get("pkg", [""])[0],
                                        form.get("profile", [""])[0], form.get("console", [""])[0])
            except (ValueError, tarfile.TarError) as e:
                return self.err(400, str(e))
            gn = game_title("x360", p[1])
            log_event("info", f"Moved {gn} to your profile (v{vid})", "", "x360", p[1], gn)
            self.send_response(303)
            self.send_header("Location", f"/x360/{quote(p[1])}/{vid}?done=" +
                             quote(f"Done! Version {vid} is yours. Open SaveRelay on your 360 to download it."))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if p == ["api", "import-360"]:
            body = self.read_body(MAX_UPLOAD)
            if not body:
                return self.err(400, "bad upload")
            try:
                title, vid = x360_import(q.get("name", [""])[0], body, q.get("profile", [""])[0])
            except ValueError as e:
                return self.err(400, f"that isn't an Xbox 360 save ({e})")
            gn = game_title("x360", title)
            log_event("upload", f"Imported {gn} (v{vid}) from a file", "", "x360", title, gn)
            return self.send(200, f"OK x360/{title}/{vid}\n")
        # import a .saverelay share file (sent as the raw request body by the hub page)
        if p == ["api", "import"]:
            body = self.read_body(MAX_UPLOAD)
            if body is None:
                return self.err(400, "bad upload")
            try:
                with tarfile.open(fileobj=io.BytesIO(body), mode="r:") as t:
                    info = json.loads(t.extractfile("saverelay-share.json").read())
                    save = t.extractfile("save.tar").read()
                plat, game = info["platform"], info["game"]
                if not (ID_RE.match(plat) and ID_RE.match(game)):
                    raise ValueError("bad ids")
                label = ("From " + str(info.get("from", "a friend")))[:60]
                vid, _ = store_save(plat, game, save, str(info.get("name", ""))[:100], "shared", label=label)
            except (KeyError, ValueError, tarfile.TarError, TypeError, AttributeError) as e:
                return self.err(400, f"that isn't a SaveRelay share file ({e})")
            gn = game_title(plat, game)
            log_event("upload", f"Imported {gn} (v{vid}), shared by {str(info.get('from', 'a friend'))[:40]}", "", plat, game, gn)
            return self.send(200, f"OK {plat}/{game}/{vid}\n")
        if len(p) == 4 and p[0] == "label" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            form = parse_qs((self.read_body(4096) or b"").decode("utf-8", "ignore"))
            with lock:
                meta = load_meta(p[1], p[2])
                v = next((v for v in meta["versions"] if v["id"] == int(p[3])), None)
                if v:
                    text = form.get("text", [""])[0].strip()[:60]
                    if text:
                        v["label"] = text
                    else:
                        v.pop("label", None)
                    save_meta(p[1], p[2], meta)
            self.send_response(303)
            self.send_header("Location", f"/game/{quote(p[1])}/{quote(p[2])}")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if len(p) == 4 and p[0] == "resolve" and self.ids_ok(p[1], p[2]) and ID_RE.match(p[3]):
            form = parse_qs((self.read_body(4096) or b"").decode("utf-8", "ignore"))
            keep = form.get("keep", [""])[0]
            try:
                res = resolve_waiting(p[1], p[2], p[3], keep) if keep in ("waiting", "hub") else None
            except (OSError, ValueError, tarfile.TarError) as e:
                return self.send(200, render_game(p[1], p[2], self.addr, f"Couldn't keep it: {e}"), "text/html; charset=utf-8")
            notice = ("" if res is None else f"Kept {device_label(p[3])}'s save. It's now the latest (v{res})." if res
                      else f"Kept the save that was already on the hub. {device_label(p[3])} should download it next time.")
            return self.send(200, render_game(p[1], p[2], self.addr, notice), "text/html; charset=utf-8")
        if len(p) == 4 and p[0] == "pin" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            form = parse_qs((self.read_body(4096) or b"").decode("utf-8", "ignore"))
            set_pinned(p[1], p[2], int(p[3]), form.get("on", ["1"])[0] != "0")
            self.send_response(303)
            self.send_header("Location", f"/game/{quote(p[1])}/{quote(p[2])}")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if len(p) == 4 and p[0] == "send" and self.ids_ok(p[1], p[2]) and p[3].isdigit():
            length = min(int(self.headers.get("Content-Length", "0") or 0), 4096)
            form = parse_qs(self.rfile.read(length).decode("utf-8", "ignore"))
            target = form.get("target", [""])[0]
            v, data = read_version(p[1], p[2], int(p[3]))
            if not v or (target and not ID_RE.match(target)):
                return self.err(404, "no such version")
            try:
                vid, _ = store_save(p[1], p[2], data, "", v["device"], target="" if target == PC_CEMU else target)
                if target == PC_CEMU and p[1] == "wiiu":
                    apply_to_pc_cemu(p[2], data)
                label = dict((n, l) for n, l, _, _ in destinations(p[1])).get(target, "")
                notice = f"Version {p[3]} is now the latest (v{vid})" + (f" and was sent to {label}." if target else ".")
                gn = game_title(p[1], p[2])
                log_event("send", f"Sent {gn} (v{p[3]}) to {label}" if target else f"Made v{p[3]} of {gn} the latest",
                          "", p[1], p[2], gn)
            except (OSError, ValueError, tarfile.TarError) as e:
                notice = f"Couldn't send it: {e}"
            return self.send(200, render_game(p[1], p[2], self.addr, notice), "text/html; charset=utf-8")
        if p == ["update-hub"]:
            try:
                log_event("update", f"Updating the hub to {UPDATE['version']}")
                self_update()
                body = page("Updating", '<div class="card"><b>Updating the hub...</b><p class="meta">It restarts by itself. '
                            'This page reloads in a few seconds.</p></div><script>setTimeout(()=>location.href="/",6000)</script>', self.addr)
                return self.send(200, body, "text/html; charset=utf-8")
            except Exception as e:
                log_event("error", f"Hub update failed: {e}")
                return self.err(500, f"update failed: {e}")
        if p == ["api", "backgrounds"]:
            try:
                pid = bg_add(self.read_body(BG_MAX))
            except ValueError as e:
                return self.err(400, str(e))
            log_event("info", "Added a background picture")
            return self.send(200, f"OK {pid}\n")
        if len(p) == 4 and p[:2] == ["api", "backgrounds"] and BG_ID_RE.match(p[2]) and p[3] == "wiiu":
            try:
                bg_add_wiiu(p[2], self.read_body(BG_WIIU_W * BG_WIIU_H * 3))
            except ValueError as e:
                return self.err(400, str(e))
            return self.send(200, "OK\n")
        if p in (["themes", "background"], ["themes", "background-delete"]):
            form = parse_qs((self.read_body(4096) or b"").decode("utf-8", "ignore"))
            f = lambda k: form.get(k, [""])[0]
            notice = ""
            if p[1] == "background-delete":
                if BG_ID_RE.match(f("pic")):
                    bg_delete(f("pic"))
                    notice = "Picture deleted."
            else:
                dev = "pc" if f("device") == "pc" else device_id(f("device"))
                if dev and dev in dict(bg_targets()):
                    pic = f("pic")
                    if pic == "none":
                        bg_set(dev, pid="")
                        notice = f"{dict(bg_targets())[dev]} has no background picture now."
                    elif BG_ID_RE.match(pic) and bg_file(pic)[0]:
                        bg_set(dev, pid=pic)
                        notice = ("The PC app now has your picture." if dev == "pc" else
                                  f"{dict(bg_targets())[dev]} gets your picture the next time SaveRelay opens there.")
                    elif f("dim").isdigit():
                        bg_set(dev, dim=int(f("dim")))
            self.send_response(303)
            self.send_header("Location", "/themes?notice=" + quote(notice) + "#pictures")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if p in (["themes", "use"], ["themes", "save"], ["themes", "delete"]):
            form = parse_qs((self.read_body(8192) or b"").decode("utf-8", "ignore"))
            code = form.get("code", [""])[0]
            notice = ""
            try:
                if p[1] == "delete":
                    delete_my_theme(form.get("name", [""])[0])
                    notice = "Theme deleted."
                else:
                    t = parse_theme_code(code) if code != "default" else DEFAULT_THEME
                    if p[1] == "use":
                        CONFIG["pc_theme"] = t
                        save_config()
                        notice = f"The PC app now uses {t['name']}."
                    else:
                        save_my_theme(t)
                        notice = f"Saved {t['name']} to your themes. Your Wii U and Thor can pick it too."
            except ValueError as e:
                notice = str(e)
            # back to the Themes page (where you were on it: see THEMES_JS)
            self.send_response(303)
            self.send_header("Location", "/themes?notice=" + quote(notice))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if p == ["backup"]:
            form = parse_qs((self.read_body(8192) or b"").decode("utf-8", "ignore"))
            act = form.get("act", [""])[0]
            dest = form.get("dir", [""])[0].strip().strip('"')
            b = backup_settings()
            if act == "add" and dest:
                if not os.path.isdir(dest):
                    return self.send(200, page("Backup", '<div class="card">That folder doesn\'t exist on this PC. '
                                     '<a class="btn" href="/#backup">Back</a></div>', self.addr), "text/html; charset=utf-8")
                if dest not in b["dirs"]:
                    b["dirs"].append(dest)
                save_config()
                threading.Thread(target=run_backup, args=(dest,), daemon=True).start()   # first backup right away
            elif act == "remove" and dest in b["dirs"]:
                b["dirs"].remove(dest)
                b["log"].pop(dest, None)
                save_config()
            elif act == "now" and dest in b["dirs"]:
                run_backup(dest, force=True)
            elif act == "hour":
                try:
                    b["hour"] = max(0, min(23, int(form.get("hour", ["3"])[0])))
                except ValueError:
                    pass
                save_config()
            self.send_response(303)
            self.send_header("Location", "/#backup")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if p == ["report", "open"]:
            link = (self.read_body(16384) or b"").decode("utf-8", "ignore").strip()
            # only ever the bug report form of SaveRelay's own repo
            if not link.startswith(REPORT_ISSUE_URL.format(repo=UPDATE_REPO)) or any(c in link for c in "\r\n\"'<> "):
                return self.err(400, "not a report link")
            try:
                import webbrowser
                ok = webbrowser.open(link)
            except Exception:
                ok = False
            return self.send(200, "OK\n" if ok else "ERR no browser\n")
        if p == ["backup", "restore"]:
            form = parse_qs((self.read_body(8192) or b"").decode("utf-8", "ignore"))
            dest, fpath = form.get("dir", [""])[0], form.get("file", [""])[0]
            if dest not in backup_settings()["dirs"] or fpath not in [x[1] for x in backup_list(dest)]:
                return self.err(404, "no such backup")
            try:
                n = restore_from_backup(fpath)
                notice = (f"Brought back {n} game{'s' * (n != 1)}." if n else
                          "Every game in that backup is already on this PC, so nothing needed bringing back.")
                log_event("info", f"Restored {n} game(s) from a backup")
            except (OSError, zipfile.BadZipFile, ValueError) as e:
                notice = f"Couldn't restore from that backup: {e}"
            return self.send(200, render_restore(dest, self.addr, notice), "text/html; charset=utf-8")
        if p == ["settings"]:
            length = min(int(self.headers.get("Content-Length", "0") or 0), 8192)
            form = parse_qs(self.rfile.read(length).decode("utf-8", "ignore"))
            CONFIG["pc_cemu_mlc"] = form.get("pc_cemu_mlc", [""])[0].strip().strip('"')
            save_config()
            self.send_response(303)
            self.send_header("Location", "/")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if len(p) != 4 or p[0] != "api" or p[1] != "save":
            return self.err(404, "not found")
        if not self.ids_ok(p[2], p[3]):
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            length = 0
        if length <= 0 or length > MAX_UPLOAD:
            return self.err(400, "bad length")
        chunks, got = [], 0
        while got < length:
            chunk = self.rfile.read(min(1 << 16, length - got))
            if not chunk:
                break
            chunks.append(chunk)
            got += len(chunk)
        if got != length:
            return self.err(400, "upload cut off")
        target = device_id(q.get("target", [""])[0])
        if target and not ID_RE.match(target):
            return self.err(400, "bad target")
        data = b"".join(chunks)
        if p[2] == "x360" and q.get("layout", [""])[0] == "unpacked":
            try:                                          # from XenDroid+ / Xenia: back into a 360 save
                x360_fix_hashes()
                with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as t:
                    files = [(m.name, t.extractfile(m).read()) for m in t.getmembers() if m.isfile()]
                data = x360_repack(p[3].upper(), files)
            except (tarfile.TarError, ValueError) as e:
                log_event("error", f"Couldn't turn an emulator save into a 360 save: {e}",
                          device_id(q.get("device", [""])[0])[:40], "x360", p[3].upper())
                return self.err(400, f"couldn't turn this into a 360 save: {e}")
        try:
            vid, new = store_save(p[2], p[3], data, q.get("name", [""])[0][:100],
                                  device_id(q.get("device", [""])[0])[:40], target=target if target != PC_CEMU else "",
                                  label=q.get("label", [""])[0], check_conflict=not q.get("force", [""])[0])
        except Conflict as c:
            l = c.latest
            gn = game_title(p[2], p[3])
            log_event("conflict", f"Both changed: {gn} was also changed on {device_label(l['device'])}",
                      device_id(q.get("device", [""])[0])[:40], p[2], p[3], gn)
            return self.send(409, f"ERR CONFLICT|{l['id']}|{device_label(l['device'])}|{l['time']}\n")
        except ValueError as e:
            log_event("error", f"Upload failed: {e}", device_id(q.get("device", [""])[0])[:40], p[2], p[3])
            return self.err(400, str(e))
        print(f"  stored {p[2]}/{p[3]} v{vid}" + ("" if new else " (unchanged)") + (f" -> {target}" if target else ""))
        gn = game_title(p[2], p[3])
        log_event("send" if target else "upload",
                  f"Uploaded {gn} (v{vid})" + ("" if new else ", same as before") +
                  (f" and sent it to {device_label(target)}" if target else ""),
                  device_id(q.get("device", [""])[0])[:40], p[2], p[3], gn)
        if target == PC_CEMU and p[2] == "wiiu":
            try:
                n = apply_to_pc_cemu(p[3], data)
                print(f"  put {n} files into Cemu on this PC")
            except (OSError, ValueError, tarfile.TarError) as e:
                return self.err(500, f"saved on hub, but couldn't put it in Cemu: {e}")
        return self.send(200, f"OK {vid}\n")


# ============================================================ discovery + main

def discovery_loop(port):
    """Answer "SAVERELAY?" broadcasts so apps can find the hub without typing an IP."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(("", DISCOVERY_PORT))
    except OSError as e:
        print(f"  (auto-discovery off: {e})")
        return
    while True:
        try:
            data, addr = s.recvfrom(64)
            if data.strip() == b"SAVERELAY?":
                s.sendto(f"SAVERELAY {port}".encode(), addr)
        except OSError:
            time.sleep(1)


def lan_ip():
    """The address other devices at home should use. Prefers a normal home-network
    address (192.168.x.x) over VPN addresses like Mullvad's or Tailscale's."""
    found = []
    try:
        found += socket.gethostbyname_ex(socket.gethostname())[2]
    except OSError:
        pass
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))
        found.append(s.getsockname()[0])
    except OSError:
        pass
    finally:
        s.close()
    found = [ip for ip in found if not ip.startswith("127.")]

    def rank(ip):
        if ip.startswith("192.168."):
            return 0
        if re.match(r"172\.(1[6-9]|2\d|3[01])\.", ip):
            return 1
        if ip.startswith("10."):
            return 2
        return 3          # 100.x (Tailscale) and anything else last
    return min(found, key=rank) if found else "127.0.0.1"


def note_first_setup():
    """Remember when this hub was first set up (the oldest save it has, or now). Used later for the
    early supporter badge; it never leaves this PC."""
    if CONFIG.get("first_setup"):
        return
    times = [g["first"] for g in all_games_first() if g.get("first")]
    CONFIG["first_setup"] = int(min(times + [time.time()]))
    save_config()


def all_games_first():
    out = []
    pdir_root = DATA_DIR
    if not os.path.isdir(pdir_root):
        return out
    for platform in os.listdir(pdir_root):
        if not ID_RE.match(platform):
            continue
        for game, meta in list_platform(platform):
            out.append({"first": min((v.get("time", 0) for v in meta["versions"]), default=0)})
    return out


def save_config():
    if CONFIG_PATH:
        with open(CONFIG_PATH, "w", encoding="utf-8") as f:
            json.dump(CONFIG, f, indent=2)


def load_config(path):
    global CONFIG_PATH
    CONFIG_PATH = path
    if os.path.exists(path):
        with open(path, "r", encoding="utf-8") as f:
            CONFIG.update(json.load(f))
    else:
        with open(path, "w", encoding="utf-8") as f:
            json.dump(CONFIG, f, indent=2)


def start_server(port=DEFAULT_PORT, data=None):
    """Start the hub in the background and return the server (used by the PC app too)."""
    global DATA_DIR
    DATA_DIR = data or os.path.join(os.path.dirname(os.path.abspath(__file__)), "saverelay_data")
    os.makedirs(DATA_DIR, exist_ok=True)
    load_config(os.path.join(DATA_DIR, "hub_config.json"))
    note_first_setup()
    srv = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    srv.public_ip = lan_ip()
    threading.Thread(target=discovery_loop, args=(port,), daemon=True).start()
    threading.Thread(target=update_loop, daemon=True).start()
    threading.Thread(target=covers_loop, daemon=True).start()
    threading.Thread(target=backup_loop, daemon=True).start()
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description="SaveRelay Hub")
    ap.add_argument("--port", type=int, default=DEFAULT_PORT)
    ap.add_argument("--data", default=os.path.join(here, "saverelay_data"), help="where saves are stored")
    args = ap.parse_args()
    srv = start_server(args.port, args.data)
    ip = srv.public_ip
    print("")
    print("  SaveRelay Hub " + HUB_VERSION)
    print("  ------------------------------------------------")
    print(f"  Hub address   {ip}:{args.port}")
    print(f"  Web page      http://{ip}:{args.port}/")
    print(f"  Saves folder  {DATA_DIR}")
    print("  ------------------------------------------------")
    print("  Apps find the hub automatically. If one can't,")
    print(f"  type in {ip}:{args.port} by hand.")
    print("  Windows asks about the firewall the first time:")
    print("  allow Python on Private networks.")
    print("")
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        print("  bye!")


if __name__ == "__main__":
    main()
