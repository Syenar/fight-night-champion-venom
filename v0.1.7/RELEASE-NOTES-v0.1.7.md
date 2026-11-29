# Fight Night Champion Venom v0.1.7 (prerelease)

Status: **prerelease, not yet published.** Like v0.1.6, this release is a Windows installer. `VenomInstaller.exe` builds the game on your PC from your own Fight Night Champion files, title update 2 and DLC. The download contains no game files, no recompiled game code and no prebuilt game binaries.

This package replaces an earlier, unpublished v0.1.7 recipe that was built on 2026-11-22. Do not mix files from the two.

## What's new

- **SBS 3D settings in the game menus.** Settings has a new DISPLAY tab with three rows: Side-by-Side 3D (Off/On), Behind Screen (0-10) and In Front of Screen (0-10). The tab comes from the Legends DLC Settings menu, so it appears in the menus that use that menu. That includes the main menu, the pause menus, Bare Knuckles and online pause menus. The launcher builds this menu at launch from your own stock `fe.big` and Legends DLC files. Your files are never changed.
- **Your settings are saved.** Your choices are stored in the `venom-sbs-profile` file in your Venom user data and loaded at startup. Both LF and CRLF line endings are accepted.
- **Live SBS toggle.** Turning Side-by-Side 3D on or off takes effect immediately. Off gives the normal flat picture.
- **Full-screen half-SBS.** Each eye is squeezed to half width and fills the screen. Set your 3D TV or headset to side-by-side (half) mode.
- **Depth-based 3D.** The second eye is generated from the game's depth buffer. Behind Screen sets how far the background recedes. In Front of Screen sets how far near objects come out. Parallax is smoothed and limited at depth edges to avoid holes and tearing. Menus and other 2D overlays the game draws in its UI pass are detected with a per-frame UI mask and kept at screen depth. When a frame has no usable depth, the last depth is held for up to 20 frames and then faded out, so the 3D does not flicker.
- **Alt+Enter borderless toggle.** Alt+Enter switches between windowed and borderless full screen while the game runs. The installed launcher also accepts `-WindowMode Borderless` to start in borderless full screen.
- **GPU hang fix for depth 3D.** An earlier test build could hang the GPU (DEVICE_HUNG) after several minutes of fighting. This release fixes the cause (a UI snapshot that could be freed while the GPU still used it), speeds up the row pass and bounds the shader loops. The release build passed a 16-minute fight soak, including knockdowns and a KO, without errors.
- **GPU crash diagnostics.** The depth 3D passes write GPU breadcrumbs (`venom_dred`, on by default). If the GPU hangs, the log names the last stereo pass that ran. For full Direct3D 12 DRED reports, set the environment variable `VENOM_DRED=1` before starting the game; it is off by default.
- **No black flashes on brief inactive frames.** The presenter keeps the last frame for brief inactive guest-output transitions.

## How to install

1. Extract the installer ZIP.
2. Open `VenomInstaller.exe`, choose the folder with your extracted game, update and DLC, and click **Install**. The steps are the same as for v0.1.6.
3. Start the game with the installed `Start-Installed-TU2.ps1`. Open **Settings > DISPLAY** to turn on Side-by-Side 3D.

Back up your saves before the first run. Upgrading copies the saves from a previous Venom build automatically when it is in the same builds folder.

## Known limitations

- **The DISPLAY tab needs the Legends DLC.** The runtime serves the generated menu through the Legends DLC Settings movie. The base game's `fe.big` is not opened through the same redirect, so the base-game copy of the Settings menu is not replaced. The installer imports your Legends DLC, so normal installs have the tab. If your game folder has no unmodified `databigs\xenon\fe.big`, the launcher skips the tab and says so. If another mod changed that file, pass an unmodified copy with `-StockFeBigPath`.
- **The 3D is depth-based, not true stereo.** The game renders one view. The second eye is built from that view and its depth. Hidden surfaces cannot be revealed.
- **The background bends near fighter edges.** Where a near fighter meets a far background, the background stretches slightly around the outline. This is most visible at high Behind or In Front values.
- **The HUD band is still a fixed screen region.** In addition to the UI mask, the bottom 21% of the screen is kept at screen depth. Scene content inside that band is flattened.
- **Not yet verified by a full player install.** The SDK, title hooks and installer were built from these sources and the patches were checked against the tested builds. Gameplay, DLC, saves and visual 3D quality on a fresh install still need live acceptance.
- **Rare crash after leaving Settings (game audio).** In long sessions the game can very rarely close with `Call to invalid or unregistered function` shortly after leaving the Settings menu. It comes from the game's own audio code calling a sound object that was already freed, not from the 3D work, and it did not reproduce in repeat runs. If it happens, relaunch the game. A guard for it is being tested for a later release.

