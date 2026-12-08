# Venom v0.1.12

An installer release: the game, the title code and the runtime are the same as v0.1.11. An existing
v0.1.11 install updates in place (saves and settings kept); the in-game UPDATE GAME row offers it.

## Install from your original files

- **What you need** (your own copies): Fight Night Champion for Xbox 360 as a disc image (`.iso`,
  USA/Europe) or its extracted folder; Title Update 2 (`TU_12K228L_000000C000000.00000000000G3`, or a zip
  or folder with it); and the 12 DLC packs (package files or the zips they came in): Fight Night Legends
  Pack, All Champion Mode Boxers, Heavyweight Andre Bishop, Channel-Wide Presell Order, Boxer Experience
  Point Pack 10000 XP and 25000 XP, and the Gold boosts Conditioning, Endurance, Reflex, Speed, Strength
  and Toughness.
- Put them in one folder and click **Browse**, or drop the files and folders onto the window or onto
  `VenomInstaller.exe`. The window then shows a checklist: Game, TU2, DLC n of 12, and the name of any
  missing or different pack. Click **Install**.
- Files are recognised by their content, not their names. Original files, already-extracted folders and
  Xenia content folders all work, also mixed. Setup extracts the original files once into
  `Venom Builds\.venom-inputs\extracted-<id>` (about 6 GB; free space is checked first), checks the same
  hashes as before and reuses that copy for later installs. Your original files are only read.
- RAR and 7z archives are not opened: extract them first, for example with 7-Zip.

## Fixes and changes

- Dropping files onto `VenomInstaller.exe` closed it at once without a message, and the window did not
  accept drops. Both work now, with any number of files and folders (paths with spaces or non-English
  characters, on any drive).
- When the Microsoft C++ Build Tools or the Windows SDK are missing, **Install C++ Build Tools** downloads
  Microsoft's Visual Studio 2022 Build Tools bootstrapper from Microsoft, checks its Microsoft signature and
  opens Microsoft's installer with the needed components selected. You review it and accept Microsoft's
  license there yourself; setup continues when it closes.
