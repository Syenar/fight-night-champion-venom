# Venom v0.1.20

Every controller works, and DualSense triggers react to the fight.

- **All controllers are recognized.** The game now uses SDL for controllers by default instead of
  XInput, so PlayStation (DualSense, DualShock 4), Switch Pro and most other controllers work
  without setup, as well as Xbox controllers. To go back to the old XInput mode, start the
  launcher with `-InputBackend xinput`.
- **DualSense adaptive triggers.** On a PS5 controller:
  - both triggers have a light resting weight;
  - when a hit lands while you're blocking, the block trigger goes stiff, harder for heavier hits;
  - when you take a clean hit, both triggers shake, slower and stronger for heavier hits.
  The effects follow whichever button BLOCK is mapped to. Other controllers are not affected.
- **New INPUT settings:** TRIGGER EFFECTS (DUALSENSE) ON/OFF and TRIGGER EFFECT STRENGTH
  10%–100%. Changes apply right away and are saved.

**Everyone needs to update:** v0.1.20 can't fight v0.1.19 or older (the online build fingerprint
changed).

Install / update: the in-game UPDATE GAME row offers v0.1.20, or run the installer on your Venom
Builds folder. Saves and settings are kept.
