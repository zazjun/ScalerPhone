# First-person handset animation

The handset remains an **EitherHand dagger** (type 2, `WeapTypeDagger`) with zero damage. Open Animation Replacer selects project clips for the player when ScalerPhone.esp:800 is equipped on exactly one hand. The release supplies no behavior graph edits, custom hooks, animation dependencies beyond OAR, or third-person replacements.

| Path | Coverage |
| --- | --- |
| Both sides | 1HM/dual idle, walk, run, turns, sprint, dagger draw and sheath |
| Left handset plus right-hand equipment | Weapon-conditioned draw/sheath paths and appropriate movement overrides for sword, dagger, war axe, mace, staff and spells; generic fallback for other cases |
| Mount | Right Weapon 43; left Shield 42; shield-adjustment leaf contains only that track |
| Unchanged | Ordinary equipment without the phone, attacks, third person and external packs |

The [asset provenance manifest](../assets/animations/1p_dagger/provenance-v1.0.0.json) records all 56 installed HKX entries, 28 source motions and hashes for the 10 OAR configuration files. Copies under different conditions intentionally share a clip where they target the same graph leaf. The complete OAR install tree is under `assets/animations/1p_dagger/meshes/`. No unmodified clip, skeleton, reference hand mesh, or third-party replacement is distributed; Bethesda-derived motion is outside the project Apache 2.0 grant. See [license scope](../THIRD_PARTY_NOTICES.md).

## Authoring sources and provenance

The [standard retargeter](../tools/asset_pipeline/animation/dagger_grip.py) describes the general retarget and the final right dagger draw/sheath adjustments. The [final left draw tool](../tools/asset_pipeline/animation/author_release_draw.py) records the exact staged left-arm corrections; it requires the legal local Skyrim animation archive and the matching earlier donor HKX for that leaf, then checks the generated output against the frozen manifest. It is not part of ordinary packaging and does not regenerate the other 50 HKX. The other final leaves (including left sheath) are archived as approved bytes; a clean checkout does not independently recreate their entire authoring history.

The privately archived Blender master embeds native skeletons and hand geometry used for fit and visual reference. It remains out of Git, as do legal game archives and third-party tool binaries. Reproduce the installed asset set without Blender by using the [frozen release packager](BUILDING.md). Blender 4.5.17 and PyNifly 30.4.0 were used for animation authoring.

## Acceptance boundary

SE and AE stock input files checked for the final motion set are identical. The owner accepted the frozen build in game. Static and offline comparison do not guarantee the outcome with every user load order: OAR user overrides, higher-priority replacers and external behaviors can change the winning animation. See [compatibility](Compatibility.md) and [known limitations](KNOWN_LIMITATIONS.md).
