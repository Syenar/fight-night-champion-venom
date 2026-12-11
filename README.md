# Fight Night Champion Venom

Venom is an Xbox 360 Fight Night Champion native recompilation project. You supply your own game, matching title update and DLC. Commercial game data and generated game code are not distributed here.

[Join the Fight Night Champion Venom Discord](https://discord.gg/Pe3eXtbEH8) for release announcements, bug reports, and support.

## Current state

Development is active. The native TU2 source-build pipeline has built the runtime/GPU SDK, content helper and complete 219-object title, then installed and launched the game. Private tests completed a Jack Johnson Bare Knuckles bout and an XP-pack save/cold-restart check. A separate controller candidate completed a Rocky Marciano versus Joe Louis bout, including the corner prompt and round-two transition. These are bounded test results, not certification of every fighter, controller or game mode.

The Windows installer builds the game locally from owned files. The preview reached the main menu on a fresh profile and completed a Bare Knuckles match as Jack Johnson against Lennox Lewis. The v0.1.3 update fixed invisible fighters in the opening Bishop–Frost bout and verified the fix after reloading a migrated Champion save. [Latest Windows installer release](https://github.com/Syenar/fight-night-champion-venom/releases/latest)

Since v0.1.20 the game recognizes Xbox, PlayStation (DualSense, DualShock 4), Switch Pro and most other controllers through SDL, and DualSense adaptive triggers react to blocked and clean hits (INPUT settings: TRIGGER EFFECTS, TRIGGER EFFECT STRENGTH). Since v0.1.21 DISPLAY > 3D MODE offers TRUE STEREO, which renders each fight once per eye (menus stay depth-based SBS). Texture bugs and photo import remain in development.

## Venom Online (v0.1.13 and later)

Venom Online adds 1v1 fights between Venom players without EA servers. It is **off by default**; turn it on in **Settings > ONLINE** and restart the game.

- **Fights:** Play a Friend (invite code or same network), Ranked Quick Match and World Championship. Each fight runs on both PCs and the result is signed by both.
- **Gyms:** create a gym, find one with SEARCH GYMS, ask to join, and play gym spars. There is no central server: the owner's PC keeps the gym's signed record, members keep copies, and hosting passes to a backup if the owner disappears.
- **Friends (v0.1.18):** hold BACK for 1 second to open FRIENDS. Add friends from recent opponents, gym members or friend codes (with a six-word check), see who is online and send FIGHT requests that the other player accepts or declines. FRIENDS ONLY and trusted gyms are optional.
- **Updates:** the game checks for new releases and can update in place, keeping saves and settings.

Tested so far with two copies on one PC: Play a Friend, Ranked Quick Match, friend FIGHT requests, gym join and gym spars, each played to a signed decision. Not yet proven: play between two PCs over the internet (v0.1.19 reworked gym search and joining over the internet; tested on one PC so far), gym seasons in the game, and hosting handover in the game. When online, other players can see your IP address; see the release notes for privacy and firewall details.

The online source is in [native/online](native/online) (gym, network, crypto and fight-sync libraries, plus libsodium 1.0.22) and the game-side layer is [native/sdk/runtime/venom-online.patch](native/sdk/runtime/venom-online.patch). Release notes for each version are in [native/installer](native/installer).

The earlier [November 17 created-boxer milestone](native/GITHUB_MILESTONE_20261117.md) records the user-confirmed LAST versus George Foreman result and its exact scope.

## Build and install the native game

1. Download the Windows installer ZIP and extract the full archive into a short path. Open VenomInstaller.exe. [Latest Windows installer release](https://github.com/Syenar/fight-night-champion-venom/releases/latest)
2. Click **Browse** and choose the folder containing your extracted Xbox 360 game, matching TU2, and owned DLC, or their common parent. Click **Install**. Setup locates nearby inputs and prepares the required portable build tools.
3. If Setup asks for Microsoft C++ Build Tools, install the **Desktop development with C++** workload and a Windows SDK, then run Setup again.
4. Open the new output folder in **Venom Builds** and run its installed launcher using PowerShell 7. Keep the output folder because it contains the locally built game and its dependencies.

Setup can automatically copy profiles and saves from a verified previous install in the same **Venom Builds** folder. Use **Advanced** to select a previous install in a different location or specify the SDK and media paths manually. [Windows installer guide](native/installer/windows/README.md)

Older installer builds are kept on the [old-builds branch](https://github.com/Syenar/fight-night-champion-venom/tree/old-builds), and each version's source is in its release's source-only ZIP. From v0.1.18 the source is also on this branch and its git tag.

The source-only ZIP supports the manual command-line build, including the pinned SDK and LLVM versions. Keep game data and build output outside version control. [Native installer source workflow](native/installer/README.md)

## Other project components

The [runtime contract](native/runtime) is development scaffolding and does not launch the complete game by itself. The [browser launcher](web/launcher) is an SBS transport prototype; it does not provide standalone browser gameplay or game data. Browser and stereo work remain separate later milestones.

## Project guides

- [Installer source workflow](native/installer/README.md)
- [Windows installer front end](native/installer/windows/README.md)
- [Current engineering status](docs/STATUS.md)
- [Execution checklist](docs/FULL_GAME_EXECUTION_CHECKLIST.md)
- [Browser and SBS plan](docs/FULL_GAME_BROWSER_SBS_PLAN.md)

Proprietary files, extracted assets, generated title code and private runtime captures stay local and are excluded from releases.