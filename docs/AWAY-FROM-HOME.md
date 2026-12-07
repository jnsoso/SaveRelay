# Using SaveRelay away from home

SaveRelay works on your home Wi-Fi out of the box. To sync from anywhere (say, your Thor on a trip),
use **[Tailscale](https://tailscale.com/)**. It's free for personal use and builds a private, encrypted network
between your own devices. No port forwarding, and nothing is exposed to the internet.

1. Install Tailscale on the PC (or Pi) running the hub, and sign in.
2. Install Tailscale on your Android device / Thor and sign in with the same account.
3. In the Tailscale app on the PC, note its Tailscale address (looks like `100.x.y.z`).
4. In SaveRelay on the Thor: **Settings → Hub**, enter `100.x.y.z:8642` and press Save.

That's it: SaveRelay now reaches your hub from anywhere with internet. At home it keeps working too.

**Consoles:** the Wii U and Xbox 360 can't run Tailscale, so they sync when they're at home. That's usually where
they are anyway. Saves you sent from the road are waiting for them as "Sent to you".

**Please don't** port-forward the hub on your router. It has no password. Tailscale is the safe way.
