<!-- Screenshot slot: add a real in-game capture here when one is approved for release. -->

# Size Scaler – Smartphone

**Resize characters in Skyrim through an interactive, fully equipable smartphone.**

Size Scaler – Smartphone brings a modern handheld device into Skyrim, combining remote character targeting, real-time size control, a dedicated phone HUD, and a dynamic physical screen.

Designed as a standalone mod with optional Giantess Mod (GTS / SizeMatter NG) integration.

## Features

- **Physical smartphone** — Equip the device in either hand, with a dynamic screen and custom first-person grip support.
- **Remote targeting** — Aim at a character and bind them instantly using the corresponding hand's attack input while the phone HUD is active.
- **Real-time phone HUD** — View the selected character, size multiplier, estimated height, scaling limits and active backend.
- **Flexible size control** — Grow or shrink characters using instant, smooth or delayed scaling modes.
- **Size restoration** — Restore a character's natural size or reset their multiplier to 1.00×.
- **Persistent target binding** — Retain target information and scaling state across save reloads.
- **Standalone scaling** — Works without GTS through Skyrim's native `SetScale` functionality.
- **Optional GTS integration** — Supports compatible SizeMatter NG builds and their personal scaling limits.
- **Customisable controls** — Configurable hotkeys, scaling parameters and size limits.
- **Multilingual support** — English and Simplified Chinese, with support for additional language files.

The smartphone uses a non-combat targeting mechanism designed to select characters without dealing damage, casting spells or consuming combat resources.

## Compatibility

| Game runtime | SKSE |
| --- | --- |
| Skyrim SE 1.5.97 | SKSE 2.0.20 |
| Skyrim AE 1.6.1170 | SKSE 2.2.6 |

These are the currently targeted game runtimes. Verification status per runtime is documented in [Known Limitations](docs/KNOWN_LIMITATIONS.md).

## Requirements

### Required

- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [Prisma UI](https://github.com/PrismaUI-SKSE/framework)

### Optional

- [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) — In-game configuration menus.
- [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) — Custom first-person smartphone grips.
- [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) — GTS-aware scaling.

GTS is not required.

## How It Works

1. Equip the smartphone in either hand.
2. Open the phone HUD.
3. Aim at a character and use the corresponding hand's attack input to bind the target.
4. Adjust the character's size using the mouse wheel or directional keys.
5. Restore their original size whenever needed.

The phone follows Skyrim's configured control mappings.

| Action | Default control |
| --- | --- |
| Remote targeting — right hand | Left mouse button |
| Remote targeting — left hand | Right mouse button |
| Manual target binding | `;` |
| Grow / shrink | Mouse wheel or `↑` / `↓` |
| Change scaling increment | `→` |
| Unbind target | `←` |
| Restore size | `'` / `"` |

See the [User Guide](docs/User_Guide.md) for installation, detailed controls and configuration.

## Release Status

**Version 1.0.0 — Release Candidate 3**

The project is preparing for its first public release.

This repository contains the corresponding source snapshot, technical documentation and distributable project assets. Compiled installation packages will be made available upon formal release.

Custom first-person animations are currently excluded from this repository pending redistribution clarification.

## Development

ScalerPhone is implemented as a native SKSE plugin with a Prisma UI front end.

The project includes:

- C++ runtime and scaling systems
- Papyrus integration
- HTML and JavaScript phone interface
- Mesh and texture generation tools
- Localisation resources
- Automated tests and verification tools

The primary plugin build entry point is `m1/CMakeLists.txt`.

See [Building from Source](docs/BUILDING.md) for the required toolchain, dependency layout and current build limitations.

## Documentation

| Document | Description |
| --- | --- |
| [User Guide](docs/User_Guide.md) | Installation, controls and configuration |
| [Building from Source](docs/BUILDING.md) | Developer setup and build requirements |
| [Known Limitations](docs/KNOWN_LIMITATIONS.md) | Compatibility and verification notes |
| [Translation Guide](docs/Translation_Guide.md) | Language support and translation |
| [Changelog](CHANGELOG.md) | Version history |
| [Third-Party Notices](THIRD_PARTY_NOTICES.md) | Dependencies and asset attribution |
| [AI Disclosure](AI_DISCLOSURE.md) | AI involvement in development |

## Credits

Special thanks to the developers and contributors behind SKSE, CommonLibSSE-NG, Prisma UI, Open Animation Replacer, SKSE Menu Framework, Giantess Mod, nifly and PyNifly.

Detailed credits and third-party licensing information are available in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## AI Disclosure

This project is author-directed and extensively developed using AI coding tools. Product design, feature decisions and in-game testing are directed by the author; the majority of the implementation — plugin code, HUD, tooling and documentation — was produced by AI agents working from those directions.

Tagged **AI-Generated Content** under the Nexus Mods disclosure categories. See [AI_DISCLOSURE.md](AI_DISCLOSURE.md) for the full statement.

## License

No open-source license has been granted at this time. Third-party components and assets remain subject to their respective terms.

THIS MOD IS NOT MADE, GUARANTEED OR SUPPORTED BY ZENIMAX OR ITS AFFILIATES.

---

Developed by **zazjun**.
