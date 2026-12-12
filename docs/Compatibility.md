# ScalerPhone v1.0.0-RC6 · compatibility

One x64 production build, two pinned Windows Steam targets. Check SkyrimSE.exe, not which content upgrade you own.

| Runtime | SKSE | Address Library | RC6 evidence |
| --- | --- | --- | --- |
| SE 1.5.97 | 2.0.20 | version-1-5-97-0.bin | Offline checks below. Earlier installer: player confirmed left grip and sprint, reported a generic right grip. Retest RC6. |
| AE 1.6.1170 | 2.2.6 | versionlib-1-6-1170-0.bin | Offline checks below, using a matching database fixture, not an installed AE load order. Retest RC6. |

No other versions are advertised. The [production profile](../src/core/RuntimeProfile.h) pairs each executable with its SKSE, address IDs, offsets and byte guards. The CommonLibSSE-NG-GTS build enables both targets. [Loader checks](../tools/verification/verify_loader.py) verified both Query pairs, rejected adjacent SKSE versions, 1.6.640, the editor and missing databases. This is not a successful game load.

[Local image checks](../tools/verification/audit_runtime.py) covered the renderer singleton, HUD and mouse table entries and seven function ranges on SE and eight on AE (including InputDispatcher). The executables were Steam-wrapped; this run could not check the live instruction bytes. Do not relax the mapped-address and signature checks. Render and game structure compatibility still need live confirmation.

Both animation archives had identical uncompressed first-person trees (771 entries including 17 behavior graphs). The 25 distinct motion sources produced the same 37 edited outputs in the two builds. The normal ESP identity, bilingual record pair, meshes, scripts and display textures are the same on both targets. They have not been visually verified in RC6.

## Dependencies

- Use the [matching SKSE](https://skse.silverlock.org/) and [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444). Install [Prisma UI](https://github.com/PrismaUI-SKSE/framework) with V1 support for the game build. This is necessary for the HUD.
- [OAR](https://github.com/ersh1/OpenAnimationReplacer) provides the custom grips. [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) 3.14 or later in 3.x provides settings. Neither is bundled.
- [GTS](https://github.com/Sermitse/GTS_Plugin) is optional. Integration checks for a compatible 3.5.x V1 interface. Test with GTS, without GTS and with native scaling forced. Do not assume an arbitrary GTS fork implements the expected API.
- Historical SE log only: Prisma UI 1.4.1, OAR 3.2.0, Menu Framework 3.14 and GTS 3.5.5 loaded. OAR's local plugin export lists 1.6.1170. An export or Address Library flag does not prove that a particular build of each dependency works on AE. Use game-matched versions; no live AE dependency set was tested.

## Final checks

Use a backup save and the exact archive pair. Check first-person selection on both hands with the other hand empty, holding a weapon, or using magic. Draw and holster, swap hands, stand, walk, run and sprint. Check ordinary equipment after removal and verify the stowed handset location. Confirm the live view, HUD, settings, controls, language overlay, save reload and scaling with both backends. See [coverage](First_Person.md). No RC6 configuration is signed off in game yet.
