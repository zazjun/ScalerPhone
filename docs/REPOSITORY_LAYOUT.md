# Repository Layout

| Path | Responsibility |
| --- | --- |
| `src/core` | Entry point, runtime identity and coordination |
| `src/scaling` / `src/targeting` | Native/GTS resizing and actor selection |
| `src/handset` / `src/input` / `src/hooks` | Handset session, input handling and runtime hooks |
| `src/persistence` / `src/settings` | co-save, settings, locale lookup and menu |
| `src/integration` | Integration bridge, Papyrus source and separately attributed ABI declarations |
| `src/ui` / `src/rendering` | HUD, web UI and dynamic handset screen |
| `tests` | Native, renderer, HUD and packaging test fixtures |
| `tools/asset_pipeline` | Mesh, texture, animation and record generators |
| `tools/build` / `tools/packaging` / `tools/verification` | Build helpers, MO2 assembly and offline verification |
| `tools/probes` | Optional historical/in-game diagnostics, excluded from production |
| `assets` / `distribution` | Game asset inputs and packaged INI/language/notice inputs |
| `cmake` / `docs` | Build targets and documentation |

The historical `m0` probe is now in `tools/probes/m0`; shared declarations moved to `src/integration/abi` and notice texts to `distribution/notices`. Production `m1` code moved to the corresponding functional source directory, HUD web files to `src/ui/hud`, and tests to `tests`. Asset generators and Papyrus source from `m4` live in their named directories above. The `m5` renderer moved to `src/rendering`, while diagnostics moved to `tools/probes/ae` or `tools/probes/screen`.

These are repository paths, not installed Skyrim paths. The installer still ships `SKSE/Plugins/ScalerPhone.dll`, `ScalerPhone.esp`, `Scripts/*.pex`, `PrismaUI/views/ScalerPhone/`, `ScalerPhone/Languages/` and the original asset paths. The optional Chinese overlay still replaces only the ESP and the static screen texture.


See [First-person coverage](First_Person.md) for the current animation inputs and output paths.
