# Build and install from owned TU2 inputs

Players use the Windows installer ZIP. It contains `native/prebuilt`, and setup then needs none of the source-build tools below: without `--sdk-checkout`, `Build-Install-Venom.py` copies the ready-made engine and content tool, translates the owned XEX and TU2, compiles the 214 game files with the bundled `clang.exe` and `native/title/guest-kit` (no Microsoft headers) and finishes the ready-made executable (`native/title/venom_guest_build.py`, `venom_title_image.py`). Every object and the finished executable must match the release's SHA-256 values in `prebuilt.json`.

To make a release: build it once from source on the release PC as described below with `--online`, then run `native/title/build-prebuilt.py --build <that output> --clang23 ... --clang22 ... --vc-redist <Microsoft's vc_redist.x64.exe> --work <fresh folder> --output native/prebuilt`, and package. Any change in `native/title`, `native/sdk`, `native/online` or `native/content-tool` needs a new source build and a new prebuilt folder. A source build has another online build fingerprint than the release, so it cannot fight release players online.

# Source build

`Build-Install-Venom.py` builds the pinned SDK, builds the attributed content helper, qualifies the exact TU2 generator output, builds all 219 title objects, and installs a local launcher. It finishes with installed input checks and does not launch the game. Generated sources, objects, binaries, decoded assets, logs, saves, support tools, and receipts stay below the caller's private output directory.

Use Windows, Python, Git, CMake, Ninja, the Windows SDK/MSVC libraries, LLVM 23.1.4, and LLVM 22.1.8. The qualification used Python 3.11.15. Supply a local SDK Git checkout containing the locked upstream revision and submodule objects. Its working files are never copied. Missing pinned objects stop the build; this command does not fetch over the network.

```powershell
python -B native/installer/Build-Install-Venom.py `
  --sdk-checkout C:/BuildCache/rexglue-sdk `
  --game-data-root D:/Owned/FightNightChampion `
  --update-data-root D:/Owned/FightNightChampion-TU2 `
  --dlc-title-root D:/Owned/45410915 `
  --output D:/PrivateVenomBuild/build-r1 `
  --clang23 C:/LLVM23/bin/clang++.exe `
  --clang22 C:/LLVM22/bin/clang++.exe `
  --jobs 2
```

The game root must satisfy the launcher's exact retail, shader, XP archive, and Legends speech hashes. The distinct update root must always contain the exact TU2 default.xexp. A sibling default.xexp in the game root is optional; if present, it must match the same exact TU2 hash. A mismatched sibling is rejected because the runtime searches it before the separate update mount. The DLC root contains 00000002 and Headers for title 45410915; all 52 manifest files are checked before copying. All owned inputs are read only. Use a fresh private output outside every input tree; the installation defaults to output/installed and must remain inside output.

APT tools are bundled by default. Their source lock binds all four helpers: aptpatch_display.py, ebbig.py, refpack_enc.py, and refpack.py. The optional --apt-tools-root override must supply exactly the same locked source bytes. The driver stages the helpers, LICENSE, NOTICE, and source lock below output/apt-tools. The installed launcher uses that private copy, so it does not depend on the source checkout or an external helper snapshot for XP generation.

The stages run sequentially, with at most the requested compiler job count within each build. The SDK's CLI/GPU imports and all 431 expected generator materials must match before fresh SDK artifact hashes are bound into a private title recipe. The tracked base profile stays unchanged. The title's 219 objects, executed link response, and bundled DLL imports are checked. The normal installer then generates the exact XP and decoded speech overlays and imports the caller's DLC into its user directory. Source media and existing data outside the output remain unchanged.

The installed launcher verifies the new title and helper build receipts and pins their hashes in venom-install.json. It preserves the existing 60 Hz/full-readback defaults; XInput is the controller default and SDL is opt-in with an optional caller mapping. These checks establish build/input identity. Gameplay, save persistence, DLC playability, performance, SBS, browser, shutdown, and release acceptance remain separate gates.

A successful command writes build-install-receipt.json with child receipt hashes, the exact title hash, the installed launcher path, and explicit gameLaunched/runtimeTested false fields. Logs and child command arguments remain in output/logs and output/commands.json. The executedPhases, freshSdkBuild, freshTitleBuild, and reusedCompletedBuildStages fields distinguish a fresh build from reused qualified artifacts.

On a fresh user profile, the first launch can open the Champion Mode prison bout. To reach the main menu immediately, pause, select **Throw in the Towel**, choose **Throw in the Towel** in the confirmation, and confirm. For a quick DLC check, open **Game Modes** and look for **Bare Knuckles Mode**.

Use the same command with --resume to revalidate completed stages. Incomplete folders without receipts are preserved and refused. A content-identical locked APT source directory and a fresh --install-root child may be rebound without rebuilding the SDK/title. Such changes retain the prior input/receipt snapshots and an explicit input-rebinding receipt; compile and media identities must remain unchanged. Existing installations are preserved rather than rewritten.

The initial qualification executed the complete public SDK/helper/title build and normal installer with an explicit APT source directory. The bundled helpers then byte-matched all four tested files and reproduced the exact XP overlay hash. A subsequent normal resume reused the qualified compiled artifacts and created a fresh installation using output-staged bundled tools. The final readable driver is checked by AST equivalence and a further qualified resume/preflight. No game was launched by these checks, and no compilation is claimed for a resume whose fresh-build fields are false.

Only source and non-proprietary manifests belong in these recipes. Game media, generated title sources, binaries, decoded data, and captures must not be committed or bundled with them. See the sibling content-tool attribution and SDK diagnostic limitations.

## Launch with SDL

Since v0.1.20 the installed launcher uses SDL by default, so Xbox, PlayStation (DualSense, DualShock 4), Switch Pro and most other controllers work without setup. On a DualSense, the adaptive triggers react to blocked and clean hits; set venom_trigger_haptics=false or venom_trigger_strength=0..100 in the venom-settings file of your user data to turn them off or weaken them. To use the old XInput backend instead, pass -InputBackend xinput. The examples below show how to pass the backend explicitly. Replace the example path with your installation path.

```powershell
& 'D:/PrivateVenomBuild/build-r1/installed/Start-Installed-TU2.ps1' -InputBackend sdl
```

If SDL needs a custom mapping for your controller, pass the absolute path to an existing mapping file.

```powershell
& 'D:/PrivateVenomBuild/build-r1/installed/Start-Installed-TU2.ps1' -InputBackend sdl -ControllerMappingFile 'D:/Controllers/gamecontrollerdb.txt'
```

## Preserving saves when upgrading

Choose a new build output under the same parent as your previous Venom output. The installer automatically copies the existing profiles and saves into the new build after compilation. Downloads and rebuilds use the same process. Close the old game before the build reaches the save-copy step so the update includes your latest checkpoint.

If you moved the previous build or several unrelated save histories are available, use **Previous Venom output** in the Windows installer or pass `--previous-output` with the old build output folder. The old build and saves stay available. The new build gets its own save copy and imports DLC from the supplied owned DLC folder. Use the new installed launcher after upgrading. Resuming an existing output keeps its current saves.

## SBS 3D settings (v0.1.7)

Each launch generates the SBS DISPLAY settings menu into the run folder with `Build-SbsSettingsOverlay.py`, from your stock `databigs/xenon/fe.big` and the installed Legends DLC `dlc_main.big` and `dlc.toc`. All three inputs and all outputs are hash checked; your files are read only. The launcher passes the folder to the runtime as `--venom_settings_ui_root` and enables `--venom_native_sbs_settings` and `--venom_hold_guest_output_on_inactive`. Only the small members are built (no 248 MB `fe.big` copy), because the runtime serves the menu through the Legends DLC Settings movie. If an input is missing or not stock, the launcher skips the menu and says so; `-CheckOnly` reports it. If another mod changed your game folder's `fe.big`, pass an unmodified copy with `-StockFeBigPath <file>` (its hash must match the stock file). `-PrepareOnly` creates a run folder, including the settings menu, without starting the game.

Choose the window with `-WindowMode Windowed` (default) or `-WindowMode Borderless`. Alt+Enter toggles borderless full screen while the game runs.

```powershell
& 'D:/PrivateVenomBuild/build-r1/installed/Start-Installed-TU2.ps1' -WindowMode Borderless
```

## Frame rate, resolution and the title screen (v0.1.8)

The DISPLAY tab adds FRAME RATE (30/60/120/144, applied live), RESOLUTION (1x/2x/3x draw resolution scale, applied at the next start) and RESTART TO APPLY. The game saves both values in `venom-display-settings` in the user data (`VENOM_DISPLAY_1`, frame rate, scale; LF). The installed launcher reads that file at every start and passes `--fnc_frame_rate` and `--draw_resolution_scale_x/y`. `-FrameRate` and `-ResolutionScale` on the installed launcher override and save the values. Without the file the defaults are 60 fps and 1x, as in v0.1.7.

RESTART TO APPLY works through the launcher (v0.1.9: the relaunch waits up to 2 minutes for any other game process to close and shows a message box if it still cannot start): each launch writes its own command line to `venom-relaunch.txt` in the run folder and passes it as `--venom_relaunch_file`. When the saved resolution differs from the running one, the game starts that command with `-RelaunchAfterPid <pid>` and ends with exit code 75. The new launcher waits for the old game process to end, then prepares and starts the game again; its output is in `relaunch-*.log` in the run root.

The same settings-overlay step also writes `base/03_pressstart.big`, the press-start screen with VENOM under the logo, from your stock `fe.big`; the runtime serves it through the same redirect. Its hash is checked like the other generated files.

```powershell
& 'D:/PrivateVenomBuild/build-r1/installed/Start-Installed-TU2.ps1' -FrameRate 60 -ResolutionScale 2
```

## True stereo fights (v0.1.21)

DISPLAY > 3D MODE (RESTART) chooses how fights are turned into 3D while SIDE-BY-SIDE 3D is on. DEPTH MAP (default) is the depth-based SBS of earlier versions. TRUE STEREO renders each fight twice, once from each eye, into the left and right half of the frame, so every eye sees its own view (no depth guesswork at edges). The game saves the choice as `venom_true_stereo` in `venom-settings`; it applies at the next start (RESTART TO APPLY offers it). At start the launcher decodes your own `data/xenon/scrape/fnbgame.scrape` (the in-fight frame script) with `fnc_content.exe unlzx`, rewrites it with `Build-TrueStereoScrape.py` into `settings-ui/stereo/fnbgame.scrape` in the run folder, checks the hashes of your file and of the result, and the runtime serves it in place of the stock script. Nothing in your game folder changes. If SIDE-BY-SIDE 3D is off at start, or a file differs, the launcher says so and fights use the stock script. Menus stay depth-based SBS. Each eye gets half the horizontal resolution of the frame. If you switch SIDE-BY-SIDE 3D off while the game runs, fights stay in true stereo until the next start.

v0.1.22: each eye is now drawn as a whole frame (shadows, ambient shading, post effects) and the two are placed side by side afterwards. The ambient-shading pass is drawn once without the eye shift, the shadow map is made once and kept for the right eye, the right eye replays the left eye's shader constants draw for draw (the game only sends constants it thinks changed), and motion blur is left out in true stereo (it smeared a see-through copy of the boxer into the other eye). This removes the outline around the boxers and the flatter, differently lit right eye. The depth sliders show the paused fight behind the menu. v0.1.22 also carries an optional fallback relay for online play (runtime cvar `venom_online_relay_url`, a WebSocket host used only after 5 s without a direct connection). It is off by default: no relay host is set.

v0.1.23: true stereo draws the fight once and the GPU replays it for the second eye. The command processor records the eye's GPU commands (from a capture marker after the shadow and ambient-shading passes to one after the post effects), then replays them with the other eye's shift, so the game's own render threads do the fight's work only once (the walk-out ran at about 30 frames per second in v0.1.22 and about 40 in v0.1.23 on the same PC). The motion-blur velocity pass now has its own textures: it used to share them with the shadow map and the ambient shading, which the replayed eye still reads, and the left eye looked dark and unlit.

v0.1.24: true stereo fights run at 60 frames per second. The launcher's default `ReadbackResolve full` copies every resolve back to guest memory and waits for the GPU each time; in a true-stereo fight frame (eye markers seen in that frame or the one before) the resolves feed only later GPU passes, so they are no longer read back. Menus, loading and everything outside true-stereo fights keep the full readback (the game builds the boxers' glove and trunk textures with read-back resolves). On the same PC the walk-out and the first round went from about 40 to 60 frames per second.

## Camera, EXTRAS and controller drop-outs (v0.1.29)

Settings > CAMERA has distance, height, side and zoom for the camera behind the boxer, first-person zoom and smoothing. Settings > EXTRAS has LEGACY SKILL LEVEL CAP (220 to 340), DOWNLOADABLE CONTENT, SKIP START-UP MOVIES (on by default), DEVELOPER MENU, LIVE STAT BLOCK and TEXTURE MEMORY. The game saves them as `venom_extra_*` lines in `venom-settings`. The skill cap, the developer menu and the stat block do nothing online, and DLC is always unlocked online. TEXTURE MEMORY only sets how much graphics memory unused textures may keep, so it may differ between two online players. A controller that disappears for up to 3 seconds stays connected for the game. After a crash the game writes `venom-crash.txt` in `user-data`. This code derives from FNC Reborn TU2 (see THIRD_PARTY_NOTICES.md).

Setup needs the Legends Pack; the other DLC packs are optional. It reads .rar and .7z files with an installed 7-Zip, and a first install copies the saves of an FNC Reborn install.

## Online and closing fixes (v0.1.29)

- A match is announced only when both players report the connection, in either order, and a player's first message is kept until the other side has sent its own. Before, one player could stay on "Searching for Opponent" or "Transferring boxer information".
- DNF: closing the game during a ranked fight counts as a quit, and so does a crash, because they look the same. A lost connection counts for neither player. Invites and gym fights don't count.
- The sync check leaves out button presses once the fight is decided, so a fight that ended normally is no longer marked "unverified".
- On PCs with two graphics chips the game uses the fastest one with its own memory, unless Windows' graphics settings say otherwise.
- The game ends its process at once after saving. The libraries' clean-up at that point could crash.
- Legacy Mode moves a boxer's face files along when the game swaps two boxers' ids, and leaves imported boxers out of a new career when there is no free face slot.

## Window title and network symbol (v0.1.27)

The window title shows the installed version (the launcher reads it from `venom-release.json` and passes it as `--venom_version`). With Online on, the "network busy" symbol used to stay on in every menu. The game shows it while an online request is open, and it cancelled one of its own requests by accident at sign-in (the gym settings) and then waited for it forever: a request has a field that the game never fills in but still checks when it cancels an owner's requests. The title now fills it in (`sub_82606C58` in `fnc_hooks.cpp`). The built-in server also tells the game's news ticker to ask for messages every 10 minutes instead of every second.

## Bareknuckle Legacy Mode (v0.1.28)

Settings > LEGACY > BAREKNUCKLE FIGHTS makes every Legacy Mode fight a bareknuckle fight, with the game's own bareknuckle hands and damage. It is off by default and can be changed at any time, also during a career; it applies from the next fight. Amateur fights keep their headgear, and sparring and training keep their gloves. Fight Now, Champion Mode and online fights do not change. It needs the Legends Pack. The game saves it as `venom_legacy_bareknuckle` in `venom-settings`.

## Black skin on a new install (v0.1.28)

The game draws the boxers' skin, gloves and trunks into textures once, while a fight loads. Shaders are prepared in the background and draws that are not ready are skipped, so in the first fights of a new install those textures could stay black. Draws to targets the game doesn't use every frame now wait for their shaders; the fight picture itself still doesn't wait, so there is no new stutter. For testing, the environment variable `REX_VENOM_WAIT_ONE_OFF_SHADERS=false` turns this off.

## Online names and gyms (v0.1.28)

- **Usernames:** the first time Online is turned on the game asks for a name (3 to 11 letters, numbers or spaces); SETTINGS > CHANGE USERNAME changes it later. Four characters are added so that equal names can be told apart. A new name applies at the next start.
- **SKILL POINT LIMIT** (Settings > GYM, host only): 70 to 210, or 220 for no limit. Boxers above it are scaled down in gym fights only; saved boxers don't change.
- **PUBLIC GYM: Yes** lets anyone join without approval. With No, joins wait for the host unless AUTO-ACCEPT JOINS is on.
- **Invite to Fight** works between gym members without a 1v1 link. Both players need v0.1.28.

## Reset skill points (v0.1.26)

Legacy Mode's Skills screen has RESET SKILL POINTS on the Y button (when you have no unsaved changes and have spent XP). It puts all 17 skills back to your boxer's starting levels and gives back all the XP spent on them. It is saved right away. Athleticism, boosts, record and career stay as they are. It isn't offered online or in Create a Fighter. The launcher makes the changed screen from your own copy of the game each time it starts (`build-offline-xp-overlay.py --skills`); if that fails, the game shows its own screen without the option.

## Normal fights at high resolution (v0.1.25)

The launcher's default `ReadbackResolve full` copies every resolve back to guest memory and waits for the GPU each time. In fights without true stereo, a scene-size resolve target that is resolved 30 frames in a row is no longer read back; one-off resolves (the boxers' glove and trunk textures) and other sizes still are. `venom_skip_scene_readback=false` in the venom-settings file turns this off.

Also in v0.1.25: the recompiled game code uses the processor's fused multiply-add instruction where there is one (results are bit for bit the same, and processors without it use the old code), small screen clears no longer claim almost all of the console's video memory, and changed memory pages are uploaded together at the start of a GPU submission. Every upload page has 64 KB of spare memory behind it; before that, some 3x fights ended in a graphics driver reset.

The log file and the game's replay files are written on background threads, so a drive that is busy with something else can't hold up the picture. `venom_background_log=false` and `venom_background_cache=false` turn that off.

## Settings tabs, camera, keyboard and button pictures (v0.1.9)

The generated Settings menu has four Venom tabs: DISPLAY (3D, frame rate, resolution, GRAPHICS PRESET, ANTI-ALIASING, TEXTURE FILTERING, V-SYNC, FPS COUNTER, RESTART TO APPLY), CAMERA (CAMERA VIEW, FIRST PERSON IN CYCLE, BACK BUTTON SWITCHES CAMERA), INPUT (CONTROLLER LAYOUT, one controller binding row per game control, VIBRATION, KEYBOARD, one row per `keyboard.txt` control, BUTTON PICTURES) and UPDATE (UPDATE GAME). The game saves the camera and input rows, the controller layout and the bindings (runtime cvars `venom_pad_a` ... `venom_pad_r3`, value = physical button 0 A, 1 B, 2 X, 3 Y, 4 LB, 5 RB, 6 LT, 7 RT, 8 L3, 9 R3) in `venom-settings` and the graphics rows in `venom-graphics-settings` in the user data (LF, `name=value`); the launcher passes the saved camera/input values back as `--venom_*` flags at every start. Binding rows are press-to-bind: A (or Left/Right) on a row starts a capture that the title runs host-side in its pad poll (the game sees no buttons meanwhile); the next controller button (mapped back through the current bindings) or key binds, Back/Esc cancel, 5 s times out. The bindings always stay a permutation (a button or key that another control uses is swapped), so accept and back can never be lost. Keyboard rows write `keyboard.txt` directly. RESET TO DEFAULTS restores the Xbox layout and the default keys. UPDATE GAME reacts to A (and Left/Right) and its label shows the live state (CHECKING..., UP TO DATE, NO CONNECTION, NEW VERSION - PRESS A, UPDATING...); labels are refreshed live through the Settings list's own refresh call, keeping the highlighted row. F1 toggles the FPS counter and F2 (or Back during a round) switches the camera while the game window has focus.

Keyboard controls read `keyboard.txt` in the user data (created with the default layout and instructions on first start, re-read while the game runs). When BUTTON PICTURES is PLAYSTATION or KEYBOARD, each launch runs `Build-ButtonPrompts.py` (with `xenos_dxt.py`) on your stock glyph movies in `data/xenon/fe/external/ion_sports07/platform/proxy/art` and writes `<settings-ui>/prompts/playstation` and `/keyboard` (about 6 s). The keyboard key caps are labelled from your `keyboard.txt`. The PlayStation set and the default-layout keyboard set are hash checked; if generation fails or an input is missing, the launcher says so and the game shows Xbox buttons. With BUTTON PICTURES = XBOX nothing is generated.
## Verify, repair and update an existing install (v0.1.9)

Run the newest installer on a **Venom Builds** folder that already holds a Venom install and it updates that install in place instead of building a second one: saves, profiles, `venom-display-settings`, `venom-sbs-profile`, `venom-sbs-preview`, run folders and logs stay where they are. Everything the update replaces (launcher folder, rebuilt stages, receipts) is moved to `venom-backups/<time>-<old>-to-<new>/` inside the install, and a failed build puts the previous install back. Only stages whose sources changed are rebuilt (the SDK when its lock changes, the title when hooks or recipes change, the content helper when its source changes). Supported starting points: v0.1.6 and later. Use `--side-by-side` with `Quick-Install-Venom.py` to build a separate install as before.

```powershell
# From the extracted installer (no window opens; output goes to the console):
.\VenomInstaller.exe --verify  [install folder]   # report; ends with RESULT: ALL MATCH or what differs
.\VenomInstaller.exe --repair  [install folder]   # restore/rebuild only what differs
.\VenomInstaller.exe --update  [install folder]   # in-place update to this release
# From an install:
& 'D:/Venom Builds/Venom-.../installed/Start-Installed-TU2.ps1' -Verify
& 'D:/Venom Builds/Venom-.../installed/Start-Installed-TU2.ps1' -Repair
& 'D:/Venom Builds/Venom-.../installed/Start-Installed-TU2.ps1' -CheckForUpdate
& 'D:/Venom Builds/Venom-.../installed/Start-Installed-TU2.ps1' -Update
```

The default install folder is `Venom Builds` beside the extracted installer. Verify checks the launcher files against `venom-install.json` (and the release copy), every build receipt pin, the title executable and runtime DLLs against the title build receipt, the content helper, the SDK bundle, the staged APT tools, the owned game/update files the launcher and the DISPLAY menu need, the imported DLC, and the portable Python. Owned game, update and DLC folders are only read; a difference there is reported for you to fix. Verify reports are also written to `logs/venom-verify-*.json`.

`-CheckForUpdate` / `-Update` ask the GitHub Releases API of `Syenar/fight-night-champion-venom` (read only, no account; prereleases included). `-Update` downloads `Venom-<tag>-Windows-installer.zip` to a temporary folder, checks its SHA-256 against the digest GitHub publishes for the asset and every file against the package manifest, then runs the new release's in-place update with the install's own Python and starts nothing else. The launcher also checks in the background at most every 6 hours (`-NoUpdateCheck` or `VENOM_UPDATE_CHECK=0` turns that off) and writes `runs/venom-update-status.txt`, which the game reads (`--venom_update_status_file`). The game's UPDATE GAME row sets `venom_update_request`; the title then re-checks and, when a newer release exists, starts the launcher with `-UpdateAfterPid <pid>` from `venom-update.txt` (`--venom_update_file`) and exits with code 76. The launcher waits for the game to close, updates, and starts the game again.

Updates and repairs (v0.1.28): `venom_maintenance.py update` / `repair` use the same ready-made files as a fresh install. An install made from other files (an older release, or a source build) gets all three stages again; an install that already has this release's files keeps them. The Visual C++ runtime is checked first; when it is missing, Microsoft's own installer window opens (`VENOM_NO_DIALOGS=1`, for automation, stops instead). Nothing has been moved at that point. Installed private test builds (`v*-*test`) are offered newer public releases.

## Original media (v0.1.12)

`Quick-Install-Venom.py --game-folder` accepts folders and files and may be repeated (the Windows installer passes every dropped item). When the extracted forms are not found, `owned_media.py` (standard library only, read only, streamed, bounded, path-checked) reads the original media: an XDVDFS disc image (plain XISO or a full XGD2/XGD3 image), STFS packages (LIVE/CON/PIRS; every data block is checked against its SHA-1 hash entry) raw or inside zips, and the disc's EB v3 `databigs` archives. Everything is extracted into `<builds>/.venom-inputs/extracted-<id>/{game,update,dlc}` (`<id>` is derived from the selected sources), verified against the same hashes as extracted inputs and reused when complete. `dlc` is a Xenia content folder: `00000002/<pack>` with the 332-byte `Headers/00000002/<pack>.header` records (XCONTENT_AGGREGATE_DATA plus the license mask, as `native/content-tool` writes them) and `000B0000/<TU package>` (Xenia's Install Content copies read-only packages unchanged and writes no header for them). `Install-BuildTools.ps1` is for source builds only; setup never runs it.
