# Venom v0.1.25

Much faster fights at high resolution, and no more short freezes while your drive is busy.

- **Normal fights run much faster, most of all at 3x resolution.** Each time the game copied a
  finished image (shadows, lighting, post effects), the emulator waited for the graphics card to
  copy it back. Normal fights no longer do that; v0.1.24 did this for true stereo only. The game's
  math now also uses a faster processor instruction, with exactly the same results. On our test PC,
  3x fights went from about 45 to a full 60 FPS, and with the 120 FPS setting from about 50 to
  about 120. How much you gain depends on your PC.
- **Short freezes fixed.** Venom waited on your drive while saving its log and the instant replay,
  so the picture could stop for up to a second when another program was writing a lot to the same
  drive. Both are now saved in the background.
- **Graphics driver resets at 3x.** While testing the faster fights, the graphics driver sometimes
  reset while a fight was loading. The likely cause is fixed, and we haven't seen it since.

**Everyone needs to update for online:** v0.1.25 can't fight v0.1.24 or older (the online build
fingerprint changed).

Install / update: the in-game UPDATE GAME row offers v0.1.25, or run the installer on your Venom
Builds folder. Saves and settings are kept.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.25-Windows-installer.zip` | 2,933,488 bytes | `486b33f45a292125f5defe20f184ab79a3f6a8db3bce8c23831097bf7bab6735` |
| `Venom-v0.1.25-source-only.zip` | 2,674,410 bytes | `19b2329b1f3146d3ee833008fe825393289f63130fdaafaf7d8a2da610332f53` |
