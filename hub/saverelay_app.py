"""SaveRelay for Windows: the hub as a normal PC app.

No black command window. SaveRelay sits in the system tray (bottom right, by the
clock) and opens its own window when you click it: a real app window (pywebview,
which uses the Edge WebView2 that comes with Windows 10 and 11), not a browser tab.
Closing the window keeps SaveRelay running in the tray. Built into SaveRelay.exe by
GitHub Actions (see .github/workflows/build.yml); you can also run it with Python:

    pip install pystray pillow pywebview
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


def open_browser_window(port):
    """Fallback when the app window can't be used: Edge's app mode (no tabs or address bar)."""
    target = url(port)
    if sys.platform == "win32":
        for exe in (r"%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe",
                    r"%ProgramFiles%\Microsoft\Edge\Application\msedge.exe"):
            exe = os.path.expandvars(exe)
            if os.path.exists(exe):
                subprocess.Popen([exe, f"--app={target}", "--window-size=1180,860"])
                return
    webbrowser.open(target)


def ask_running_app_to_show(port):
    """SaveRelay is already open: ask it to bring its window to the front."""
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/app/show", timeout=3) as r:
            return r.status == 200
    except Exception:
        return False


# Shown in the window while SaveRelay restarts into a new version.
RESTARTING_HTML = """<!doctype html><html><head><meta charset="utf-8"><style>
html,body{margin:0;height:100%;background:#07080a;color:#f2f4f8;
  font-family:"Segoe UI Variable","Segoe UI",system-ui,sans-serif}
.wrap{height:100%;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:22px}
.ring{width:46px;height:46px;border-radius:50%;border:5px solid #181b21;border-top-color:#5b8cff;
  animation:spin .9s linear infinite}
@keyframes spin{to{transform:rotate(360deg)}}
h1{font-size:26px;font-weight:600;margin:0}
p{margin:0;color:#8a919e;font-size:15px}
</style></head><body><div class="wrap"><div class="ring"></div>
<h1>Updating SaveRelay&hellip;</h1><p>It'll open again by itself in a few seconds.</p></div></body></html>"""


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


# ---------------------------------------------------------------- Start menu

def start_menu_shortcut():
    """Put "SaveRelay" in the Start menu (never on the Desktop), so Windows search finds it by
    that name instead of "SaveRelay.exe". Redone only when the .exe has moved."""
    if sys.platform != "win32" or not getattr(sys, "frozen", False) or not os.environ.get("APPDATA"):
        return
    lnk = os.path.join(os.environ["APPDATA"], "Microsoft", "Windows", "Start Menu", "Programs", APP_NAME + ".lnk")
    marker = os.path.join(data_dir(), ".start_menu")
    exe = sys.executable
    try:
        if os.path.exists(lnk) and open(marker, encoding="utf-8").read() == exe:
            return
    except OSError:
        pass
    q = lambda v: v.replace("'", "''")
    ps = ("$s=(New-Object -ComObject WScript.Shell).CreateShortcut('%s');$s.TargetPath='%s';"
          "$s.WorkingDirectory='%s';$s.IconLocation='%s,0';$s.Description='SaveRelay';$s.Save()"
          % (q(lnk), q(exe), q(os.path.dirname(exe)), q(exe)))
    try:
        subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", ps], timeout=30,
                       creationflags=0x08000000, capture_output=True)    # CREATE_NO_WINDOW
        if os.path.exists(lnk):
            with open(marker, "w", encoding="utf-8") as f:
                f.write(exe)
    except (OSError, subprocess.SubprocessError):
        pass


# ---------------------------------------------------------------- tray app

def main():
    port = hub.DEFAULT_PORT
    background = "--background" in sys.argv
    after_update = "--after-update" in sys.argv

    # Tidy up after an update (the app used to be called SaveRelay-PC.exe).
    olds = [sys.executable + ".old", os.path.join(here(), "SaveRelay-PC.exe.old")]
    if os.environ.get("LOCALAPPDATA"):
        olds.append(os.path.join(os.environ["LOCALAPPDATA"], "SaveRelay", "update", "SaveRelay.old.exe"))
    olds.append(os.path.join(data_dir(), ".update", "SaveRelay.old.exe"))

    def tidy():
        # Right after an update the old version is still closing for a few seconds and its
        # file can't be deleted yet, so keep trying for a minute.
        for _ in range(30):
            left = []
            for old in olds:
                try:
                    os.remove(old)
                except FileNotFoundError:
                    pass
                except OSError:
                    left.append(old)
            if not left:
                return
            olds[:] = left
            time.sleep(2)
    threading.Thread(target=tidy, daemon=True).start()
    threading.Thread(target=start_menu_shortcut, daemon=True).start()
    # "Start with Windows" points at the .exe by name: keep it pointing at this one.
    try:
        if getattr(sys, "frozen", False) and autostart_enabled():
            set_autostart(True)
    except OSError:
        pass

    # Already running? Just show its window.
    if not port_free(port):
        if after_update:                      # the old version is still closing
            for _ in range(40):
                time.sleep(0.25)
                if port_free(port):
                    break
        if not port_free(port):
            if hub_running(port) and not ask_running_app_to_show(port):
                open_browser_window(port)     # an older SaveRelay without its own window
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

    try:
        import webview                        # pywebview: a real app window
    except Exception as e:
        print(f"  App window unavailable ({e}); using Edge instead.")
        webview = None

    state = {"window": None, "quitting": False, "visible": not background}

    def show_window():
        w = state["window"]
        if not w:
            return open_browser_window(port)
        try:
            w.show()
            w.restore()
            state["visible"] = True
            w.on_top = True                   # pop it in front of whatever's open...
            w.on_top = False                  # ...without keeping it there
        except Exception as e:
            print(f"  Couldn't show the window: {e}")

    def on_open(icon=None, item=None):
        show_window()

    def on_autostart(icon, item):
        set_autostart(not autostart_enabled())

    def on_folder(icon, item):
        if sys.platform == "win32":
            os.startfile(hub.DATA_DIR)

    def on_quit(icon, item):
        state["quitting"] = True
        icon.stop()
        try:
            srv.shutdown()
        finally:
            if state["window"]:
                state["window"].destroy()     # ends the window loop; main() then returns
            else:
                os._exit(0)

    def restart(new_exe):
        # Show "Updating..." in the window, start the new version, then leave. The new
        # copy waits for this one to let go of the port, then opens its own window.
        w = state["window"]
        visible = state["visible"]
        if w and visible:
            try:
                w.load_html(RESTARTING_HTML)
            except Exception:
                pass
            time.sleep(0.4)
        args = [new_exe, "--after-update"] + ([] if visible else ["--background"])
        flags = 0x00000008 | 0x00000200 if sys.platform == "win32" else 0   # DETACHED_PROCESS | NEW_PROCESS_GROUP
        # Start the new copy as a fresh app: without this it inherits this copy's unpacked
        # files folder and runs out of it, so Windows can't clean that folder up when this
        # copy closes ("Failed to remove temporary directory").
        env = {k: v for k, v in os.environ.items() if not (k.startswith("_PYI") or k.startswith("_MEI"))}
        env["PYINSTALLER_RESET_ENVIRONMENT"] = "1"
        subprocess.Popen(args, creationflags=flags, close_fds=True, env=env)
        try:
            srv.shutdown()
            srv.server_close()
        finally:
            os._exit(0)

    hub.APP_RESTART = restart
    hub.APP_SHOW = show_window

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
        if not background and not after_update and not webview:
            open_browser_window(port)
        if not background and not after_update:
            try:
                icon.notify("SaveRelay is running. Closing the window keeps it here by the clock.", "SaveRelay")
            except Exception:
                pass

    if not webview:
        icon.run(setup=ready)
        return

    # The tray icon gets its own thread; the window needs the main one.
    threading.Thread(target=icon.run, kwargs={"setup": ready}, daemon=True).start()

    window = webview.create_window(
        "SaveRelay", url(port), width=1180, height=860, min_size=(760, 560),
        hidden=background, background_color="#07080A", text_select=True)
    state["window"] = window

    def on_closing():
        # The X button hides the window; SaveRelay keeps running in the tray.
        if state["quitting"]:
            return True
        window.hide()
        state["visible"] = False
        return False

    window.events.closing += on_closing
    try:
        webview.start(private_mode=False, storage_path=os.path.join(data, "webview"))
    except Exception as e:
        # No WebView2 on this PC (rare on Windows 10/11): carry on with Edge instead.
        print(f"  App window failed ({e}); using Edge instead.")
        state["window"] = None
        if not background:
            open_browser_window(port)
        while not state["quitting"]:
            time.sleep(1)
    try:
        icon.stop()
    except Exception:
        pass
    os._exit(0)


if __name__ == "__main__":
    main()
