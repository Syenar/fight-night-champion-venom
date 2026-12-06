# Venom v0.1.13 — Venom Online

The first normal release with **Venom Online**: online 1v1 fights against other Venom players.
Online is **off by default**; with it off, the game plays exactly like v0.1.12.

**New:** Play a Friend (invite code or same network), Quick match, World Championship, back-to-back
fights, gyms (create, search, join, spars, standings, belts), leaderboards and ONLINE INFO.

**Turn it on:** Settings > ONLINE > ONLINE (NEXT START), accept the notice, restart the game.

**Please read before going online**
- Other players can see your IP address; the game uses public DHT/STUN servers and UPnP (when your router
  allows it), and shares gym data with gym members. Nothing of this happens while Online is off.
- The first online start shows a Windows Firewall prompt for `venom_fnc_tu2_dlc.exe`; allow it on your
  network.
- The first online start checks your game files: **15 minutes or more on a hard drive**. Leave the game
  running.
- **Both players need v0.1.13.** Earlier versions (including the v0.1.12-online-test build) cannot fight it.

**Fixed since the v0.1.12-online-test build**
- False desync reports: the fight check no longer compares controller timing values that each PC records
  from its own clock.
- A button press at the final bell no longer marks the fight as unverified.
- Gym hosting no longer flips between two installs that run the same player's identity.

**Install / update**
- New install: extract the installer ZIP, open `VenomInstaller.exe`, choose your game ISO, TU2 and the 12
  DLC packages, click Install.
- Update: the in-game UPDATE GAME row offers v0.1.13, or run the installer on your Venom Builds folder.
  Saves and settings are kept. v0.1.12-online-test users: run the v0.1.13 installer on that Venom Builds
  folder (the test build does not check for updates).
- Venom Online needs Microsoft C++ Build Tools 14.44.35207 and Windows SDK 10.0.26100 (servicing 7705).
  Use **Install C++ Build Tools** in the installer; if your SDK differs, setup downloads exactly that SDK
  from Microsoft after you accept Microsoft's license. An in-game update asks in a "Venom update" window;
  answering No stops it before anything is changed.

**Known limits:** a very slow fight load can drop the connection (restart and fight again); Play a
Friend is always 10 rounds; the bare-knuckle World Championship is untested online; the store shows only
installed DLC; keep RESOLUTION at 1x online.

Full notes: `native/installer/RELEASE-NOTES-v0.1.13.md` in the ZIP.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.13-Windows-installer.zip` | 2,827,862 bytes | `33a7bc162734ef402bdb977c530afa7f20f4aa770184676cdc3b8b7fd470d767` |
| `Venom-v0.1.13-source-only.zip` | 2,569,654 bytes | `1f0e958506245bbf6bf75de004d8293f22b183a1b0c93c038183ff0ba9134328` |
| `VenomInstaller.exe` (inside the installer ZIP) | 603,136 bytes | `7c34d094e22dc167ea6667ca1af4e2bf9be6a4f1a009ce9176c915a4dba85b4b` |

