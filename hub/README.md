# SaveRelay Hub

**On Windows, use `SaveRelay-PC.exe` from the Releases page instead**: same hub, but as a normal
app with its own window and a tray icon (source: `saverelay_app.py`). The steps below are for
running the plain Python version.

1. Install Python 3 (Windows: tick "Add Python to PATH").
2. Double-click `Start SaveRelay Hub.bat` (macOS/Linux: `./start_hub.sh`).
3. Allow it through the firewall on Private networks.

Saves are stored in `saverelay_data/` next to this file. To move to a new PC, copy that folder.

Options: `python saverelay_hub.py --port 8642 --data D:\MySaves`

Xbox 360 FTP login (default `xboxftp` / `xboxftp`) can be changed in `saverelay_data/hub_config.json`.
