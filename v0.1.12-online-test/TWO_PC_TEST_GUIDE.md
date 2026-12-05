# Venom Online two-PC test guide (v0.1.12-online-test)

**Test build (pre-release).** It is v0.1.11 plus Venom Online. Online is **off** until you turn it on
(Settings > ONLINE, or the main menu's ONLINE entry, which also offers RESTART NOW).

This guide takes about an hour: about 30–40 minutes of building on each PC (they can build at the same
time), then about 20 minutes of testing together.

## 1. Before you start (both PCs)

Each PC needs:

- **Its own copy of the game files**, in one folder, as you have them (no need to extract anything):
  - the Fight Night Champion Xbox 360 disc image (`.iso`, USA/Europe), or its extracted folder;
  - Title Update 2: the file `TU_12K228L_000000C000000.00000000000G3` (or a zip with it);
  - the 12 DLC packs, as package files or the zips they came in: Fight Night Legends Pack, All Champion
    Mode Boxers, Heavyweight Andre Bishop, Channel-Wide Presell Order, Boxer Experience Point Pack
    10000 XP and 25000 XP, and the Gold boosts Conditioning, Endurance, Reflex, Speed, Strength and
    Toughness.

  The installer recognises the files by their content and extracts and checks them itself. RAR or 7z
  archives must be extracted first (7-Zip). Never copy game files from one PC to the other: each person
  uses their own copy. Both copies must be the same, unmodified files (the game compares them when the
  PCs connect).
- **Microsoft C++ Build Tools 14.44.35207** (Visual Studio 2022 version 17.14) and **Windows SDK
  10.0.26100.0**. Newer versions may stay installed. This exact pair is what makes both PCs build the same
  game code; with any other version the installer stops and says which version it found. If they are
  missing, the installer offers **Install C++ Build Tools**, which opens Microsoft's own installer with
  these components selected (you accept Microsoft's license there).
- At least 25 GB of free space on the drive you install to (the build, about 6 GB of game files the installer extracts from your originals, plus the build tools and SDK source it fetches into `.venom-inputs` the first time), and PowerShell 7.
- **An internet connection during the first install:** the installer downloads build tools and source
  code into `.venom-inputs`. Later installs into the same builds folder reuse them.
- **A PC that can run Venom:** a DirectX 12 graphics card and a controller, the same as for normal Venom.
- Your normal Venom install stays as it is. Install this test build into a **new, empty folder**.

## 2. What to copy to the second PC

Copy **only the installer ZIP**: `Venom-v0.1.12-online-test-Windows-installer.zip` (and this guide).
Check that the ZIP's SHA-256 matches on both PCs (PowerShell: `Get-FileHash <zip>`); the expected value
is in the table at the end of this guide.

Never copy game files, the `Venom Builds` folder, saves or anything else from PC 1 to PC 2.

## 3. Install (do this on each PC)

1. Make a new, empty folder, for example `D:\Venom Online Test`, and extract the ZIP into it.
2. Open `VenomInstaller.exe`. Click **Browse** and choose the folder with your game files from section 1
   (or drop the ISO, the TU2 file and the DLC files onto the window). The window checks them and shows
   **Game: found, TU2: found, DLC: 12 of 12**; if something is missing it names it. Then click
   **Install**. The first install extracts your game files (a few minutes; later installs into the same
   folder reuse them). The build goes into `D:\Venom Online Test\Venom Builds\Venom-<date-time>`.
   - This build always uses the online (deterministic) build mode. It takes longer than a normal install.
   - It never updates or changes another Venom install.
3. Wait for "Installation complete". If it says the Microsoft C++ Build Tools are missing, click
   **Install C++ Build Tools**, finish Microsoft's installer, and setup continues. If it stops with
   "Refusing the online (deterministic) build", install the Build Tools / Windows SDK versions from
   section 1 and run it again into a new folder.

The game is started with the installed launcher (replace the folder with yours):

```powershell
& 'D:\Venom Online Test\Venom Builds\Venom-<date-time>\installed\Start-Installed-TU2.ps1'
```

## 4. Compare the build on both PCs (no game start needed)

On each PC run:

```powershell
& 'D:\Venom Online Test\Venom Builds\Venom-<date-time>\installed\Start-Installed-TU2.ps1' -OnlineIdentity
```

It prints the **online build fingerprint** and the **simulation code hash**. They must be **the same on
both PCs**. (The exe and DLL hashes it also prints can differ between PCs if the Build Tools are
installed in different folders; that is fine. The fingerprint and code hash must not differ.)

Expected for this test build (from the two offline test installs):

- online build fingerprint: `2590fe5060150f2d`
- simulation code hash: `01c0dcdfcb736f6cc90600ae1ca568bfdeb8879e7a21af62261faa2e656c1bcb`

If yours differs, stop and send the output (section 10).

When the PCs connect, the game also compares the game data, the TU2, the DLC and the fight settings.
If one of them differs, the connection is refused and the log says which one (section 10).

## 5. Turn Online on (both PCs)

1. Start the game. Before going online, set **Settings > DISPLAY > RESOLUTION** to **1x** on both PCs and
   use the same FRAME RATE (online fights refuse other resolution scales). RESTART TO APPLY if you
   changed them.
2. Go to **Settings > ONLINE > ONLINE (NEXT START)** and set it **ON** (or choose **ONLINE** on the main
   menu, which offers the same switch and **RESTART NOW**).
3. The first time, a notice appears. Read it: going online shows your IP address to the other player
   and to the DHT/STUN servers used to find each other, may open a port on your router through UPnP,
   and gym data stays with the other gym members. There is a photo-face checkbox: leave it unticked for
   this test. Choose **ACCEPT** (CANCEL changes nothing).
4. Choose **RESTART NOW**, or quit the game and start it again with the launcher. The game now starts
   online.
   - Running `Start-Installed-TU2.ps1 -CheckOnly` prints `Venom Online: ON`.

**Windows Firewall:** the first online start may show a Windows prompt asking whether to allow
`venom_fnc_tu2_dlc.exe` on networks. That choice is yours. If you don't allow it, connecting may only work
on the same home network or not at all.

**Router:** nothing to set up for the first try. If the PCs can't connect from different homes, see
section 11.

## 6. First fight: invite on PC 1, join on PC 2

1. **PC 1** (inviting): quit the game, then start it with an invite:

   ```powershell
   & '...\installed\Start-Installed-TU2.ps1' -OnlineInvite
   ```

   After the game reaches the menus, open `...\Venom-<date-time>\user-data\venom-online\invite-code.txt`.
   Line 1 is the 16-character invite code. Send it to PC 2 (chat, phone). It is a private 1v1 code.
2. **PC 2** (joining): quit the game, then start it with that code:

   ```powershell
   & '...\installed\Start-Installed-TU2.ps1' -OnlineJoin <the 16-character code>
   ```

3. Give it up to a minute to find each other. In PC 1's game, set up and host an online fight against a
   friend. On PC 2 the game shows the invite: accept it. Both games then show the fight setup with two
   players.
4. Fight a full bout (all rounds, or until a KO).

**Fallback if the invite doesn't connect:** both PCs open the game's quick match / ranked match search
at the same time. Venom pairs PCs whose builds and game files match (the same simulation identity).

**Pass:**

- the fight runs to the end on both PCs with the same events (same punches landing, same knockdowns, same
  result);
- both PCs show the same winner, method and round;
- each PC's `user-data\venom-online\fights\<fight>\` folder has a `result.event` file;
- neither log shows `DESYNC` or `REFUSED`.

## 7. Short gym test

1. **PC 1:** in the game's Online Gyms screens, create a gym (any name).
2. **PC 1:** Settings > ONLINE > MY INVITE CODE: press A to make a code, press A again to copy it. The panel
   shows the code and six words. Send the code (and read out the six words) to PC 2.
3. **PC 2:** Settings > ONLINE > JOIN WITH CODE: type or PASTE the code, JOIN. When the six-word popup
   appears, compare the words with PC 1's; choose THE WORDS MATCH only if they are the same.
4. **PC 1:** in the gym's petitions screen, accept PC 2.
5. Both: the member list shows both players. Settings > ONLINE > STATUS shows OFFICIAL on both.
6. Play one gym fight between the two members (as in section 6, from the gym's fight screens).
7. **Pass:** both PCs show the same member list, the same result and the same standings.

## 8. Turn Online off

Settings > ONLINE > ONLINE (NEXT START) **OFF**, then quit and start the game again. Offline play is
exactly as in v0.1.11. `-CheckOnly` prints `Venom Online: OFF`.

## 9. What "pass" looks like overall

- Section 4: the fingerprint and code hash are the same on both PCs.
- Section 5: the notice appears once, and the next start is online.
- Section 6: a full fight ends with one result that both PCs show, no desync, no refusal.
- Section 7: the gym is joined and both PCs show the same standings after one fight.
- Section 8: with Online off the game behaves as before (your saves and settings unchanged).

## 10. Logs and what to send back

From **each** PC, zip and send:

- the output of `Start-Installed-TU2.ps1 -OnlineIdentity`;
- the newest `runtime.log`: `...\Venom-<date-time>\runs\tu2-native-launch-<date-time>\runtime.log`
  (one folder per game start; send the ones of the test starts);
- the folder `...\Venom-<date-time>\user-data\venom-online\fights\` (the fight records);
- `...\Venom-<date-time>\user-data\venom-online\invite-code.txt` if you made an invite;
- a note of what you saw (and screenshots of anything odd).

Don't send anything else from `user-data`: it holds your saves and identity keys. Never send
`identity.key`, `installation.key` or an identity backup text.

Useful lines in `runtime.log`: `[VENOM-ONLINE-M3] simid:` (the build parts of this PC), `HELLO ok ...
simulation identity equal` (good) or `simulation identity differs: <part>` (names what differs:
code, gpu-plugin, title-update, dlc, game-data, fight-fixed-cvars), `session join REFUSED` (with the
reason), `DESYNC`, `fight ends: result signed by both` (good).

## 11. If the PCs can't connect

- Try both PCs on the same home network first.
- Allow the game in the Windows firewall prompt (your choice; you can change it later in Windows
  Security > Firewall > Allow an app).
- Some routers block direct connections between homes. UPnP on the router helps (Venom asks the router
  for a port only while online). Venom never needs a port forward for the first test.
- Check `runtime.log` for `REFUSED` or `simulation identity differs` and send the logs.

## 12. Known limits of this test build

- Online leaderboards and high scores show "Unable to retrieve content".
- Lobbies list nothing (the list keeps spinning; B leaves).
- The Fight Night Store shows only the DLC you have installed.
- A real fight between two PCs and gym play are not tested yet; this is the first such test.
- Creating a gym needs the on-screen keyboard and is untested.
- A rare crash ("Call to invalid or unregistered function at guest address 0x8216BA7C") can happen in
  the menus. It is older than Venom Online (also seen in offline builds) and is being looked into; if
  it happens, start the game again and send that `runtime.log`.
- Both PCs need the exact Build Tools / SDK versions from section 1.
- Fights may run slower than in v0.1.11 on some PCs (software-exact maths for determinism).
- The game's UPDATE row shows TEST BUILD (V0.1.12) - NO UPDATES; this build is never updated
  automatically. To leave the test, keep using your normal Venom install (it was never changed).

## Package

| File | Size (bytes) | SHA-256 |
|---|---|---|
| Venom-v0.1.12-online-test-Windows-installer.zip (copy this one) | 2736429 | `25a74247d254bd498c8242bd0c6ef7f06aee8e7f1972415f52db735c7398be02` |
| Venom-v0.1.12-online-test-source-only.zip (not needed for the test) | 2478221 | `d37f4594359bb1c011912ebc6f400ae1657c1c5c9925346b96ca5dd204c98737` |
