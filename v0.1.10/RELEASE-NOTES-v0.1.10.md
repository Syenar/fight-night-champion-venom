# Fight Night Champion Venom v0.1.10

A bug-fix release: black screens and the camera views added in v0.1.9. Like v0.1.9, it is a Windows installer: `VenomInstaller.exe` builds the game on your PC from your own Fight Night Champion files, title update 2 and DLC, and the download contains no game files or prebuilt game binaries. Running it on an existing `Venom Builds` folder (or UPDATE GAME in Settings > UPDATE) updates v0.1.9 in place. Saves and settings are kept.

## Fixes

- **Black screen at knockdown impact and in Champion/Career transitions.** The picture could go black while the game kept running, for example at the moment of a knockdown punch or between Champion/Career scenes. Fixed in the graphics renderer (`native/sdk/gpu/sdk.patch`): a hidden depth-only pass no longer takes over the final colour image.
- **Camera after a knockdown.** When a knocked-down boxer got up and the fight went on, your chosen view did not come back and **Back** did nothing until the next round. The camera now follows the game's own fight state, so your view and Back return as soon as the fight resumes. Replays, the knockdown fall and the count still use the game's own cameras while they are on screen. A replay camera the game leaves behind when you skip the between-round scenes is also ignored once the fight is running.
- **First person and behind view on the player 2 side.** These views always followed the boxer on the left (player 1), even when your controller was on the player 2 side. They now follow the boxer your controller drives. If two controllers are on sides, the first controller's boxer is used. With no controller on a side (CPU vs CPU), the game's camera is kept and Back does the game's own action.
- **Camera log.** The game log now gets one short `VENOM_CAMERA_SLOTS` line whenever the game's camera changes, and one `VENOM_CAMERA me=` line per round naming the boxer the views follow. This helps with bug reports.
- Settings > UPDATE shows UP TO DATE (V0.1.10).

All other features and known limitations are as in v0.1.9 (see `RELEASE-NOTES-v0.1.9.md`), except that the v0.1.9 note "After a knockdown, Back may not switch the camera again until the next round starts" is fixed.

## Known issues

- The black-screen fix was tested on knockdown hits and Champion fights. The between-rounds scene in Career mode has not been checked by hand yet. Please report it if it still goes black.
- Rarely, the graphics driver stops responding (DEVICE_HUNG) during a fight with 3D on, and the game closes. This also happened in earlier versions and is not caused by this release.

