# Fight Night Champion Venom v0.1.8 (prerelease)

Like v0.1.7, this release is a Windows installer. `VenomInstaller.exe` builds the game on your PC from your own Fight Night Champion files, title update 2 and DLC. The download contains no game files, no recompiled game code and no prebuilt game binaries.

## What's new

- **FRAME RATE setting.** Settings > DISPLAY has a new FRAME RATE row: 30, 60, 120 or 144. The change applies right away and is saved.
- **RESOLUTION setting.** A new RESOLUTION row sets the internal draw resolution: 1x (720p, as before), 2x or 3x. Higher values look sharper and need a stronger graphics card. The new resolution is used from the next start.
- **RESTART TO APPLY.** After you change RESOLUTION, select RESTART TO APPLY. The game closes and starts again at the new resolution. Your settings are saved first. If the resolution did not change, the row does nothing.
- **Live 3D depth preview.** When you highlight the Behind Screen or In Front of Screen slider, the screen behind the menu shows a 3D scene with your current depth values, so you can see what you are changing. From the pause menu during a fight it shows the paused fight. From the main menu it shows a scene saved from your last fight. Only the highlighted slider stays on screen while you adjust it. Side-by-Side 3D must be on.
- **Cleaner 3D around ropes and thin objects.** The background next to ring ropes and other thin near objects stretches about 30% less, and their edges keep their own depth instead of blending into the rows above and below them.
- **VENOM on the title screen.** The press-start screen shows VENOM under the Fight Night Champion logo. It is made at launch from your own game files, like the DISPLAY menu.
- **Launcher options.** `Start-Installed-TU2.ps1` accepts `-FrameRate 30|60|120|144` and `-ResolutionScale 1|2|3`. Both are saved in `venom-display-settings` in your Venom user data, the same file the DISPLAY menu writes. Without a saved file the game starts at 60 fps and 1x, like v0.1.7.

## How to install

1. Extract the installer ZIP.
2. Open `VenomInstaller.exe`, choose the folder with your extracted game, update and DLC, and click **Install**. The steps are the same as for v0.1.7.
3. Start the game with the installed `Start-Installed-TU2.ps1`. Open **Settings > DISPLAY** for Side-by-Side 3D, depth, FRAME RATE and RESOLUTION.

Back up your saves before the first run. Upgrading copies the saves from a previous Venom build automatically when it is in the same builds folder.

## Known limitations

- **RESTART TO APPLY needs the installed launcher.** It restarts the game with the same command it was started with. If you start the game some other way, the row does nothing; close the game and start it again to use the new resolution.
- **The depth preview needs a fight first.** The main-menu preview uses a scene saved during your last fight with 3D on (`venom-sbs-preview` in your user data). Before your first fight there is no saved scene, so the main-menu preview stays off until you have played one.
- **High frame rates and resolutions depend on your PC.** 120 and 144 are targets; in our tests fights ran at about 85 fps on the 120 setting. 2x and 3x need much more GPU power. On one test PC the GPU stopped responding once (a Windows TDR) at 2x during the fight intro screens. If that happens, lower RESOLUTION.
- **Closing the game can report an error.** Closing the window can end with error code `0xC0000409` instead of a clean exit. Your settings and saves are already written by then. This is known from earlier builds.
- **The DISPLAY tab needs the Legends DLC.** The runtime serves the generated menu through the Legends DLC Settings movie. The installer imports your Legends DLC, so normal installs have the tab. If your game folder has no unmodified `databigs\xenon\fe.big`, the launcher skips the tab and the VENOM title and says so. If another mod changed that file, pass an unmodified copy with `-StockFeBigPath`.
- **The 3D is depth-based, not true stereo.** The game renders one view. The second eye is built from that view and its depth. Hidden surfaces cannot be revealed, and the background bends slightly around fighter outlines at high depth values.
- **The HUD band is still a fixed screen region.** The bottom 21% of the screen is kept at screen depth.
- **Rare crash after leaving Settings (game audio).** In long sessions the game can very rarely close with `Call to invalid or unregistered function` shortly after leaving the Settings menu. It comes from the game's own audio code, not from the 3D work. If it happens, start the game again.

