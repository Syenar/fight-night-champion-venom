# Venom v0.1.24

True stereo fights at 60 frames per second.

- **TRUE STEREO (DISPLAY > 3D MODE) now runs at 60 FPS in fights.** Each time the game copied a
  finished image (shadows, lighting, post effects, each eye), the emulator waited for the graphics
  card to copy it back. True stereo doubles those copies. In true-stereo fight frames these copies
  are no longer read back. Menus and loading still read them back, because the game builds the
  boxers' glove and trunk textures that way. On our test PC, fights went from about 40 to 60 FPS.
- Normal 3D (DEPTH MAP) and 2D are unchanged.

**Everyone needs to update for online:** v0.1.24 can't fight v0.1.23 or older (the online build
fingerprint changed).

Install / update: the in-game UPDATE GAME row offers v0.1.24, or run the installer on your Venom
Builds folder. Saves and settings are kept.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.24-Windows-installer.zip` | 2,917,492 bytes | `4e06798efb14e9a1c5894ce648781528b74cee775d8ba247bbb96367d4998006` |
| `Venom-v0.1.24-source-only.zip` | 2,658,415 bytes | `d31466c2bd8fa3f3a28425f25ba71aa14c29f0c9f32ca1cea15140c14112408d` |
