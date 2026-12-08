# Size Scaler – Smartphone

A physical smartphone for Skyrim that binds a target character and scales their body size, with its own scaling backend and optional Giantess Mod (GTS / SizeMatter NG) support.

You equip the handset like a one-handed staff, open a phone HUD, aim at an NPC, and press the attack key of the hand holding the phone. The phone binds that character instantly. From there you resize them, restore their natural size, and keep the binding across saves. The phone is not a weapon: it does no damage, casts nothing, and consumes no magicka, stamina or staff charge.

- **Internal name:** `ScalerPhone`
- **Public name:** Size Scaler – Smartphone
- **Version:** 1.0.0 — this snapshot is the RC3 code (tag `v1.0.0-rc.3`)
- **Plugin:** `ScalerPhone.esp` (English). Chinese ships as a separate optional overlay under the same file name.

## Where this code sits

Four different things, and only one of them is here:

| | Status |
| --- | --- |
| **This repository** | A cleaned source snapshot matching the RC3 code. No binaries, no installer, no animation assets. It cannot assemble the finished mod on its own. |
| **Local candidate installer** | Built and verified by the author on their own machine, kept locally. Not published, not downloadable from GitHub. |
| **GitHub Draft Release** | A draft attached to tag `v1.0.0-rc.3`. Unpublished, zero attachments. |
| **Nexus Mods** | Not published. No page exists. |

So: **there is no download here.** The source is here, the release notes are drafted, nothing has been shipped.

What is missing from this snapshot, and why the archive cannot be rebuilt from it:

- The six first-person OAR animation files (`assets/animations/1p_staff/`). They are modified from Skyrim's own animation archive and are held back until their redistribution status is confirmed with the host platform.
- The compiled `.pex` Papyrus files, produced outside the repository (see *Building from source*).
- `ScalerPhone.dll` and its PDB, which are build outputs.
- The assembler inputs that `tools/build_release.py` requires, which include the animation assets above. It will fail here by design; that is not a defect.

## Features

- **Handset as a one-handed staff.** Either hand, one at a time. The other hand stays fully usable with a weapon, shield or spell.
- **Phone HUD.** Draggable-era style overlay driven by the in-game state: bound target, current size multiplier, estimated height, backend and effective limits.
- **Remote targeting.** A read-only Havok raycast (8192 units, roughly 115 m) binds whatever character you aim at, through the vanilla near-interaction limit.
- **Manual binding.** The legacy bind key still works, including fallback resolution for actors without an activation prompt.
- **Size control.** Wheel or arrow keys, three change modes (smooth, delayed, instant), configurable lower and upper size limits.
- **Size reset.** Restore the target's natural size or force the overall multiplier back to 1.00×.
- **Target memory.** The binding, the natural baseline and the power grant are stored in the co-save and survive reloads.
- **Two backends.** SizeMatter NG (GTS) when a verified build is present, native `SetScale` when it is not.
- **Localisation.** English and Simplified Chinese ship in the box; third-party UTF-8 language INIs are auto-discovered.

## Requirements

| Component | Notes |
| --- | --- |
| Skyrim Special Edition **1.5.97** or Anniversary Edition **1.6.1170** | AE 1.6.640 is explicitly disabled. |
| [SKSE64](https://skse.silverlock.org/) | 2.0.20 for SE 1.5.97, 2.2.6 for AE 1.6.1170. |
| [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444) | `version-1-5-97-0.bin` or `versionlib-1-6-1170-0.bin`, matching your runtime. |
| [Prisma UI](https://github.com/PrismaUI-SKSE/framework) | **Required.** The phone HUD is a Prisma view. Must expose the V1 interface and match your runtime. |

### Optional

| Component | What it adds |
| --- | --- |
| [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) 3.14+ (3.x) | In-game Settings and Targets menus. Without it the INI still works, but there is no in-game configuration UI. |
| [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) | Custom first-person left/right hand grip animations (idle, walk, run). Without OAR the phone uses vanilla staff animations; nothing else changes. |
| [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) | GTS-aware scaling backend and personal size cap. Verified against 3.5.5.0; unknown 3.5.x DIY builds fall back to a conservative cap. |
| Community Shaders with TruePBR | Only needed for the separate 4K PBR case add-on. Not part of the main archive. |

## Installation (MO2)

1. Install the archive `Size_Scaler_Smartphone_v1.0.0_SE1597_AE161170_Full.zip` as a normal MO2 mod. The archive root is the Data folder.
2. Enable `ScalerPhone.esp`. Keep the original plugin file name if you are replacing an older version, so the load order does not shift.
3. Disable any older ScalerPhone overlay mod. Check **Conflicts** for the winning `ScalerPhone.dll`, `ScalerPhone.esp`, the two handset meshes, the first-person OAR files, `ScalerPhone.defaults.ini`, the language INIs and `PrismaUI/views/ScalerPhone/`.
4. Launch through SKSE. `ScalerPhone.log` and the HUD title should report `1.0.0`.

Existing saves from v0.6.x upgrade in place: the handset keeps FormID `0x01000800`, the co-save record format and INI config version 2 are unchanged.

### Configuration files

- `Data/ScalerPhone.defaults.ini` — read-only template shipped with the mod.
- `Data/SKSE/Plugins/ScalerPhone/ScalerPhone.ini` — your live settings. On a fresh MO2 install this is created in **Overwrite**. It is shared across saves.
- Edit the user INI with the game closed. Settings changed in-game are applied immediately; they are written to disk when you close the Settings menu (with auto-save on) or when you press **Save Settings**.

### Chinese plugin

The main archive ships the **English** plugin as `ScalerPhone.esp`. Chinese is a separate optional download, `Size_Scaler_Smartphone_v1.0.0_Chinese_ESP.zip`:

1. Install it as its own MO2 mod **below** the main mod in priority, so its `ScalerPhone.esp` wins the conflict.
2. Load order, FormIDs and all non-text records are identical. Saves carry over unchanged.
3. Disable the overlay to return to English. Nothing to rename.

The two plugins differ in four `FULL`/`DESC` text fields only. HUD language is a separate setting and is not affected by which plugin you run.

## Getting the phone

The mod does **not** add the handset to your inventory automatically. Use the console:

```
help "Size Scaler"     # English plugin
help "智能手机"         # if you installed the Chinese overlay
player.additem <FormID> 1
```

The first time you actually equip the handset in a hand slot, the **Size Scaler** lesser power is granted to that save, once. Unequipping or dropping the phone does not take the power away, but the power only works while the phone is equipped.

## Controls

| Action | Default | Notes |
| --- | --- | --- |
| Open / close HUD | Cast the **Size Scaler** power, or the toggle hotkey | The hotkey is `F6` when *Open HUD without equipping* is enabled and the key is set to 0. Drawing the phone also opens the HUD; sheathing closes it. |
| Bind target (remote) | The attack/use key of the hand holding the phone | Right hand → left mouse button, left hand → right mouse button, by default. Follows your own key remapping. |
| Bind target (manual) | `;` | Falls back to the crosshair target, then to a nearby loaded actor, then to the console selection, then to the player. |
| Unbind | `←` | Keeps any size change already applied. |
| Cycle step | `→` | 0.10× → 1.00× → 0.01× |
| Grow / shrink | Mouse wheel, or `↑` / `↓` | The wheel returns to the camera when neither direction can be applied. |
| Reset size | `'` / `"` | Natural baseline or base 1.00×, selectable in Settings. |

All of these can be rebound in **Settings → Controls & Input**, and in the INI.

### Remote targeting rules

- **The condition is the HUD, not the draw state.** Probing is enabled while the phone HUD is visible and interactive. Holding the phone sheathed does not disable it, and drawing the phone does not enable it by itself — the HUD does. Drawing the phone is simply the normal way to get the HUD.
- The hand holding the phone decides which input is used: right hand uses the game's right-attack action (mouse button 1 by default), left hand uses left-attack (mouse button 2 by default). Remapping follows your control map; nothing is hard-coded to a physical button.
- **With no phone equipped but the HUD still open**, the last valid hand is reused; if there is no valid record, the right hand is assumed.
- The attack input of the phone hand is consumed at the input hook, for every phase (down, held, up). Vanilla staff attacks, spell casts, projectiles, sounds and `OnHit` events never start.
- A press triggers exactly one probe. Holding the key does not repeat.
- The other hand is normally untouched: attacks, blocks and casts pass through unchanged.
- The probe is a read-only physics query. It produces no damage, no stagger, no impact, no sound, no AI detection, no hostility, no bounty, no magicka, stamina or charge cost, and no weapon skill experience.
- Self-hit is ignored, and solid world geometry blocks the ray, so you cannot bind a character through a wall.
- A miss keeps the previous binding instead of clearing it.
- With the HUD closed, the phone hand's vanilla staff attack is still intercepted — the phone never swings or casts.

## GTS compatibility

- With a verified SizeMatter NG (GTS) 3.5.5.0 build, scaling goes through the GTS V1 API and respects the GTS personal cap.
- Unknown DIY 3.5.x builds that expose a compatible V1 API use a conservative cap plus a read-back check.
- Without GTS, or with **Force native SetScale** enabled, the mod writes `SetScale` directly. The engine-safe range is about 10×.
- Resetting size hands control back to GTS; the mod does not call GTS restore spells.
- The phone's own lower/upper limits are independent of both the GTS personal cap and the native engine limit. Setting a limit to `0` disables that side of the phone limit only; the mod never writes a 0× scale.

## Known limitations

- **Third-person custom animations are paused.** First-person grip animations ship for OAR. In third person the phone uses the vanilla staff animation; every phone function still works.
- **First-person custom animations need OAR.** Without it you get vanilla first-person staff animations.
- **No in-game auto-grant.** The handset must be added by console in this release.
- **Dual wielding two phones is blocked**, and the HUD is disabled if a double equip slips through.
- **The 4K PBR case add-on is a separate download** and its in-game look is not signed off yet.
- **Mod removal from an in-progress save is untested.** Test on a save copy.
- **The dual-attack input is consumed.** While the phone is drawn and equipped, or while a probe hand exists, the `Dual Attack` action is swallowed and never triggers a probe. This is a side effect of protecting the phone hand, not a feature; binding dual attack to a key you use for something else will feel like that key stopped working.
- **Real-game verification matrix.** The build is confirmed to work in play by the author, but the per-item SE 1.5.97 / AE 1.6.1170 test matrix has not been fully signed off. Report anything that misbehaves.
- **Remote targeting accuracy is unverified in several situations.** No playtest evidence yet covers: very large or very small characters, overlapping targets, wall and obstacle edges, third-person aiming under camera mods, outdoor shots across a cell boundary, or probe latency in dense crowds. The current ray plus visual-bounding-sphere fallback is unchanged and is not known to be defective — it is simply not proven in those cases.
- Third-person crosshair alignment under camera mods (SmoothCam, custom FOV) has not been tested.

## Building from source

There are **two** CMake entry points and they do not build the same thing:

| Entry point | What it produces |
| --- | --- |
| `CMakeLists.txt` (repository root) | The **M0 diagnostic probe**: `project(ScalerPhone VERSION 0.0.1)`, a `ScalerPhone` shared library from `m0/Probe.cpp` plus the `ScalerPhone_M0_InputTest` executable. It emits a DLL with the *same file name* as the real plugin. Never ship it. |
| `m1/CMakeLists.txt` | The **released SKSE plugin**: `project(ScalerPhone VERSION 1.0.0)`, zlib, the static support libraries, the test targets, and the `ScalerPhone` shared library behind `if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)`. |

`build-m1.cmd` drives the second one.

### What `build-m1.cmd` assumes

It derives `SCALER_ROOT` from `%~dp0..\..`, so the script's grandparent directory is treated as the workspace root. In practice the checkout must sit at `<root>/source/ScalerPhone`, with the dependency tree under the same `<root>`. Cloning somewhere else means editing that line; `SCALERPHONE_M1_BUILD_ROOT` only relocates the build tree and `tmp`, not the tool paths. Everything else resolves under `<root>`:

| Path under `<root>` | Purpose | Supplied by |
| --- | --- | --- |
| `work/tools/cmake/bin/cmake.exe`, `ctest.exe` | Configure, build, test | you |
| `work/vcpkg_installed/x64-windows-static-md` | CommonLibSSE-NG and xbyak for the static-DLL-CRT triplet | `vcpkg install` with that triplet |
| `work/ScalerPhone/tmp` | `TEMP`/`TMP` during the build | created by the script |
| `work/ScalerPhone/build-m1-nmake` | build tree | created by the script |

Environment variables it reads:

| Variable | Default | Effect |
| --- | --- | --- |
| `SCALER_VS` | differs per repository: the development copy defaults to the author's toolchain root, the public copy defaults to `%ProgramFiles%\Microsoft Visual Studio\2022\Community` | root of the Visual Studio install holding `VC\Auxiliary\Build\vcvars64.bat`; set it to yours |
| `SCALER_WINSDK` | `10.0.26100.0` | Windows 10 SDK version passed to `vcvars64.bat` |
| `SCALERPHONE_M1_BUILD_ROOT` | unset | relocates the build tree and `tmp` |

The toolset is pinned with `-vcvars_ver=14.44`, so a different MSVC minor version needs that line changed. CMake is invoked with NMake Makefiles, `RelWithDebInfo`, `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`, `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded`, `CMAKE_DEPENDS_USE_COMPILER=FALSE` and `SCALERPHONE_AE_PROBE=OFF`.

**zlib** is fetched by `FetchContent` from `<root>/work/ScalerPhone/zlib-1.4.tar.xz` when that file exists, otherwise from `https://www.zlib.net/zlib-1.4.tar.xz`. The download is pinned to SHA-256 `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c`, and only the inflate-side sources are compiled.

### Not covered by `build-m1.cmd`

- **Papyrus.** `m4/build_power_scripts.py` needs Caprica at `<root>/work/tools/caprica/Caprica.exe`, the Creation Kit import set at `<root>/work/spell-prototype/imports` (including `TESV_Papyrus_Flags.flg`), and a PEX reader module `verify_size_spell_pex.py` that the project keeps outside this repository. None of those are in the tree, and the compiled `.pex` files are not either. The two `.psc` sources are in `m4/`.
- **Meshes.** `m4/build-mesh.cmd` and `m4/redesign/build-redesign-mesh.cmd` (with `m4/CMakeLists.txt`, `m4/redesign/CMakeLists.txt`) build the handset generators and need nifly.
- **Textures.** `m4/redesign/build_pbr_textures.py` needs `texconv` from DirectXTex, on `PATH` or via `SCALER_TEXCONV`.
- **ESP records.** Already committed under `assets/records/phase-b/`, so no Creation Kit round trip is needed to place them.

### Not verified in this snapshot

The code in this repository has **not** been built or tested in a clean environment. Everything recorded about the build was produced on the author's own machine with the layout above. A fresh clone, with only the files in this repository, has not been shown to compile: the vcpkg dependency set, the CMake binary, Caprica, the Papyrus imports and the PEX verifier all have to be supplied first.

For reference, the build that produced the shipped DLL reported: CTest 5/5, native unit tests 187/187, loader export checks 19/19. Those numbers come from that machine, not from a clean-room build.

### Reproducibility, precisely

**Archive assembly** is deterministic: running the packager twice over the same DLL, ESP and assets yields identical ZIP bytes, which is how the shipped archive was verified. That is not a reproducible **compile** — rebuilding the DLL elsewhere will not match, because the toolchain embeds absolute paths and timestamps.

### Offline checks

```powershell
python -B m1/verify_loader.py <ScalerPhone.dll> <empty-dir>
python -B tools/check_languages.py
python -B m1/build_records.py --verify-dual assets/records/phase-b
python -B tools/build_release.py --dry-check
node --test m1/ui/PhonePresentation.test.cjs m1/ui/PhoneView.test.cjs
```

`--dry-check` needs the first-person animation assets. In this source snapshot they are withheld (see the release-status section), so that one command is expected to fail here; the rest run without them.

## Reporting issues

Include: game runtime and SKSE version, mod version, GTS/SizeMatter NG version and the backend shown in **Targets**, whether OAR and SKSE Menu Framework are installed, reproduction steps, and `Documents/My Games/Skyrim Special Edition/SKSE/ScalerPhone.log`.

## Credits

- **Bethesda Game Studios** — Skyrim SE/AE, Creation Kit, Papyrus.
- **ianpatt and the SKSE team** — SKSE64.
- **Ryan-rsm-McKenzie and contributors** — CommonLibSSE-NG (MIT). The GTS fork of CommonLibSSE-NG is MIT as well.
- **Sermitse** — Giantess Mod / GTS Plugin (Apache-2.0), whose published V1 API this mod integrates with.
- **QTR-Modding** — SKSE Menu Framework (GPL-3.0; consumed through its published API, not redistributed).
- **PrismaUI-SKSE** — Prisma UI framework (required runtime dependency, not redistributed).
- **ersh1** — Open Animation Replacer (GPL-3.0; optional runtime dependency).
- **Victor Zverovich** — {fmt}; **Gabi Melman** — spdlog; **MITSUNARI Shigeo** — xbyak; **Kristofer Berggren** — rapidcsv; **Jean-loup Gailly and Mark Adler** — zlib.
- **nifly / PyNifly** authors — offline mesh and animation authoring tooling (build-time only).

Full license texts ship in `Notices/` and in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## AI disclosure

This mod was built with heavy use of AI coding agents. The author defined the requirements, product design, feature decisions, integration direction and in-game testing; the C++ plugin, Papyrus scripts, HUD front-end, build and verification tooling, and documentation were largely written by AI agents under that direction, with the author reviewing results and driving fixes from playtests. See [AI_DISCLOSURE.md](AI_DISCLOSURE.md) for the full statement.

## License

No project license has been chosen yet. The source is published for reference and contribution; it is not licensed for redistribution or reuse beyond what GitHub's terms allow. Asset and dependency licensing is documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
