# Native Windows build/install front end

## v0.1.13: Venom Online

**v0.1.13 is the first normal release with Venom Online** (online 1v1 fights, quick match, World Championship, gyms and leaderboards). Online is off by default: turn it on in Settings > ONLINE (it applies at the next start). Fresh installs and in-place updates of one release have the same online build fingerprint. Saves and settings are kept. Both players need v0.1.13. See `native/installer/RELEASE-NOTES-v0.1.13.md`.

## v0.1.12

v0.1.12 added the seamless installer: give it your original files (the game ISO, the TU2 package and the DLC packages or their zips) and it extracts and verifies them itself; files and folders can be dropped onto the window or onto VenomInstaller.exe; the window lists what you need and shows a checklist of what it found. VenomInstaller.exe is rebuilt for this (new SHA-256 in the package manifest). See `native/installer/RELEASE-NOTES-v0.1.12.md` (and `RELEASE-NOTES-v0.1.12-online-test.md` for the Venom Online test build that preceded v0.1.13).

## v0.1.11

This release adds graphics rows to Settings > DISPLAY (an FPS counter, also F1, graphics presets, FXAA, texture filtering and v-sync) and CAMERA, INPUT and UPDATE tabs: in-fight camera switching (TV, first person, behind the boxer) with Back or F2; controller layouts (Xbox, PlayStation, custom) with per-control button remapping; keyboard play with in-game key remapping (`keyboard.txt`), PlayStation or keyboard button pictures and a vibration switch; and verify/repair, in-place update and an in-game UPDATE GAME row. The installer builds them from source: `native/sdk/gpu/sdk.patch` adds the FPS counter, FXAA and texture-filtering options, `native/sdk/runtime/sdk.patch` adds keyboard controls, the vibration switch, the button-picture redirect and v-sync, and `native/title/src/fnc_hooks.cpp` carries the new Settings rows, the camera, the graphics preset and the update request. The launcher generates the Settings menu and, when selected, the button pictures at launch from your own stock files. v0.1.11 makes the 3D depth preview show the paused fight (`native/sdk/gpu/sdk.patch`, `native/title/src/fnc_hooks.cpp`) and hides the depth sliders while 3D is off; see `native/installer/RELEASE-NOTES-v0.1.11.md`. v0.1.10 fixes black screens at knockdown impact and in Champion/Career transitions (`native/sdk/gpu/sdk.patch`, render-target cache) and the camera views after a knockdown and makes first person and the behind view follow the boxer your controller drives (player 2 side too); see `native/installer/RELEASE-NOTES-v0.1.10.md`. See `native/installer/RELEASE-NOTES-v0.1.9.md` for the v0.1.9 details and limitations and `native/sdk/v0.1.9-review/` for the v0.1.9 SDK source changes on their own.

Install on a Venom Builds folder that already holds a Venom install now updates it in place (saves and settings kept, replaced files backed up in venom-backups); the same release verifies and repairs it. `VenomInstaller.exe --verify | --repair | --update [install folder]` runs the same steps in the console without the window. The launcher gains `-Verify`, `-Repair`, `-CheckForUpdate` and `-Update`, and the game can start an update from its UPDATE tab. See `native/installer/README.md`.

## v0.1.8

This release adds FRAME RATE (30/60/120/144) and RESOLUTION (1x/2x/3x) rows and a RESTART TO APPLY row to Settings > DISPLAY, a live 3D preview behind the depth sliders, less background stretch around ring ropes and other thin objects, and VENOM on the press-start screen. The installer builds them from source: `native/sdk/gpu/sdk.patch` carries the resolution-scale-aware depth 3D, the slider preview and the rope-edge filter, `native/sdk/runtime/sdk.patch` adds the press-start screen to the settings-UI redirect, and `native/title/src/fnc_hooks.cpp` carries the DISPLAY rows, the frame-rate change, the preview focus state and the restart. The launcher generates the DISPLAY menu and the press-start screen at launch from your own stock files. The v0.1.8 notes and review diffs are in the v0.1.8 release. VenomInstaller.exe itself is unchanged from v0.1.7 (same source, same SHA-256).

## v0.1.7

This release adds SBS 3D to the installed build: a DISPLAY tab in Settings (Side-by-Side 3D, Behind Screen, In Front of Screen), saved in `venom-sbs-profile`, a live flat/SBS toggle, full-screen half-SBS, depth-based 3D, an Alt+Enter borderless toggle and a presenter hold against black flashes. The installer builds them from source: `native/sdk/gpu/sdk.patch` and `native/sdk/runtime/sdk.patch` are single unified patches against the pinned ReXGlue SDK revision, and `native/title/src/fnc_hooks.cpp` carries the settings binding and Alt+Enter. The launcher generates the DISPLAY menu at launch from your own stock `fe.big` and Legends DLC files. The v0.1.7 review diffs are in the v0.1.7 release.

Extract the installer ZIP and open VenomInstaller.exe. Put your own Fight Night Champion files in one folder: the Xbox 360 disc image (.iso, USA/Europe) or its extracted folder, the Title Update 2 package (`TU_12K228L_000000C000000.00000000000G3`) and the DLC packages (package files or the zips they came in). Since v0.1.29 only the Legends Pack is required, because the Settings menu and speech are made from it; the other 11 are optional, and setup says which are missing. Files inside .rar or .7z archives are found too if 7-Zip is installed. Click **Browse** and choose that folder, or drop the files and folders onto the window (or onto VenomInstaller.exe). Setup checks them right away and shows Game, TU2 and DLC n of 12 with any missing pack named; then click **Install**. Original files are detected by their content, extracted once into `Venom Builds\.venom-inputs\extracted-<id>` (about 6 GB; free space is checked first) and verified against the same hashes as extracted folders, and that copy is reused by later installs. Your original files are only read. RAR and 7z archives are not opened: extract them first, for example with 7-Zip. The installation goes into **Venom Builds** beside the extracted installer. A verified previous install in the same builds folder can supply your saves automatically.

**Players need no Microsoft C++ Build Tools, Windows SDK, CMake, Git or LLVM (new in v0.1.28).** The installer ZIP holds the engine, the content tool and Venom's own part of the game executable ready-made. Only the game's own code is made on your PC, because it comes from your `default.xex` and TU2 and cannot be shipped: setup translates it, compiles it with the LLVM compiler inside the release (a few minutes, depending on the PC) and places it in the ready-made executable, which must then have the release's exact SHA-256. Every player therefore has the same game executable. Setup still downloads a private Python from python.org and, when it is not installed, PowerShell 7 from its official GitHub release.

If the **Microsoft Visual C++ runtime** (14.44 or newer) is missing, setup opens Microsoft's own signed installer for it, which is in the release. Read and accept Microsoft's license in that window and click Install; Windows then asks for permission. Nothing is installed without that click. If you close the window, setup stops, says so and changes nothing.

To play, double-click **Play Venom** (`Play Venom.cmd`) in the new install folder.

If setup fails, the window shows the reason and the log's location: `Venom Builds\logs\setup-<date>.log` (everything shown in the window), `Venom Builds\logs\vc-runtime-<date>.log` (Microsoft's runtime installer) and `logs` inside the new install folder (each step).

To uninstall, close the game and delete the install's folder in **Venom Builds** (or all of **Venom Builds** when you have only one install). Your saves are in its `user-data` folder: copy that first if you want to keep them. Venom writes no registry entries. The Visual C++ runtime is a shared Windows component and can stay; it is listed in Windows Settings > Apps.

Use **Advanced** to specify separate game, update or DLC folders, a custom output, an explicit previous installation, or a build to resume.

Review exact command shows the direct Python command before execution. Build and install asks for confirmation, then runs that command without a shell. The backend retains ownership of media hashes, source locks, overlap checks, generation, compilation, installation and preflight checks. The UI shows stage output and bounded tails of actual compiler log files. It reports the process exit code and requires the final receipt to exist before reporting command completion. Gameplay, DLC playability, save persistence, performance, SBS, browser and publication acceptance are separate gates.

The front end writes no registry or AppData settings. Remember inputs writes installer-ui-inputs.ini only inside the selected output after the backend creates pipeline-inputs.json. Load previous inputs reads that file from an output you select. Resume remains unchecked after loading; explicitly select it to pass --resume. The optional install-folder override remains inside output and supports the backend's fresh-install child selection. Existing incomplete stages remain preserved and refused by the backend. Keep the window open while a build runs. An installer-owned Windows job contains only its own build descendants; a monitoring failure or installer termination stops that owned job and preserves incomplete output. The UI never launches the installed game. Full logs and stage receipts remain below output, even when the display trims older text.

The installer itself uses the static Microsoft CRT and imports only Windows system DLLs; It requests the current user's permissions (asInvoker), with no elevation request. Source media, updates, DLC, source-cache objects and existing installations are read only.

## Rebuild and package

From the extracted source root, use an explicit private output on D: or E: with sufficient space. No command below launches a GUI or builds the title.

```powershell
python -B native/installer/windows/build-installer.py `
  --output E:/Venom-QA/installer-compile-r1 `
  --clang-cl C:/LLVM23/bin/clang-cl.exe `
  --msvc 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/14.44.35207' `
  --windows-sdk 'C:/Program Files (x86)/Windows Kits/10' `
  --sdk-version 10.0.26100.0

python -B native/installer/windows/package-installer.py `
  --version v0.1.1 `
  --installer-build E:/Venom-QA/installer-compile-r1 `
  --output E:/Venom-QA/installer-packages-r1
```

The build script pins source/compiler hashes in its private receipt, runs 248 Windows argument-parser round trips, path/CLI checks and an owned-job cleanup check in a console-only test executable, and checks the GUI EXE imports for external CRT/framework dependencies. /Brepro and a zero PE timestamp make builds repeatable with identical sources, tools and libraries. The package script checks directories for reparse points before descending, then uses a bounded source allowlist, sorted inventory, fixed ZIP timestamps and verified per-file SHA-256 values. Running it twice against unchanged inputs produces byte-identical bundles with the same Python/zlib implementation. Use the GitHub release tag for --version. Both ZIP filenames, the package manifests and the packaging receipt record that version. The receipt also records final archive hashes. The source-only ZIP contains no executables. The installer ZIP adds the independently built UI executable, its nonlocal identity record and `native/prebuilt` (made by `native/title/build-prebuilt.py` from a finished source build of the release): the engine DLLs and tools, LLVM's compiler, Microsoft's Visual C++ runtime installer and the game executable with every byte that comes from the game blanked. No game code, generated PPC code, capture, profile or user data is included.

This is a private review build. Compilation and static checks do not verify visible GUI behavior. Computer Use and GUI automation are prohibited for this work. Use automated native interfaces and command-line evidence for build/install acceptance; visible layout and folder-dialog behavior remain unverified unless separately observed. Publication must wait for the user's required full build, DLC and gameplay acceptance.

## Explicit app-owned native self-test

The opt-in native UI self-test is documented in [NATIVE_UI_SELF_TEST.md](NATIVE_UI_SELF_TEST.md). It uses only this program's own controls and the real pinned Python pipeline, with an explicit scenario/command authorization and private E: receipts. Source/console regressions are available; no GUI/backend run is claimed before the frozen scenario receives root review. [GUI_ACCEPTANCE.md](GUI_ACCEPTANCE.md) separates actual control/build-flow evidence from unverified human layout, text, keyboard and DPI behavior. No Computer Use or generic desktop automation is permitted or required.
