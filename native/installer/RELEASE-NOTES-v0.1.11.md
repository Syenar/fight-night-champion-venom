# Fight Night Champion Venom v0.1.11 (prerelease)

A small update to the 3D settings. Like v0.1.10, it is a Windows installer: `VenomInstaller.exe` builds the game on your PC from your own Fight Night Champion files, title update 2 and DLC, and the download contains no game files or prebuilt game binaries. Running it on an existing `Venom Builds` folder (or UPDATE GAME in Settings > UPDATE) updates v0.1.10 in place. Saves and settings are kept.

## Changes

- **3D depth preview shows the paused fight.** When you pause a fight and open Settings > DISPLAY, the preview behind the BEHIND SCREEN and IN FRONT OF SCREEN sliders now shows the fighters exactly as they were when you paused. Before, it could show the arena intro shot instead. Outside a round (for example from the main menu), the preview shows a fighter picture that is refreshed once per session.
- **Depth sliders hidden while 3D is off.** BEHIND SCREEN and IN FRONT OF SCREEN only appear in Settings > DISPLAY when SIDE-BY-SIDE 3D is on. Turn 3D on and they show up right away.
- Settings > UPDATE shows UP TO DATE (V0.1.11).

## Known issues

- **Occasional GPU hang.** Rarely, the game can stop with a "device hung" error (`DEVICE_HUNG` in the log), most often with 3D on. This was already possible in earlier versions. Start the game again; your saves are not affected.
- **Career between-rounds scene not checked by hand yet.** The black-screen fix from v0.1.10 has been tested in Fight Now and at the start of Champion mode, but the between-rounds scene in Career has not been checked by hand.

All other features, fixes and known limitations are as in v0.1.10 (see `RELEASE-NOTES-v0.1.10.md` and `RELEASE-NOTES-v0.1.9.md`).
