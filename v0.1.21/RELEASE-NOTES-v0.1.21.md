# Venom v0.1.21

True stereo 3D for fights: each eye now gets its own view.

- **New DISPLAY setting: 3D MODE (RESTART).** DEPTH MAP is the side-by-side 3D from earlier
  versions. TRUE STEREO draws every fight twice, once from each eye, so depth is real instead of
  estimated from a depth map: no smearing around gloves, ropes or edges. The HUD sits at screen
  depth in both eyes, and shadows and motion blur are worked out per eye. Menus stay in DEPTH MAP.
  - Applies at the next start (RESTART TO APPLY offers it) and needs SIDE-BY-SIDE 3D on.
  - Each eye has half the width of the frame, like any half side-by-side picture.
  - Frame rate in our tests matched DEPTH MAP.
  - The launcher builds the stereo version of the game's fight script from your own game files
    each time it starts; your game folder is not changed.
- **Online fix:** players with different DualSense trigger settings (v0.1.20) were counted as
  having different game settings. Trigger settings and 3D MODE are now personal settings that never
  block a match.

**Everyone needs to update:** v0.1.21 can't fight v0.1.20 or older (the online build fingerprint
changed).

Install / update: the in-game UPDATE GAME row offers v0.1.21, or run the installer on your Venom
Builds folder. Saves and settings are kept.
