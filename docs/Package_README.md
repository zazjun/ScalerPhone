# Size Scaler – Smartphone 1.0.0

A physical smartphone for Skyrim. Equip it like a one-handed staff, aim at a character, press the attack key of the hand holding the phone, and that character is bound to the phone. Resize them, restore them, keep the binding across saves.

The phone is not a weapon: no damage, no casting, no magicka, stamina or charge cost.

## Requirements

- Skyrim SE **1.5.97** (SKSE 2.0.20) or AE **1.6.1170** (SKSE 2.2.6). AE 1.6.640 is disabled.
- Address Library for SKSE Plugins, matching your runtime.
- **Prisma UI** — required, the phone HUD is a Prisma view.
- Optional: SKSE Menu Framework 3.x (in-game settings), Open Animation Replacer (custom first-person grips), Giantess Mod / SizeMatter NG (GTS backend), Community Shaders + TruePBR (4K case add-on only).

## Install

Install this archive as a normal MO2 mod, enable `ScalerPhone.esp`, and make sure it wins the conflicts against any older ScalerPhone install.

This archive ships the **English** plugin as `ScalerPhone.esp`. Chinese is a separate optional overlay — install `Size_Scaler_Smartphone_v1.0.0_Chinese_ESP.zip` **below** this mod in priority (so it wins the `ScalerPhone.esp` conflict) and you are done. No renaming, and disabling the overlay returns you to English.

There is no PDB in this archive. Debug symbols are in a separate download for crash-log readers only; you do not need them to play.

Read `使用指南.md` / `User_Guide` for the full walkthrough, including INI migration.

## Get the phone

The phone is **not** added automatically. In the console:

```
help "Size Scaler"       (English plugin, this archive)
help "智能手机"           (Chinese overlay)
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
| Reset size | `'` / `"` |

Remote binding fires one read-only raycast per press (8192 units). It produces no damage, sound, stagger, AI detection, hostility or bounty, and it never starts a vanilla staff attack or spell. A miss keeps the previous target.

## Known limitations

- Third-person custom animations are paused; third person uses the vanilla staff animation. All phone functions still work.
- First-person custom grips need Open Animation Replacer; without it you get vanilla first-person staff animations.
- No automatic handset grant in this release.
- Equipping two phones at once is blocked.
- Removing the mod from an in-progress save is untested — try it on a save copy.
- Per-item SE/AE verification is still in progress; report anything odd.

## Files of interest

- `ScalerPhone.defaults.ini` — read-only template. Your settings live in `SKSE/Plugins/ScalerPhone/ScalerPhone.ini` (usually MO2 Overwrite).
- `Notices/` — third-party license texts.
- `THIRD_PARTY_NOTICES.md` — what is used, what is shipped, and what is still unresolved.
- `AI_DISCLOSURE.md` — how this mod was built.
- `CHANGELOG.md` — version history.

THIS MOD IS NOT MADE, GUARANTEED OR SUPPORTED BY ZENIMAX OR ITS AFFILIATES.

## Credits

Bethesda Game Studios · ianpatt and the SKSE team · Ryan-rsm-McKenzie and CommonLibSSE-NG contributors · Sermitse (Giantess Mod / GTS, Apache-2.0) · QTR-Modding (SKSE Menu Framework) · PrismaUI-SKSE · ersh1 (Open Animation Replacer) · Victor Zverovich ({fmt}) · Gabi Melman (spdlog) · MITSUNARI Shigeo (xbyak) · Kristofer Berggren (rapidcsv) · Jean-loup Gailly and Mark Adler (zlib) · nifly and PyNifly authors.

Full license texts are in `Notices/`. See `THIRD_PARTY_NOTICES.md` for the complete breakdown.

## AI disclosure and license

This mod was built with heavy AI involvement; see `AI_DISCLOSURE.md`. No project license has been chosen yet.
