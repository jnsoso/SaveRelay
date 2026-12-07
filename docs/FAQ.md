# FAQ & troubleshooting

### The app says "Hub offline" / "Can't reach the hub"
1. Is the hub running on your PC? Open `http://localhost:8642` on the PC to check.
2. Same Wi-Fi? The console/handheld and the PC must be on the same home network (guest networks often block this).
3. **Windows Firewall:** the first time, Windows asks whether to allow Python. Choose **Private networks**.
   If you clicked away, search "Allow an app through Windows Firewall" and tick Python (Private).
4. Type the address by hand. It's shown in the hub window (e.g. `192.168.1.20:8642`).

### The app can't find the hub automatically
Auto-discovery uses a UDP broadcast that some routers (and mesh systems) block. Enter the address by hand; everything else works the same.
Giving your PC a fixed IP in your router settings means you'll never have to change it.

### The Wii U app says "Needs Aroma"
SaveRelay needs Aroma with the MochaPayload (included in the standard Aroma download) to read system save storage.

### A Wii U game doesn't see the save I downloaded
- Play the game once and save on that console first, so its save folder exists with the right permissions.
- Wii U ↔ Cemu: SaveRelay maps the account folder automatically (Cemu usually uses `80000001`).
  If you have several Wii U accounts, the save goes to the one that already has a save for that game, otherwise the first account.

### Xbox 360: "couldn't fetch from the Xbox"
The hub downloads 360 saves from **Aurora's FTP server**. Check it's on (Aurora → Settings → Network) and that
your PC can reach the Xbox. If you changed the FTP login, put it in `saverelay_data/hub_config.json`.

### Xbox 360: the game says the save is corrupt or belongs to someone else
360 saves are signed to the profile (and console) that made them. Restoring on the same profile works directly.
Moving to another profile or console needs re-signing with a tool like Horizon.

### Android: Cemu doesn't show the save
In Cemu: *Settings → General → Data storage → custom root*, and pick that **same** folder in SaveRelay.
SaveRelay can't reach Cemu's private app folder, so the custom root is required.

### The Thor's bottom screen doesn't show anything
Settings → *Use both screens* must be on. Some firmware versions don't report the second screen to apps;
SaveRelay then works on one screen.

### Where are my backups?
- Wii U: `SD:/wiiu/saverelay/backups/<title id>/`
- Xbox 360: `SaveRelay\Backups\` next to the script
- Android: a `SaveRelay backups` folder inside each emulator folder
- Hub: every upload is a version (the last 30, plus every named version, are kept) in `hub/saverelay_data/`

### Is it safe to put the hub on the internet?
No. The hub has no password and is meant for your home network only. Don't port-forward it. See [SECURITY.md](../SECURITY.md).

### How do I move the hub to a new PC?
Copy the `saverelay_data` folder next to `saverelay_hub.py` on the new PC.
