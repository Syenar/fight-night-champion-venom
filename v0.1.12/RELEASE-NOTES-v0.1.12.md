# Venom v0.1.12

A setup release: the game, the title code and the runtime are the same as v0.1.11. Setup now works
straight from your own original files.

## What you need

Your own copies of:

- **Fight Night Champion for Xbox 360**: the disc image (`.iso`, USA/Europe), or its extracted folder.
- **Title Update 2**: the file `TU_12K228L_000000C000000.00000000000G3` (or a zip or folder with it).
- **The 12 DLC packs**, as package files or the zips they came in: Fight Night Legends Pack, All
  Champion Mode Boxers, Heavyweight Andre Bishop, Channel-Wide Presell Order, Boxer Experience Point Pack
  10000 XP and 25000 XP, and the Gold boosts Conditioning, Endurance, Reflex, Speed, Strength and
  Toughness.

## Install

1. Extract the installer ZIP to a **short folder**, for example `D:\Venom`.
2. Open `VenomInstaller.exe`. Click **Browse** and choose the folder with your files, or drag the files
   and folders onto the window (or onto `VenomInstaller.exe`).
3. The window shows a checklist: **Game**, **TU2**, **DLC n of 12**, and names anything missing or
   different. When all are found, click **Install**.

Setup recognises the files by their content, not their names. Original files, extracted folders and
Xenia content folders all work, also mixed. It extracts your files once (about 6 GB, free space is checked
first), checks every file against the known hashes, and reuses them for later installs. Your original
files are only read. RAR and 7z archives are not opened: extract them first, for example with 7-Zip.

## Also in this release

- **Game files the way Venom reads them.** Besides the disc files, setup lays out the game's data
  archives and the Legends DLC as loose files, including 459 extra files the game opens under other names
  (Legends character files, DLC menu and venue files, shader aliases). All are checked by hash, so an
  incomplete set stops setup instead of the game.
- **Folder depth check.** The game cannot open files whose full path is longer than 259 characters. If
  the installer folder is too deep, setup stops and asks you to move it to a shorter path such as
  `D:\Venom`.
- **Install C++ Build Tools.** If the Microsoft C++ Build Tools or the Windows SDK are missing, this button
  downloads Microsoft's own installer (signature checked) and opens it with the needed parts selected. You
  read and accept Microsoft's license there; setup continues when it closes.
- **Drag and drop fixed.** Dropping files onto `VenomInstaller.exe` used to close it without a message;
  the window did not accept drops at all.
- **Update in place.** Running this installer on a `Venom Builds` folder with v0.1.11 updates that install
  in place: saves and settings are kept, and the replaced files are backed up in `venom-backups`. The
  in-game UPDATE GAME row also offers it.

