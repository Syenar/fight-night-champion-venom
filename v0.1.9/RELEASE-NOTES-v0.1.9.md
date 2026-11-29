# Fight Night Champion Venom v0.1.9 (prerelease)

Like v0.1.8, this release is a Windows installer. `VenomInstaller.exe` builds the game on your PC from your own Fight Night Champion files, title update 2 and DLC. The download contains no game files, no recompiled game code and no prebuilt game binaries.

## What's new

- **More Settings tabs.** Settings now has four Venom tabs: DISPLAY, CAMERA, INPUT and UPDATE. Your choices are saved and used again at the next start.
- **Graphics options in DISPLAY.** Below the 3D, frame rate and resolution rows:
  - GRAPHICS PRESET: LOW (30 fps, 1x, no anti-aliasing), DEFAULT (60 fps, 1x) or MAX (up to 144 fps if your screen supports it, 3x, FXAA HIGH, 16x filtering). CUSTOM leaves your own values alone. A new resolution needs RESTART TO APPLY.
  - ANTI-ALIASING: OFF, FXAA or FXAA HIGH. Applies right away, in both 3D eyes.
  - TEXTURE FILTERING: DEFAULT, 2X, 4X, 8X or 16X. Applies right away.
  - V-SYNC: OFF or ON. Applies right away. Leave it off unless you see tearing (see limitations).
  - FPS COUNTER: shows the frame rate in the top-left corner, in the same place in both 3D eyes. **F1** turns it on or off while you play.
- **Camera switching (CAMERA tab).** During a round, press **Back** on the controller (or **F2** on the keyboard) to switch the fight camera: TV view, first person, behind your boxer, and back to TV. CAMERA VIEW picks the starting view, FIRST PERSON IN CYCLE takes first person out of the cycle, and BACK BUTTON SWITCHES CAMERA turns the Back button switching off. Replays, knockdowns, corner scenes and menus always use the game's own cameras. 3D works in every view.
- **Controller layout and button remapping (INPUT tab).** CONTROLLER LAYOUT: XBOX (stock), PLAYSTATION (bumpers and triggers swapped, so block is on R1 and the triggers act as the bumpers) or CUSTOM. Below it is one row per game control (LEFT HOOK / ACCEPT, RIGHT HOOK / BACK, LEFT STRAIGHT, RIGHT STRAIGHT, PUSH, POWER MODIFIER, LEAN / BODY MODIFIER, BLOCK, stick clicks). To change one, highlight it and press **A**: the row shows PRESS A BUTTON..., then press the controller button you want. Back cancels, and nothing happens after 5 seconds. If that button already does something else, the two swap, so every control always has exactly one button and the menus stay usable. Changing a binding makes the layout CUSTOM. The D-pad, sticks, Start and Back are not remapped. Applies right away and is saved.
- **Keyboard play and key remapping (INPUT tab).** You can play with the keyboard, with or without a controller. KEYBOARD: AUTO (the default) uses the keyboard when no controller is connected, ON always, OFF never. One row per keyboard control (buttons, D-pad, movement, punch stick): highlight it, press **A** (or Enter), the row shows PRESS A KEY..., then press the key. Esc cancels. Letters, digits, arrows, Space, Enter, Backspace, Tab, Shift, Ctrl, Alt and F3-F12 can be used (F1 and F2 are taken). A key that another control uses is swapped. The choice is written to `keyboard.txt` in your Venom user data and applies right away; you can also edit that file by hand. Default keys: WASD move, I/J/K/L and U/O punch, Space block, Shift left trigger, Q/E bumpers, Enter accept, Backspace back, Esc pause, Tab Back, arrows D-pad.
- **RESET TO DEFAULTS (INPUT tab).** Press A on it to go back to the Xbox layout and the default keys.
- **Button pictures (INPUT tab).** BUTTON PICTURES: XBOX, PLAYSTATION or KEYBOARD. PlayStation shows cross/circle/square/triangle, L1/R1/L2/R2 and so on; keyboard shows the keys from your `keyboard.txt`. The pictures are made at launch from your own game files and are used from the next start (RESTART TO APPLY or start the game again).
- **Vibration switch (INPUT tab).** VIBRATION: ON or OFF for the controller rumble. Applies right away.
- **UPDATE GAME (UPDATE tab).** Highlight UPDATE GAME and press **A** (Left/Right also work). The row shows CHECKING..., then UP TO DATE, NO CONNECTION - RETRY, CHECK FAILED - RETRY, or NEW VERSION - PRESS A. Press A again on NEW VERSION: the row shows UPDATING..., the game closes, the launcher updates the install (saves and settings kept) and starts the game again.
- **Check and repair your install.** `Start-Installed-TU2.ps1 -Verify` (or `VenomInstaller.exe --verify`) checks every installed file and ends with `RESULT: ALL MATCH` or a list of what differs. `-Repair` restores or rebuilds only what differs. Your game, update and DLC folders are only read.
- **One-step update.** Running the new installer on your `Venom Builds` folder now updates the existing install in place: saves, settings and logs stay, replaced files are kept in `venom-backups`, and a failed update puts the old version back. `-Update` on the launcher downloads the newest release from GitHub, checks it and updates for you.
- **More reliable RESTART TO APPLY.** The restart now waits up to two minutes for the old game window to close instead of giving up, and if the game still cannot start you get a message box saying why.
## How to install

1. Extract the installer ZIP.
2. Open `VenomInstaller.exe`, choose the folder with your extracted game, update and DLC, and click **Install**. If your `Venom Builds` folder already has a Venom install (v0.1.6 or later), it is updated in place.
3. Start the game with the installed `Start-Installed-TU2.ps1`. Open **Settings** and use the DISPLAY, CAMERA, INPUT and UPDATE tabs.

Back up your saves before the first run.

## Known limitations

- **First person is built from the boxer's head position.** Your own body is still drawn, so gloves come into view when you guard, and in clinches the opponent fills the screen. The game's motion blur shows on fast head movement. At very close range the 3D depth is strong.
- **Camera views only in live rounds.** Between rounds, replays and knockdown scenes use the game's cameras; your view comes back at the next round. After a knockdown, Back may not switch the camera again until the next round starts. Career setups where you control the other corner were not checked.
- **F1 and F2 need the game window in front.** Keys only reach the game when its window has focus.
- **V-sync can lower the frame rate.** On a 60 Hz screen with 3D on, V-SYNC ON dropped the game to about 36-47 fps for a few seconds in our tests. Keep it off unless you see tearing.
- **MAX preset is heavy.** MAX uses 3x resolution (about 44-45 fps on our test PC in 3D). Its frame rate is capped by your screen's refresh rate. Use DEFAULT or a lower RESOLUTION on weaker PCs.
- **No crowd or MSAA setting.** The game already renders fights with 4x MSAA; there is no separate crowd density option yet.
- **Button pictures change only the buttons.** The controller drawing on the game's own CONTROLS screens stays an Xbox 360 pad, and the pictures do not follow controller remapping. After you remap keys, restart so the keyboard pictures show the new keys. Left and right Shift (and Ctrl/Alt) count as the same key.
- **Key names outside the list.** A key that is not in the capture list (or several keys for one control in keyboard.txt) shows as OTHER; change it in keyboard.txt. Key capture listens only while the game window is in front.
- **Keyboard on the "select side" screen.** Use A/D to pick your side there; the arrow keys may not move the controller icon.
- **UPDATE GAME and -Update need the installed launcher and an internet connection.** Updates come only from the project's GitHub releases and are checked against the SHA-256 GitHub publishes. The very first update from v0.1.8 is done by running the v0.1.9 installer (older versions have no update button).
- **Closing the game can report an error.** Closing the window can end with error code `0xC0000409` instead of a clean exit. Your settings and saves are already written by then. This is known from earlier builds.
- **The 3D is depth-based, not true stereo.** The game renders one view; the second eye is built from that view and its depth. Hidden surfaces cannot be revealed. The HUD band at the bottom of the screen is kept at screen depth.
- **The Venom Settings tabs need the Legends DLC and an unmodified `fe.big`.** As in v0.1.8, the launcher skips the tabs and says so if those files are missing or changed (`-StockFeBigPath` takes an unmodified copy).

