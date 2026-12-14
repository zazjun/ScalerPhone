# ScalerPhone - Character Size Control

[English](README.md)

**ScalerPhone - 人物体型控制**

**一部属于 Skyrim 的智能手机，让体型大小尽在掌控。**

ScalerPhone 为 Skyrim 引入了一部可实际装备和使用的智能手机，将远程目标选取、精细体型控制、专属手机 HUD 与动态实体屏幕融为一体。

ScalerPhone 最初是为了丰富 [Giantess Mod / SizeMatter NG（GTS）](https://github.com/Sermitse/GTS_Plugin) 的玩法体验而开发的。通过一个专门的游戏内交互设备，让体型调整成为更加直观、更具沉浸感的玩法。

**为 GTS 玩法而设计，为独立使用而开发。**

## 功能特色

- **实体智能手机** — 支持左右手装备，配备动态屏幕及专属第一人称持握动作。
- **远程目标选取** — 将手机对准目标，使用持握手机一侧的攻击按键即可绑定人物。
- **实时手机 HUD** — 查看当前目标、体型倍率、估算身高、缩放范围及当前缩放后端。
- **灵活的体型控制** — 支持即时、平滑及延迟三种缩放模式，可自定义调整步长与体型范围。
- **体型恢复** — 将目标恢复至自然初始体型，或重置为 1.00× 倍率。
- **持久化目标绑定** — 跨存档保留已绑定目标及相关体型信息。
- **双屏同步** — 手机 HUD 与实体手机屏幕实时同步显示信息及操作结果。
- **GTS 集成** — 支持兼容版本的 SizeMatter NG，并遵循其人物体型上限。
- **独立缩放** — 无需安装 GTS，即可通过 Skyrim 原生 `SetScale` 功能调整人物体型。
- **个性化设置** — 通过 **Scaler Phone** 设置菜单，自定义快捷键、界面显示、缩放行为及目标管理。
- **多语言支持** — 内置英语与简体中文，支持扩展第三方语言文件。

手机采用非战斗式目标选取机制，绑定人物时不会造成伤害、释放魔法或消耗战斗资源。

## 设计理念

ScalerPhone 源于作者在体验 GTS 玩法时产生的个人开发需求。

GTS 为体型相关机制与互动玩法提供了丰富的基础，而 ScalerPhone 更专注于玩家如何控制体型。项目希望通过一个具有实体外观、操作反馈和专属界面的游戏内设备，让体型调整不再局限于控制台指令或设置菜单。

延续 GTS 以女性角色为核心的设计方向，本项目默认仅允许女性角色增大体型。玩家也可以通过设置调整这一规则，选择符合自身偏好的玩法。

尽管项目起源于 GTS，ScalerPhone 始终作为一个独立模组开发。通过原生缩放后端，它既能丰富 GTS 的玩法体验，也能作为独立的人物体型调整工具使用。

## 兼容性

| 游戏版本 | 推荐 SKSE |
| --- | --- |
| Skyrim SE 1.5.97 | SKSE 2.0.20 |
| Skyrim AE 1.6.1170 | SKSE 2.2.8 |

两种 Steam 运行时共用一个安装包。请按游戏版本选择 SKSE 与 Address Library。其他可用的 SKSE 版本见[兼容性说明](docs/Compatibility.md)。AE 1.6.1170 请跳过 SKSE 2.2.7，使用 2.2.8。

## 前置需求

### 必要前置

- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [Prisma UI](https://github.com/PrismaUI-SKSE/framework)

### 可选前置

- [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) — 提供游戏内设置菜单，需要 3.x 系列中的 3.14 或更高版本。
- [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) — 提供专属第一人称手机持握动作。
- [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) — 使用 GTS 缩放后端，实现体型控制集成。

GTS 为可选前置，ScalerPhone 可以在未安装 GTS 的环境中独立运行。

## 使用方式

1. 用 `help "ScalerPhone" 4` 查找 WEAP，再输入 `player.additem <FormID> 1`，将手机装备到任一只手。
2. 使用 **Size Scaler** 特殊能力打开手机 HUD。
3. 对准人物，使用持握手机一侧的攻击按键绑定目标。
4. 使用鼠标滚轮或方向键调整目标体型。
5. 根据需要恢复目标体型。

手机操作遵循 Skyrim 当前配置的按键映射。

### 默认按键

| 操作 | 默认按键 |
| --- | --- |
| 远程选取目标 — 右手持握 | 鼠标左键 |
| 远程选取目标 — 左手持握 | 鼠标右键 |
| 手动绑定目标 | `;` |
| 增大／缩小 | 鼠标滚轮或 `↑`／`↓` |
| 切换调整步长 | `→` |
| 解除目标绑定 | `←` |
| 重置体型 | 美式键盘的撇号键（扫描码 40，按当前布局显示） |

### 个性化设置

通过 **Scaler Phone** 设置菜单，可以根据个人偏好调整：

- 快捷键及输入方式
- 即时、平滑及延迟缩放模式
- 缩放步长、速率及体型范围
- 角色体型增大权限
- HUD 尺寸及显示选项
- 公制与英制身高单位
- 12 小时制与 24 小时制
- 界面语言
- 缩放后端及目标管理

也可以通过用户 INI 配置文件进行设置。

有关安装方式、详细操作及功能设置，请参阅[使用指南](docs/User_Guide.md)。

## 发布状态

本分支源码已包含 v1.0.2 配置保存修复。Nexus Mods 当前玩家下载仍为 v1.0.1。

**v1.0.1** 已在 [Nexus Mods](https://www.nexusmods.com/skyrimspecialedition/mods/202470?tab=files) 发布。本次更新修复了 Steam 版 Skyrim AE 1.6.1170 搭配 SKSE 2.2.8 时插件无法加载的问题，并将 Size Scaler 界面版本号更新为 1.0.1。支持的版本组合见[兼容性说明](docs/Compatibility.md)。

仓库包含工程源码、开发工具及最终的[第一人称动画资产](docs/First_Person.md)。源码构建及历史 v1.0.0 安装包的校验方式见[构建指南](docs/BUILDING.md)。

## 项目开发

ScalerPhone 采用原生 SKSE 插件架构，并通过 Prisma UI 实现手机交互界面。

项目主要包含：

- C++ 运行时与体型缩放系统
- 原生缩放及 GTS 缩放后端
- Papyrus 集成
- HTML 与 JavaScript 手机界面
- 动态实体屏幕渲染
- 模型与纹理生成工具
- 可扩展的多语言资源
- 自动化测试及验证工具

主要插件构建入口为 [根目录 CMakeLists.txt](CMakeLists.txt)。

有关开发环境、依赖项及构建要求，请参阅[源码构建指南](docs/BUILDING.md)。

## 项目文档

| 文档 | 内容 |
| --- | --- |
| [使用指南](docs/User_Guide.md) | 安装、操作与配置 |
| [源码构建指南](docs/BUILDING.md) | 开发环境及构建要求 |
| [已知限制](docs/KNOWN_LIMITATIONS.md) | 兼容性及验证说明 |
| [翻译指南](docs/Translation_Guide.md) | 多语言支持与翻译 |
| [更新日志](CHANGELOG.md) | 版本迭代记录 |
| [第三方声明](THIRD_PARTY_NOTICES.md) | 依赖、致谢及资源归属 |
| [AI 开发声明](AI_DISCLOSURE.md) | AI 在项目开发中的参与情况 |

## 致谢

特别感谢 [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) 开发团队，他们创造的玩法是本项目诞生的灵感来源。

同时感谢 SKSE、CommonLibSSE-NG、Prisma UI、Open Animation Replacer、SKSE Menu Framework、nifly 及 PyNifly 的开发者与贡献者。

ScalerPhone 的实现离不开 Skyrim 模组社区长期积累并分享的工具、技术与知识。

完整致谢及第三方许可信息参见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## AI 辅助开发

ScalerPhone 是一个由作者主导、借助 AI 辅助开发的项目。

项目创意、产品设计、功能决策及游戏内测试由作者负责，AI 工具生成了大部分代码，并参与动画、测试及文档制作。

完整说明参见 [AI_DISCLOSURE.md](AI_DISCLOSURE.md)。

## 许可

本项目自主编写的代码及 [NOTICE](NOTICE) 列明的原创材料采用 [Apache License 2.0](LICENSE) 许可证。

第三方组件及资源仍遵循各自的许可与分发条款，详情参见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

---

由 **zazjun** 开发。
