# ScalerPhone - Character Size Control

[简体中文](README.zh-CN.md)

**A smartphone for Skyrim. Character size, at your fingertips.**

ScalerPhone brings an interactive, equippable smartphone into Skyrim, combining remote character targeting, precise size control, a dedicated phone HUD, and a live physical screen.

Originally created to complement [Giantess Mod / SizeMatter NG (GTS)](https://github.com/Sermitse/GTS_Plugin), ScalerPhone offers a dedicated way to interact with character size, turning scaling into a more intuitive and immersive part of gameplay.

**Designed for GTS gameplay. Built to work independently.**

## Features

- **Physical smartphone** — Equip the handset in either hand, with a live screen and custom first-person grips.
- **Remote targeting** — Aim at a character and bind them using the attack input of the hand holding the phone.
- **Real-time phone HUD** — View the selected character, current size multiplier, estimated height, scaling limits, and active backend.
- **Flexible size control** — Grow or shrink characters using instant, smooth, or delayed scaling, with configurable increments and limits.
- **Size restoration** — Restore a character's natural size or reset their multiplier to 1.00×.
- **Persistent target binding** — Retain the selected target and scaling information across save reloads.
- **Synchronised displays** — The phone HUD and physical handset screen reflect the same information and respond to changes in real time.
- **GTS integration** — Work with compatible SizeMatter NG builds while respecting their personal scaling limits.
- **Standalone scaling** — Resize characters without GTS through Skyrim's native `SetScale` functionality.
- **Customisable settings** — Configure controls, display preferences, scaling behaviour, and target management through the **Scaler Phone** settings menu.
- **Multilingual support** — English and Simplified Chinese, with support for additional language files.

Targeting is non-combat: selecting a character does not deal damage, cast spells, or consume combat resources.

## Design Philosophy

ScalerPhone began as a personal project inspired by the gameplay of GTS.

GTS provides a rich foundation for size-related mechanics and interactions. ScalerPhone complements that experience by focusing on how players control character size, offering a dedicated in-game device instead of relying solely on console commands or configuration menus.

Following the female-focused design direction of GTS, character growth is limited to female characters by default. This preference is configurable, allowing players to tailor the experience to their own playstyle.

Although its origins are rooted in GTS, ScalerPhone is an independently developed mod. Its native scaling backend allows it to serve both the GTS community and players looking for a standalone character-scaling tool.

## Compatibility

| Game runtime | Recommended SKSE |
| --- | --- |
| Skyrim SE 1.5.97 | SKSE 2.0.20 |
| Skyrim AE 1.6.1170 | SKSE 2.2.8 |

One package targets these two Windows Steam builds. Match SKSE and Address Library to the game executable. See the [compatibility notes](docs/Compatibility.md) for other accepted SKSE versions. On AE 1.6.1170, skip SKSE 2.2.7 and use 2.2.8.

## Requirements

### Required

- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [Prisma UI](https://github.com/PrismaUI-SKSE/framework)

### Optional

- [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) — In-game settings menu. Version 3.14 or later in the 3.x series.
- [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) — Custom first-person smartphone grips.
- [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) — Integrated size control using the GTS scaling backend.

GTS integration is optional. ScalerPhone works independently without it.

## How It Works

1. Use `help "ScalerPhone" 4` and `player.additem <WEAP FormID> 1`, then equip the smartphone in either hand.
2. Use the **Size Scaler** power to open the phone HUD.
3. Aim at a character and use the attack input of the corresponding hand to bind the target.
4. Adjust the character's size using the mouse wheel or directional keys.
5. Restore their size whenever needed.

The smartphone follows Skyrim's configured control mappings.

### Default Controls

| Action | Default control |
| --- | --- |
| Remote targeting — right hand | Left mouse button |
| Remote targeting — left hand | Right mouse button |
| Manual target binding | `;` |
| Grow / shrink | Mouse wheel or `↑` / `↓` |
| Change scaling increment | `→` |
| Unbind target | `←` |
| Restore size | Apostrophe on US keyboards (scan code 40; name follows your layout) |

### Personalise Your Experience

The **Scaler Phone** settings menu allows you to adjust the experience to your preferences, including:

- Custom hotkeys and input behaviour
- Instant, smooth, and delayed scaling
- Scaling increments, speed, and size limits
- Character growth permissions
- HUD size and display preferences
- Metric and imperial height units
- 12-hour and 24-hour time formats
- Interface language
- Scaling backend and target management

Settings can also be configured through the user INI file.

See the [User Guide](docs/User_Guide.md) for installation, detailed controls, and configuration.

## Release Status

Source on this branch includes the v1.0.2 configuration persistence fix. The current player download on Nexus Mods is still v1.0.1.

**v1.0.1** is available on [Nexus Mods](https://www.nexusmods.com/skyrimspecialedition/mods/202470?tab=files). This update fixes loading with SKSE 2.2.8 on Steam Skyrim AE 1.6.1170 and updates the Size Scaler app title to 1.0.1. For supported version pairs, see the [compatibility notes](docs/Compatibility.md).

This repository includes the source, development tools and final [first-person animation assets](docs/First_Person.md). See [Building](docs/BUILDING.md) for source builds and verification of the archived v1.0.0 installer pair.

## Development

ScalerPhone is implemented as a native SKSE plugin with a Prisma UI front end.

The project brings together:

- C++ runtime and scaling systems
- Native and GTS scaling backends
- Papyrus integration
- HTML and JavaScript phone interface
- Dynamic physical screen rendering
- Mesh and texture generation tools
- Extensible localisation resources
- Automated tests and verification tools

The primary plugin build entry point is [root CMakeLists.txt](CMakeLists.txt).

See [Building from Source](docs/BUILDING.md) for the toolchain, dependencies, and current build requirements.

## Documentation

| Document | Description |
| --- | --- |
| [User Guide](docs/User_Guide.md) | Installation, controls, and configuration |
| [Building from Source](docs/BUILDING.md) | Developer setup and build requirements |
| [Known Limitations](docs/KNOWN_LIMITATIONS.md) | Compatibility and verification notes |
| [Translation Guide](docs/Translation_Guide.md) | Language support and translation |
| [Changelog](CHANGELOG.md) | Version history |
| [Third-Party Notices](THIRD_PARTY_NOTICES.md) | Dependencies, credits, and asset attribution |
| [AI Disclosure](AI_DISCLOSURE.md) | AI involvement in development |

## Credits

Special thanks to the [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) team for creating the gameplay that inspired this project.

Thanks also to the developers and contributors behind SKSE, CommonLibSSE-NG, Prisma UI, Open Animation Replacer, SKSE Menu Framework, nifly, and PyNifly.

ScalerPhone is made possible by the tools, knowledge, and contributions shared throughout the Skyrim modding community.

Detailed credits and third-party licensing information are available in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## AI-Assisted Development

ScalerPhone is an author-directed, AI-assisted project.

Its concept, product design, feature decisions, and in-game testing are directed by the author, with AI tools generating most of the code and helping prepare the animation, tests and documentation.

See [AI_DISCLOSURE.md](AI_DISCLOSURE.md) for the full disclosure.

## License

Project-authored code and materials identified in [NOTICE](NOTICE) are licensed under the [Apache License 2.0](LICENSE).

Third-party components and assets remain subject to their respective licenses and distribution terms. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for details.

---

Developed by **zazjun**.
