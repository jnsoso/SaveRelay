# Security & privacy

- **SaveRelay is for your home network.** The hub has no accounts or passwords, so anyone on your network can
  read and upload saves. Never port-forward port 8642 or put the hub on the internet.
- **Nothing leaves your network.** SaveRelay has no cloud service, no analytics and no tracking. Saves, play time
  and device names stay in `hub/saverelay_data/` on your PC.
- The hub only accepts plain `.tar` saves, validates every name it uses as a path, and refuses paths containing `..`.
- Found a security problem? Please open an issue with as little detail as needed to describe it, or contact
  the maintainer privately first if it could put users' consoles at risk.
