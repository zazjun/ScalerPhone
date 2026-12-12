# ScalerPhone - Character Size Control v1.0.0-RC6

A physical smartphone for Skyrim. Equip it in either hand, aim at a character, press the attack key of the hand holding the phone, and that character is bound to the phone. Resize them, restore them, keep the binding across saves.

The phone uses the dagger slot, but targeting is non-combat: no damage, no casting, no magicka, stamina or charge cost.

## Requirements

- Steam Skyrim SE **1.5.97** (SKSE 2.0.20) or AE **1.6.1170** (SKSE 2.2.6). Both use this same archive. RC6 is awaiting in-game confirmation on both versions.
- Address Library for SKSE Plugins, matching your runtime.
- **Prisma UI** — required, the phone HUD is a Prisma view.
- Optional: SKSE Menu Framework 3.14 or later in the 3.x series (in-game settings), Open Animation Replacer (custom first-person grips), Giantess Mod / SizeMatter NG (GTS backend).

## Install

On upgrade, unequip the handset, exit Skyrim and back up both save files and the user INI. Disable older builds, overlays, animation experiments and diagnostics. Do not merge folders. No behavior generator is required. Install this archive as a normal MO2 mod, enable `ScalerPhone.esp`, and make sure it wins the conflicts against any older ScalerPhone install.

This archive ships the **English** plugin as `ScalerPhone.esp`. Chinese is a separate optional overlay — install `ScalerPhone-v1.0.0-RC6-Chinese.zip` **below** this mod in priority (so it wins both the `ScalerPhone.esp` and `textures/ScalerPhone/Screen.dds` conflicts) and you are done. No renaming, and disabling the overlay returns you to English.

The Full archive does not include a PDB. Crash analysis requires debug symbols matching its DLL.

Read `使用指南.md` for the full walkthrough, including INI migration. Open **Scaler Phone → Settings** in game to configure controls, language, or the 12/24-hour clock.

## Get the phone

The phone is **not** added automatically. In the console:

```
help "ScalerPhone" 4
player.additem <FormID> 1
```

The **Size Scaler** lesser power is granted once, the first time you actually equip the phone in a hand slot.

## Controls

| Action | Default |
| --- | --- |
| Open / close HUD | Cast **Size Scaler**, or the toggle hotkey (F6 when enabled) |
| Bind target (remote) | Attack key of the hand holding the phone |
| Bind target (manual) | `;` |
| Unbind | `←` |
| Cycle step | `→` |
| Grow / shrink | Wheel or `↑` / `↓` |
| Reset size | Apostrophe on US keyboards; layout-aware scan code 40 |

Remote binding fires one read-only raycast per press (8192 units). It produces no damage, sound, stagger, AI detection, hostility or bounty, and it never starts a vanilla attack or spell. A miss keeps the previous target.

## Known limitations

- Third-person custom animations are paused; third person uses the vanilla dagger animation. All phone functions still work.
- First-person custom grips need Open Animation Replacer; without it you get vanilla first-person dagger animations.
- No automatic handset grant in this release.
- Equipping two phones at once is blocked.
- Removing the mod from an in-progress save is untested — try it on a save copy.
- The handset uses the dagger equipment type. Test the stowed model and both hands on a separate save before upgrading.

## Files of interest

- `ScalerPhone.defaults.ini` — read-only template. Your settings live in `SKSE/Plugins/ScalerPhone/ScalerPhone.ini` (usually MO2 Overwrite).
- `Notices/` — third-party license texts.
- `THIRD_PARTY_NOTICES.md` — what is used, what is shipped, and what stays separate.
- `AI_DISCLOSURE.md` — how this mod was built.
- `CHANGELOG.md` — version history.

THIS MOD IS NOT MADE, GUARANTEED OR SUPPORTED BY ZENIMAX OR ITS AFFILIATES.

## Credits

Bethesda Game Studios · ianpatt and the SKSE team · Ryan-rsm-McKenzie and CommonLibSSE-NG contributors · Sermitse (Giantess Mod / GTS, Apache-2.0) · QTR-Modding (SKSE Menu Framework) · PrismaUI-SKSE · ersh1 (Open Animation Replacer) · Victor Zverovich ({fmt}) · Gabi Melman (spdlog) · MITSUNARI Shigeo (xbyak) · Kristofer Berggren (rapidcsv) · Jean-loup Gailly and Mark Adler (zlib) · nifly and PyNifly authors.

Full license texts are in `Notices/`. See `THIRD_PARTY_NOTICES.md` for the complete breakdown.

## AI disclosure and license

This mod was built with heavy AI involvement; see `AI_DISCLOSURE.md`. See LICENSE and NOTICE for the Apache 2.0 scope. Game-derived clips and records are excluded.
