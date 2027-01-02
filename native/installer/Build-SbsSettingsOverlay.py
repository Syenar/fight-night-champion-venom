"""Build the Venom SBS DISPLAY settings overlay from STOCK game data.

Produces, in <out> (must not exist or be empty):
  base/gamesettingdata.big   patched base Settings movie (loose-file form == fe.big member bytes)
  base/fe.big                stock fe.big + patched member appended, entry 251 repointed (unless --members-only)
  legends/gamesettingdata.big patched Legends (DLC) Settings movie (member bytes)
  legends/dlc_main.big       stock Legends dlc_main.big + patched member appended, entry 10 repointed
  legends/dlc.toc            stock dlc.toc with the dlc_main.big size updated
  sbs-settings-overlay.json  receipt (input/output hashes, verification)
  listings/*.dis.txt         full disassembly of each patched movie's frame-0 action

Venom Online M4 (m4 copy of the v0.1.11 script): adds the ONLINE tab (category 300, rows 301-306) and
the role-filtered GYM tab (category 310, rows 311-328); see VARIANT_TABS.

Patch (one DISPLAY tab, category 200; ids must match fnc_hooks kDisplayControls first_id=201):
  201 SIDE-BY-SIDE 3D  toggle OFF/ON           initSettings(201, title, 'toggle', labels, values, true)
  202 BEHIND SCREEN    slider values [0, 10]   initSettings(202, title, 'slider', labels, values)
  203 IN FRONT OF SCREEN slider values [0, 10] initSettings(203, ...)
  204 FRAME RATE       toggle 30/60/120/144    (fps-resolution-r2; applied live by the title hook)
  205 RESOLUTION (RESTART) toggle 1X/2X/3X     (fps-resolution-r2; saved for the next launch)
  206 RESTART TO APPLY toggle NO/YES           (sbs-preview-r1; YES restarts the game when the saved
                                               resolution differs from the running scale)
  v0.1.11: 202 and 203 are listed only while 201 is ON (see SBS_ONLY_ROWS).
  sbs-preview-r1 focus/exit notification (title hook contract, see fnc_hooks venom_sbs_preview):
    venomOrigOnChange = onChangeCallback;
    onChangeCallback = function(callbackType, categoryEnum, settingEnum, newValue) {   // stock header
        venomOrigOnChange(callbackType, categoryEnum, settingEnum, newValue);
        ION_Settings.GetCurrentSettingValue(categoryEnum + 5000, settingEnum, callbackType);  // marker
    }
    for (X, n) in (onScreenExit, 0), (goToPreviousScreen, 1), (goToNextScreen, 2):
        venomOrigX = X;  X = function() { ION_Settings.GetCurrentSettingValue(4999, n); venomOrigX(); }
  The settings screen calls mcData.onChangeCallback(0, category, setting, value) from its row
  highlightCallback (focus change) and (1, ...) after a value change or while it fills a tab;
  B calls mcData.goToPreviousScreen, accept-to-continue flows goToNextScreen, and the screen's
  onExitScreen calls mcData.onScreenExit.
  The title answers marker gets (category 4999..5999) itself and never passes them to the game.
  context[Settings.eContext.X].push(200) for EVERY context array the stock movie builds
  (base: 9 contexts, Legends: 11 incl. FROM_BARE_KNUCKLES_PAUSE_MENU and FROM_ONLINE_PAUSE_MENU).
  Context names whose constant-pool index is > 255 are emitted as PushConstWord + GetMember (0x4E),
  the form the stock Legends code itself uses for FROM_BARE_KNUCKLES_PAUSE_MENU.
Also (sbs-preview-r1) base/03_pressstart.big: the press-start screen with VENOM under the logo
(see the VENOM press-start title section).
The stock frame-0 action is copied verbatim to the end of the Apt data file with a larger
ConstantPool and our code before its End (same scheme as tools/apt-tools/aptpatch_display.py).

Usage:
  python -I -B Build-SbsSettingsOverlay.py --apt-tools <dir> --stock-fe <fe.big>
         --stock-dlc-main <dlc_main.big> --stock-dlc-toc <dlc.toc> --out <dir> [--members-only]
"""
from argparse import ArgumentParser
from hashlib import file_digest, sha256
import json
from pathlib import Path
import re
import shutil
import struct
import sys

CATEGORY = 200
TAB_NAME = 'DISPLAY'
ROWS = [  # (setting id, title, kind, labels, values, arity)
    (201, 'SIDE-BY-SIDE 3D', 'toggle', ['OFF', 'ON'], [0, 1], 6),
    (202, 'BEHIND SCREEN', 'slider', ['', ''], [0, 10], 5),
    (203, 'IN FRONT OF SCREEN', 'slider', ['', ''], [0, 10], 5),
    (204, 'FRAME RATE', 'toggle', ['30', '60', '120', '144'], [0, 1, 2, 3], 6),
    # ux-fix: label 3 is shown while Venom Online is on (now or at the next start); the title then
    # ignores changes and the player's own scale stays saved (design 3.1 override layer).
    (205, 'RESOLUTION (RESTART)', 'toggle', ['1X', '2X', '3X', '1X (LOCKED: ONLINE IS ON)'], [0, 1, 2, 3], 6),
    # v0.1.21: TRUE STEREO renders fights once per eye (next start, while SIDE-BY-SIDE 3D is on).
    (208, '3D MODE (RESTART)', 'toggle', ['DEPTH MAP', 'TRUE STEREO'], [0, 1], 6),
    # v0.1.9: the graphics rows live in DISPLAY too (one tab for display + graphics).
    (211, 'GRAPHICS PRESET', 'toggle', ['CUSTOM', 'LOW', 'DEFAULT', 'MAX'], [0, 1, 2, 3], 6),
    (213, 'ANTI-ALIASING', 'toggle', ['OFF', 'FXAA', 'FXAA HIGH'], [0, 1, 2], 6),
    (215, 'TEXTURE FILTERING', 'toggle', ['DEFAULT', '2X', '4X', '8X', '16X'], [0, 1, 2, 3, 4], 6),
    (212, 'V-SYNC', 'toggle', ['OFF', 'ON'], [0, 1], 6),
    (207, 'FPS COUNTER', 'toggle', ['OFF', 'ON'], [0, 1], 6),
    (206, 'RESTART TO APPLY', 'toggle', ['NO', 'YES'], [0, 1], 6),
]
# v0.1.9: more tabs. Category and setting ids must match the title's kSettingsControls table
# (fnc_hooks.cpp); setting ids never equal a category number.
TABS = [
    (CATEGORY, TAB_NAME, ROWS),
    (220, 'CAMERA', [
        (221, 'CAMERA VIEW', 'toggle', ['TV', 'FIRST PERSON', 'BEHIND BOXER'], [0, 1, 2], 6),
        (222, 'FIRST PERSON IN CYCLE', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (223, 'BACK BUTTON SWITCHES CAMERA', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        # Camera adjustments (title: fnc_extras in fnc_dlc_unlock.cpp; labels follow its value tables).
        (224, 'BEHIND: DISTANCE', 'toggle', ['3 FT', '4 FT', '4.5 FT (DEFAULT)', '5 FT', '6 FT', '7 FT', '8 FT', '10 FT', '12 FT'], [0, 1, 2, 3, 4, 5, 6, 7, 8], 6),
        (225, 'BEHIND: HEIGHT', 'toggle', ['0 FT', '0.5 FT', '1 FT (DEFAULT)', '1.5 FT', '1.8 FT', '2.5 FT', '3 FT', '4 FT'], [0, 1, 2, 3, 4, 5, 6, 7], 6),
        (226, 'BEHIND: SIDE', 'toggle', ['3 FT LEFT', '1.5 FT LEFT', 'CENTER (DEFAULT)', '0.75 FT RIGHT', '1.5 FT RIGHT', '3 FT RIGHT'], [0, 1, 2, 3, 4, 5], 6),
        (227, 'BEHIND: ZOOM', 'toggle', ['CLOSEST', 'CLOSER', 'DEFAULT', 'WIDER', 'WIDEST'], [0, 1, 2, 3, 4], 6),
        (228, 'FIRST PERSON: ZOOM', 'toggle', ['CLOSEST', 'CLOSER', 'DEFAULT', 'WIDER', 'WIDEST'], [0, 1, 2, 3, 4], 6),
        (229, 'CAMERA SMOOTHING', 'toggle', ['OFF', 'LIGHT', 'DEFAULT', 'HEAVY', 'VERY HEAVY'], [0, 1, 2, 3, 4], 6),
    ]),
    (230, 'INPUT', [
        # v0.1.9: CONTROLLER LAYOUT (XBOX / PLAYSTATION presets fill the binding rows; changing a binding
        # row makes it CUSTOM), controller binding rows (which physical button drives each game input),
        # VIBRATION (the stock movie defines settingsEnum.VIBRATION but never lists it), KEYBOARD, one row
        # per keyboard.txt control (written to keyboard.txt), BUTTON PICTURES.
        (234, 'CONTROLLER LAYOUT', 'toggle', ['XBOX', 'PLAYSTATION', 'CUSTOM'], [0, 1, 2], 6),
        (251, 'LEFT HOOK / ACCEPT (A)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (252, 'RIGHT HOOK / BACK (B)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (253, 'LEFT STRAIGHT (X)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (254, 'RIGHT STRAIGHT (Y)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (255, 'PUSH (LB)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (256, 'POWER MODIFIER (RB)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (257, 'LEAN / BODY MODIFIER (LT)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (258, 'BLOCK (RT)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (259, 'LEFT STICK CLICK (L3)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (260, 'RIGHT STICK CLICK (R3)', 'toggle', ['A / CROSS', 'B / CIRCLE', 'X / SQUARE', 'Y / TRIANGLE', 'LB / L1', 'RB / R1', 'LT / L2', 'RT / R2', 'L3', 'R3', 'PRESS A BUTTON...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (231, 'VIBRATION', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        # v0.1.20: DualSense adaptive triggers (blocked and clean hits); other pads ignore them.
        (235, 'TRIGGER EFFECTS (DUALSENSE)', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (236, 'TRIGGER EFFECT STRENGTH', 'toggle', ['10%', '20%', '30%', '40%', '50%', '60%', '70%', '80%', '90%', '100%'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9], 6),
        (232, 'KEYBOARD', 'toggle', ['OFF', 'ON', 'AUTO'], [0, 1, 2], 6),
        (261, 'KEY: A (LEFT HOOK / ACCEPT)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (262, 'KEY: B (RIGHT HOOK / BACK)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (263, 'KEY: X (LEFT STRAIGHT)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (264, 'KEY: Y (RIGHT STRAIGHT)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (265, 'KEY: LB (PUSH)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (266, 'KEY: RB (POWER)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (267, 'KEY: LT (LEAN / BODY)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (268, 'KEY: RT (BLOCK)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (269, 'KEY: START (PAUSE)', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (270, 'KEY: BACK', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (271, 'KEY: LEFT STICK CLICK', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (272, 'KEY: RIGHT STICK CLICK', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (273, 'KEY: D-PAD UP', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (274, 'KEY: D-PAD DOWN', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (275, 'KEY: D-PAD LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (276, 'KEY: D-PAD RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (277, 'KEY: MOVE UP', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (278, 'KEY: MOVE DOWN', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (279, 'KEY: MOVE LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (280, 'KEY: MOVE RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (281, 'KEY: MOVE UP-LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (282, 'KEY: MOVE UP-RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (283, 'KEY: MOVE DOWN-LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (284, 'KEY: MOVE DOWN-RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (285, 'KEY: PUNCH STICK UP', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (286, 'KEY: PUNCH STICK DOWN', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (287, 'KEY: PUNCH STICK LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (288, 'KEY: PUNCH STICK RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (289, 'KEY: PUNCH STICK UP-LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (290, 'KEY: PUNCH STICK UP-RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (291, 'KEY: PUNCH STICK DOWN-LEFT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (292, 'KEY: PUNCH STICK DOWN-RIGHT', 'toggle', ['NONE', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'SPACE', 'ENTER', 'BACKSPACE', 'TAB', 'ESC', 'SHIFT', 'CTRL', 'ALT', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10', 'F11', 'F12', 'OTHER', 'PRESS A KEY...'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60], 6),
        (233, 'BUTTON PICTURES (RESTART)', 'toggle', ['XBOX', 'PLAYSTATION', 'KEYBOARD'], [0, 1, 2], 6),
        (293, 'RESET TO DEFAULTS', 'toggle', ['PRESS A', 'DONE'], [0, 1], 6),
    ]),
    # Venom Online M4: the ONLINE tab (6 rows; 7 in a gym) and the role-filtered GYM tab. Rows are
    # served by the runtime (venom_online_gyms.cpp VenomOnline_GymRowValue/Set) through the title
    # (kDisplayControls). ux-fix: 307 INVITE A FRIEND (1V1) makes a 1v1 code in game; JOIN WITH CODE
    # takes 1v1 and gym codes; MY GYM INVITE CODE (302) is the gym code row.
    (300, 'ONLINE', [
        (301, 'ONLINE (NEXT START)', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (307, 'INVITE A FRIEND (1V1)', 'toggle', ['ONLINE IS OFF (TURN IT ON ABOVE)', 'PRESS A: MAKE A 1V1 CODE', 'CODE READY - PRESS A TO SHOW', 'FRIEND JOINED - CONNECTING', 'NEEDS NETWORK (SEE LOG)', 'FAILED - PRESS A TO RETRY'], [0, 1, 2, 3, 4, 5], 6),
        (302, 'MY GYM INVITE CODE', 'toggle', ['NO GYM (JOIN OR CREATE ONE)', 'PRESS A: MAKE A CODE', 'SEE PANEL - PRESS A TO COPY', 'COPIED', 'ONLY THE HOST OR A GM'], [0, 1, 2, 3, 4], 6),
        (303, 'JOIN WITH CODE', 'toggle', ['PRESS A TO ENTER A CODE', 'CHECKING CODE...', 'NEEDS NETWORK (SEE PANEL)', 'NOT A VENOM CODE', 'ALREADY IN A GYM', 'JOINED - WAITING FOR APPROVAL', 'CANCELLED', 'FRIEND FOUND - CONNECTING', 'CONNECTED TO YOUR FRIEND', 'ONLINE IS OFF (TURN IT ON ABOVE)', 'CODE NOT FOUND OR EXPIRED'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 6),
        (304, 'STATUS', 'toggle', ['OFFLINE (ONLINE IS OFF)', 'ONLINE - NO GYM', 'GYM: OFFICIAL', 'GYM: PROVISIONAL (HOST OFFLINE)', 'GYM: WAITING TO CONFIRM GYM STATE', 'GYM: TAKEOVER PENDING', 'GYM: THIS PC ONLY (NO PEERS)'], [0, 1, 2, 3, 4, 5, 6], 6),
        (305, 'BACK UP IDENTITY', 'toggle', ['EXPORT (PRESS A)', 'IMPORT (PRESS A, RESTART)', 'EXPORTED', 'IMPORT AT NEXT START', 'BACKUP RECOMMENDED: EXPORT (A)', 'FAILED'], [0, 1, 2, 3, 4, 5], 6),
        (306, 'GYM MANAGEMENT...', 'toggle', ['OPEN THE GYM TAB (RB)'], [0], 6)
    ]),
    (310, 'GYM', [
        (311, 'GYM STATUS', 'toggle', ['OFFLINE (ONLINE IS OFF)', 'ONLINE - NO GYM', 'GYM: OFFICIAL', 'GYM: PROVISIONAL (HOST OFFLINE)', 'GYM: WAITING TO CONFIRM GYM STATE', 'GYM: TAKEOVER PENDING', 'GYM: THIS PC ONLY (NO PEERS)'], [0, 1, 2, 3, 4, 5, 6], 6),
        (312, 'MY ROLE', 'toggle', ['MEMBER', 'GM', 'HOST', 'CREATOR', 'CREATOR + HOST', 'CREATOR + GM'], [0, 1, 2, 3, 4, 5], 6),
        (313, 'LEAVE GYM', 'toggle', ['PRESS A TWICE TO LEAVE', 'PRESS A AGAIN TO CONFIRM', 'LEFT THE GYM', 'REFUSED'], [0, 1, 2, 3], 6),
        # Gym setting 12: only the host changes it, every member sees it. 220 is the game's own total.
        (330, 'SKILL POINT LIMIT', 'toggle', [*(str(n) for n in range(70, 220, 10)), '220 (NO LIMIT)'], list(range(16)), 6),
        (314, 'AUTO-ACCEPT JOINS', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (315, 'MEMBER ANSWERING', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (316, 'SELECTED MEMBER (SEE PANEL)', 'toggle', ['1', '2', '3', '4', '5', '6', '7', '8', '9', '10', '11', '12', '13', '14', '15', '16'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15], 6),
        (317, 'ADD AS BACKUP HOST', 'toggle', ['PRESS A', 'ADDED', 'HOST ONLY'], [0, 1, 2], 6),
        (318, 'CLEAR BACKUP HOST LIST', 'toggle', ['PRESS A', 'CLEARED', 'HOST ONLY'], [0, 1, 2], 6),
        (319, 'HAND HOSTING TO MEMBER', 'toggle', ['PRESS A', 'RELEASE WRITTEN', 'NEEDS THE MEMBER ONLINE', 'HOST ONLY'], [0, 1, 2, 3], 6),
        (320, 'NEW INVITE CODE', 'toggle', ['PRIVATE (PRESS A)', 'PUBLIC (PRESS A)', 'PRIVATE CODE MADE', 'PUBLIC CODE MADE', 'REFUSED'], [0, 1, 2, 3, 4], 6),
        (321, 'REVOKE ALL CODES', 'toggle', ['PRESS A', 'REVOKED', 'HOST ONLY'], [0, 1, 2], 6),
        (322, 'TRANSFER CREATOR ROLE', 'toggle', ['PRESS A', 'TRANSFERRED', 'REFUSED'], [0, 1, 2], 6),
        (323, 'RENOUNCE CREATOR ROLE', 'toggle', ['PRESS A TWICE', 'PRESS A AGAIN TO CONFIRM', 'RENOUNCED', 'REFUSED'], [0, 1, 2, 3], 6),
        (324, 'RECLAIM HOSTING', 'toggle', ['PRESS A', 'CLAIM PUBLISHED', 'REFUSED'], [0, 1, 2], 6),
        (325, 'SELECTED DISPUTE (SEE PANEL)', 'toggle', ['1', '2', '3', '4', '5', '6', '7', '8', '9', '10', '11', '12', '13', '14', '15', '16'], [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15], 6),
        (326, 'RULE DISPUTE', 'toggle', ['CHOOSE THEN PRESS A', 'FIGHTER A (PRESS A)', 'FIGHTER B (PRESS A)', 'VOID (PRESS A)', 'RULED', 'HOST ONLY'], [0, 1, 2, 3, 4, 5], 6),
        (327, 'RE-ADMIT LOST KEY', 'toggle', ['PRESS A', 'RE-ADMITTED', 'HOST ONLY'], [0, 1, 2], 6),
        (328, 'RE-FOUND: SIGN', 'toggle', ['PRESS A', 'SIGNED', 'NEEDS NETWORK'], [0, 1, 2], 6),
        (329, 'VERIFY DISPUTED FIGHT', 'toggle', ['PRESS A', 'RUNNING', 'VERDICT SUBMITTED', 'RECORDING NEEDED', 'NOTHING TO VERIFY'], [0, 1, 2, 3, 4], 6)
    ]),
    (340, 'LEGACY', [
        # The next Legacy Mode fights use the game's own Bare Knuckles rules (title: fnc_dlc_unlock.cpp).
        (341, 'BAREKNUCKLE FIGHTS', 'toggle', ['OFF', 'ON'], [0, 1], 6),
    ]),
    (350, 'EXTRAS', [
        # Title: fnc_extras in fnc_dlc_unlock.cpp.
        (351, 'LEGACY SKILL LEVEL CAP', 'toggle', ['220 (ORIGINAL)', '260', '300', '320', '340 (EVERY SKILL)'], [0, 1, 2, 3, 4], 6),
        (352, 'DOWNLOADABLE CONTENT (RESTART)', 'toggle', ['LOCKED', 'UNLOCKED'], [0, 1], 6),
        (353, 'SKIP START-UP MOVIES', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (354, 'DEVELOPER MENU (RESTART)', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (355, 'LIVE STAT BLOCK', 'toggle', ['OFF', 'ON'], [0, 1], 6),
        (356, 'TEXTURE MEMORY (RESTART)', 'toggle', ['DEFAULT', 'HIGH', 'VERY HIGH'], [0, 1, 2], 6),
    ]),
    (240, 'UPDATE', [
        # v0.1.9: a press row; the label is the live update state (title answers the state index).
        # v0.1.16: the update is prepared while the game runs (PREPARING UPDATE...), then RESTART TO UPDATE.
        (241, 'UPDATE GAME', 'toggle', ['PRESS A TO CHECK', 'CHECKING...', 'UP TO DATE', 'NO CONNECTION - RETRY', 'NEW VERSION - PRESS A', 'PREPARING UPDATE...', 'CHECK FAILED - RETRY', 'RESTART TO UPDATE - PRESS A'], [0, 1, 2, 3, 4, 5, 6, 7], 6),
    ]),
]
ALL_ROWS = [r for _, _, rows in TABS for r in rows]
# Venom Online M4: tabs whose visible rows depend on a runtime mask: {category: {mask: [row ids]}}.
# Query: get(4996, VARIANT_QUERY_BASE + category) -> mask (title -> runtime VenomOnline_GymVariant).
VARIANT_QUERY_BASE = 9000
VARIANT_TABS = {300: {0: [301, 307, 302, 303, 304, 305], 1: [301, 307, 302, 303, 304, 305, 306]}, 310: {0: [311], 1: [311, 312, 313], 2: [311], 3: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321], 4: [311], 5: [311, 312, 316, 322, 323, 324], 6: [311], 7: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324], 8: [311], 9: [311, 312, 313], 10: [311], 11: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 325, 326], 12: [311], 13: [311, 312, 316, 322, 323, 324], 14: [311], 15: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326], 16: [311], 17: [311, 312, 313], 18: [311], 19: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 327], 20: [311], 21: [311, 312, 316, 322, 323, 324], 22: [311], 23: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 327], 24: [311], 25: [311, 312, 313], 26: [311], 27: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 325, 326, 327], 28: [311], 29: [311, 312, 316, 322, 323, 324], 30: [311], 31: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 327], 32: [311], 33: [311, 312, 313, 328], 34: [311], 35: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 328], 36: [311], 37: [311, 312, 316, 322, 323, 324, 328], 38: [311], 39: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 328], 40: [311], 41: [311, 312, 313, 328], 42: [311], 43: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 325, 326, 328], 44: [311], 45: [311, 312, 316, 322, 323, 324, 328], 46: [311], 47: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 328], 48: [311], 49: [311, 312, 313, 328], 50: [311], 51: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 327, 328], 52: [311], 53: [311, 312, 316, 322, 323, 324, 328], 54: [311], 55: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 327, 328], 56: [311], 57: [311, 312, 313, 328], 58: [311], 59: [311, 312, 313, 314, 315, 316, 317, 318, 319, 320, 321, 325, 326, 327, 328], 60: [311], 61: [311, 312, 316, 322, 323, 324, 328], 62: [311], 63: [311, 312, 314, 315, 316, 317, 318, 319, 320, 321, 322, 323, 324, 325, 326, 327, 328]}}
# SKILL POINT LIMIT (330) follows the top rows in every in-gym GYM mask.
for _m in range(1, 64, 2):
    VARIANT_TABS[310][_m].insert(2 if _m & 4 else 3, 330)
# M5: bit6 adds 329 (VERIFY DISPUTED FIGHT) to every in-gym GYM mask.
for _m in range(64):
    VARIANT_TABS[310][_m | 64] = VARIANT_TABS[310][_m] + ([329] if _m & 1 else [])
for _vc, _vm in VARIANT_TABS.items():
    _ids = {r[0] for c, _, rows in TABS if c == _vc for r in rows}
    assert all(set(v) <= _ids for v in _vm.values()), _vc
# v0.1.11: BEHIND SCREEN / IN FRONT OF SCREEN are listed only while SIDE-BY-SIDE 3D is ON.
# categories[200].settings holds every DISPLAY id or the ids without these two; frame 0 picks the list
# from get(4996, 201) and venomPoll re-lists the tab (mcGameSetting.updateSubCategoryGUI()) on the
# frame after the SBS row changes. Ids never shift; the title's FocusedRowIndex skips the hidden rows.
SBS_ROW = 201
SBS_ONLY_ROWS = (202, 203)
assert [r[0] for r in ROWS[:3]] == [SBS_ROW, *SBS_ONLY_ROWS]  # preview rows stay at rows 1-2 when shown
assert len({r[0] for r in ALL_ROWS}) == len(ALL_ROWS)
assert not ({r[0] for r in ALL_ROWS} & {c for c, _, _ in TABS})
FOCUS_MARKER_BASE = 5000   # get(category + 5000, setting) on every onChangeCallback
EXIT_MARKER = 4999         # get(4999, 0) when the settings screen closes
KEY_MARKER = 4998          # v0.1.9: get(4998, keyCode) for every key the screen's local handler sees
POLL_MARKER = 4997         # v0.1.9: get(4997, 0) -> next setting id whose label must be refreshed (0 none)
VALUE_MARKER = 4996        # v0.1.9: get(4996, id) -> current value of that Venom row
WRAPPERS = [  # (stock frame function, saved-original variable); exit wrappers pass their index - 1
    ('onChangeCallback', 'venomOrigOnChange'),
    ('onScreenExit', 'venomOrigScreenExit'),
    ('goToPreviousScreen', 'venomOrigPrevScreen'),
    ('goToNextScreen', 'venomOrigNextScreen'),
]
EXIT_WRAPPERS = 3
MEMBER = 'gamesettingdata.big'

TOOLS_SHA256 = {
    'aptpatch_display.py': '596d698c46de67a0c3c86f12fcedb720d705c8655d8e507bf1b61646e8f2fdfd',
    'aptdis.py': '8e210335e1fb246a30f3dc6f73667f1cac83a0c2c3cc91a73fc1b30708feb027',
    'ebbig.py': 'ba39f8c60bdc64ac4cad84bd9443ae23d422f0a9dcecbb9b28a6c7e1a025f4ee',
    'refpack.py': '548468db5b136ebb2443d82560c9e9bd08632314605039e13646e99b5cddd540',
    'refpack_enc.py': 'c9ff4171d0d4d91e398222e02776bcce43f1e9ccd2e4a7433f03b56592002677',
}
# Stock inputs (pinned).
STOCK = {
    'fe': dict(sha256='f584ae369a1e9a80040161324b4dde67f23d15f234032e17515454775a25cad0',
               size=248528752, index=251, offset=244697568, member_size=8440),
    'dlc_main': dict(sha256='4686ee204ba7aeccbae8c5b384d76e3281ef84f10bb26f83e27ddc99db8eab6c',
                     size=22172256, index=10, offset=5633488, member_size=9564,
                     member_sha256='082c08216ca64af833bee0442f0a41f21c52c8a908f24bea10a38edaaafd31b0'),
    'dlc_toc': dict(sha256='d643f4e2434014cd543d979f768ac7c2bb2f4a0bedce1fd9e4708348339a6040', size=64),
}
EXPECTED_CONTEXTS = {
    'base': ['FROM_PLAY_NOW_FLOW', 'FROM_MAIN_MENU', 'FROM_PAUSE_MENU', 'FROM_LEGACY',
             'FROM_AMATEUR_TOURNAMENT', 'FROM_MOVIE_PAUSE_MENU', 'FROM_GYMS',
             'FROM_TRAINING_PAUSE_MENU', 'FROM_ONLINE_PAUSE_MENU'],
    'legends': ['FROM_PLAY_NOW_FLOW', 'FROM_BARE_KNUCKLES', 'FROM_MAIN_MENU', 'FROM_PAUSE_MENU',
                'FROM_BARE_KNUCKLES_PAUSE_MENU', 'FROM_LEGACY', 'FROM_AMATEUR_TOURNAMENT',
                'FROM_MOVIE_PAUSE_MENU', 'FROM_GYMS', 'FROM_TRAINING_PAUSE_MENU',
                'FROM_ONLINE_PAUSE_MENU'],
}
REQUIRED_PAUSE = ['FROM_PAUSE_MENU', 'FROM_MOVIE_PAUSE_MENU', 'FROM_TRAINING_PAUSE_MENU',
                  'FROM_ONLINE_PAUSE_MENU']


def u32(b, o): return struct.unpack_from('>I', b, o)[0]
def p32(v): return struct.pack('>I', v)


def sha_file(path):
    with Path(path).open('rb') as f:
        return file_digest(f, 'sha256').hexdigest()


def load_tools(root):
    for name, digest in TOOLS_SHA256.items():
        got = sha_file(root / name)
        assert got == digest, f'{name}: unexpected tool hash {got}'
    sys.path.insert(0, str(root))
    import aptpatch_display as pack  # noqa: E402  (BIGF/Asm/update_toc helpers; nothing runs on import)
    import aptdis
    from ebbig import read_index
    return pack, aptdis, read_index


def stock_context_tables(listing):
    """Names X for which the stock frame-0 action builds `context[Settings.eContext.X] = [...]`."""
    names = []
    for i, row in enumerate(listing):
        if row.split(None, 1)[1:] != ["PushValueOfVar 'context'"]:
            continue
        window = listing[i + 1:i + 6]
        if len(window) < 5 or 'PushGlobalVar' not in window[0] or "'Settings'" not in window[1] \
                or "'eContext'" not in window[2]:
            continue
        name = window[3].split("'")[1]
        if 'GetMember' in window[4] and 'PushConstWord' in window[3]:
            pass  # word-index form: PushConstWord X ; GetMember
        elif 'GetNamedMember' not in window[3]:
            continue
        names.append(name)
    # Legends builds FROM_MAIN_MENU in both arms of an IsFeatureAvailable(BARE_KNUCKLES) branch.
    return list(dict.fromkeys(names))


def stock_function_header(data, stock_listing, name):
    """(offset, params_count, flags, params_ptr, size, magic) of the stock frame DefineFunction2 `name`."""
    rows = [r for r in stock_listing if r.split(None, 1)[1:] and
            r.split(None, 1)[1].startswith(f'function {name}(')]
    assert len(rows) == 1, f'stock function {name}: {len(rows)} definitions'
    off = int(rows[0].split()[0], 16)
    assert data[off] == 0x8E, f'{name}: not a DefineFunction2'
    q = (off + 1 + 3) & ~3
    _, np_, flags, pp, size = struct.unpack_from('>5I', data, q)
    return off, np_, flags, pp, size, bytes(data[q + 20:q + 28])


def emit_sbs_value(a, sid=SBS_ROW):
    """v0.1.11: ION_Settings.GetCurrentSettingValue(4996, sid) -> value left on the stack."""
    a.int_(sid); a.int_(VALUE_MARKER); a.int_(2); a.const('ION_Settings'); a.op(0x1C)
    a.const('GetCurrentSettingValue'); a.op(0x52)


def emit_display_settings(a):
    """v0.1.11: categories[200].settings = venomSbsRows ? [every DISPLAY id] : [ids without 202, 203]."""
    ids_on = [r[0] for r in ROWS]
    ids_off = [sid for sid in ids_on if sid not in SBS_ONLY_ROWS]
    a.var('categories'); a.int_(CATEGORY); a.op(0x4E); a.const('settings')
    a.const('venomSbsRows'); a.op(0x1C); a.op(0x12)          # if (!venomSbsRows) -> off
    a.b.append(0x9D); a.align(); off = len(a.b); a.b += p32(0)
    for sid in reversed(ids_on): a.int_(sid)
    a.int_(len(ids_on)); a.op(0x42)                          # InitArray
    a.b.append(0x99); a.align(); join = len(a.b); a.b += p32(0)
    a.b[off:off + 4] = struct.pack('>i', len(a.b) - (off + 4))
    for sid in reversed(ids_off): a.int_(sid)
    a.int_(len(ids_off)); a.op(0x42)
    a.b[join:join + 4] = struct.pack('>i', len(a.b) - (join + 4))
    a.op(0x4F)                                               # SetMember


def emit_variant_get(a, cat):
    """M4: ION_Settings.GetCurrentSettingValue(4996, 9000 + cat) -> visibility mask on the stack."""
    a.int_(VARIANT_QUERY_BASE + cat); a.int_(VALUE_MARKER); a.int_(2); a.const('ION_Settings'); a.op(0x1C)
    a.const('GetCurrentSettingValue'); a.op(0x52)


def emit_variant_settings(a, cat):
    """M4: categories[cat].settings = the row list of mask venomV<cat> (branch chain, default mask 0)."""
    var = f'venomV{cat}'
    a.var('categories'); a.int_(cat); a.op(0x4E); a.const('settings')
    masks = sorted(VARIANT_TABS[cat])
    cases = []
    for m in masks[1:]:
        a.const(var); a.op(0x1C); a.int_(m); a.op(0x49)       # venomV == m
        a.b.append(0x9D); a.align(); cases.append((m, len(a.b))); a.b += p32(0)
    joins = []

    def push_list(ids):
        for sid in reversed(ids): a.int_(sid)
        a.int_(len(ids)); a.op(0x42)                          # InitArray
    push_list(VARIANT_TABS[cat][masks[0]])
    a.b.append(0x99); a.align(); joins.append(len(a.b)); a.b += p32(0)
    for m, at in cases:
        a.b[at:at + 4] = struct.pack('>i', len(a.b) - (at + 4))
        push_list(VARIANT_TABS[cat][m])
        a.b.append(0x99); a.align(); joins.append(len(a.b)); a.b += p32(0)
    for at in joins:
        a.b[at:at + 4] = struct.pack('>i', len(a.b) - (at + 4))
    a.op(0x4F)                                                # SetMember


def emit_wrappers(a, data, stock_listing, name_ptr, params_ptr):
    """sbs-preview-r1: wrap onChangeCallback / onScreenExit to notify the title (see module doc)."""
    info = {}

    def define_function2(np_, flags, pp, magic, body):
        a.b.append(0x8E); a.align()
        hdr = len(a.b); a.b += p32(name_ptr) + p32(np_) + p32(flags) + p32(pp) + p32(0) + magic
        start = len(a.b); body(); a.b[hdr + 16:hdr + 20] = p32(len(a.b) - start)

    def call_original(var, regs):
        for r in reversed(regs): a.op(0xB9, r)          # PushRegister (last argument first)
        a.int_(len(regs)); a.const(var); a.op(0x3D); a.op(0x17)  # CallFunction ; Pop

    def notify(push_args, argc=2):
        push_args()                                     # last argument first
        a.int_(argc); a.const('ION_Settings'); a.op(0x1C)  # GetVariable
        a.const('GetCurrentSettingValue'); a.op(0x52); a.op(0x17)  # CallMethod ; Pop

    def branch(op):  # BranchIfTrue (0x9D) / Branch (0x99); returns the operand position to fix up
        a.b.append(op); a.align(); at = len(a.b); a.b += p32(0); return at

    def land(at):  # branch target = here
        a.b[at:at + 4] = struct.pack('>i', len(a.b) - (at + 4))

    def get_marker(push_args):  # ION_Settings.GetCurrentSettingValue(...) -> value left on the stack
        push_args(); a.int_(2); a.const('ION_Settings'); a.op(0x1C)
        a.const('GetCurrentSettingValue'); a.op(0x52)

    NO_EF = False

    def refresh_core(push_mc, sbs_rows=False):
        # if (mc != undefined) {
        #   while ((venomRowId = get(4997, 0)) != 0) { settings[venomRowId].value = get(4996, venomRowId); venomDirty = 1 }
        #   [venomPoll only, v0.1.11] if (get(4996, 201) != venomSbsRows) { venomSbsRows = get(4996, 201);
        #     categories[200].settings = ...; settings[202/203].value = get(4996, id); mc.updateSubCategoryGUI() }
        #   if (venomDirty) { venomDirty = 0; mc.rc.refresh(0) }
        #   if (mc.onEnterFrame == undefined) mc.onEnterFrame = venomPoll }
        push_mc(); a.op(0x76); a.op(0x49); no_mc = branch(0x9D)
        top = len(a.b)
        a.const('venomRowId'); get_marker(lambda: (a.int_(0), a.int_(POLL_MARKER))); a.op(0x1D)  # venomRowId = id
        a.const('venomRowId'); a.op(0x1C)
        a.op(0x12); done = branch(0x9D)                     # if (!id) break
        a.byte_op(0xAE, 'settings'); a.const('venomRowId'); a.op(0x1C); a.op(0x4E)  # settings[id]
        a.const('value')
        get_marker(lambda: (a.const('venomRowId'), a.op(0x1C), a.int_(VALUE_MARKER)))
        a.op(0x4F)                                          # .value = get(4996, id)
        a.const('venomDirty'); a.op(0x5A); a.op(0x1D)       # venomDirty = 1
        back = branch(0x99); a.b[back:back + 4] = struct.pack('>i', top - (back + 4))
        land(done)
        if sbs_rows:
            # v0.1.11: re-list DISPLAY when SIDE-BY-SIDE 3D changed. Runs from onEnterFrame, i.e. after the
            # screen's onChange returned, so the row clips it is still using are not rebuilt under it.
            # updateSubCategoryGUI (stock) reloads m_carrSettingID from categories[m_categoryEnum].settings,
            # recreates the rows and highlights row 0 (the SBS row itself).
            emit_sbs_value(a); a.const('venomSbsRows'); a.op(0x1C); a.op(0x49); same = branch(0x9D)
            a.const('venomSbsRows'); emit_sbs_value(a); a.op(0x1D)
            emit_display_settings(a)
            for sid in SBS_ONLY_ROWS:  # values of rows that were not listed when the screen opened
                a.byte_op(0xAE, 'settings'); a.int_(sid); a.op(0x4E); a.const('value')
                emit_sbs_value(a, sid); a.op(0x4F)
            a.int_(0); push_mc(); a.const('updateSubCategoryGUI'); a.op(0x52); a.op(0x17)
            land(same)
            for vcat in VARIANT_TABS:  # M4: if (get(4996, 9000+c) != venomV<c>) { update; re-list if shown }
                var = f'venomV{vcat}'
                emit_variant_get(a, vcat); a.const(var); a.op(0x1C); a.op(0x49); vsame = branch(0x9D)
                a.const(var); emit_variant_get(a, vcat); a.op(0x1D)
                emit_variant_settings(a, vcat)
                for sid, *_ in [r for c, _, rows in TABS if c == vcat for r in rows]:
                    a.byte_op(0xAE, 'settings'); a.int_(sid); a.op(0x4E); a.const('value')
                    emit_sbs_value(a, sid); a.op(0x4F)
                push_mc(); a.const('m_categoryEnum'); a.op(0x4E); a.int_(vcat); a.op(0x49); a.op(0x12)
                notshown = branch(0x9D)
                a.int_(0); push_mc(); a.const('updateSubCategoryGUI'); a.op(0x52); a.op(0x17)
                land(notshown)
                land(vsame)
        a.const('venomDirty'); a.op(0x1C); a.op(0x12); skip = branch(0x9D)
        a.const('venomDirty'); a.op(0x59); a.op(0x1D)       # venomDirty = 0
        # keep the list on the tab the player sees: mc.m_categoryEnum = venomCat (last focused category)
        push_mc(); a.const('m_categoryEnum'); a.const('venomCat'); a.op(0x1C); a.op(0x4F)
        # refresh(n) also selects row n of the tab: keep the focused row (title answers get(4995, 0))
        get_marker(lambda: (a.int_(0), a.int_(4995))); a.int_(1); push_mc(); a.const('rc'); a.op(0x4E)
        a.const('refresh'); a.op(0x52); a.op(0x17)
        land(skip)
        if not NO_EF:
            push_mc(); a.const('onEnterFrame'); a.op(0x4E); a.op(0x76); a.op(0x49); a.op(0x12); installed = branch(0x9D)
            push_mc(); a.const('onEnterFrame'); a.const('venomPoll'); a.op(0x1C); a.op(0x4F)
            land(installed)
        land(no_mc)

    def mc_var():
        a.const('venomMc'); a.op(0x1C)

    import os
    # Frame locals (v0.1.9): venomMc (the list clip, set by the onChangeCallback wrapper), venomDirty,
    # venomRowId, and venomPoll, the onEnterFrame handler that keeps the Venom row labels live.
    if not False:
        a.const('venomMc'); a.op(0x76); a.op(0x3C)
        a.const('venomCat'); a.int_(0); a.op(0x3C)
        a.const('venomDirty'); a.op(0x59); a.op(0x3C)
        a.const('venomRowId'); a.op(0x59); a.op(0x3C)
        a.const('venomPoll'); a.function(lambda: refresh_core(mc_var, sbs_rows=True), name_ptr, params_ptr); a.op(0x3C)

    def call_refresh():
        pass

    for index, (stock, saved) in enumerate(WRAPPERS):
        off, np_, flags, pp, size, magic = stock_function_header(data, stock_listing, stock)
        regs = [u32(data, pp + 8 * i) for i in range(np_)]
        # saved = stock ; stock = function(...) {...}
        a.const(saved); a.const(stock); a.op(0x1C); a.op(0x1D)
        a.const(stock)
        if stock == 'blockLocalEventHandler':
            assert np_ == 3 and 1 <= regs[0] <= 255, regs
            r_key = regs[0]

            def body(r_key=r_key, saved=saved):
                # only A (accept, key code 302) reaches the title: if (keyCode == 302) { marker; refresh }
                a.op(0xB9, r_key); a.int_(302); a.op(0x49); a.op(0x12); not_a = branch(0x9D)
                notify(lambda: (a.op(0xB9, r_key), a.int_(KEY_MARKER)))   # title sees A
                if not False: call_refresh()
                land(not_a)
                a.op(0xB9, r_key); a.int_(1); a.const(saved); a.op(0x3D)  # venomOrigKeyHandler(keyCode)
                a.op(0x3E)                                                  # Return
        elif stock == 'onChangeCallback':
            assert np_ == 4 and all(1 <= r <= 255 for r in regs), regs
            r_type, r_cat, r_set, r_val = regs

            def body(regs=regs, r_type=r_type, r_cat=r_cat, r_set=r_set, saved=saved):
                call_original(saved, regs)
                notify(lambda: (a.op(0xB9, r_type), a.op(0xB9, r_set), a.op(0xB9, r_cat),
                                a.int_(FOCUS_MARKER_BASE), a.op(0x47)), 3)
                if not False:  # v0.1.9: redraw rows the title changed
                    a.const('venomMc'); a.op(0xB9, 2); a.const('mcGameSetting'); a.op(0x4E); a.op(0x1D)
                    # venomCat = categoryEnum on focus events (callbackType 0)
                    a.op(0xB9, r_type); a.int_(0); a.op(0x49); a.op(0x12); not_focus = branch(0x9D)
                    a.const('venomCat'); a.op(0xB9, r_cat); a.op(0x1D)
                    land(not_focus)
                    refresh_core(mc_var)
        else:
            assert np_ == 0, regs

            def body(code=index - 1, saved=saved):
                notify(lambda: (a.int_(code), a.int_(EXIT_MARKER)))
                call_original(saved, [])
        define_function2(np_, flags, pp, magic, body)
        a.op(0x1D)                                      # SetVariable
        info[stock] = dict(StockOffset=off, Flags=hex(flags), Registers=regs, SavedAs=saved)
    return info


def patch_apt(pack, aptdis, data, const, label):
    data = bytearray(data); const = bytearray(const)
    n_items, items_off = u32(const, 0x18), u32(const, 0x1C)

    def item_string(ci):
        t, v = u32(const, items_off + ci * 8), u32(const, items_off + ci * 8 + 4)
        return const[v:const.index(b'\0', v)].decode('latin1') if t == 1 else None

    movie = u32(const, 0x14)
    assert u32(data, movie + 4) == 0x09876543
    frames = u32(data, movie + 20); icnt, iptr = u32(data, frames), u32(data, frames + 4)
    acts = [u32(data, iptr + 4 * k) for k in range(icnt) if u32(data, u32(data, iptr + 4 * k)) == 1]
    assert len(acts) == 1, f'{label}: expected one frame-0 action, found {len(acts)}'
    act_item = acts[0]
    old = u32(data, act_item + 4)
    assert data[old] == 0x88, 'frame action does not start with ConstantPool'
    pool_n, pool_ptr = u32(data, old + 4), u32(data, old + 8)
    pool = [u32(data, pool_ptr + 4 * i) for i in range(pool_n)]
    pool_strings = [item_string(ci) for ci in pool]
    stock_listing = []
    end = aptdis.disasm(bytes(data), aptdis.Const(bytes(const)), old, stock_listing) - 1
    assert data[end] == 0x00 and stock_listing[-1].endswith('End'), stock_listing[-1]
    # A stock movie must not already define category 200 (rejects double-patched input).
    for cat, _, _ in TABS:
        assert not any(r.split(None, 1)[1:] == [f'PushShort {cat}'] for r in stock_listing), \
            f'{label}: input already contains category {cat}'
    contexts = stock_context_tables(stock_listing)
    assert contexts == EXPECTED_CONTEXTS[label], f'{label}: stock contexts {contexts}'

    # Strings our code pushes. Reuse stock pool entries; append only missing ones.
    needed = [n for _, n, _ in TABS] + ['Object', 'Array', 'name', 'settings', 'toggle', 'slider']
    for _, title, kind, labels, _, _ in ALL_ROWS:
        needed += [title, kind] + labels
    needed += contexts
    needed += ['ION_Settings', 'GetCurrentSettingValue'] + [n for w in WRAPPERS for n in w]
    needed += ['value', 'venomDirty', 'venomRowId', 'venomMc', 'venomCat', 'm_categoryEnum', 'venomPoll', 'mcGameSetting', 'rc', 'refresh', 'onEnterFrame']  # v0.1.9
    needed += ['venomSbsRows', 'updateSubCategoryGUI']  # v0.1.11
    needed += [f'venomV{c}' for c in VARIANT_TABS]  # M4
    byte_needed = ['categories', 'context', 'Settings', 'eContext', 'push', 'initSettings']
    new_strings = [s for s in dict.fromkeys(needed) if s not in pool_strings]
    for s in byte_needed:
        assert s in pool_strings and pool_strings.index(s) < 256, f'{label}: {s} not byte-addressable'
    strings = {}
    for s in new_strings:
        strings[s] = len(const); const += s.encode('latin1') + b'\0'
    while len(const) % 4: const.append(0)
    items = bytearray(const[items_off:items_off + n_items * 8])
    new_item = {}
    for s, off in strings.items():
        new_item[s] = n_items + len(new_item); items += p32(1) + p32(off)
    const[0x1C:0x20] = p32(len(const)); const[0x18:0x1C] = p32(n_items + len(new_item))
    const += items

    def pool_ix(s):
        if s in pool_strings: return pool_strings.index(s)
        return pool_n + list(new_item).index(s)

    fn_off = int(next(l for l in stock_listing if 'function1  size=' in l).split()[0], 16)
    assert data[fn_off] == 0x9B
    q = (fn_off + 1 + 3) & ~3
    name_ptr, params_ptr = u32(data, q), u32(data, q + 8)

    while len(data) % 8: data.append(0)
    new = len(data)
    assert new % 8 == old % 8
    a = pack.Asm(new, pool_ix)
    a.b.append(0x88); a.align(); patch_at = len(a.b); a.b += p32(0) + p32(0)
    verbatim = bytes(data[old + 12:end])
    a.b += verbatim
    assert (old + 12) % 4 == (new + 12) % 4

    # for each tab: categories[C] = new Object(); .name = NAME; .settings = [ids]; rows; contexts
    word_contexts = []
    for cat, tab_name, rows in TABS:
        a.var('categories'); a.int_(cat); a.int_(0); a.const('Object'); a.op(0x40); a.op(0x4F)
        a.var('categories'); a.int_(cat); a.op(0x4E); a.const('name'); a.const(tab_name); a.op(0x4F)
        if cat == CATEGORY:  # v0.1.11: venomSbsRows = get(4996, 201); settings = with/without 202, 203
            a.const('venomSbsRows'); emit_sbs_value(a); a.op(0x3C)
            emit_display_settings(a)
        elif cat in VARIANT_TABS:  # M4: venomV<cat> = get(4996, 9000 + cat); settings = rows of that mask
            a.const(f'venomV{cat}'); emit_variant_get(a, cat); a.op(0x3C)
            emit_variant_settings(a, cat)
        else:
            a.var('categories'); a.int_(cat); a.op(0x4E); a.const('settings')
            for sid, *_ in reversed(rows): a.int_(sid)
            a.int_(len(rows)); a.op(0x42); a.op(0x4F)
        for sid, title, kind, labels, values, arity in rows:
            if arity == 6: a.op(0x73)  # isEnabled = true (toggle only, as verified live)

            def values_body(vs=values):
                for v in reversed(vs): a.int_(v)
                a.int_(len(vs)); a.const('Array'); a.op(0x40); a.op(0x3E)

            def labels_body(ls=labels):
                for t in reversed(ls): a.const(t)
                a.int_(len(ls)); a.const('Array'); a.op(0x40); a.op(0x3E)
            a.function(values_body, name_ptr, params_ptr)
            a.function(labels_body, name_ptr, params_ptr)
            a.const(kind); a.const(title); a.int_(sid); a.int_(arity); a.byte_op(0xB0, 'initSettings')
        for c in contexts:
            a.int_(cat); a.int_(1)
            a.var('context'); a.op(0x71); a.member('Settings'); a.member('eContext')
            if pool_ix(c) < 256:
                a.member(c)
            else:
                a.const(c); a.op(0x4E); word_contexts.append(c)
            a.op(0x4E); a.byte_op(0xB2, 'push')
    word_contexts = list(dict.fromkeys(word_contexts))
    wrapper_info = emit_wrappers(a, data, stock_listing, name_ptr, params_ptr)
    a.op(0x00)
    data += a.b
    while len(data) % 4: data.append(0)
    idx_ptr = len(data)
    for ci in pool: data += p32(ci)
    for s in new_item: data += p32(new_item[s])
    data[new + patch_at:new + patch_at + 8] = p32(pool_n + len(new_item)) + p32(idx_ptr)
    data[act_item + 4:act_item + 8] = p32(new)
    info = dict(StockActionOffset=old, NewActionOffset=new, StockPoolCount=pool_n,
                AddedStrings=new_strings, Contexts=contexts, WordIndexContexts=word_contexts,
                StockListingLines=len(stock_listing), Wrappers=wrapper_info)
    return bytes(data), bytes(const), new, verbatim, stock_listing, info


def verify(aptdis, data, const, new, verbatim, stock_listing, contexts, label):
    listing = []
    aptdis.disasm(data, aptdis.Const(const), new, listing)
    assert listing[-1].endswith('End') and not any('unknown' in r for r in listing), label
    # verbatim stock statements preserved
    q = (new + 1 + 3) & ~3
    assert data[q + 8:q + 8 + len(verbatim)] == verbatim
    ops = [r.split(None, 1)[1].strip() if len(r.split(None, 1)) > 1 else '' for r in listing]
    stock_ops = [r.split(None, 1)[1].strip() for r in stock_listing]

    def rel(rows, shift):  # branch targets are absolute in listings; compare them relative
        return [re.sub(r'-> ([0-9A-F]{6})', lambda m: f'-> {int(m.group(1), 16) - shift:+d}', o) for o in rows]
    assert rel(ops[1:len(stock_ops) - 1], new) == rel(stock_ops[1:-1], int(stock_listing[0].split()[0], 16)), \
        f'{label}: stock statements changed'
    widgets = {}
    pushed_by_tab = {}
    for cat, tab_name, rows in TABS:
        # exactly one category object and one tab name per tab
        # (DISPLAY: + 1 for the v0.1.11 re-list in venomPoll)
        # (M4 variant tabs: + 2 for the re-list in venomPoll: categories[cat].settings and the shown-tab test)
        assert sum(1 for o in ops if o == f'PushShort {cat}') == 3 + len(contexts) + (cat == CATEGORY) + \
            (2 if cat in VARIANT_TABS else 0), (label, cat)
        assert sum(1 for i, o in enumerate(ops) if o == "PushValueOfVar 'categories'"
                   and ops[i + 1] == f'PushShort {cat}' and ops[i + 2] == 'PushZero'
                   and ops[i + 3].endswith("'Object'") and ops[i + 4] == 'NewObject') == 1
        assert sum(1 for i, o in enumerate(ops) if o.endswith(f"'{tab_name}'")
                   and ops[i - 1].endswith("'name'")) == 1, tab_name
        for sid, title, kind, labels, values, arity in rows:
            at = [i for i, o in enumerate(ops) if o.endswith(repr(title))
                  and i + 1 < len(ops) and ops[i + 1] == f'PushShort {sid}']
            assert len(at) == 1, f'{label}: {title} x{len(at)}'
            i = at[0]
            region = ops[i - 1:i + 4]
            assert region[0].endswith(repr(kind)) and region[2] == f'PushShort {sid}'
            assert region[3] == (f'PushByte {arity}'), region
            assert region[4] == "CallNamedFuncPop 'initSettings'", region
            widgets[sid] = [listing[k] for k in range(i - 1, i + 4)]
        # each context pushed exactly once per tab
        pushed = []
        for i, o in enumerate(ops):
            if o == "CallNamedMethodPop 'push'" and ops[i - 8] == f'PushShort {cat}':
                assert ops[i - 7] == 'PushOne' and ops[i - 6] == "PushValueOfVar 'context'"
                assert ops[i - 5] == 'PushGlobalVar' and ops[i - 4] == "GetNamedMember 'Settings'"
                assert ops[i - 3] == "GetNamedMember 'eContext'" and ops[i - 1] == 'GetMember'
                pushed.append(ops[i - 2].split("'")[1])
            elif o == "CallNamedMethodPop 'push'" and ops[i - 9] == f'PushShort {cat}':
                assert ops[i - 2] == 'GetMember' and ops[i - 3].startswith('PushConstWord')
                assert ops[i - 1] == 'GetMember'
                pushed.append(ops[i - 3].split("'")[1])
        assert sorted(pushed) == sorted(contexts) and len(pushed) == len(set(pushed)), (cat, pushed)
        for c in REQUIRED_PAUSE: assert c in pushed, (cat, c)
        pushed_by_tab[tab_name] = pushed
    pushed = pushed_by_tab[TAB_NAME]
    # sbs-preview-r1 wrappers: saved original, anonymous replacement, marker call inside it
    for stock, saved in WRAPPERS:
        at = [i for i, o in enumerate(ops) if o.endswith(repr(saved)) and ops[i + 1].endswith(repr(stock))
              and ops[i + 2] == 'GetVariable' and ops[i + 3] == 'SetVariable']
        assert len(at) == 1, f'{label}: wrapper save for {stock} x{len(at)}'
        i = at[0] + 4
        assert ops[i].endswith(repr(stock)) and ops[i + 1].startswith('function ('), ops[i:i + 2]
    assert sum(1 for o in ops if o.endswith("'GetCurrentSettingValue'")) >= len(WRAPPERS)
    assert sum(1 for o in ops if o == f'PushShort {FOCUS_MARKER_BASE}') == 1
    assert sum(1 for o in ops if o == f'PushShort {EXIT_MARKER}') == EXIT_WRAPPERS
    assert sum(1 for o in ops if o == f'PushShort {KEY_MARKER}') <= 1
    assert sum(1 for o in ops if o == f'PushShort {POLL_MARKER}') == (0 if False else 2)
    # whole-movie check: no other block mentions category 200
    blocks = 0
    for blabel, off in aptdis.blocks(data, u32(const, 0x14)):
        out = []
        aptdis.disasm(data, aptdis.Const(const), off, out)
        assert out and not any('unknown' in r for r in out), blabel
        for cat, _, _ in TABS:
            hits = sum(1 for r in out if r.split(None, 1)[1:] == [f'PushShort {cat}'])
            if off != new: assert hits == 0, f'{label}: {blabel} also references {cat}'
        blocks += 1
    return listing, dict(ListingLines=len(listing), ContextsPushedOnce=pushed,
                         DisplayTabDefinitions=1, Tabs=pushed_by_tab, Widgets=widgets, MovieBlocksChecked=blocks)


def build_member(pack, aptdis, payload, label, listings):
    members, footer = pack.bigf_read(payload)
    blobs = {name: pack.unrefpack(d) for name, d in members}
    data, const, new, verbatim, stock_listing, info = patch_apt(pack, aptdis, blobs['0'], blobs['1'], label)
    listing, proof = verify(aptdis, data, const, new, verbatim, stock_listing, info['Contexts'], label)
    (listings / f'{label}-stock-frame0.dis.txt').write_text('\n'.join(stock_listing) + '\n', encoding='utf-8')
    (listings / f'{label}-patched-frame0.dis.txt').write_text('\n'.join(listing) + '\n', encoding='utf-8')
    for m in members:
        if m[0] in ('0', '1'):
            raw = data if m[0] == '0' else const
            m[1] = pack.refpack(raw)
            assert pack.unrefpack(m[1]) == raw
            assert len(m[1]) < len(raw), 'member must fit the in-place decompression buffer'
    packed = pack.bigf_write(members, footer)
    again, again_footer = pack.bigf_read(packed)
    assert again == members and again_footer == footer
    info.update(proof, PatchedAptSha256=sha256(data).hexdigest(), PatchedConstSha256=sha256(const).hexdigest())
    return packed, info


def append_member(read_index, source, destination, index, packed, stock):
    original = read_index(source)
    assert original[index][0].lower() == MEMBER and original[index][2] == stock['offset'] \
        and original[index][3] == stock['member_size']
    with destination.open('xb') as dst, source.open('rb') as src:
        shutil.copyfileobj(src, dst, 16 << 20)
    with destination.open('r+b') as f:
        f.seek(0, 2); end = f.tell(); f.write(bytes((-end) % 16))
        at = f.tell(); f.write(packed); f.write(bytes((-len(packed)) % 16))
        new_size = f.tell()
        ent = 0x30 + index * 16
        f.seek(ent); e = f.read(16)
        f.seek(ent); f.write(p32(at >> 4) + e[4:8] + p32(len(packed)) + e[12:16])
        f.seek(0x1C); hdr = u32(f.read(4), 0)
        if hdr == end:
            f.seek(0x1C); f.write(p32(new_size))
    revised = read_index(destination)
    assert revised[:index] == original[:index] and revised[index + 1:] == original[index + 1:]
    assert revised[index][2] == at and revised[index][3] == len(packed)
    with destination.open('rb') as f:
        f.seek(at); assert f.read(len(packed)) == packed
    return dict(AppendOffset=at, OutputSize=new_size, HeaderSizeFieldUpdated=(hdr == end))


def read_member(path, stock):
    with path.open('rb') as f:
        f.seek(stock['offset']); payload = f.read(stock['member_size'])
    assert len(payload) == stock['member_size']
    return payload


def check_stock(path, key):
    st = STOCK[key]
    assert path.stat().st_size == st['size'], f'{path}: size'
    got = sha_file(path)
    assert got == st['sha256'], f'{path}: not the pinned stock file ({got})'
    return got


# ---------------------------------------------------------------- sbs-preview-r1: VENOM press-start title
# The press-start screen is the loose bootflow movie data/xenon/fe/game/screens/bootflow/03_pressstart.big
# (byte-identical to fe.big entry 8125). Its member '2' is an XPR2 holding the full-screen 1280x720
# background with the FIGHT NIGHT CHAMPION logo: DXT1, tiled, 8in16, data at 12 + header size.
# We draw VENOM (our own polygon lettering) under CHAMPION, re-encode only the touched DXT1 blocks,
# and move the PRESS START clip and the copyright line down in the frame-0 placements (member '0').
# The runtime serves the result through the settings-UI redirect as base/03_pressstart.big.
TITLE_MEMBER = '03_pressstart.big'
TITLE_STOCK = dict(index=8125, offset=239603536, member_size=238916,
                   member_sha256='7191ec9d36df115d23b22db3009ff0b8f64a8edd1aed437c695336b6af2cc18c')

TITLE_W, TITLE_H = 1280, 720
TITLE_BW, TITLE_BH, TITLE_PITCH = 320, 180, 320


def title_t2d(x, y, pitch=TITLE_PITCH, l=3):
    macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (l + 7)
    micro = ((x & 7) + ((y & 0xE) << 2)) << l
    off = macro + ((micro & ~0xF) << 1) + (micro & 0xF) + ((y & 1) << 4)
    return (((off & ~0x1FF) << 3) + ((y & 16) << 7) + ((off & 0x1C0) << 2)
            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (off & 0x3F))


def title_unpack565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def title_pack565(c):
    r, g, b = (min(255, max(0, int(v + 0.5))) for v in c)
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def title_decode_block(raw):
    b = bytes(raw[i ^ 1] for i in range(8))           # 8in16 -> little-endian BC1
    c0, c1, bits = struct.unpack('<HHI', b)
    a, d = title_unpack565(c0), title_unpack565(c1)
    if c0 > c1:
        pal = [a, d, tuple((2 * x + y) / 3 for x, y in zip(a, d)), tuple((x + 2 * y) / 3 for x, y in zip(a, d))]
    else:
        pal = [a, d, tuple((x + y) / 2 for x, y in zip(a, d)), (0, 0, 0)]
    return [pal[(bits >> (2 * i)) & 3] for i in range(16)]


def title_encode_block(px):
    """BC1 4-colour block: endpoints from the extremes along the dominant axis."""
    mean = [sum(p[k] for p in px) / 16 for k in range(3)]
    # dominant axis by power iteration on the covariance
    cov = [[sum((p[i] - mean[i]) * (p[j] - mean[j]) for p in px) for j in range(3)] for i in range(3)]
    v = [1.0, 1.0, 1.0]
    for _ in range(8):
        v = [sum(cov[i][j] * v[j] for j in range(3)) for i in range(3)]
        n = max(abs(x) for x in v) or 1.0
        v = [x / n for x in v]
    proj = [sum((p[k] - mean[k]) * v[k] for k in range(3)) for p in px]
    lo, hi = px[proj.index(min(proj))], px[proj.index(max(proj))]
    c0, c1 = title_pack565(hi), title_pack565(lo)
    if c0 == c1:
        bits = 0
        if c0 == 0:
            c0 = 1  # keep 4-colour mode (c0 > c1)
        else:
            c1 = c0 - 1 if c0 > 0 else 0
    if c0 < c1:
        c0, c1 = c1, c0
    a, d = title_unpack565(c0), title_unpack565(c1)
    pal = [a, d, tuple((2 * x + y) / 3 for x, y in zip(a, d)), tuple((x + 2 * y) / 3 for x, y in zip(a, d))]
    bits = 0
    for i, p in enumerate(px):
        best = min(range(4), key=lambda k: sum((p[j] - pal[k][j]) ** 2 for j in range(3)))
        bits |= best << (2 * i)
    b = struct.pack('<HHI', c0, c1, bits)
    return bytes(b[i ^ 1] for i in range(8))


# VENOM lettering: own polygon artwork, no font data
TITLE_CAP = 34.0       # cap height, matches CHAMPION (~33 px)
TITLE_STROKE = 10.5
TITLE_GAP = 12.0
TITLE_TOP = 519.0      # CHAMPION ends at y=513


def title_poly_inside(pts, x, y):
    inside = False
    j = len(pts) - 1
    for i in range(len(pts)):
        xi, yi = pts[i]; xj, yj = pts[j]
        if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
            inside = not inside
        j = i
    return inside


def title_rect(x0, y0, x1, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def title_rrect_inside(x, y, x0, y0, x1, y1, r):
    if not (x0 <= x <= x1 and y0 <= y <= y1):
        return False
    cx = min(max(x, x0 + r), x1 - r); cy = min(max(y, y0 + r), y1 - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def title_glyphs():
    s, h = TITLE_STROKE, TITLE_CAP
    out = []   # (width, [shape...]); shape = ('poly', pts) | ('ring', outer, inner)
    vw = 33
    out.append((vw, [('poly', [(0, 0), (s + 0.5, 0), (vw / 2, h - 11), (vw - s - 0.5, 0), (vw, 0),
                               (vw / 2 + 5.5, h), (vw / 2 - 5.5, h)])]))
    ew = 25
    out.append((ew, [('poly', title_rect(0, 0, s, h)), ('poly', title_rect(0, 0, ew, 7.5)),
                     ('poly', title_rect(0, h / 2 - 3.5, ew - 3, h / 2 + 3.5)), ('poly', title_rect(0, h - 7.5, ew, h))]))
    nw = 32
    out.append((nw, [('poly', title_rect(0, 0, s - 1, h)), ('poly', title_rect(nw - s + 1, 0, nw, h)),
                     ('poly', [(0, 0), (s, 0), (nw, h), (nw - s, h)])]))
    ow = 31
    out.append((ow, [('ring', (0, 0, ow, h, 10.0), (s - 0.5, 7.5, ow - s + 0.5, h - 7.5, 3.0))]))
    mw = 42
    out.append((mw, [('poly', title_rect(0, 0, s - 1, h)), ('poly', title_rect(mw - s + 1, 0, mw, h)),
                     ('poly', [(0, 0), (s, 0), (mw / 2, 17), (mw - s, 0), (mw, 0), (mw / 2 + 4.5, 27),
                               (mw / 2 - 4.5, 27)])]))
    return out


def title_layout():
    gs = title_glyphs()
    total = sum(w for w, _ in gs) + TITLE_GAP * (len(gs) - 1)
    x = 640.0 - total / 2
    placed = []
    for w, shapes in gs:
        placed.append((x, shapes)); x += w + TITLE_GAP
    return placed, 640.0 - total / 2, 640.0 + total / 2


def title_coverage_fn():
    placed, _, _ = title_layout()

    def inside(px, py):
        for ox, shapes in placed:
            lx, ly = px - ox, py - TITLE_TOP
            if ly < 0 or ly > TITLE_CAP or lx < -1 or lx > 45:
                continue
            for sh in shapes:
                if sh[0] == 'poly' and title_poly_inside(sh[1], lx, ly):
                    return True
                if sh[0] == 'ring' and title_rrect_inside(lx, ly, *sh[1]) and not title_rrect_inside(lx, ly, *sh[2]):
                    return True
        return False
    return inside


def title_grit(x, y):
    h = (x * 374761393 + y * 668265263) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFF) / 255.0


def title_draw(get_px, set_px):
    """Blend VENOM over the image. get_px/set_px work in pixel coordinates."""
    inside = title_coverage_fn()
    _, x0, x1 = title_layout()
    SS = 4
    cov = {}
    for y in range(int(TITLE_TOP) - 1, int(TITLE_TOP + TITLE_CAP) + 2):
        for x in range(int(x0) - 1, int(x1) + 2):
            n = sum(inside(x + (i + 0.5) / SS, y + (j + 0.5) / SS) for i in range(SS) for j in range(SS))
            if n:
                cov[(x, y)] = n / (SS * SS)
    # soft drop shadow (offset 2,2) then the letters
    for (x, y), c in cov.items():
        for sx, sy in ((x + 2, y + 2), (x + 1, y + 1)):
            r, g, b = get_px(sx, sy)
            k = 1 - 0.45 * c
            set_px(sx, sy, (r * k, g * k, b * k))
    for (x, y), c in cov.items():
        n = title_grit(x, y)
        tone = 0.80 + 0.20 * n if n > 0.12 else 0.55   # sparse dark specks like the stock logo
        fill = (236 * tone, 234 * tone, 228 * tone)
        r, g, b = get_px(x, y)
        set_px(x, y, (r + (fill[0] - r) * c, g + (fill[1] - g) * c, b + (fill[2] - b) * c))
    xs = [x for x, _ in cov]; ys = [y for _, y in cov]
    return min(xs) - 1, min(ys) - 1, max(xs) + 3, max(ys) + 3


def title_patch_texture(xpr):
    xpr = bytearray(xpr)
    assert xpr[:4] == b'XPR2'
    hdr = struct.unpack('>I', xpr[4:8])[0]
    base = 12 + hdr
    assert struct.unpack('>I', xpr[8:12])[0] == len(xpr) - base == 0x78000
    # fetch constant sanity: tiled, pitch 40, DXT1 8in16, 1280x720
    fc = struct.unpack('>6I', xpr[0x48:0x60])
    assert fc[0] == 0x8A000002 and fc[1] == 0x52 and fc[2] == 0x0059E4FF, [hex(v) for v in fc]
    blocks = {}

    def block(bx, by):
        k = (bx, by)
        if k not in blocks:
            o = base + title_t2d(bx, by)
            blocks[k] = [list(p) for p in title_decode_block(xpr[o:o + 8])]
        return blocks[k]

    def get_px(x, y):
        return block(x >> 2, y >> 2)[(y & 3) * 4 + (x & 3)]

    def set_px(x, y, c):
        block(x >> 2, y >> 2)[(y & 3) * 4 + (x & 3)] = list(c)

    box = title_draw(get_px, set_px)
    for (bx, by), px in blocks.items():
        o = base + title_t2d(bx, by)
        xpr[o:o + 8] = title_encode_block(px)
    return bytes(xpr), box, len(blocks)


# Apt layout: make room under the logo
TITLE_MOVES = {'mcPressStart': (510.0, 556.0), 'txtCopyright': (601.7999877929688, 631.7999877929688)}


def title_patch_layout(apt):
    """Move the PRESS START clip and the copyright line down (frame-0 PlaceObject translations)."""
    apt = bytearray(apt)
    assert apt[:14] == b'Apt Data:1:7:4'
    done = {}
    for name, (old, new) in TITLE_MOVES.items():
        so = apt.index(name.encode() + b'\0')
        ref = struct.pack('>I', so)
        hits = [i for i in range(0, len(apt) - 3, 4) if apt[i:i + 4] == ref]
        assert len(hits) == 1, (name, hits)
        item = hits[0] - 52
        assert struct.unpack('>I', apt[item:item + 4])[0] == 3, name          # PlaceObject
        ty = struct.unpack('>f', apt[item + 36:item + 40])[0]
        assert abs(ty - old) < 1e-3, (name, ty)
        apt[item + 36:item + 40] = struct.pack('>f', new)
        done[name] = (item, ty, new)
    return bytes(apt), done


def build_title(pack, payload):
    members, footer = pack.bigf_read(payload)
    names = [m[0] for m in members]
    assert names == ['0', '3', 'sg1', '2', 'sg2', '1'], names
    info = {}
    for m in members:
        if m[0] == '2':
            raw = pack.unrefpack(m[1])
            new, box, nblocks = title_patch_texture(raw)
            info.update(TextureBox=list(box), TextureBlocks=nblocks)
        elif m[0] == '0':
            raw = pack.unrefpack(m[1])
            new, moved = title_patch_layout(raw)
            info['Moved'] = {k: dict(Item=v[0], FromY=v[1], ToY=v[2]) for k, v in moved.items()}
        else:
            continue
        m[1] = pack.refpack(new)
        assert pack.unrefpack(m[1]) == new
        assert len(m[1]) < len(new), 'member must fit the in-place decompression buffer'
    packed = pack.bigf_write(members, footer)
    again, again_footer = pack.bigf_read(packed)
    assert again == members and again_footer == footer
    return packed, info


def main():
    ap = ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--apt-tools', type=Path, required=True)
    ap.add_argument('--stock-fe', type=Path, required=True)
    ap.add_argument('--stock-dlc-main', type=Path, required=True)
    ap.add_argument('--stock-dlc-toc', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--members-only', action='store_true', help='skip the 248 MB base fe.big copy')
    a = ap.parse_args()

    out = a.out
    if out.exists():
        assert out.is_dir() and not any(out.iterdir()), f'{out} exists and is not empty'
    pack, aptdis, read_index = load_tools(a.apt_tools.resolve())
    receipt = dict(Status='BUILT', Tool='Build-SbsSettingsOverlay.py', Category=CATEGORY,
                   Rows=[dict(Category=c, Tab=n, Id=r[0], Title=r[1], Kind=r[2], Values=r[4]) for c, n, rows in TABS for r in rows], Inputs={}, Outputs={})
    receipt['Inputs']['AptTools'] = TOOLS_SHA256
    receipt['Inputs']['StockFe'] = dict(Path=str(a.stock_fe), Sha256=check_stock(a.stock_fe, 'fe'))
    receipt['Inputs']['StockDlcMain'] = dict(Path=str(a.stock_dlc_main), Sha256=check_stock(a.stock_dlc_main, 'dlc_main'))
    receipt['Inputs']['StockDlcToc'] = dict(Path=str(a.stock_dlc_toc), Sha256=check_stock(a.stock_dlc_toc, 'dlc_toc'))
    toc = a.stock_dlc_toc.read_bytes()
    assert toc[:8] == b'DLC_TOC_' and toc.count(p32(STOCK['dlc_main']['size'])) == 1

    out.mkdir(parents=True, exist_ok=True)
    (out / 'base').mkdir(); (out / 'legends').mkdir()
    listings = out / 'listings'; listings.mkdir()

    fe_index = read_index(a.stock_fe)
    assert fe_index[STOCK['fe']['index']][0] == MEMBER
    assert sum(1 for e in fe_index if e[0].lower() == MEMBER) == 1
    base_member = read_member(a.stock_fe, STOCK['fe'])
    base_packed, base_info = build_member(pack, aptdis, base_member, 'base', listings)
    base_info['StockMemberSha256'] = sha256(base_member).hexdigest()
    (out / 'base' / MEMBER).write_bytes(base_packed)
    receipt['Outputs']['BaseMember'] = dict(Path='base/' + MEMBER, Size=len(base_packed),
                                            Sha256=sha256(base_packed).hexdigest(), Patch=base_info)
    if not a.members_only:
        info = append_member(read_index, a.stock_fe, out / 'base' / 'fe.big', STOCK['fe']['index'], base_packed, STOCK['fe'])
        receipt['Outputs']['BaseFeBig'] = dict(Path='base/fe.big', Sha256=sha_file(out / 'base' / 'fe.big'), **info)

    assert fe_index[TITLE_STOCK['index']][0].lower() == TITLE_MEMBER
    assert fe_index[TITLE_STOCK['index']][2:4] == (TITLE_STOCK['offset'], TITLE_STOCK['member_size'])
    title_member = read_member(a.stock_fe, TITLE_STOCK)
    assert sha256(title_member).hexdigest() == TITLE_STOCK['member_sha256']
    title_packed, title_info = build_title(pack, title_member)
    title_info['StockMemberSha256'] = TITLE_STOCK['member_sha256']
    (out / 'base' / TITLE_MEMBER).write_bytes(title_packed)
    receipt['Outputs']['BaseTitle'] = dict(Path='base/' + TITLE_MEMBER, Size=len(title_packed),
                                           Sha256=sha256(title_packed).hexdigest(), Patch=title_info)

    dlc_index = read_index(a.stock_dlc_main)
    assert dlc_index[STOCK['dlc_main']['index']][0] == MEMBER
    dlc_member = read_member(a.stock_dlc_main, STOCK['dlc_main'])
    assert sha256(dlc_member).hexdigest() == STOCK['dlc_main']['member_sha256']
    dlc_packed, dlc_info = build_member(pack, aptdis, dlc_member, 'legends', listings)
    dlc_info['StockMemberSha256'] = STOCK['dlc_main']['member_sha256']
    (out / 'legends' / MEMBER).write_bytes(dlc_packed)
    receipt['Outputs']['LegendsMember'] = dict(Path='legends/' + MEMBER, Size=len(dlc_packed),
                                               Sha256=sha256(dlc_packed).hexdigest(), Patch=dlc_info)
    info = append_member(read_index, a.stock_dlc_main, out / 'legends' / 'dlc_main.big',
                         STOCK['dlc_main']['index'], dlc_packed, STOCK['dlc_main'])
    receipt['Outputs']['LegendsDlcMain'] = dict(Path='legends/dlc_main.big',
                                                Sha256=sha_file(out / 'legends' / 'dlc_main.big'), **info)
    patched_toc = toc.replace(p32(STOCK['dlc_main']['size']), p32(info['OutputSize']))
    assert len(patched_toc) == len(toc) and sum(x != y for x, y in zip(toc, patched_toc)) <= 4
    (out / 'legends' / 'dlc.toc').write_bytes(patched_toc)
    receipt['Outputs']['LegendsDlcToc'] = dict(Path='legends/dlc.toc', Sha256=sha256(patched_toc).hexdigest(),
                                               DlcMainSize=info['OutputSize'])
    for k in ('StockFe', 'StockDlcMain', 'StockDlcToc'):  # inputs untouched
        assert sha_file(Path(receipt['Inputs'][k]['Path'])) == receipt['Inputs'][k]['Sha256']
    receipt['SourceFilesUnmodified'] = True
    receipt['LiveTested'] = False
    (out / 'sbs-settings-overlay.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({k: v.get('Sha256') for k, v in receipt['Outputs'].items()}, indent=2))


if __name__ == '__main__':
    main()
