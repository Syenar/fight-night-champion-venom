# Venom v0.1.13 — Venom Online

v0.1.13 is the first normal release with **Venom Online**: online 1v1 fights against other Venom
players. Online is **off by default**. While it is off, the game plays exactly like v0.1.12.

An existing Venom install (v0.1.11, v0.1.12, or the v0.1.12-online-test build) updates in place: your
saves and settings are kept, and everything that is replaced is backed up in `venom-backups`.

## What's new: Venom Online

- **Play a Friend:** one player creates the fight, the friend joins (with an invite code or on the same
  network), both pick boxers and fight.
- **Quick match** (Ranked Quick Match) and **World Championship:** the game finds another Venom player
  and runs the fight to a result that both PCs sign. Fights use the game's own rules (10 rounds of 2
  minutes).
- **Back-to-back fights:** after a fight, both players can start another one without restarting.
- **Gyms:** create a gym, find one with SEARCH GYMS, ask to join, see members, play gym spars, and follow
  standings, seasons and belts.
- **Leaderboards and high scores.**
- **ONLINE INFO** shows how many players are online.

### How to turn it on

1. Open **Settings > ONLINE** and set **ONLINE (NEXT START)** to on (or use ONLINE in the main menu).
2. The first time, a notice explains what going online means (see "Privacy" below). Accept it.
3. Restart the game (RESTART NOW). The game starts online from then on. Turning it off also applies at
   the next start.

### Privacy

When Online is on, other players can see your PC's IP address, the game uses public DHT and STUN servers
to find other players, asks your router to open a port (UPnP) when the router allows it, and shares your
gym data with the gym's members. Nothing of this happens while Online is off.

### Firewall

The first online start shows a **Windows Firewall** prompt for `venom_fnc_tu2_dlc.exe`. Allow it on your
network, or the PCs may not find each other. That choice is yours.

### First online start checks your game files

The first time the game starts online after installing or updating, it checks your game files. On a
hard drive this can take **15 minutes or more**; later starts reuse the result. Leave the game running.
A friend can already link with you during the check; the link completes by itself when the check ends.

### Both players need v0.1.13

Two PCs can only fight when both run v0.1.13 built by its installer (the game compares the fight code,
game files, TU2, DLC and fight settings). Earlier versions, including the v0.1.12-online-test build,
cannot fight v0.1.13. Both PCs need their own copy of the game, TU2 and the same DLC, unmodified.

### Fixed since the v0.1.12-online-test build

- **False desync reports fixed.** Fights were reported as desynced (and kept as unverified) although
  both PCs showed the same fight: the check compared controller timing values that each PC records from
  its own clock. Those values are no longer compared.
- **A button press at the final bell no longer marks the fight as unverified.** The last presses of a
  fight are not sent to the other PC once the result is in, so they could make the two PCs' checks
  differ in the final moments.
- **Gym hosting:** when the same player's identity runs on two installs at once, the gym host no longer
  flips back and forth between them.

## Install and update

- **New install:** extract `Venom-v0.1.13-Windows-installer.zip`, open `VenomInstaller.exe`, choose (or
  drop) your game ISO, the TU2 package and the 12 DLC packages, and click **Install**, as in v0.1.12.
- **Update:** Settings > UPDATE > UPDATE GAME in the game offers v0.1.13. You can also run the v0.1.13
  installer on your existing **Venom Builds** folder, or `Start-Installed-TU2.ps1 -Update`. Saves and
  settings are kept.
- **v0.1.12-online-test users:** that test build does not check for updates. Run the v0.1.13 installer on
  its Venom Builds folder; it updates the test install in place and keeps your saves and settings.
- **Build tools.** Venom Online is always built with one exact set of Microsoft tools, so every PC gets
  the same fight code: Microsoft C++ Build Tools **14.44.35207** (Visual Studio 2022 17.14) and Windows SDK
  **10.0.26100, servicing 7705**. Newer versions may stay installed beside them. If they are missing,
  click **Install C++ Build Tools** in the installer. If your installed Windows SDK is a different
  servicing release, setup shows Microsoft's Windows SDK license and, after you accept it, downloads exactly
  that SDK from Microsoft (16 files, about 74 MB, every file checked) into `.venom-inputs` without
  installing it.
- **Updating needs the same tools.** An update builds v0.1.13 exactly like a new install. When you
  update from the game (Settings > UPDATE > UPDATE GAME) and your Windows SDK is a different servicing
  release, a **Venom update** window opens Microsoft's license and asks whether you accept it: **Yes**
  downloads the SDK and continues the update, **No** stops **before changing anything** (your current
  version and saves are kept). If the C++ Build Tools are missing, a window offers to open Microsoft's
  installer for them, like the installer's **Install C++ Build Tools** button. You can also update by
  running `VenomInstaller.exe` from the v0.1.13 download on your Venom Builds folder, or with
  `Start-Installed-TU2.ps1 -Update` in a PowerShell window (answer `y` to the license question). Details of
  every update are in `runs\update-*.log`.
- The first build after updating rebuilds everything once (about as long as a new install).

## Known limits

- **A very slow fight load can drop the connection.** If one PC loads a fight much more slowly than the
  other (for example the first fight after the install on a hard drive, about 50 seconds or more after
  the other PC), the other player's game drops the connection after 15 seconds (the original game's
  own rule), and the slow PC can stay on the loading screen. Restart that game if needed and start the
  fight again; later loads are fast.
- **Play a Friend is always 10 rounds:** the game greys out the round count and length in the Play a
  Friend lobby.
- The **bare-knuckle** World Championship has not been tested online.
- The Fight Night Store shows only the DLC you have installed.
- A fight that still reports a desync is kept as **unverified** (it is not thrown away); please send
  its fight folder.
- Keep RESOLUTION at 1x for online fights (other scales are locked while Online is on).
- Online fights run at a fixed rate with software-emulated FMA math, so they can be a little slower than
  offline play on some PCs.
- Some routers block direct connections. Finding each other across the internet is less reliable than on
  the same home network.

## Files and checksums

<!-- Fill in after the final package build. -->

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.13-Windows-installer.zip` | TBD | TBD |
| `Venom-v0.1.13-source-only.zip` | TBD | TBD |
| `VenomInstaller.exe` (inside the ZIP) | TBD | TBD |
