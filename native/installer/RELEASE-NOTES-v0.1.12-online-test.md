# Venom v0.1.12-online-test — Test build (pre-release)

**This is a test build (pre-release).** The updater never
offers it, it never updates another Venom install in place, and it checks for no updates itself
(Settings > UPDATE shows TEST BUILD (V0.1.12) - NO UPDATES). Install it into a new, empty folder.

It is v0.1.11 (frozen 3D-preview fix, depth sliders hidden while SBS is off) plus Venom Online.

## New since the first pre-release (2026-12-01)

This rebuild of the same test version carries every online fix made since the first pre-release. Both
players must use this rebuild: it has a new online build fingerprint, and earlier builds of this test
version cannot fight it.

- **Full online fights.** Quick match (Ranked Quick Match) and **World Championship** searches pair two
  PCs and run the fight to a result signed by both. Fights use the game's own rules: **10 rounds of 2
  minutes** (before, every online fight ended after one 1-minute round, "Winner by Decision").
- **Play a Friend** works: the host creates the fight, the friend joins, both pick boxers and fight.
- **Back-to-back fights** in one session: after a fight ends, both players can start another one
  without restarting the game.
- **Leaderboards and high scores** open (no more "Unable to retrieve content").
- **ONLINE INFO** shows live counts (for example Players Online 2 when both PCs are online).
- **Gyms:** creating a gym, finding it with SEARCH GYMS (also on the same home network), join requests
  accepted from the host's player hub, member lists on both PCs, the gym hub, and gym spars (Invite to
  Fight) run to a result. Gym hosting follows the player's identity, and the gym survives a restart.
- **First online start checks the game files.** The first time the game starts online after the
  install, it checks your game files (the simulation identity). On a hard drive this can take **15
  minutes or more**; later starts reuse the result. Your friend can link
  (invite code or same network) before the check finishes: the link completes on its own once it does,
  and ONLINE INFO then shows Players Online 2. Before, the game gave up after 10 minutes and the PCs never
  finished linking.
- **Gym hosting fix:** when the same player's identity runs on two installs at once, the gym host no
  longer flips back and forth between them.
- **False desync reports fixed.** Fights were reported as desynced (and kept as unverified) although
  both PCs showed the same fight: the check compared controller timing values that each PC records from
  its own clock. Those values are no longer compared. **Both players must use this build:** the fight
  check changed, so it cannot be compared with earlier builds of this test version.
- **Fixes:** the menu crash "Call to invalid or unregistered function at guest address 0x8216BA7C"
  (an audio queue overflow) is fixed; the guest no longer hangs on fight loading; false desyncs from
  per-PC memory addresses are gone; files under very long install paths are read and written correctly
  (simulation identity, gym data).

## What's in it

- **Venom Online, off by default.** Settings > ONLINE > ONLINE (NEXT START). The first time you turn it
  on, a notice explains what going online means (IP visibility, the public DHT/STUN servers, UPnP,
  gym data). It applies at the next start; turning it off also applies at the next start. The main
  menu's ONLINE entry offers the same switch and RESTART NOW. While it is off the game behaves exactly
  as v0.1.11.
- **Online 1v1 fights** between two PCs over the Venom tunnel (invite code or quick match), with signed
  per-second fight streams, a two-signed result and a fight lockdown that never touches your saved
  settings.
- **Gyms** (ONLINE and GYM tabs, the game's own Online Gyms screens): create, invite, join, members,
  seasons, results, standings, weight classes, rivals, leaderboards, OWC belts, verification of
  disputed fights.
- **Deterministic build.** The installer always builds with the pinned toolchain (`--online`), so two
  PCs that build from the same installer get the same simulation code. The real crypto backend
  (libsodium 1.0.22) is built from the bundled source and checked against its pinned SHA-256.
- Launcher test aids: `-OnlineIdentity` (prints the online build fingerprint to compare between PCs;
  starts nothing), `-OnlineInvite` and `-OnlineJoin <code>` (1v1 invite code at start).

## What to check in the game

1. Both PCs show the same online build fingerprint (`-OnlineIdentity`).
2. The ONLINE switch and its first-time notice; the next start is online.
3. PC 1 makes a 1v1 invite, PC 2 joins, and a full fight ends with a result signed by both, with no
   desync.
4. A short gym test: create a gym on PC 1, join it from PC 2, play one gym fight, and both PCs show the
   same standings.
5. With Online off, the game is unchanged (saves, settings, offline bouts).

See TWO_PC_TEST_GUIDE.md (next to this package) for the step-by-step test.

## Known limits

- **First online start after install can take 15+ minutes on a hard drive** while the game files are
  checked (see above). Leave the game running; the link with your friend completes by itself.
- **Play a Friend is always 10 rounds:** the game greys out the round count and round length in the
  Play a Friend lobby, so they cannot be changed there.
- **A very slow fight load can drop the connection.** If one PC loads a fight much more slowly than the
  other (for example the first fight after the install on a hard drive, about 50 seconds or more after
  the other PC), the other player's game drops the connection after 15 seconds (the original game's
  own rule), and the slow PC can stay on the loading screen. Restart that game if needed and start the
  fight again; later loads are fast.
- A fight that still reports a desync is kept as **unverified** (it is not thrown away); please send
  its fight folder.
- The **bare-knuckle** World Championship has not been tested online.
- The first online start shows a **Windows Firewall** prompt for `venom_fnc_tu2_dlc.exe`; allow it on
  your network, or the PCs may not find each other.
- The Fight Night Store shows only the DLC you have installed.
- Two PCs have been tested on one machine and one home network so far; finding each other across the
  internet (DHT) is less reliable than on the same network.
- **Both PCs need the same pinned build tools:** Microsoft C++ Build Tools 14.44.35207 (Visual Studio
  2022 17.14) and Windows SDK 10.0.26100 servicing 7705. Newer versions may stay installed beside them.
  If the installed Windows SDK is a different servicing release (or missing), setup shows Microsoft's
  Windows SDK license and, after you accept it, downloads exactly that SDK from Microsoft (16 files, 74 MB,
  every file checked by hash) into `.venom-inputs` without installing it. Only the files the build reads
  are checked, so other components installed beside them (for example a Windows Driver Kit or optional
  Visual Studio parts) no longer stop the build.
- Both PCs need their own copy of the game, TU2 and the same DLC; the simulation identity also
  compares the game files, so both copies must be the same unmodified files.
- Keep resolution scale 1x for online fights (other scales refuse an online fight).
- The fight runs at a fixed rate, and FMA math is emulated in software for determinism, so it may be
  slower than v0.1.11 on some PCs.
- Some routers block direct connections; relays need a third Venom player. UPnP is used when the
  router allows it.
- Windows may ask whether to allow the game through the firewall; that choice is yours.
- Whole executables can differ between PCs when the build tools are installed in different folders
  (debug paths only); the simulation code hash must still be equal.

## Seamless install from your original files (installer update, same version)

- **Original files work directly.** Put your own Fight Night Champion Xbox 360 disc image (`.iso`), the
  Title Update 2 package (`TU_12K228L_000000C000000.00000000000G3`) and the 12 DLC packages (package files
  or the zips they came in) in one folder and choose it, or drop them onto the installer. Everything is
  detected by its content, not its name; already-extracted folders and Xenia content folders still work, also
  mixed with original files. Setup extracts them once into `Venom Builds\.venom-inputs\extracted-<id>`
  (game, update and DLC; about 6 GB, free space is checked first), checks the same hashes as before (retail
  `default.xex`, the startup files, TU2 `default.xexp`, all 52 DLC files) and reuses that copy next time.
  The game folder is built the way the launcher reads it: the disc files, every member of the disc's
  `databigs` archives as loose files, and the Fight Night Legends DLC folder under `datadlc\dlc_pack1`.
  The title update is also kept the way Xenia's Install Content keeps it (`000B0000\<package>`). Your
  original files are only read. RAR and 7z archives are not opened: extract them first (7-Zip).
- **Drag and drop.** Files and folders can be dropped onto the window or onto `VenomInstaller.exe`. Before,
  dropping onto the exe closed it at once without a message, and the window did not accept drops.
- **What you need, and a checklist.** The window lists the files you need (game, TU2, the 12 DLC packs by
  name) and, after you choose or drop files, shows Game, TU2 and DLC n of 12 with any missing pack named.
- **Build Tools.** When the Microsoft C++ Build Tools or the Windows SDK are missing, **Install C++ Build
  Tools** downloads Microsoft's signed bootstrapper and opens Microsoft's own installer with the needed
  components selected; you accept Microsoft's license there yourself.
