# Building ScalerPhone

The repository root builds the **ScalerPhone SKSE plugin** at the version defined in CMake. The CMake entry point is [CMakeLists.txt](../CMakeLists.txt); the target definitions are in [cmake/ScalerPhoneTargets.cmake](../cmake/ScalerPhoneTargets.cmake).

## Toolchain

- Visual Studio 2022 / MSVC 14.44 (x64); Windows SDK 10.0.26100.0.
- CMake 3.25 or later and NMake.
- A matching vcpkg `x64-windows-static-md` package tree providing pinned CommonLibSSE-NG-GTS and xbyak. The supported dependency fingerprint and upstream notices are described in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
- zlib 1.4 is pinned by SHA-256 in CMake. It is fetched from the upstream archive unless supplied locally.

## Build and test from the repository root

From Command Prompt:

```bat
set "SCALER_DEPS=C:\path\to\vcpkg_installed\x64-windows-static-md"
build.cmd
```

`build.cmd` uses CMake from `PATH` by default. Set `SCALER_CMAKE_BIN` to use a specific directory, `SCALER_VS` for a custom Visual Studio root, and `SCALER_WINSDK` to override the SDK. An existing x64 Developer Command Prompt can supply Visual Studio; use the pinned toolset above. `SCALER_ZLIB_SOURCE` may point to an extracted, verified zlib 1.4 source tree for offline development.

Pass an explicit first argument for a separate build directory. The default is `build/windows-production` in the checkout. The script configures RelWithDebInfo and runs CTest. On platforms other than Windows, root CMake exposes only portable targets and does not build a production DLL.

## Diagnostics (optional)

The default production target contains no M0, AE or dynamic-screen diagnostics. To build one, use an independent output directory:

```bat
build.cmd build\m0 m0
build.cmd build\ae ae
build.cmd build\screen screen
```

These commands configure explicit, non-default CMake targets and put their identically named diagnostic DLLs under `diagnostics/m0`, `diagnostics/ae` or `diagnostics/screen` within the selected build directory. Do not put these into a player installation or pass them to the packager. See [Repository Layout](REPOSITORY_LAYOUT.md) for their source locations.

## Additional checks

```powershell
python -B tools/verification/verify_loader.py build/windows-production/ScalerPhone.dll <empty-directory>
python -B tools/verification/check_languages.py
python -B tools/asset_pipeline/records/build_records.py --verify-dual assets/records/phase-b
node --test tests/hud/PhonePresentation.test.cjs tests/hud/PhoneView.test.cjs
```

For an out-of-tree native build, set `SCALERPHONE_HUD_TEST_PACKET` to its `HudTestPacket.json` before running the Node tests. The dual-record helper needs `scripts/skyrim_plugin_records.py` from the development workspace or its location on `PYTHONPATH`.

## Reproduce the frozen v1.0.0 installers

The [release packager](../tools/packaging/release.py) reads committed assets and three separately supplied **frozen** runtime files. It does not download, build, launch the game, re-export animations, or use a prior installer as a data input. The runtime input directory must contain only the expected files at these paths (additional files are ignored):

- `SKSE/Plugins/ScalerPhone.dll`
- `Scripts/ScalerPhoneNative.pex`
- `Scripts/ScalerPhonePowerEffect.pex`

Use the exact files retained in the accepted build. A newly compiled DLL is not a substitute. SHA-256 pins for every path, both raw ZIPs, and the format timestamps are in the [freeze manifest](../distribution/release/frozen-v1.0.0.json).

```powershell
python -B tools/packaging/release.py --runtime X:/frozen-runtime --out X:/new-release-output
python -B tools/packaging/release.py --verify-pair X:/ScalerPhone-v1.0.0.zip X:/ScalerPhone-v1.0.0-Chinese.zip
```

Verification needs just the two ZIPs and the repository manifest; it does not require the sidecars or matching filenames. The output is an 85-entry English Full (83 runtime files, `LICENSE` and `NOTICE.txt`) and a two-entry optional Chinese overlay. Pair metadata and the SHA-256 receipt stay outside both ZIPs. The verified encoder was CPython 3.13.14 with zlib 1.3.1. A different ZIP encoder may alter the container digest; if that happens, do not distribute the mismatch as the frozen release.

The frozen DLL keeps the accepted binary's internal text label `v1.0.0-RC8`; the numeric SKSE version stays 1.0.0.0. Current source builds use CMake project version metadata. Only from the original v1.0.0 checkout, to reproduce the historical labels in a developer build, pass `-DSCALERPHONE_FROZEN_RC8_METADATA=ON` to CMake. That option is not a claim of independent DLL byte reproducibility. The main/overlay archives are not tracked in Git.

## Optional authoring

- To edit animations, see [First-person animation](First_Person.md). The release pack uses the checked-in modified HKX; the Blender rig and upstream game assets are not required for packaging.
- Papyrus source is in `src/integration/papyrus/`. An independent PEX build requires Caprica, the game's legal Papyrus imports, and the PEX verification helper.
- Mesh authoring requires compatible nifly; optional texture tooling requires texconv. Neither is part of the default SKSE build.
- Record authoring uses a licensed Skyrim.esm and the external helper described above. The two checked-in ESP variants are already pinned; do not substitute newly generated records in the frozen package.
- Use the preserved historical branch for earlier RC packaging. The legacy scripts and `derived.json` record the old recipes, not the current assets.
