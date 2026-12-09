# Building from Source

Everything needed to compile this project on Windows, and an honest account of what has and has not been verified.

## Two build entry points, two different products

| Entry point | What it produces |
| --- | --- |
| `CMakeLists.txt` (repository root) | The **M0 diagnostic probe**: `project(ScalerPhone VERSION 0.0.1)`, a `ScalerPhone` shared library built from `m0/Probe.cpp`, plus the `ScalerPhone_M0_InputTest` executable. It emits a DLL with the *same file name* as the real plugin. Never ship it. |
| `m1/CMakeLists.txt` | The **released SKSE plugin**: `project(ScalerPhone VERSION 1.0.0)`, zlib, the static support libraries, the test targets, and the `ScalerPhone` shared library behind `if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)`. |

`build-m1.cmd` drives the second one.

## Toolchain

- Visual Studio 2022 with the **MSVC 14.44** toolset
- Windows 10 SDK **10.0.26100.0**
- CMake 3.25 or newer
- vcpkg with the **`x64-windows-static-md`** triplet, providing CommonLibSSE-NG and xbyak

## Workspace layout

`build-m1.cmd` derives `SCALER_ROOT` from `%~dp0..\..`, treating the script's grandparent directory as the workspace root. The checkout must therefore sit at `<root>/source/ScalerPhone`, with the dependency tree under the same `<root>`:

| Path under `<root>` | Purpose | Supplied by |
| --- | --- | --- |
| `work/tools/cmake/bin/cmake.exe`, `ctest.exe` | Configure, build, test | you |
| `work/vcpkg_installed/x64-windows-static-md` | CommonLibSSE-NG and xbyak for the static-CRT triplet | `vcpkg install` with that triplet |
| `work/ScalerPhone/tmp` | `TEMP`/`TMP` during the build | created by the script |
| `work/ScalerPhone/build-m1-nmake` | build tree | created by the script |

Cloning somewhere else means editing that line. `SCALERPHONE_M1_BUILD_ROOT` only relocates the build tree and `tmp`, not the tool paths.

## Environment variables

| Variable | Default | Effect |
| --- | --- | --- |
| `SCALER_VS` | the author's toolchain root in the development copy, `%ProgramFiles%\Microsoft Visual Studio\2022\Community` in the public copy | root of the Visual Studio install holding `VC\Auxiliary\Build\vcvars64.bat`; set it to yours |
| `SCALER_WINSDK` | `10.0.26100.0` | Windows 10 SDK version passed to `vcvars64.bat` |
| `SCALERPHONE_M1_BUILD_ROOT` | unset | relocates the build tree and `tmp` |

The toolset is pinned with `-vcvars_ver=14.44`; a different MSVC minor version needs that line changed.

## What the script passes to CMake

```
-G "NMake Makefiles"
-DCMAKE_DEPENDS_USE_COMPILER=FALSE
-DCMAKE_BUILD_TYPE=RelWithDebInfo
-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL
-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded
-DSCALERPHONE_AE_PROBE=OFF
```

It then builds and runs CTest.

## zlib

Fetched by `FetchContent` from `<root>/work/ScalerPhone/zlib-1.4.tar.xz` when that file exists, otherwise from `https://www.zlib.net/zlib-1.4.tar.xz`. The download is pinned to SHA-256 `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c`, and only the inflate-side sources are compiled.

## Inputs outside this script

- **Papyrus.** `m4/build_power_scripts.py` needs Caprica at `<root>/work/tools/caprica/Caprica.exe`, the Creation Kit import set at `<root>/work/spell-prototype/imports` (including `TESV_Papyrus_Flags.flg`), and a PEX reader module `verify_size_spell_pex.py` that the project keeps outside this repository. The compiled `.pex` files are not in the tree either; only the two `.psc` sources under `m4/`.
- **Meshes.** `m4/build-mesh.cmd` and `m4/redesign/build-redesign-mesh.cmd` (with `m4/CMakeLists.txt` and `m4/redesign/CMakeLists.txt`) build the handset generators and need nifly.
- **Textures.** `m4/redesign/build_pbr_textures.py` needs `texconv` from DirectXTex, on `PATH` or via `SCALER_TEXCONV`.
- **Animations.** RC5 uses first-person dagger OAR configuration under `assets/animations/1p_dagger/`. The seven paired HKX clips are maintained outside this source snapshot. `tools/build_1p_staff_anims.py` is the earlier staff workflow, not an RC5 asset generator.
- **ESP records.** Already committed under `assets/records/phase-b/`. The optional verification script needs the workspace’s `scripts/skyrim_plugin_records.py`, which is not included in this repository.

## Assembling a release package

`tools/build_release.py` produces three archives: the main mod with the English plugin, the optional Chinese plugin overlay, and a debug-symbol package. It validates the inputs, checks the DLL/PDB RSDS pairing, and writes a per-file `SHA256SUMS.txt`.

Use `--candidate RC5` for the standard candidate archive names. Assembly also needs the matching DLL/PDB, compiled Papyrus scripts, the record helper above and the withheld first-person animation clips. This source snapshot cannot assemble the accepted Full by itself.

Use a new explicit `--out-dir` to avoid overwriting an existing archive. The accepted menu-integrated Full was assembled from the original RC5 Full by replacing the menu DLL, two language files and two navigation guides; the other 40 entries were unchanged.

## Verified status

The frozen RC5 build in the development workspace passed CTest 7/7, native HUD tests 2/2, loader checks 19/19 and both 279-key language catalogs. An offline harness also observed English and Chinese Settings/Targets registration under Scaler Phone. These checks cover the accepted build, not a clean clone.

**This source tree has not been built or tested in a clean environment.** A fresh clone, with only the files in this repository, has not been shown to compile: the vcpkg dependency set, the CMake binary, Caprica, the Papyrus imports and the PEX verifier all have to be supplied first.

## Reproducibility, precisely

**Archive assembly** is deterministic: running the packager twice over the same DLL, ESP and assets yields identical ZIP bytes, which is how the shipped archive was verified.

That is not a reproducible **compile**. Rebuilding the DLL elsewhere will not produce identical bytes, because the toolchain embeds absolute paths and timestamps into the image and its PDB.

## Offline checks

Run without launching the game:

```powershell
python -B m1/verify_loader.py <ScalerPhone.dll> <empty-dir>
python -B tools/check_languages.py
python -B m1/build_records.py --verify-dual assets/records/phase-b
node --test m1/ui/PhonePresentation.test.cjs m1/ui/PhoneView.test.cjs
```

With every assembly input available, use `python -B tools/build_release.py --candidate RC5 --dry-check` to verify the input set.
