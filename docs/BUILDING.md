# Building ScalerPhone

The repository root builds the **ScalerPhone v1.0.0-RC6 SKSE plugin** by default. The CMake entry point is [CMakeLists.txt](../CMakeLists.txt); the target definitions are in [cmake/ScalerPhoneTargets.cmake](../cmake/ScalerPhoneTargets.cmake). Repository paths changed after RC5, but the installer paths and game identifiers did not.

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

Pass an explicit first argument for a separate build directory. The default is `build/windows-production` in the checkout and does not use the developer's RC5 build directory. The script configures RelWithDebInfo and runs CTest. On platforms other than Windows, root CMake exposes only portable targets and does not build a production DLL.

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

## What is not in a source checkout

- Papyrus sources are in `src/integration/papyrus/`. Separately compiling PEX needs Caprica, the Skyrim import set and the workspace's PEX verification helper.
- The generators in `tools/asset_pipeline/mesh/` require a compatible nifly checkout. The optional texture tool requires texconv. They are not part of the default SKSE build.
- The [Dagger recipe](First_Person.md) needs the owner's frozen hand poses and licensed Skyrim animation inputs. The original master files, grip archive, compiled plugin, PEX and game-derived HKX are not supplied here. A fresh checkout alone is **not** a complete installer build.
- For a matching local record pair use `build_records.py --dual --grip dagger --handset-model --power-script --third-person-fit` with Skyrim.esm and a fresh output directory. The external development helper is described above. Do not use the legacy light fixture.
- Set `SCALERPHONE_TRIM_ROOT` for source-path trimming and `SCALER_COMMONLIBSSE_DIR` if the pinned static dependency was rebuilt elsewhere. Do not set the historical receipt flag. The older `build_release.py` workflow is historical, not a command for this candidate.

## v1.0.0-RC6 · one installer for both [target runtimes](Compatibility.md)

The [RC6 candidate packager](../tools/packaging/dagger_candidate.py) checks the pinned build inputs. The Full ZIP contains 57 runtime files plus `LICENSE` and `NOTICE.txt`; the Chinese ZIP contains only the translated ESP and static screen. The packager writes the full and pair manifests and `SHA256SUMS.txt` beside, not inside, the installers. Use `--verify-pair FULL CHINESE` with the pair JSON beside the Full ZIP, or specify it with `--pair-manifest PATH`. Historical RC6 packages with embedded manifests are still verifiable. Inputs are owner-held; the recipe does not authorize distribution or publish anything.

- `ScalerPhone-v1.0.0-RC6.zip`
- `ScalerPhone-v1.0.0-RC6-Chinese.zip`
- `ScalerPhone-v1.0.0-RC6-Symbols.zip` (developer only)

Runtime receipt: DLL SHA-256 `45214dfcfd4752181df32dd602809c7c9ee9f12ab606146c3c742638366161a4`. This production build includes pre-release file properties, log and display labels. No guarantee of byte-identical rebuilds. SKSE reports the numeric compatibility version 1.0.0.0; the Windows textual file and product version is v1.0.0-RC6. INI and co-save schema versions are independent. The installer does not write MO2 metadata.
