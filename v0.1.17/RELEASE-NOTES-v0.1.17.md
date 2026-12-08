# Venom v0.1.17

Much faster game updates.

- **Small game updates take a few minutes instead of about 30.** An update that changes game code used to
  rebuild the whole game. Now only the changed parts are rebuilt; everything else is reused from your
  current install, checked file by file. In our test a typical update took under 4 minutes from start to
  finish, so the game starts again by itself afterwards.
- **Builds use your whole PC.** The game is now compiled on all your CPU threads (limited by memory)
  instead of 2, so a first install or a full rebuild is also much faster.
- No gameplay or online changes: v0.1.16 and v0.1.17 players can fight each other (same online build
  fingerprint).

The speedup already applies to this update: going from v0.1.16 to v0.1.17 reuses your whole current game
build and takes a few minutes.

Install / update: the in-game UPDATE GAME row offers v0.1.17, or run the installer on your Venom Builds
folder. Saves and settings are kept.
