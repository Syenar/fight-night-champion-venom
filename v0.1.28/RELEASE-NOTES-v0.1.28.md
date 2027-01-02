# Venom v0.1.28

## New

- **Setup no longer needs Microsoft Build Tools or the Windows SDK.** Download, unzip, choose your game
  files and click Install. If your PC is missing the Microsoft Visual C++ runtime, setup opens Microsoft's
  own installer for it, which comes with the download. Your PC still prepares its own part of the game from
  your files, so setup takes several minutes. The download is bigger now, about 82 MB.
- **Play Venom.** Setup puts a "Play Venom" file in the install folder. Double-click it to start the game.
- **Bareknuckle Legacy Mode.** Turn on Settings > LEGACY > BAREKNUCKLE FIGHTS and every real fight in
  your Legacy career is fought without gloves. Training and sparring keep their gloves, and amateurs
  keep their headgear. You can switch it at any time; it counts from the next fight. It is off by
  default, does not change Fight Now, Champion Mode or online fights, and needs the Legends Pack.
- **Usernames for online.** Pick a name of 3 to 11 letters, numbers or spaces when you first turn Online
  on, or later under SETTINGS > CHANGE USERNAME. Four characters stay at the end so that two players
  with the same name can be told apart. A new name shows after a restart.
- **Skill point limit for gyms.** The gym's host can set a limit from 70 to 210 skill points under
  Settings > GYM > SKILL POINT LIMIT, or leave it at 220 for no limit. In gym fights a boxer above the
  limit is scaled down for that fight only; your saved boxer does not change.
- **Public gyms let anyone join.** With PUBLIC GYM on Yes, new members no longer wait for the host.
- **Invite to Fight works between gym members without a 1v1 link**, and tells you when the other player
  declined, is busy, didn't answer or can't be reached. Both players need v0.1.28.

## Fixed

- **Clear setup errors.** If setup fails it says what went wrong and shows where its log is.
- **Dropping files on the setup window** only checks them now. It could start the whole install before.
- **Online XP is no longer lost.** Unspent online XP went to 0 after leaving the Skills screen.
- **AUTO-ACCEPT JOINS** works as soon as the host turns it on, also for requests already waiting.
- **Typing letters on a PC keyboard** works in the game's text boxes, such as gym names.
- **Players no longer stay "busy"** for new invites after quitting an online fight.
- **Legacy Mode no longer asks you to restart for Online.** Now only the ONLINE menu does that.
- **Missing skin and trunks textures on a new install.** In the first fights after installing, skin,
  gloves or trunks could show up as solid black.

## Known issues

- Legacy Mode can freeze or break a save if you use more than one imported created boxer. A fix is
  planned for v0.1.29.
- SEARCH GYMS shows "PUBLIC GYM: Yes" for every gym, even private ones.
- Asking to join a private gym says you've been added, although you're still waiting for approval.
- A new member can show as "BOXER" plus a code for up to 10 minutes.
- The first time Online starts, checking the game files can take several minutes. Gym search finds
  nothing until that is done.

## Not fully tested yet

- On the final v0.1.28 build, online fights between two players, typing a gym name, and staying in the
  gym menu for a long time have not been tested yet. If something goes wrong there, please report it.
  Fixes will go into v0.1.29.
- During testing, one PC had a blue screen less than a minute after the game started. Windows pointed
  to the AMD graphics driver, and the cause isn't known. Save your other work before you play.

**Everyone needs to update for online:** v0.1.28 can't fight v0.1.27 or older.

Install / update: the in-game UPDATE GAME row offers v0.1.28, or run the installer on your Venom
Builds folder. Saves and settings are kept.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.28-Windows-installer.zip` | 82,178,670 bytes | `9e2c82f9390901d8f44eed2afd54dce9e88147fd67d789a0ba6d91c44c9b4f55` |
| `Venom-v0.1.28-source-only.zip` | 2,984,143 bytes | `9529b440d45c98df584d2d2086ad028aa03585f0ae3abd489c033d16d8f1a46f` |
