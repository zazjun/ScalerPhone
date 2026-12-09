<!-- 宣传图位置：拿到经批准可公开的实机截图后放在这里。 -->

# 体型调节器 – 智能手机

**用一部可装备的交互式智能手机，在《上古卷轴 5：天际》里调整角色体型。**

Size Scaler – Smartphone 把一部现代手持设备带进天际：远程锁定角色、实时控制体型、专属手机 HUD，以及一块会动的实体屏幕。

独立运行，可选接入 Giantess Mod（GTS / SizeMatter NG）。

## 功能

- **实体手机** —— 左右手均可装备，带动态屏幕与自定义第一人称握姿支持。
- **远程锁定** —— 手机 HUD 激活时，瞄准角色并按持机那只手的攻击键，即刻绑定目标。
- **实时手机 HUD** —— 显示当前目标、体型倍率、估算身高、缩放上限与当前生效的后端。
- **灵活的体型控制** —— 即时、平滑、延迟三种缩放模式。
- **体型还原** —— 恢复角色自然体型，或把倍率重置为 1.00×。
- **绑定持久化** —— 目标信息与缩放状态随存档保留，读档后恢复。
- **独立缩放** —— 不装 GTS 也能用，走天际原生 `SetScale`。
- **可选 GTS 集成** —— 支持兼容的 SizeMatter NG 版本及其个人缩放上限。
- **可定制操作** —— **Scaler Phone** 菜单集中管理快捷键、显示、缩放和目标设置。HUD 与实体动态屏可同步切换 12／24 小时制。
- **多语言支持** —— 简体中文与英文，并支持额外语言文件。

手机的锁定机制不参与战斗：选中角色时不造成伤害、不施法、不消耗任何战斗资源。

## 兼容性

| 游戏版本 | SKSE |
| --- | --- |
| 天际特别版 1.5.97 | SKSE 2.0.20 |
| 天际周年纪念版 1.6.1170 | SKSE 2.2.6 |

以上为当前支持的运行时。各版本的实际验证进度见[已知限制](docs/KNOWN_LIMITATIONS.md)。

## 前置需求

### 必需

- [SKSE64](https://skse.silverlock.org/)
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- [Prisma UI](https://github.com/PrismaUI-SKSE/framework)

### 可选

- [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) —— 游戏内设置（3.14 或更高的 3.x 版本）。
- [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) —— 自定义第一人称持机握姿。
- [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) —— GTS 缩放支持。

不装 GTS 也能正常使用。

## 使用流程

1. 把手机装备到任意一只手。
2. 打开手机 HUD。
3. 瞄准角色，按持机那只手的攻击键完成绑定。
4. 用鼠标滚轮或方向键调整体型。
5. 需要时还原对方原本的体型。

操作跟随天际自身的按键映射。

| 操作 | 默认键位 |
| --- | --- |
| 远程锁定 —— 右手 | 鼠标左键 |
| 远程锁定 —— 左手 | 鼠标右键 |
| 手动绑定目标 | `;` |
| 增大 / 缩小 | 鼠标滚轮或 `↑` / `↓` |
| 切换缩放档位 | `→` |
| 解除绑定 | `←` |
| 还原体型 | 常见布局的物理撇号键（菜单显示 `/`） |

安装步骤、完整按键说明与配置方法见[使用指南](docs/User_Guide.md)。

## 发布状态

**版本 1.0.0 —— Release Candidate 5**

RC5 是目前已实机验收的候选版本，首次公开发布仍在准备中。

本仓库包含对应的源码快照、技术文档与可分发的项目资产。本次候选源码快照不附带安装包。

第一人称自定义动画文件暂未纳入本仓库，待确认分发许可。

## 开发

ScalerPhone 由原生 SKSE 插件与 Prisma UI 前端构成。

项目包含：

- C++ 运行时与缩放系统
- Papyrus 集成
- HTML / JavaScript 手机界面
- 模型与贴图生成工具
- 本地化资源
- 自动化测试与校验工具

插件的构建入口是 `m1/CMakeLists.txt`。

所需工具链、依赖布局与当前构建限制见[从源码构建](docs/BUILDING.md)。

## 文档

| 文档 | 说明 |
| --- | --- |
| [使用指南](docs/User_Guide.md) | 安装、操作与配置 |
| [从源码构建](docs/BUILDING.md) | 开发环境与构建要求 |
| [已知限制](docs/KNOWN_LIMITATIONS.md) | 兼容性与验证说明 |
| [翻译指南](docs/Translation_Guide.md) | 语言支持与翻译方法 |
| [更新日志](CHANGELOG.md) | 版本历史 |
| [第三方声明](THIRD_PARTY_NOTICES.md) | 依赖与资产署名 |
| [AI 使用披露](AI_DISCLOSURE.md) | AI 参与情况 |

## 鸣谢

感谢 SKSE、CommonLibSSE-NG、Prisma UI、Open Animation Replacer、SKSE Menu Framework、Giantess Mod、nifly 与 PyNifly 的作者与贡献者。

完整的署名与第三方授权信息见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## AI 辅助开发

本项目由作者主导，大量使用 AI 编码工具。产品设计、功能决策与实机测试由作者负责，AI 参与了大量实现与文档工作。

完整声明见 [AI_DISCLOSURE.md](AI_DISCLOSURE.md)。

## 许可

目前未授予任何开源许可。第三方组件与资产仍遵循各自的授权条款。

本模组非由 ZENIMAX 或其关联公司制作、保证或支持。

---

开发者：**zazjun**
