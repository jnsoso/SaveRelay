"""
End-to-end tests for the SaveRelay Hub. Starts a real hub on a free port with a
temporary data folder and talks to it over HTTP, the same way the apps do.

    python -m unittest discover -s tests -v
"""
import ftplib
import io
import json
import os
import shutil
import socket
import sys
import tarfile
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "hub"))
import saverelay_hub as hub  # noqa: E402

WW = "0005000010143500"   # an example Wii U title id


def make_tar(files):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as t:
        for path, data in files:
            ti = tarfile.TarInfo(path)
            ti.size = len(data)
            t.addfile(ti, io.BytesIO(data))
    return buf.getvalue()


def tga(w=4, h=4):
    hdr = bytes([0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, w, 0, h, 0, 32, 8])
    return hdr + bytes([10, 20, 30, 255]) * (w * h)


class FakeAuroraFTP(threading.Thread):
    """Just enough of an FTP server to stand in for Aurora's."""
    daemon = True

    def __init__(self, files):
        super().__init__()
        self.files = files
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(5)
        self.port = self.sock.getsockname()[1]

    def run(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.handle, args=(c,), daemon=True).start()

    def handle(self, c):
        f = c.makefile("rwb")

        def w(s):
            f.write((s + "\r\n").encode())
            f.flush()
        w("220 hi")
        ds = None
        while True:
            line = f.readline().decode().strip()
            if not line:
                break
            cmd, _, arg = line.partition(" ")
            cmd = cmd.upper()
            if cmd == "USER":
                w("331 pw")
            elif cmd == "PASS":
                w("230 ok")
            elif cmd == "TYPE":
                w("200 ok")
            elif cmd == "CWD":
                w("250 ok" if arg.endswith("/00000001") else "550 no")
            elif cmd == "PASV":
                ds = socket.socket()
                ds.bind(("127.0.0.1", 0))
                ds.listen(1)
                p = ds.getsockname()[1]
                w(f"227 Entering Passive Mode (127,0,0,1,{p >> 8},{p & 255})")
            elif cmd in ("RETR", "NLST"):
                data = self.files.get(arg) if cmd == "RETR" else "\r\n".join(self.files).encode()
                if data is None:
                    w("550 nf")
                    continue
                w("150 go")
                d, _ = ds.accept()
                d.sendall(data)
                d.close()
                ds.close()
                w("226 done")
            elif cmd == "QUIT":
                w("221 bye")
                break
            else:
                w("502 no")
        c.close()


class HubTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix="saverelay-test-")
        hub.DATA_DIR = os.path.join(cls.tmp, "data")
        os.makedirs(hub.DATA_DIR)
        hub.load_config(os.path.join(hub.DATA_DIR, "hub_config.json"))
        hub.Handler.log_message = lambda *a: None      # keep test output clean
        hub.print = lambda *a, **k: None
        cls.srv = hub.ThreadingHTTPServer(("127.0.0.1", 0), hub.Handler)
        cls.srv.public_ip = "127.0.0.1"
        cls.base = f"http://127.0.0.1:{cls.srv.server_port}"
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        shutil.rmtree(cls.tmp, ignore_errors=True)

    # ---------------------------------------------------------- helpers
    def get(self, path):
        with urllib.request.urlopen(self.base + path) as r:
            return r.read()

    def get_err(self, path):
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.get(path)
        return cm.exception.code, cm.exception.read().decode()

    def post(self, path, data):
        req = urllib.request.Request(self.base + path, data=data, method="POST")
        with urllib.request.urlopen(req) as r:
            return r.read().decode()

    def upload(self, platform, game, files, **q):
        return self.post(f"/api/save/{platform}/{game}?" + urllib.parse.urlencode(q), make_tar(files))

    def get_err_post(self, path, files):
        req = urllib.request.Request(self.base + path, data=make_tar(files), method="POST")
        with self.assertRaises(urllib.error.HTTPError) as cm:
            urllib.request.urlopen(req)
        return cm.exception.code, cm.exception.read().decode()

    def lines(self, path):
        return [l.split("|") for l in self.get(path).decode().splitlines() if l]

    # ---------------------------------------------------------- tests
    def test_welcome_tour(self):
        page = self.get("/welcome").decode()
        self.assertIn("Welcome to", page)
        self.assertIn("srFx", page)
        status = json.loads(self.get("/welcome/status"))
        self.assertIn("devices", status)
        self.assertEqual(self.post("/welcome/done", b""), "OK\n")
        self.assertEqual(hub.CONFIG.get("welcomed"), 1)

    def test_ping(self):
        self.assertTrue(self.get("/api/ping").startswith(b"SAVERELAY"))

    def test_upload_list_download_and_dedupe(self):
        files = [("user/80000001/save0.dat", b"hello"), ("meta/meta.xml", b"<x/>")]
        self.assertEqual(self.upload("wiiu", WW, files, name="Wind Waker", device="wiiu"), "OK 1\n")
        # identical content -> same version
        self.assertEqual(self.upload("wiiu", WW, files, name="Wind Waker", device="wiiu"), "OK 1\n")
        row = next(r for r in self.lines("/api/list/wiiu") if r[0] == WW)
        self.assertEqual(row[1], "Wind Waker")
        self.assertEqual(row[2], "1")
        data = self.get(f"/api/save/wiiu/{WW}")
        with tarfile.open(fileobj=io.BytesIO(data)) as t:
            self.assertIn("user/80000001/save0.dat", t.getnames())

    def test_content_hash_ignores_account_folder_and_meta(self):
        a = make_tar([("user/80000001/s.dat", b"x"), ("meta/meta.xml", b"one")])
        b = make_tar([("user/80000002/s.dat", b"x"), ("meta/meta.xml", b"two")])
        self.assertEqual(hub.content_hash(a, "wiiu")[0], hub.content_hash(b, "wiiu")[0])
        c = make_tar([("user/80000001/s.dat", b"y")])
        self.assertNotEqual(hub.content_hash(a, "wiiu")[0], hub.content_hash(c, "wiiu")[0])

    def test_rejects_bad_input(self):
        code, _ = self.get_err("/api/list/..%2Fetc")
        self.assertEqual(code, 400)
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.post("/api/save/wiiu/game1", b"not a tar at all" * 40)
        self.assertEqual(cm.exception.code, 400)
        code, _ = self.get_err("/api/save/wiiu/nothinghere")
        self.assertEqual(code, 404)

    def test_send_to_and_sent_to_you(self):
        game = "0005000010101c00"
        self.get("/api/hello?device=ayn-thor&platforms=wiiu,gc&label=Ayn%20Thor")
        self.get("/api/hello?device=wiiu&platforms=wiiu&label=Wii%20U")
        dests = self.lines("/api/devices?platform=wiiu&exclude=wiiu")
        self.assertIn("ayn-thor", [d[0] for d in dests])
        self.upload("wiiu", game, [("user/80000001/a", b"1")], device="wiiu", target="ayn-thor")
        mine = {r[0]: r[7] for r in self.lines("/api/list/wiiu?device=ayn-thor")}
        self.assertEqual(mine[game], "1")
        theirs = {r[0]: r[7] for r in self.lines("/api/list/wiiu?device=wiiu")}
        self.assertEqual(theirs[game], "0")
        self.get(f"/api/save/wiiu/{game}?device=ayn-thor")       # downloading clears it
        mine = {r[0]: r[7] for r in self.lines("/api/list/wiiu?device=ayn-thor")}
        self.assertEqual(mine[game], "0")

    def test_send_to_pc_cemu_remaps_account_and_backs_up(self):
        game = "0005000010145d00"
        cemu = os.path.join(self.tmp, "cemu")
        save = os.path.join(cemu, "mlc01", "usr", "save", "00050000", "10145d00", "user", "80000001")
        os.makedirs(save)
        with open(os.path.join(save, "slot.dat"), "wb") as f:
            f.write(b"old")
        hub.CONFIG["pc_cemu_mlc"] = cemu
        try:
            self.upload("wiiu", game, [("user/80000002/slot.dat", b"new"), ("meta/meta.xml", b"<m/>")],
                        device="wiiu", target="pc-cemu")
            with open(os.path.join(save, "slot.dat"), "rb") as f:
                self.assertEqual(f.read(), b"new")
            self.assertTrue(os.listdir(os.path.join(hub.DATA_DIR, "_pc_backups", "wiiu", game)))
        finally:
            hub.CONFIG["pc_cemu_mlc"] = ""

    def test_conflict_when_both_devices_changed(self):
        game = "0005000010180600"
        files = lambda t: [("user/80000001/s", t)]
        self.upload("wiiu", game, files(b"start"), device="wiiu")                    # Wii U v1
        self.get(f"/api/save/wiiu/{game}?device=ayn-thor")                           # Thor takes v1
        self.upload("wiiu", game, files(b"thor progress"), device="ayn-thor")        # Thor uploads v2
        # The Wii U kept playing from v1 and now uploads: both changed -> 409
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.upload("wiiu", game, files(b"wiiu progress"), device="wiiu")
        self.assertEqual(cm.exception.code, 409)
        body = cm.exception.read().decode()
        self.assertTrue(body.startswith("ERR CONFLICT|2|ayn-thor|"), body)
        # The list tells the Wii U what it last synced, so it can show "Both changed"
        row = next(r for r in self.lines("/api/list/wiiu?device=wiiu") if r[0] == game)
        self.assertEqual(row[8], hub.content_hash(make_tar(files(b"start")), "wiiu")[0])
        # Choosing "keep this one" uploads anyway; nothing is lost
        self.assertEqual(self.upload("wiiu", game, files(b"wiiu progress"), device="wiiu", force="1"), "OK 3\n")
        self.assertEqual(len(self.lines(f"/api/history/wiiu/{game}")), 3)
        # A device that's up to date uploads without any fuss
        self.get(f"/api/save/wiiu/{game}?device=ayn-thor")
        self.assertEqual(self.upload("wiiu", game, files(b"thor again"), device="ayn-thor"), "OK 4\n")

    def test_labels_are_kept_forever(self):
        game = "000500001012be00"
        old = hub.KEEP_VERSIONS
        hub.KEEP_VERSIONS = 3
        try:
            self.upload("wiiu", game, [("user/80000001/s", b"v1")], label="Before final boss")
            for i in range(2, 8):
                self.upload("wiiu", game, [("user/80000001/s", f"v{i}".encode())])
            hist = self.lines(f"/api/history/wiiu/{game}")
            ids = [int(h[0]) for h in hist]
            self.assertIn(1, ids)                     # named one survived
            self.assertEqual(hist[-1][4], "Before final boss")
            self.assertEqual(len(ids), 4)             # 3 newest + the named one
            self.get(f"/api/label/wiiu/{game}/7?text=Last%20one")
            self.assertEqual(self.lines(f"/api/history/wiiu/{game}")[0][4], "Last one")
        finally:
            hub.KEEP_VERSIONS = old

    def test_pinned_versions_are_kept_forever(self):
        game = "000500001012be01"
        old = hub.KEEP_VERSIONS
        hub.KEEP_VERSIONS = 3
        try:
            self.upload("wiiu", game, [("user/80000001/s", b"v1")])
            self.assertEqual(self.get(f"/api/pin/wiiu/{game}/1?on=1"), b"OK\n")
            for i in range(2, 8):
                self.upload("wiiu", game, [("user/80000001/s", f"v{i}".encode())])
            ids = [int(h[0]) for h in self.lines(f"/api/history/wiiu/{game}")]
            self.assertEqual(ids, [7, 6, 5, 1])       # 3 newest + the pinned one
            self.assertIn("pinned", self.get(f"/game/wiiu/{game}").decode())
            # unpinning from the page lets it be cleared out next time
            self.post(f"/pin/wiiu/{game}/1", b"on=0")
            self.upload("wiiu", game, [("user/80000001/s", b"v8")])
            self.assertNotIn(1, [int(h[0]) for h in self.lines(f"/api/history/wiiu/{game}")])
            self.assertEqual(self.get_err(f"/api/pin/wiiu/{game}/99")[0], 404)
        finally:
            hub.KEEP_VERSIONS = old

    def test_restore_preview(self):
        game = "000500001012be02"
        self.upload("wiiu", game, [("user/80000001/a", b"old"), ("user/80000001/b", b"same"),
                                   ("user/80000001/c", b"only then")])
        self.upload("wiiu", game, [("user/80000002/a", b"newer!"), ("user/80000002/b", b"same"),
                                   ("user/80000002/d", b"only now")])
        rows = self.lines(f"/api/compare/wiiu/{game}/1")
        self.assertEqual(rows[0], ["2", "1"])
        self.assertEqual(rows[1:], [["changed", "user/*/a", "6", "3"], ["new", "user/*/c", "-1", "9"],
                                    ["gone", "user/*/d", "8", "-1"], ["same", "user/*/b", "4", "4"]])
        page = self.get(f"/compare/wiiu/{game}/1").decode()
        self.assertIn("Restore v1", page)
        self.assertIn("1 file goes back to how it was; 1 file comes back", page)
        self.assertIn("(-3 B)", page)
        self.assertIn(f"/compare/wiiu/{game}/1", self.get(f"/game/wiiu/{game}").decode())
        self.assertEqual(self.get_err(f"/compare/wiiu/{game}/9")[0], 404)

    def test_health_check_turns_away_blank_saves(self):
        game = "000500001012be03"
        self.assertEqual(self.upload("wiiu", game, [("user/80000001/s", b"good save")]), "OK 1\n")
        code, msg = self.get_err_post(f"/api/save/wiiu/{game}", [("user/80000001/s", b"\0" * 4096)])
        self.assertEqual(code, 400)
        self.assertIn("looks broken", msg)
        code, msg = self.get_err_post(f"/api/save/wiiu/{game}", [("user/80000001/s", b"")])
        self.assertIn("looks broken", msg)
        self.assertEqual(len(self.lines(f"/api/history/wiiu/{game}")), 1)    # the good one is still the latest
        # a save that's much smaller than the one before is kept, with a warning
        self.upload("wiiu", game, [("user/80000001/s", os.urandom(40000))])
        self.upload("wiiu", game, [("user/80000001/s", b"tiny")])
        self.assertIn("Much smaller than the one before", self.get(f"/game/wiiu/{game}").decode())

    def test_both_changed_can_be_settled_on_the_pc(self):
        game = "000500001012be04"
        self.get("/api/hello?device=thor-b&platforms=wiiu&label=Thor")
        self.get("/api/hello?device=wiiu-b&platforms=wiiu&label=Wii%20U")
        self.upload("wiiu", game, [("user/80000001/s", b"start")], device="wiiu-b")
        self.get(f"/api/save/wiiu/{game}?device=thor-b")                      # both in sync
        self.upload("wiiu", game, [("user/80000001/s", b"thor played")], device="thor-b")
        code, msg = self.get_err_post(f"/api/save/wiiu/{game}?device=wiiu-b", [("user/80000002/s", b"wii u played")])
        self.assertEqual(code, 409)
        self.assertIn("Both changed", self.get("/").decode())
        game_page = self.get(f"/game/wiiu/{game}").decode()
        self.assertIn(f"/compare/wiiu/{game}/waiting/wiiu-b", game_page)
        cmp = self.get(f"/compare/wiiu/{game}/waiting/wiiu-b").decode()
        self.assertIn("which one do you keep", cmp)
        self.assertIn("Different", cmp)
        # keep the Wii U's: it becomes the latest and the warning goes away
        done = self.post(f"/resolve/wiiu/{game}/wiiu-b", b"keep=waiting")
        self.assertIn("Kept", done)
        hist = self.lines(f"/api/history/wiiu/{game}")
        self.assertEqual(hist[0][0], "3")
        self.assertNotIn("Both changed", self.get("/").decode())
        _, data = hub.read_version("wiiu", game)
        self.assertIn(b"wii u played", data)
        self.assertFalse(os.path.exists(hub.waiting_path("wiiu", game, "wiiu-b")))

    def test_both_changed_settles_when_the_device_chooses(self):
        game = "000500001012be05"
        self.upload("wiiu", game, [("user/80000001/s", b"start")], device="wiiu-c")
        self.get(f"/api/save/wiiu/{game}?device=thor-c")
        self.upload("wiiu", game, [("user/80000001/s", b"thor")], device="thor-c")
        self.get_err_post(f"/api/save/wiiu/{game}?device=wiiu-c", [("user/80000001/s", b"wiiu")])
        self.assertTrue(os.path.exists(hub.waiting_path("wiiu", game, "wiiu-c")))
        self.get(f"/api/save/wiiu/{game}?device=wiiu-c")                        # the Wii U took the hub's
        self.assertFalse(os.path.exists(hub.waiting_path("wiiu", game, "wiiu-c")))
        self.assertNotIn("waiting", hub.load_meta("wiiu", game).get("waiting", {}) or {"x": 1})

    def test_nightly_backup_and_restore(self):
        import zipfile
        dest = tempfile.mkdtemp(prefix="saverelay-backup-")
        try:
            game = "000500001012be06"
            self.upload("wiiu", game, [("user/80000001/s", b"backup me")], label="Before boss")
            hub.backup_settings()["keep"] = 2
            # add the folder from the page: the first backup runs right away
            self.post("/backup", urllib.parse.urlencode({"act": "add", "dir": dest}).encode())
            for _ in range(50):
                if hub.backup_list(dest):
                    break
                time.sleep(0.1)
            zips = hub.backup_list(dest)
            self.assertEqual(len(zips), 1)
            with zipfile.ZipFile(zips[0][1]) as z:
                self.assertIn(f"wiiu/{game}/meta.json", z.namelist())
                self.assertIn(f"wiiu/{game}/1.tar", z.namelist())
            # nothing changed: no new zip
            self.assertEqual(hub.run_backup(dest), (True, "Nothing changed since the last backup"))
            self.assertEqual(len(hub.backup_list(dest)), 1)
            # it's due again a day later, at or after the chosen hour, or anytime after 36 hours
            last = hub.backup_settings()["log"][dest]["last_ok"]
            self.assertFalse(hub.backup_due(dest, last + 3600))
            self.assertTrue(hub.backup_due(dest, last + 37 * 3600))
            # keeps only the newest few
            for i in range(3):
                os.utime(os.path.join(hub.game_dir("wiiu", game), "meta.json"), (time.time() + 100 * (i + 1),) * 2)
                time.sleep(0.01)
                ok, _ = hub.run_backup(dest, force=True)
                self.assertTrue(ok)
                newest = hub.backup_list(dest)[0][1]
                os.rename(newest, newest.replace(".zip", f"-{i}.zip"))   # different minute
            self.assertEqual(len(hub.backup_list(dest)), 2)
            # the home page shows the folder and its state
            home = self.get("/").decode()
            self.assertIn("Nightly backup", home)
            self.assertIn("Last backup", home)
            # restore: a game that's gone comes back with its history and name
            zip_path = hub.backup_list(dest)[0][1]
            shutil.rmtree(hub.game_dir("wiiu", game))
            self.assertIn("Restore from a backup", self.get("/backup/restore?dir=" + urllib.parse.quote(dest)).decode())
            done = self.post("/backup/restore", urllib.parse.urlencode({"dir": dest, "file": zip_path}).encode())
            self.assertIn("Brought back 1 game", done)
            self.assertEqual(self.lines(f"/api/history/wiiu/{game}")[0][4], "Before boss")
            # games already here are left alone
            self.assertEqual(hub.restore_from_backup(zip_path), 0)
            # an unplugged drive is reported, not crashed on
            gone = os.path.join(dest, "unplugged")
            hub.backup_settings()["dirs"].append(gone)
            ok, msg = hub.run_backup(gone)
            self.assertFalse(ok)
            self.assertIn("plugged in", msg)
            hub.backup_settings()["dirs"].remove(gone)
            # removing the folder stops backups but keeps the files
            self.post("/backup", urllib.parse.urlencode({"act": "remove", "dir": dest}).encode())
            self.assertNotIn(dest, hub.backup_settings()["dirs"])
            self.assertTrue(hub.backup_list(dest))
        finally:
            shutil.rmtree(dest, ignore_errors=True)

    def test_report_a_problem_with_diagnostics(self):
        hub.log_event("error", "Upload failed: test problem")
        text = self.get("/api/diagnostics").decode()
        self.assertIn("SaveRelay Hub", text)
        self.assertIn("Devices (", text)
        self.assertIn("Upload failed: test problem", text)
        self.assertNotIn(hub.CONFIG.get("x360_ftp_pass", "xboxftp") + "\n", text)   # no passwords
        page = self.get("/report").decode()
        self.assertIn("Send diagnostics", page)
        self.assertIn("no saves, no passwords", page)
        self.assertIn('href="/report"', self.get("/").decode())   # the footer link goes here
        # buttons always get the page's text colour, so they're readable on every theme
        self.assertIn("button.btn{color:var(--t)", page)
        # the PC app opens the report in the normal browser; nothing but the report form is allowed
        opened = []
        import webbrowser
        real = webbrowser.open
        webbrowser.open = lambda link: opened.append(link) or True
        try:
            link = hub.REPORT_ISSUE_URL.format(repo=hub.UPDATE_REPO) + "&device=PC%20app"
            self.assertEqual(self.post("/report/open", link.encode()), "OK\n")
            self.assertEqual(opened, [link])
            with self.assertRaises(urllib.error.HTTPError):
                self.post("/report/open", b"https://example.com/evil")
        finally:
            webbrowser.open = real

    def test_first_setup_is_remembered(self):
        hub.CONFIG.pop("first_setup", None)
        hub.note_first_setup()
        first = hub.CONFIG["first_setup"]
        self.assertLessEqual(first, time.time())
        hub.note_first_setup()                       # never changes once set
        self.assertEqual(hub.CONFIG["first_setup"], first)
        self.assertIn("Set up: ", hub.diagnostics_text())

    def test_icon_from_wii_u_save(self):
        game = "0005000010176900"
        self.upload("wiiu", game, [("user/80000001/s", b"1"), ("meta/iconTex.tga", tga())])
        png = self.get(f"/api/icon/wiiu/{game}")
        self.assertTrue(png.startswith(b"\x89PNG"))

    def test_playtime_and_now_playing(self):
        game = "000500001010ec00"
        self.get(f"/api/nowplaying?device=wiiu&platform=wiiu&game={game}&start={int(time.time()) - 600}")
        playing = self.lines("/api/nowplaying")
        self.assertEqual(playing[0][3], game)
        self.get(f"/api/playtime?platform=wiiu&game={game}&device=wiiu&start={int(time.time()) - 600}&seconds=600")
        self.assertEqual(self.lines("/api/nowplaying"), [])     # session over
        stats = {r[1]: int(r[2]) for r in self.lines("/api/stats")}
        self.assertEqual(stats[game], 600)
        # the same session reported twice only counts once
        self.get(f"/api/playtime?platform=wiiu&game={game}&device=wiiu&start={int(time.time()) - 600}&seconds=600")
        stats = {r[1]: int(r[2]) for r in self.lines("/api/stats")}
        self.assertEqual(stats[game], 600)

    def test_share_file_roundtrip(self):
        game = "0005000010110e00"
        self.upload("wiiu", game, [("user/80000001/s", b"friend's 100% save")], name="Tropical Freeze", device="wiiu")
        share = self.get(f"/api/share/wiiu/{game}")
        shutil.rmtree(hub.game_dir("wiiu", game))
        self.assertTrue(self.post("/api/import", share).startswith(f"OK wiiu/{game}/"))
        hist = self.lines(f"/api/history/wiiu/{game}")
        self.assertTrue(hist[0][4].startswith("From "))
        with self.assertRaises(urllib.error.HTTPError):
            self.post("/api/import", b"junk")

    def test_xbox360_pull_over_ftp(self):
        stfs = b"CON " + b"\0" * 0x168d + "Halo 3".encode("utf-16-be") + b"\0" * 0x9000
        ftp = FakeAuroraFTP({"SaveData1": stfs, "Profile": b"p" * 300})
        ftp.start()
        hub.CONFIG["x360_ftp_port"] = ftp.port
        try:
            r = self.get("/api/x360/pull?ip=127.0.0.1&title=4d5307e6&xuid=E0000ABCDEF12345&files=SaveData1,Profile")
            self.assertTrue(r.startswith(b"OK"))
            row = next(r for r in self.lines("/api/list/x360") if r[0] == "4D5307E6")
            self.assertEqual(row[1], "Halo 3")            # name read from the save itself
            files = self.lines("/api/files/x360/4D5307E6")
            self.assertEqual(files[0][3], "E0000ABCDEF12345")
            one = self.get("/api/file/x360/4D5307E6?path=00000001/Profile")
            self.assertEqual(one, b"p" * 300)
        finally:
            hub.CONFIG["x360_ftp_port"] = 21

    def test_updates(self):
        # pretend GitHub has a newer release (no real network in tests)
        import zipfile
        z = io.BytesIO()
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("SaveRelay/main.lua", "-- new script")
        saved = dict(hub.UPDATE)
        hub.UPDATE.update(checked=time.time(), tag="v9.0.0", version="9.0.0", notes="Faster syncing\nmore",
                          assets={"saverelay.wuhb": "x", "SaveRelay-Xbox360-Aurora.zip": "y"})
        hub.UPDATE_CACHE.clear()
        hub.UPDATE_CACHE[("v9.0.0", "saverelay.wuhb")] = b"WUHB"
        hub.UPDATE_CACHE[("v9.0.0", "SaveRelay-Xbox360-Aurora.zip")] = z.getvalue()
        try:
            self.assertEqual(self.get("/api/update?target=wiiu&have=1.0.0-beta.1").decode(), "UPDATE 9.0.0|Faster syncing\n")
            self.assertTrue(self.get("/api/update?target=wiiu&have=9.0.0").decode().startswith("OK"))
            # no APK in this release, so Android isn't offered it
            self.assertTrue(self.get("/api/update?target=android&have=1.0.0").decode().startswith("OK"))
            self.assertEqual(self.get("/api/update/wiiu"), b"WUHB")
            self.assertEqual(self.get("/api/update/x360"), b"-- new script")
            self.assertIn("9.0.0 is available", self.get("/").decode())
            self.assertEqual(self.get_err("/api/update?target=toaster&have=1")[0], 400)
        finally:
            hub.UPDATE.clear(); hub.UPDATE.update(saved); hub.UPDATE_CACHE.clear()

    def test_x360_tools(self):
        sys.path.insert(0, os.path.dirname(__file__))
        from test_stfs import build_package
        import stfs
        theirs = build_package([("savegame.dat", b"level 9")], profile="E0000FFFFFFFFFFF", title=0x584111F7)
        # a 360 save of mine teaches the hub my profile ID
        mine = build_package([("savegame.dat", b"level 1")], profile="E000012345678901", title=0x584111F7)
        hub.store_save("x360", "584111F7", hub.build_tar([("00000001/MyHalo", mine)]), "Halo 3", "x360", {"xuid": "E000012345678901"})
        out = self.post("/api/import-360?name=HaloSave", theirs)
        self.assertTrue(out.startswith("OK x360/584111F7/"), out)
        vid = int(out.strip().rsplit("/", 1)[1])
        page = self.get(f"/x360/584111F7/{vid}").decode()
        self.assertIn("your profile", page)                    # imported saves are made yours
        _, data = hub.read_version("x360", "584111F7", vid)
        (_, pkg), = hub.x360_packages(data)
        self.assertEqual(pkg.profile_id, "E000012345678901")
        self.assertTrue(pkg.header_hash_ok())
        self.assertEqual(self.get(f"/x360-file/584111F7/{vid}?pkg=00000001/HaloSave&path=savegame.dat"), b"level 9")
        # make an older version mine, by hand
        v2, _ = hub.x360_make_mine("584111F7", vid, "00000001/HaloSave", "E0000AAAABBBBCCC")
        _, data = hub.read_version("x360", "584111F7", v2)
        self.assertEqual(hub.x360_packages(data)[0][1].profile_id, "E0000AAAABBBBCCC")
        with self.assertRaises(ValueError):
            hub.x360_make_mine("584111F7", vid, "00000001/HaloSave", "nope")
        self.assertEqual(self.get_err("/x360-file/584111F7/999?pkg=x&path=y")[0], 404)
        # downloading on the 360 moves it to the asking profile automatically
        hub.store_save("x360", "584111F7", hub.build_tar([("00000001/HaloSave", theirs)]), "Halo", "x360", {"xuid": "E0000FFFFFFFFFFF"})
        got = self.get("/api/file/x360/584111F7?path=00000001/HaloSave&xuid=E000077778888999")
        p = stfs.Package(got)
        self.assertEqual(p.profile_id, "E000077778888999")
        self.assertTrue(p.header_hash_ok())

    def test_x360_for_emulators(self):
        """XenDroid+ / Xenia keep 360 saves unpacked; the hub turns them into packages and back."""
        sys.path.insert(0, os.path.dirname(__file__))
        from test_stfs import build_package
        import stfs
        game = "534507F1"
        orig = build_package([("savedata.bin", b"hulk smash" * 900)], profile="E000012345678901", title=0x534507F1)
        hub.store_save("x360", game, hub.build_tar([("00000001/HULKSAVE", orig)]), "The Incredible Hulk", "x360",
                       {"xuid": "E000012345678901"})
        # the emulator gets the files inside, and the fingerprint matches what it will compute
        r = urllib.request.urlopen(self.base + f"/api/save/x360/{game}?layout=unpacked&device=thor")
        tar, h = r.read(), r.headers["X-Save-Hash"]
        with tarfile.open(fileobj=io.BytesIO(tar)) as t:
            got = {m.name: t.extractfile(m).read() for m in t.getmembers() if m.isfile()}
        self.assertEqual(got, {"HULKSAVE/savedata.bin": b"hulk smash" * 900})
        self.assertEqual(hub.content_hash(make_tar(sorted(got.items())), "x360")[0], h)
        row = next(r for r in self.lines("/api/list/x360") if r[0] == game)
        self.assertEqual(row[6], h)
        # sending back the same files changes nothing
        out = self.post(f"/api/save/x360/{game}?layout=unpacked&device=thor", make_tar(sorted(got.items())))
        self.assertEqual(len(hub.load_meta("x360", game)["versions"]), 1, out)
        # a changed save becomes a new 360 package built on the 360's own header
        out = self.post(f"/api/save/x360/{game}?layout=unpacked&device=thor",
                        make_tar([("HULKSAVE/savedata.bin", b"level 2" * 100)]))
        self.assertTrue(out.startswith("OK 2"), out)
        _, data = hub.read_version("x360", game)
        (path, pkg), = hub.x360_packages(data)
        self.assertEqual(path, "00000001/HULKSAVE")
        self.assertEqual(pkg.profile_id, "E000012345678901")
        self.assertTrue(pkg.header_hash_ok())
        self.assertEqual(pkg.extract("savedata.bin"), b"level 2" * 100)
        # a game the 360 never had: a new package for your profile
        out = self.post("/api/save/x360/4E4D07F0?layout=unpacked&device=thor",
                        make_tar([("SPLATTERHOUSE/GameSave.sav", b"s" * 16384)]))
        self.assertTrue(out.startswith("OK"), out)
        _, data = hub.read_version("x360", "4E4D07F0")
        (_, pkg), = hub.x360_packages(data)
        self.assertEqual((pkg.title_id, pkg.profile_id), ("4E4D07F0", "E000012345678901"))
        self.assertEqual(pkg.extract("GameSave.sav"), b"s" * 16384)

    def test_activity(self):
        game = "00050000101AC000"
        self.upload("wiiu", game, [("user/80000001/a.dat", b"activity")], name="Activity Game", device="wiiu")
        self.get(f"/api/save/wiiu/{game}?device=ayn-thor")
        self.get("/api/log?device=wiiu&kind=error&text=" + urllib.parse.quote("Couldn't write the save"))
        events = hub.load_activity()
        self.assertEqual([e["kind"] for e in events[:3]], ["error", "download", "upload"])
        self.assertEqual(events[2]["text"], "Uploaded Activity Game (v1)")
        page = self.get("/activity").decode()
        self.assertIn("<b>Activity Game</b>", page)
        self.assertIn("Couldn&#x27;t write the save", page)
        self.assertNotEqual(self.get("/api/activity-count"), b"0")

    def test_season_themes(self):
        import datetime
        d = datetime.date
        self.assertEqual(hub.season_theme(d(2026, 12, 25))["author"], "Christmas")
        self.assertEqual(hub.season_theme(d(2026, 12, 24))["author"], "Christmas")
        self.assertEqual(hub.season_theme(d(2026, 12, 17))["author"], "Autumn")
        self.assertEqual(hub.season_theme(d(2026, 12, 23))["author"], "Winter")
        self.assertEqual(hub.season_theme(d(2026, 11, 25))["author"], "Thanksgiving")
        self.assertEqual(hub.season_theme(d(2026, 11, 24))["author"], "Autumn")
        self.assertEqual(hub.season_theme(d(2027, 1, 1))["author"], "New Year's")
        self.assertEqual(hub.season_theme(d(2026, 11, 26))["author"], "Thanksgiving")
        self.assertEqual(hub.season_theme(d(2026, 8, 1))["author"], "Summer")
        self.assertEqual(hub.season_theme(d(2026, 10, 31))["effect"], "spooky")
        self.assertEqual(hub.season_theme(d(2027, 3, 17))["effect"], "clovers")
        self.assertEqual(hub.season_theme(d(2026, 12, 25))["effect"], "festive")
        self.assertEqual(hub.season_theme(d(2026, 12, 28))["author"], "Winter")
        t = hub.season_theme(d(2027, 2, 14))
        self.assertEqual(t["name"], hub.AUTO_THEME)
        self.assertEqual(hub.parse_theme_code(hub.theme_code(t))["effect"], "hearts")
        lines = self.get("/api/themes").decode()
        self.assertIn("\tSeasons & holidays\t", lines)
        self.assertIn("\tHalloween\t", lines)
        self.assertIn("Seasons &amp; holidays", self.get("/themes").decode())

    def test_themes(self):
        t = next(x for x in hub.BUILTIN_THEMES if x["name"] == "Deep Ocean")
        code = hub.theme_code(t)
        self.assertTrue(code.startswith("SR1-") and len(code) < 90)
        self.assertEqual(hub.parse_theme_code("look at my theme: " + code + " :)"), t)
        with self.assertRaises(ValueError):
            hub.parse_theme_code("SR1-nope")
        # save one, it's offered to the consoles too
        mine = dict(t, name="Test Theme", accent="#123456")
        self.post("/themes/save", urllib.parse.urlencode({"code": hub.theme_code(mine)}).encode())
        lines = [l.split("\t") for l in self.get("/api/themes").decode().splitlines()]
        self.assertIn(["T", "mine", "Test Theme", "SaveRelay"] + [mine[k].lstrip("#") for k in hub.THEME_KEYS] + ["dots", "round", "bubbles"], lines)
        # an older code (no animated background) still reads, as no effect
        old = hub.theme_code(dict(t, effect="none"))
        self.assertEqual(hub.parse_theme_code(old)["effect"], "none")
        self.assertEqual(hub.parse_theme_code(code)["effect"], "bubbles")
        self.assertIn("srFx", self.get("/themes").decode())
        # use it on the PC: the page takes its colours
        self.post("/themes/use", urllib.parse.urlencode({"code": hub.theme_code(mine)}).encode())
        try:
            self.assertIn("#123456", self.get("/").decode())
            self.assertIn("Make a theme", self.get("/themes/make?code=" + code).decode())
        finally:
            hub.CONFIG.pop("pc_theme", None)
        self.assertNotIn("#123456", self.get("/").decode())

    def test_background_pictures(self):
        png = b"\x89PNG\r\n\x1a\n" + b"x" * 100
        with self.assertRaises(urllib.error.HTTPError):
            self.post("/api/backgrounds", b"not a picture")
        pid = self.post("/api/backgrounds", png).split()[1]
        self.assertEqual(self.get("/backgrounds/" + pid), png)
        self.get("/api/hello?device=my-wiiu&platforms=wiiu&label=Wii%20U")
        self.assertIn("Add a picture", self.get("/themes").decode())
        # no Wii U copy yet: the Wii U gets nothing
        self.post("/themes/background", urllib.parse.urlencode({"device": "my-wiiu", "pic": pid}).encode())
        self.assertEqual(self.get("/api/background?device=my-wiiu"), b"NONE\n")
        rgb = bytes(range(256)) * (1280 * 720 * 3 // 256)
        self.post(f"/api/backgrounds/{pid}/wiiu", rgb)
        got = self.get("/api/background?device=my-wiiu")
        head, _, px = got.partition(b"\n")
        self.assertEqual(head, f"BG {pid}-40 40 1280 720".encode())
        self.assertEqual(px, rgb)
        self.assertEqual(self.get(f"/api/background?device=my-wiiu&have={pid}-40"), b"SAME\n")
        self.post("/themes/background", urllib.parse.urlencode({"device": "my-wiiu", "dim": "60"}).encode())
        self.assertTrue(self.get("/api/background?device=my-wiiu").startswith(f"BG {pid}-60 60 ".encode()))
        # the PC app
        self.post("/themes/background", urllib.parse.urlencode({"device": "pc", "pic": pid}).encode())
        self.assertIn(f"/backgrounds/{pid}", self.get("/stats").decode())
        # deleting it takes it off every device
        self.post("/themes/background-delete", urllib.parse.urlencode({"pic": pid}).encode())
        self.assertEqual(self.get("/api/background?device=my-wiiu"), b"NONE\n")
        self.assertNotIn(f"/backgrounds/{pid}", self.get("/").decode())

    def test_covers(self):
        files = ["Legend of Zelda, The - The Wind Waker HD (Europe) (En,Fr,De).png",
                 "Legend of Zelda, The - The Wind Waker HD (USA, Asia) (En,Fr,Es).png",
                 "Captain Toad_ Treasure Tracker (USA).png", "Mario Kart 8 (USA) (Rev 2).png", "Mario Kart 8 (USA).png"]
        self.assertEqual(hub.cover_pick("The Legend of Zelda: The Wind Waker HD", files), files[1])
        self.assertEqual(hub.cover_pick("Captain Toad: Treasure Tracker", files), files[2])
        self.assertEqual(hub.cover_pick("Mario Kart 8", files), files[4])
        self.assertIsNone(hub.cover_pick("Splatoon", files))
        # a pretend libretro server: a game uploaded without an icon gets its cover
        png = b"\x89PNG\r\n\x1a\nCOVER"
        from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

        class Fake(BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                body = (png if self.path.endswith(".png") else
                        b'<a href="../">..</a><a href="Splatoon%20%28USA%29.png">x</a>')
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
        srv = ThreadingHTTPServer(("127.0.0.1", 0), Fake)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        old = hub.COVER_SERVER
        hub.COVER_SERVER = f"http://127.0.0.1:{srv.server_port}"
        hub._COVER_LISTS.clear()
        try:
            self.upload("wiiu", "0005000010176900", [("user/a.dat", b"x")], name="Splatoon", device="thor")
            hub.covers_pass()
            self.assertEqual(self.get("/api/icon/wiiu/0005000010176900"), png)
        finally:
            hub.COVER_SERVER = old
            srv.shutdown()

    def test_whats_new(self):
        text = "# Changelog\n\n## 1.2.0 - Big one\n\n### New\n- **Thing.** It does\n  stuff.\n### Fixed\n- **Bug.** Gone.\n\n## 1.1.0\n- Plain line\n"
        v = hub.parse_changelog(text)
        self.assertEqual([x["version"] for x in v], ["1.2.0", "1.1.0"])
        self.assertEqual(v[0]["title"], "Big one")
        self.assertEqual(v[0]["groups"][0], ("New", [("Thing", "It does stuff.")]))
        self.assertEqual(v[1]["groups"][0], ("Changes", [("Plain line", "")]))
        saved = dict(hub._CHANGELOG)
        hub._CHANGELOG.update(text=text, t=time.time())
        try:
            page = self.get("/whats-new").decode()
            self.assertIn("Version 1.2.0", page)
            self.assertIn("LATEST", page)
            self.assertIn("It does stuff.", page)
            txt = self.get("/api/whats-new").decode()
            self.assertEqual(txt.splitlines()[:3], ["V\t1.2.0\tBig one", "G\tNew", "I\tThing\tIt does stuff."])
        finally:
            hub._CHANGELOG.clear(); hub._CHANGELOG.update(saved)

    def test_forget_device(self):
        self.get("/api/hello?device=old-phone&platforms=wiiu&label=Old")
        self.assertIn("old-phone", hub.load_devices())
        self.post("/forget-device/old-phone", b"")
        self.assertNotIn("old-phone", hub.load_devices())

    def test_device_names_are_tidied_not_rejected(self):
        self.assertEqual(self.get("/api/hello?device=Alexs%20thor&platforms=wiiu&label=Thor").decode().split()[0], "SAVERELAY")
        self.assertEqual(hub.device_id("Alex's Thor!"), "Alexs-Thor")
        self.assertEqual(hub.device_id("ayn-thor"), "ayn-thor")

    def test_game_names_shared_by_consoles(self):
        # the Xbox 360 tells the hub the names in Aurora's game list
        body = self.get("/api/names/x360?set=" + urllib.parse.quote("4e4d07f0:Killer Is Dead;4D5307E6:Halo 3;bad id:x")).decode()
        self.assertIn("4E4D07F0|Killer Is Dead\n", body)
        self.assertIn("4D5307E6|Halo 3\n", body)
        self.assertNotIn("bad", body)
        self.assertEqual(hub.known_name("x360", "4e4d07f0"), "Killer Is Dead")
        self.assertEqual(hub.game_title("x360", "4E4D07F0"), "Killer Is Dead")
        # asking without set= just lists them
        self.assertIn("Killer Is Dead", self.get("/api/names/x360").decode())

    def test_version_order(self):
        order = ["0.9.9", "1.0.0-beta.1", "1.0.0-beta.2", "1.0.0-beta.10", "1.0.0", "1.0.1", "1.1.0"]
        for a, b in zip(order, order[1:]):
            self.assertTrue(hub.is_newer(b, a), f"{b} should be newer than {a}")
            self.assertFalse(hub.is_newer(a, b))
        self.assertFalse(hub.is_newer("", "1.0.0"))

    def test_web_pages_render(self):
        for path in ("/", "/stats", f"/game/wiiu/{WW}"):
            body = self.get(path).decode()
            self.assertIn("SaveRelay", body)


if __name__ == "__main__":
    unittest.main()


class VitaSaveLogicTest(unittest.TestCase):
    """Compiles the PS Vita app's save code (plain C) and runs it on this PC, then checks its
    fingerprint matches the hub's."""

    def test_vita_save_logic(self):
        import subprocess
        cc = shutil.which("gcc") or shutil.which("cc")
        if not cc:
            self.skipTest("no C compiler")
        tmp = tempfile.mkdtemp(prefix="saverelay-vita-")
        try:
            shared = os.path.join(HERE, "..", "wiiu", "source", "shared")
            vita = os.path.join(HERE, "..", "vita", "source")
            exe = os.path.join(tmp, "test_vita_saves")
            subprocess.run([cc, "-O1", "-w", "-I" + shared, "-I" + vita, os.path.join(HERE, "c", "test_vita_saves.c"),
                            os.path.join(vita, "vsaves.c"), os.path.join(shared, "tar.c"), os.path.join(shared, "sha1.c"),
                            "-o", exe], check=True)
            work = os.path.join(tmp, "run")
            os.makedirs(work)
            out = subprocess.run([exe], cwd=work, capture_output=True, text=True, timeout=60)
            self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
            self.assertIn("ALL PASSED", out.stdout)
            want = [l.split()[3] for l in out.stdout.splitlines() if l.startswith("HASH psp ULUS10041")][0]
            with open(os.path.join(work, "racer.tar"), "rb") as f:
                self.assertEqual(hub.content_hash(f.read(), "psp")[0], want, "the Vita and the hub agree on a save's fingerprint")
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class WiiUSaveLogicTest(unittest.TestCase):
    """Compiles the Wii U app's save code (plain C) and runs it against a real hub."""

    def test_c_save_logic_against_hub(self):
        import subprocess
        cc = shutil.which("gcc") or shutil.which("cc")
        if not cc:
            self.skipTest("no C compiler")
        tmp = tempfile.mkdtemp(prefix="saverelay-c-")
        try:
            src = os.path.join(HERE, "..", "wiiu", "source", "shared")
            exe = os.path.join(tmp, "test_saves")
            subprocess.run([cc, "-O1", "-w", "-I" + src, os.path.join(HERE, "c", "test_saves.c")] +
                           [os.path.join(src, f) for f in ("saves.c", "tar.c", "http.c", "sha1.c")] +
                           ["-o", exe], check=True)
            hub.DATA_DIR = os.path.join(tmp, "data")
            os.makedirs(hub.DATA_DIR)
            srv = hub.ThreadingHTTPServer(("127.0.0.1", 0), hub.Handler)
            srv.public_ip = "127.0.0.1"
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            try:
                out = subprocess.run([exe, tmp, f"127.0.0.1:{srv.server_port}"], capture_output=True, text=True, timeout=60)
            finally:
                srv.shutdown()
            self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
            self.assertIn("ALL PASSED", out.stdout)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class AuroraScriptTest(unittest.TestCase):
    """Runs the Xbox 360 Aurora script against a fake Aurora API (needs a `lua` binary)."""

    def test_aurora_script(self):
        import subprocess
        lua = shutil.which("lua5.4") or shutil.which("lua5.1") or shutil.which("lua")
        if not lua:
            self.skipTest("no lua interpreter installed")
        root = os.path.join(HERE, "..")
        out = subprocess.run([lua, "tests/lua/test_aurora.lua", "xbox360/SaveRelay/main.lua"],
                             cwd=root, capture_output=True, text=True, timeout=60)
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn("ALL PASSED", out.stdout)
