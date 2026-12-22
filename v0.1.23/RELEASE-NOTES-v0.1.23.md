# Venom v0.1.23

Faster true stereo, and both eyes lit the same.

- **TRUE STEREO (DISPLAY > 3D MODE) is faster.** The game now draws each fight frame once, and the
  graphics card replays it for the second eye. Before, the game did all its drawing work twice. In
  our test walk-out it went from about 30 to about 40 frames per second on the same PC. Normal 3D
  (DEPTH MAP) is unchanged.
- **Fixed: the left eye looked dark and unlit in rounds.** The motion-blur pass was writing over the
  shadow and lighting textures the replayed eye still reads. It now has its own textures.

**Everyone needs to update for online:** v0.1.23 can't fight v0.1.22 or older (the online build
fingerprint changed).

Install / update: the in-game UPDATE GAME row offers v0.1.23, or run the installer on your Venom
Builds folder. Saves and settings are kept.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.23-Windows-installer.zip` | 2,916,839 bytes | `e9ba27d5f2d62bd410a8fc4665f9ed4567e77260aa21d7dbf4506c913d6d3280` |
| `Venom-v0.1.23-source-only.zip` | 2,657,762 bytes | `ec88861effc38dc1452d4ff5f20127d0383cfc650ffba997e84c099564ed49ee` |
