# Venom v0.1.22

True stereo fixes: both eyes now show the same fight, lit the same way.

- **TRUE STEREO (DISPLAY > 3D MODE) reworked.** Each eye is now drawn as a whole frame and the two
  are placed side by side afterwards. Fixed in this version:
  - the outline around the boxers and the flatter, differently lit right eye (the ambient-shading
    pass was drawn shifted per eye, and the right eye picked up graphics settings left over from the
    left eye's post effects);
  - highlights and light spots at the wrong depth;
  - a see-through copy of a boxer in the other eye (motion blur is left out in true stereo);
  - the black bar between the eyes.
- **3D depth sliders:** while a slider is focused in a paused fight, the menu fades and the fight
  shows behind it with the live depth.
- **Online:** carries an optional fallback relay for players who can't connect directly. It is off
  in this release (no relay host is set) and changes nothing until it is turned on.

**Everyone needs to update:** v0.1.22 can't fight v0.1.21 or older (the online build fingerprint
changed).

Install / update: the in-game UPDATE GAME row offers v0.1.22, or run the installer on your Venom
Builds folder. Saves and settings are kept.

| File | Size | SHA-256 |
| --- | --- | --- |
| `Venom-v0.1.22-Windows-installer.zip` | 2,912,953 bytes | `b84c462f5027c9eb288c5c1ceeea2d0cef1b1f53fb8b4843010f9d0e5e73ec6b` |
| `Venom-v0.1.22-source-only.zip` | 2,653,873 bytes | `7434a9cc8e5d63f588a3739d9e086504f37580e2530c4f35ad417331a82a0010` |
