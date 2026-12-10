# Third-Party Notices

This file covers everything ScalerPhone - Character Size Control (internal name `ScalerPhone`) uses, links against, ships, or was built with. It is split by **how** the third party is involved, because the obligations differ.

License texts ship with the mod archive under `Notices/`. Where a component is not redistributed, only attribution is owed.

## Project license and exceptions

[LICENSE](LICENSE) contains the Apache License 2.0 text. [NOTICE](NOTICE) lists the project-authored scope and the eight included original handset assets. This license does not cover Skyrim records (.esp/.espENG), Skyrim-derived animation (.hkx), game content, or materials outside the project's rights.

| File or dependency | Scope and provenance |
| --- | --- |
| `src/integration/abi/GTSScaleV1.h` | Adapted declarations from [GTS](https://github.com/Sermitse/GTS_Plugin/tree/ddc259f76babaf83ced5176c9fd8bef737c08de2), API blob `989eea732d6d52b974a6c49834e0338a4c380bef`. Retains upstream Apache 2.0 and the notice in `distribution/notices/GTS-Apache-2.0.txt`. |
| `src/integration/abi/PrismaViewV1.h` | Reduced declarations for the modder-facing [Prisma UI 1.4.1 interface](https://github.com/PrismaUI-SKSE/framework/blob/8594d7762a91635f40df9dde5bd4acd87fc71777/src/PrismaUI_API.h). External framework terms apply; the framework and its runtime are not bundled. |
| [CommonLibSSE-NG-GTS](https://github.com/Arial6502/CommonLibSSE-NG-GTS/blob/9d252878efe8e8e9f14f6a378f7f87a8dc7af0ce/LICENSE) | Linked MIT library, local GTS fork package 3.6.2 at the pinned commit. Original notices are kept; SKSE and Address Library are installed separately. |
| SKSE Menu Framework / Open Animation Replacer | External runtimes. ScalerPhone calls the menu's exported API and provides its own OAR configuration; no framework implementation is bundled. |
| nifly / PyNifly | GPL-3.0 development tools only. No nifly-linked executable or PyNifly add-on is included in the plugin, source snapshot or player archive. |
| Skyrim-derived clips and records | The project supplies record definitions separately from Skyrim's master files; Apache 2.0 is not granted over the ESP/ESPENG binaries. First-person HKX remains excluded from GitHub pending redistribution clarification. |

## 1. Code compiled into `ScalerPhone.dll`

These are statically linked into the shipped plugin. Their licenses require the copyright notice and permission text to travel with the binary, which is why `Notices/` exists.

| Component | Version / provenance | License | Obligation |
| --- | --- | --- | --- |
| [CommonLibSSE-NG](https://github.com/Arial6502/CommonLibSSE-NG-GTS) (GTS fork) | vcpkg `x64-windows-static-md`, pinned commit `9d252878efe8e8e9f14f6a378f7f87a8dc7af0ce` | MIT, © 2018 Ryan-rsm-McKenzie | Notice + license text → `Notices/commonlibsse-ng-gts.txt` |
| [zlib](https://www.zlib.net/) | 1.4, built in-tree as `ScalerPhone_Inflate` | zlib license, © 1995–2026 Jean-loup Gailly and Mark Adler | Notice + license text → `Notices/zlib.txt` |
| [{fmt}](https://github.com/fmtlib/fmt) | 12.1.0, pulled in by CommonLibSSE | MIT, © 2012–present Victor Zverovich | Notice + license text → `Notices/fmt.txt` |
| [spdlog](https://github.com/gabime/spdlog) | 1.17.0, pulled in by CommonLibSSE | MIT, © 2016–present Gabi Melman and contributors | Notice + license text → `Notices/spdlog.txt` |
| [xbyak](https://github.com/herumi/xbyak) | 7.28, header-only, pulled in by CommonLibSSE | BSD-3-Clause, © 2007 MITSUNARI Shigeo | Notice + license text → `Notices/xbyak.txt` |
| [rapidcsv](https://github.com/d99kris/rapidcsv) | 8.90, listed in the vcpkg set | BSD-3-Clause, © 2017 Kristofer Berggren | Notice + license text → `Notices/rapidcsv.txt` |

Notes:

- `rapidcsv` does not appear in the project sources and the shipped DLL contains no `rapidcsv` symbol. The notice is retained as a precaution for the vcpkg dependency set; it is not a claim that the library is linked.
- `xbyak` is header-only. Its strings do not survive into the binary, but its trampoline code is compiled in through CommonLibSSE.

## 2. Runtime dependencies — not redistributed

Users install these themselves from their own sources. No files from these projects are inside the mod archive.

| Component | License | Relationship |
| --- | --- | --- |
| SKSE64 | see upstream distribution | Loader. No code or data shipped. |
| Address Library for SKSE Plugins | see upstream distribution | Data file read at runtime. Not shipped. |
| [Prisma UI](https://github.com/PrismaUI-SKSE/framework) | custom terms; public API header published for mod use | **Required.** Framework binaries and its Ultralight runtime come from the user's install. This project only ships its own HTML/CSS/JS views that talk to the published API. |
| [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) | framework GPL-3.0; consumer API headers LGPL-2.1 | Optional. Consumed through the published consumer API and its exported entry points. No framework code is compiled in or redistributed. |
| [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) | GPL-3.0 | Optional. OAR reads the project's own `config.json` files and HKX assets at runtime. No OAR code is shipped. |
| [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) | Apache-2.0 | Optional. The plugin calls the published V1 API by declaration only. No GTS code or assets are redistributed. `Notices/GTS-Apache-2.0.txt` is included because the interface is derived from that project's published header. |
| Skyrim SE/AE, Creation Kit | Bethesda EULA | Required base game. Not shipped. |

## 3. Build-time tools — not redistributed

Used to generate files that ship, but the tools themselves are not part of the archive. GPL tools do not encumber their output.

| Tool | License | Use |
| --- | --- | --- |
| [nifly](https://github.com/ousnius/nifly) | GPL-3.0 | Builds the handset NIF generator. Output NIFs are project-generated geometry. |
| PyNifly 30.4.0 (Blender add-on) | GPL-3.0 | Reads/writes NIF and HKX during animation authoring. |
| Blender 4.5.17 | GPL-3.0 | Runs the animation authoring script. |
| DirectXTex / `texconv` | MIT | BC7 compression for the 4K case textures. |
| NumPy, Pillow | BSD-3-Clause / HPND | Procedural generation of the 4K textures. |
| xEdit (SSEEdit), Caprica | MPL-2.0 / MIT | Read-only record inspection during development. |

## 4. Assets shipped in the archive

| Asset | Origin | Status |
| --- | --- | --- |
| `meshes/ScalerPhone/Handset.nif`, `Handset1stPerson.nif` | Generated by this project's code (`tools/asset_pipeline/mesh/redesign/BuildHandsetRedesign.cpp`) from the author's own design. | Project output; ownership confirmed — §5.2 |
| `textures/ScalerPhone/Case.dds`, `Case_n.dds` | Generated procedurally by `tools/asset_pipeline/mesh/redesign/build_pbr_textures.py` (4096×4096 BC7). | Project output. |
| `textures/ScalerPhone/Screen.dds`, `Screen.zh-CN.dds`, `ScreenPreview.png`, `Flat_n.dds` | Generated by project tooling; the Chinese overlay installs its localized static preview as `Screen.dds`. | Project output. |
| `PrismaUI/views/ScalerPhone/*.html/*.js` | Written for this project. No Prisma/Ultralight code copied. | Project output. |
| `ScalerPhone/Languages/*.ini` | Project text. | Project output. |
| `Scripts/*.pex` | Compiled from `src/integration/papyrus/ScalerPhoneNative.psc` and `src/integration/papyrus/ScalerPhonePowerEffect.psc`, both project source. | Project output. |
| `ScalerPhone.esp`, `ScalerPhone.espENG` | Built from project scripts (`tools/asset_pipeline/records/build_records.py`). Contain four new records referencing `Skyrim.esm` only. | Project output. |
| First-person OAR dagger grips (7 HKX clips in the local RC5 Full) | Restored from the project’s earlier dagger grip work, not generated by the earlier staff script. | HKX excluded from this source snapshot pending redistribution clarification; see §5.1. |

THIS MOD IS NOT MADE, GUARANTEED OR SUPPORTED BY ZENIMAX OR ITS AFFILIATES.

## Menu visual reference

The RC5 settings menu took visual inspiration from [Face Lighting SKSE](https://github.com/BlackMesa79/Face-Lighting-SKSE) for its warm palette and control placement. ScalerPhone implements the layout in its existing menu code. It does not include Face Lighting code, assets or configuration, and does not require it to run.

## 5. Licensing questions

Recorded with their evidence. §5.2 is closed; §5.1 has one platform question outstanding and is stated as such rather than assumed.

### 5.1 First-person HKX

RC5 restored the earlier dagger grip setup. The project’s OAR JSON configuration is included here; both the RC5 dagger HKX and the older staff HKX remain excluded pending redistribution clarification. The earlier staff assessment below is historical and does not establish permission for either set.

**What they are.** `tools/asset_pipeline/animation/build_1p_staff_anims.py` reads `Skyrim - Animations.bsa`, samples six vanilla staff clips at their original frame counts (121 / 351 / 251) and writes SE64 HKX with the same 21 rotation tracks, rewriting only the `Weapon` / `Shield` tracks to the calibrated grip. They are modified vanilla animation, not new animation and not verbatim copies of a game file.

**Four situations that must not be conflated:**

| Situation | Rule | Here? |
| --- | --- | --- |
| Porting assets to **another game** | Not allowed — Nexus porting policy; Zenimax does not permit porting | **No.** These files are for Skyrim, used in Skyrim. |
| Modifying **another author's mod** | Needs that author's permission | **No.** No third-party animation is involved. |
| Redistributing **unmodified game files** (BSA, ESM, raw assets) | Not permitted | **No.** No game file ships verbatim. |
| **Modifying vanilla content inside the same game** and distributing free of charge | The case the Creation Kit EULA addresses | **Yes.** This is the relevant case. |

**What the EULA actually says.** Creation Kit EULA (Steam app 1946180), §1.D(a), retrieved 2026-12-08:

> "…You agree that, except for the Creations Paid Content, You will not charge or require, directly or indirectly, a fee or other consideration for others to download, install or use Your Game Mods… You further agree that You are only permitted to distribute the Game Mods to users who have purchased the Product through authorized and legitimate distribution channels, solely for use with such users' own authorized copies of such Product…"

§2.A: *"As between You and ZeniMax, You are the owner of Your Game Mods and all intellectual property rights therein, subject to the licenses You grant to ZeniMax in this Agreement."*

§1 defines Game Mods to include *"graphics, artwork animations…"*. The earlier Skyrim CK EULA (Steam `eula_202480`) states the same permission without ambiguity: *"You are only permitted to distribute the New Materials, without charge (i.e., on a strictly non-commercial basis) … to other authorized users who have purchased the Product."*

**Assessment.** Free, non-commercial distribution of a same-game modification is the exact scenario that EULA provision covers, and it points to permitted. This mod is free, non-commercial, and useless to anyone who does not own Skyrim. The cross-game porting prohibition does not apply to it.

**Two things remain open, and are not resolved by the above:**

1. The EULA permission attaches to content made *with the Editor*. These HKX were authored outside the Creation Kit (Blender + PyNifly reading the game's BSA). Whether that falls inside "Game Mods" is a judgement call, not a settled reading.
2. Nexus's File Submission Guidelines prohibit submitting "game files" without permission from the rights holder. Whether a resampled clip is a "modified asset" (allowed under the EULA) or a "game file" (needs permission) is the hinge. That is a platform question, not a legal one this repository can settle.

**Status: consistent with the EULA framework, pending confirmation from the host platform.** An inquiry to Nexus Mods staff has been drafted and is being held for the author to send; it is not part of this repository. Nothing here should be read as prior approval. If the answer is no, removing the OAR tree is a one-constant change and first person falls back to vanilla staff animations.

### 5.2 Handset appearance

**Confirmed by the author on 2026-12-08.** `ScalerPhone_Handset_Redesign_v1.0` is the author's own independently designed and developed project. The earlier "local merge and testing only" note in `assets/HandsetRedesign/README.md` was a phase constraint on that project, not a third-party restriction, and it has been lifted. The author confirms they hold the rights needed to publish the handset model, textures and design as part of ScalerPhone.

Scope of that confirmation: the handset meshes (`Handset.nif`, `Handset1stPerson.nif`), the case and screen textures, and the design they implement. It does not extend to any third-party component, which keeps its own licence per §1–§3.

That file's note was updated on the same date to carry the confirmation, so the two records agree.

### 5.3 Project licence

See the project license and exceptions above. Third-party components keep their own licenses; no Skyrim-derived animation is relicensed.

Not having an open-source licence is a choice, not a defect: the mod can be published and supported without one.

## 6. Notice file index (`Notices/` in the archive)

`commonlibsse-ng-gts.txt` · `fmt.txt` · `spdlog.txt` · `xbyak.txt` · `rapidcsv.txt` · `zlib.txt` · `GTS-Apache-2.0.txt` · `HandsetRedesign.md` (asset notes, sanitised)

_Last updated: 2026-12-08._
