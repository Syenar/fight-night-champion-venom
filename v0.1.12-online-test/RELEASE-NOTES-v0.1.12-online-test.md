**Test build (pre-release). Not the main release: for normal play use [v0.1.12](https://github.com/Syenar/fight-night-champion-venom/releases/tag/v0.1.12).** The updater never offers this build and it never changes another Venom install. Install it into a new, empty folder.

This is v0.1.12 plus **Venom Online**: player-hosted online fights and Gyms, with no EA servers needed. Online is **off** until you turn it on.

## What's new

- **ONLINE on the main menu** (it replaces Xbox LIVE). When Online is off, it offers to turn it on and restart.
- **Settings > ONLINE:** switch Online on or off, make a 1v1 invite code, join with a code, see your status, and back up your identity. The first time you turn it on, a notice explains what going online shares (your IP address with the players you fight, the public DHT/STUN servers, UPnP).
- **Restart when needed:** a RESTART NEEDED popup with RESTART NOW / LATER, and a "hold Y to restart" badge at the bottom of Settings. Online uses resolution 1x, and your own setting comes back when Online is off.
- **The game's own online menus work:** the online hub, Head-to-Head (ranked quick match and custom match search), Gyms (view, search, create), World Championship, Prize Fighting and online My Corner.
- **Deterministic build:** both PCs build the same simulation code from the same installer. Check this with `Start-Installed-TU2.ps1 -OnlineIdentity`.
- **The installer is the same as v0.1.12:** it installs straight from your original disc image, the TU2 package and the DLC files.

## How to test

Two PCs, each with its own copy of the game, TU2 and the same 12 DLC packs. See **TWO_PC_TEST_GUIDE.md** (attached) for the step-by-step test. Expected for this build:
- online build fingerprint `2590fe5060150f2d`
- simulation code hash `01c0dcdfcb736f6cc90600ae1ca568bfdeb8879e7a21af62261faa2e656c1bcb`

## Known limits

- **Not tested yet:** a real fight between two PCs, and gym play. This release is that first test.
- **Online leaderboards and high scores** show "Unable to retrieve content".
- **Lobbies** list nothing: the list keeps spinning, and B leaves.
- **The Fight Night Store** shows only the DLC you have installed.
- **Creating a gym** needs the on-screen keyboard and is untested.
- **A rare menu crash** ("unregistered function at guest address 0x8216BA7C") can happen. It is older than Venom Online and is being looked into.
- **Exact build tools on both PCs:** Microsoft C++ Build Tools 14.44.35207 and Windows SDK 10.0.26100 (servicing 7705). If the SDK isn't there, setup downloads it from Microsoft after you accept its license.
- **Online fights use resolution scale 1x.** They may run slower than offline fights on some PCs.

## Files

| File | SHA-256 |
|---|---|
| Venom-v0.1.12-online-test-Windows-installer.zip | `25a74247d254bd498c8242bd0c6ef7f06aee8e7f1972415f52db735c7398be02` |
| Venom-v0.1.12-online-test-source-only.zip | `d37f4594359bb1c011912ebc6f400ae1657c1c5c9925346b96ca5dd204c98737` |

No game data is included. You need your own copy of Fight Night Champion (Xbox 360), its Title Update 2 and the DLC.

