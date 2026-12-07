# Run the hub on a Raspberry Pi, NAS or home server

The hub is tiny, so any always-on box works and your PC can stay off.

## Raspberry Pi (simplest, no Docker)
1. Use Raspberry Pi OS (it already has Python 3).
2. Copy `saverelay_hub.py` to the Pi, e.g. `/home/pi/saverelay/`.
3. Make it start by itself:
   ```
   sudo tee /etc/systemd/system/saverelay.service >/dev/null <<'UNIT'
   [Unit]
   Description=SaveRelay Hub
   After=network-online.target
   [Service]
   ExecStart=/usr/bin/python3 /home/pi/saverelay/saverelay_hub.py --data /home/pi/saverelay/data
   Restart=always
   User=pi
   [Install]
   WantedBy=multi-user.target
   UNIT
   sudo systemctl enable --now saverelay
   ```
4. Open `http://<pi-address>:8642` from any browser. Apps find it automatically.

## Docker / NAS (Synology, Unraid, TrueNAS...)
From the `hub` folder:
```
docker compose up -d
```
or
```
docker build -t saverelay-hub .
docker run -d --name saverelay --restart unless-stopped --network host -v /volume1/saverelay:/data saverelay-hub
```
Use **host networking** so auto-discovery works. If your NAS can't, publish ports `8642/tcp` and `8643/udp`
and type the hub address into each app.

## Notes
- "Send to: Cemu on this PC" only works when the hub runs on the PC that has Cemu.
- Back up the data folder now and then. It holds every save version.
