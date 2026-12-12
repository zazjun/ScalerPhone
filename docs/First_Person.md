# First-person handset animation · v1.0.0-RC6

The phone remains an **EitherHand dagger** (type 2, WeapTypeDagger) with zero damage. No new graphs, behaviors, hooks, skeleton replacements, camera edits or third-person overrides. OAR replaces first-person files for the player with ScalerPhone.esp:800 equipped on exactly one side. Replacers with higher priority or another graph can change the observed result.

| Path | Local change |
| --- | --- |
| Both sides, separate submods | 1HM and dual idle, walking, running, turns, sprint and dagger draw/sheath |
| Left-only additions | Left 1HM gait; shared draw/sheath hosts for sword, unarmed, magic, axe and mace; DW shield adjustment |
| Mount | Weapon 43 on right, Shield 42 on left; DW_ShieldAdjustment has only the Shield track |
| Exclusions | Ordinary equipment without the phone, attack clips, third person, external animation packs |

**Authoring.** Use Blender 4.5.17 with PyNifly 30.4.0. The script reads a licensed local SE 1.5.97 or AE 1.6.1170 animation archive and six approved project master clips. It retargets the approved grip, aligns the shoulder/elbow to the existing arm lengths and keeps the phone-side ready endpoint. During travel an unreachable target is projected inside the arm's span, not forced by stretching the rig. Each destination keeps its own duration, annotations, track order, non-phone side, shared translation and float data. The 36 complete clips alter 21 local rotation tracks and one mount translation each; the remaining adjustment targets one track. All 37 are modified game derivatives, **not** Apache-licensed originals.

```text
blender -b --factory-startup --disable-autoexec --addons io_scene_nifly --python-exit-code 7 --python tools/asset_pipeline/animation/dagger_grip.py -- --bsa "Skyrim - Animations.bsa" --skeleton skeletonfirst.hkx --masters approved-HKX --out new-output
```

Compare `derived.json` with [the checked manifest](../assets/animations/1p_dagger/derived.json). The linked hashes are build evidence, not a distribution of the archive. The recipe never uses a third-party animation replacement as input.

**Acceptance boundary.** Offline skin and pose comparisons do not prove OAR winners, runtime blending or where third-person equipment is stowed. For the exact pair: try both hands, draw/holster twice, stop/start walk/run/sprint, swap hands and unload the phone. Check empty, sword and spell opposite, original action recovery and stowed location. Confirm the preview and HUD, non-combat targeting, reset and persistence both with compatible GTS and without it.

**Selection, not reanimation.** The tested load order had a right-hand type-2 replacement at 210000005 (drawn) and an equip replacement at 230000006. They overlap seven phone files and one draw file, not sprint. RC6 raises only the player’s right-phone submod from 100 to 240000006. The left submod stays at 101. Both require exactly one handset. A filename match is not proof of an active graph path. The actual selected leaf was not recorded. See [the offline selection test](../tests/packaging/test_phone_priority.py).
