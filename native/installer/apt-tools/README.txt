These Python helpers come from FNCReborn by Whompay.
https://github.com/whompay/FNCReborn/tree/main/tools/display_tab

LICENSE and NOTICE retain the upstream source terms and attribution.
The local refpack.py, refpack_enc.py and ebbig.py match their upstream Git blobs.
The bundled aptpatch_display.py also includes the retained fork changes for
DISPLAY/EXTRAS tabs and Legends settings support. Its source hash is recorded
in source-lock.json. The installer imports these helpers to generate its
private XP menu overlay from locally supplied owned data.

Generated archives and game data stay in the caller's private output folder.

aptdis.py is the Apt disassembler that aptpatch_display.py imports. The v0.1.7 SBS
settings overlay builder (Build-SbsSettingsOverlay.py) uses it too. Its hash is in
source-lock.json under AdditionalSha256.
