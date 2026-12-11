"""SaveRelay for Windows: the hub as a normal PC app.

No black command window. SaveRelay sits in the system tray (bottom right, by the
clock) and opens its own window when you click it. Built into SaveRelay-PC.exe by
GitHub Actions (see .github/workflows/build.yml); you can also run it with Python:

    pip install pystray pillow
    pythonw saverelay_app.py

    --background   start hidden in the tray (used when starting with Windows)
"""
import os
import socket
import subprocess
import sys
import threading
import time
import urllib.request
import webbrowser

import saverelay_hub as hub

APP_NAME = "SaveRelay"
RUN_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"


def here():
    """Folder of SaveRelay.exe (or of this script)."""
    if getattr(sys, "frozen", False):
        return os.path.dirname(sys.executable)
    return os.path.dirname(os.path.abspath(__file__))


def resource(name):
    """A file bundled inside the .exe (or next to this script)."""
    base = getattr(sys, "_MEIPASS", here())
    return os.path.join(base, name)


def data_dir():
    """Saves go next to the app, so moving the folder moves everything. If that folder
    isn't writable (e.g. Program Files), use AppData instead."""
    d = os.path.join(here(), "saverelay_data")
    try:
        os.makedirs(d, exist_ok=True)
        test = os.path.join(d, ".write-test")
        open(test, "w").close()
        os.remove(test)
        return d
    except OSError:
        d = os.path.join(os.environ.get("LOCALAPPDATA", here()), APP_NAME, "saverelay_data")
        os.makedirs(d, exist_ok=True)
        return d


def url(port):
    return f"http://localhost:{port}/"


def hub_running(port):
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/ping", timeout=2) as r:
            return r.read().startswith(b"SAVERELAY")
    except OSError:
        return False


def port_free(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("0.0.0.0", port))
        return True
    except OSError:
        return False
    finally:
        s.close()


def open_window(port):
    """Open SaveRelay in its own app window (Edge's app mode: no tabs or address bar)."""
    target = url(port)
    if sys.platform == "win32":
        for exe in (r"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe",
                    r"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe"):
            exe = os.path.expandvars(exe)
            if os.path.exists(exe):
                subprocess.Popen([exe, f"--app={target}", "--window-size=1180,860"])
                return
    webbrowser.open(target)


# ---------------------------------------------------------------- start with Windows

def autostart_enabled():
    if sys.platform != "win32":
        return False
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY) as k:
            winreg.QueryValueEx(k, APP_NAME)
            return True
    except OSError:
        return False


def set_autostart(on):
    if sys.platform != "win32":
        return
    import winreg
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY, 0, winreg.KEY_SET_VALUE) as k:
        if on:
            cmd = f'"{sys.executable}" --background' if getattr(sys, "frozen", False) \
                else f'"{sys.executable.replace("python.exe", "pythonw.exe")}" "{os.path.abspath(__file__)}" --background'
            winreg.SetValueEx(k, APP_NAME, 0, winreg.REG_SZ, cmd)
        else:
            try:
                winreg.DeleteValue(k, APP_NAME)
            except OSError:
                pass


# ---------------------------------------------------------------- tray app

def main():
    port = hub.DEFAULT_PORT
    background = "--background" in sys.argv
    after_update = "--after-update" in sys.argv

    # Tidy up after an update.
    try:
        os.remove(sys.executable + ".old")
    except OSError:
        pass

    # Already running? Just show the window.
    if not port_free(port):
        if after_update:                      # the old version is still closing
            for _ in range(40):
                time.sleep(0.25)
                if port_free(port):
                    break
        if not port_free(port):
            if hub_running(port):
                open_window(port)
            return

    # A windowed .exe has nowhere to print to, so keep a small log file instead.
    data = data_dir()
    if sys.stdout is None or sys.stderr is None or getattr(sys, "frozen", False):
        log = os.path.join(data, "saverelay.log")
        try:
            if os.path.getsize(log) > 1_000_000:
                os.replace(log, log + ".1")
        except OSError:
            pass
        sys.stdout = sys.stderr = open(log, "a", buffering=1, encoding="utf-8", errors="replace")

    srv = hub.start_server(port, data)

    import pystray
    from PIL import Image

    def on_open(icon=None, item=None):
        open_window(port)

    def on_autostart(icon, item):
        set_autostart(not autostart_enabled())

    def on_folder(icon, item):
        if sys.platform == "win32":
            os.startfile(hub.DATA_DIR)

    def on_quit(icon, item):
        icon.stop()
        srv.shutdown()

    def restart(new_exe):
        # Start the new version FIRST. Stopping the tray icon ends the main thread, and
        # Python then exits right away, so anything after icon.stop() might never run
        # (that's how 1.0.0-beta.1 updated itself and then didn't come back).
        # The new copy waits for this one to let go of the port before it starts.
        flags = 0x00000008 | 0x00000200 if sys.platform == "win32" else 0   # DETACHED_PROCESS | NEW_PROCESS_GROUP
        subprocess.Popen([new_exe, "--after-update"], creationflags=flags, close_fds=True)
        try:
            srv.shutdown()
            srv.server_close()
        finally:
            os._exit(0)

    hub.APP_RESTART = restart

    image = Image.open(resource("logo.png"))
    icon = pystray.Icon(
        APP_NAME, image, f"SaveRelay - running at {srv.public_ip}:{port}",
        menu=pystray.Menu(
            pystray.MenuItem("Open SaveRelay", on_open, default=True),
            pystray.MenuItem(f"Hub address: {srv.public_ip}:{port}", None, enabled=False),
            pystray.Menu.SEPARATOR,
            pystray.MenuItem("Start with Windows", on_autostart, checked=lambda item: autostart_enabled()),
            pystray.MenuItem("Open saves folder", on_folder),
            pystray.Menu.SEPARATOR,
            pystray.MenuItem("Quit SaveRelay", on_quit),
        ),
    )

    def ready(icon):
        icon.visible = True
        if not background and not after_update:     # after an update the old window reloads itself
            open_window(port)
            try:
                icon.notify("SaveRelay is running. It stays here by the clock - click it any time.", "SaveRelay")
            except Exception:
                pass

    icon.run(setup=ready)


if __name__ == "__main__":
    main()
