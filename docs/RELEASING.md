# Releasing a new version

Everything is automatic once it's set up. You never edit version numbers by hand.

## One-time setup: the Android signing key

Android only installs an update if it's signed with the same key as the app already
installed. So official builds are signed with one key, kept in a GitHub secret.

1. On GitHub, open the repo → **Settings** → **Secrets and variables** → **Actions**.
2. Click **New repository secret**.
3. Name: `SAVERELAY_SIGNING_KEY`. Value: paste everything in `saverelay-signing-key.txt`.
4. Click **Add secret**.

Keep a backup of that file somewhere safe (not in the repo). If it's lost, people have
to uninstall and reinstall the Android app once.

## Every release

1. On GitHub, go to **Releases** → **Draft a new release**.
2. Under **Choose a tag**, type the new version with a `v` in front, e.g. `v1.0.0-beta.2`,
   and pick **Create new tag on publish**.
3. Give it a title and a few lines about what changed. The first line is shown on the
   Wii U when it offers the update, so make it a short summary.
4. Tick **Set as a pre-release** for betas, then click **Publish release**.

GitHub Actions then builds everything with that version number and attaches the files
to the release (takes about 10 minutes).

## How people get it

Within a few hours, every SaveRelay hub notices the new release:

- The **hub page** shows an "Update available" banner with an **Update hub** button.
- The **Wii U app** offers the update when it's opened (and updates the auto-backup
  plugin too, if it's installed).
- The **Android app** shows an update banner; Android asks "Install update?".
- The **Xbox 360 script** gets an "Update SaveRelay" item in its menu.

Consoles download updates from the hub over your home network, because they can't
download from GitHub themselves.

Forks: change `UPDATE_REPO` near the top of `hub/saverelay_hub.py` to your own repo.
