# 体型调节器 – 智能手机

为《上古卷轴 5：天际》提供一部实体智能手机：绑定目标人物、调整其体型，自带独立缩放后端，并可选支持 Giantess Mod（GTS / SizeMatter NG）。

把手机当成单手法杖装备，呼出手机 HUD，瞄准某个 NPC，按手机所在手的攻击键，即可瞬时绑定该角色。之后可以对他缩放、恢复自然体型，绑定关系随存档保留。手机不是武器：不造成伤害、不施法，也不消耗魔法值、耐力或法杖充能。

- **内部名称：** `ScalerPhone`
- **对外名称：** Size Scaler – Smartphone
- **当前版本：** 1.0.0
- **插件：** `ScalerPhone.esp`（英文）。中文以独立可选覆盖层提供，文件名相同。

## 功能

- **单手装备的手机。** 左右手均可，但同一时间只能装一只。另一只手可正常使用武器、盾牌或法术。
- **手机 HUD。** 显示绑定目标、当前倍率、估算身高、实际后端与有效范围。
- **远程绑定。** 只读 Havok 射线（8192 单位，约 115 米），可绑定原版近距离交互范围之外的角色。
- **手动绑定。** 保留原有绑定键，并对没有交互提示的角色提供兜底解析。
- **体型调节。** 滚轮或方向键，三档变化模式（平滑／延迟／即时），可配置体型下限与上限。
- **体型重置。** 恢复目标自然体型，或把整体倍率强制回到 1.00×。
- **目标记忆。** 绑定目标、自然基准与能力授予记录写入 co-save，读档后保留。
- **双后端。** 检测到经验证的 SizeMatter NG（GTS）时走 GTS 接口；否则使用原生 `SetScale`。
- **本地化。** 随包提供英文与简体中文；第三方 UTF-8 语言 INI 可自动发现。

## 前置需求

| 组件 | 说明 |
| --- | --- |
| 天际特别版 **1.5.97** 或 周年纪念版 **1.6.1170** | AE 1.6.640 明确禁用。 |
| [SKSE64](https://skse.silverlock.org/) | SE 1.5.97 用 2.0.20，AE 1.6.1170 用 2.2.6。 |
| [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444) | 按运行时选择 `version-1-5-97-0.bin` 或 `versionlib-1-6-1170-0.bin`。 |
| [Prisma UI](https://github.com/PrismaUI-SKSE/framework) | **必需。** 手机 HUD 本身是一个 Prisma 视图，需要提供 V1 接口且与运行时匹配。 |

### 可选

| 组件 | 作用 |
| --- | --- |
| [SKSE Menu Framework](https://github.com/QTR-Modding/SKSE-Menu-Framework-3) 3.14+（3.x） | 提供游戏内设置与目标菜单。未安装时 INI 仍然有效，但没有游戏内配置界面。 |
| [Open Animation Replacer](https://github.com/ersh1/OpenAnimationReplacer) | 启用自定义第一人称左右手持机动画（待机、行走、跑步）。未安装时使用原版法杖动画，其他功能不受影响。 |
| [Giantess Mod / SizeMatter NG](https://github.com/Sermitse/GTS_Plugin) | GTS 缩放后端与个人上限。已针对 3.5.5.0 验证；未知的 3.5.x DIY 构建采用保守上限。 |
| Community Shaders + TruePBR | 仅独立的 4K PBR 机壳附加包需要，不在主包内。 |

## 安装（MO2）

1. 把 `Size_Scaler_Smartphone_v1.0.0_SE1597_AE161170_Full.zip` 作为普通 MO2 模组安装。压缩包根目录即 Data。
2. 启用 `ScalerPhone.esp`。若是覆盖旧版本安装，请保持插件文件名不变，以免加载顺序移动。
3. 停用过期的 ScalerPhone 覆盖层。在 **Conflicts** 中确认获胜文件：`ScalerPhone.dll`、`ScalerPhone.esp`、两套手机模型、第一人称 OAR 文件、`ScalerPhone.defaults.ini`、语言包与 `PrismaUI/views/ScalerPhone/`。
4. 通过 SKSE 启动。`ScalerPhone.log` 与 HUD 标题应显示 `1.0.0`。

v0.6.x 存档可原地升级：手机 FormID 仍为 `0x01000800`，co-save 记录格式与 INI 配置版本 2 均未改变。

### 配置文件

- `Data/ScalerPhone.defaults.ini`：随包的只读模板。
- `Data/SKSE/Plugins/ScalerPhone/ScalerPhone.ini`：实际用户设置。全新 MO2 安装通常生成在 **Overwrite**，跨存档共用。
- 手改用户 INI 请先退出游戏。游戏内修改即时生效；关闭设置菜单时（自动保存开启）或点击 **保存设置** 时写入磁盘。

### 中文插件

主包提供的是**英文**插件 `ScalerPhone.esp`。中文是独立可选下载 `Size_Scaler_Smartphone_v1.0.0_Chinese_ESP.zip`：

1. 作为独立 MO2 模组安装在主包**下方**（优先级更高），使其同名 `ScalerPhone.esp` 获胜。
2. 加载顺序、FormID 与全部非文本记录完全一致，存档通用。
3. 停用该覆盖层即回到英文，无需改名或替换文件。

两份插件仅四个 `FULL`/`DESC` 文本字段不同。HUD 语言是独立设置，与插件语言无关。

## 获取手机

模组**不会**自动把手机放进物品栏。用控制台获取：

```
help "Size Scaler"     # 英文插件
help "智能手机"         # 安装中文覆盖层后使用
player.additem <FormID> 1
```

首次真正把手机装备到某一手槽时，该存档会一次性获得 **Size Scaler** 特殊能力。卸装或丢弃手机不会收回能力，但能力只在手机已装备时可用。

## 操作

| 操作 | 默认键 | 说明 |
| --- | --- | --- |
| 打开／关闭 HUD | 施放 **Size Scaler** 特殊能力，或呼出快捷键 | 启用「无需装备即可用快捷键呼出」且键位为 0 时使用 `F6`。拔出手机也会自动打开 HUD，收起则关闭。 |
| 绑定目标（远程） | 手机所在手的攻击／使用键 | 默认右手对应鼠标左键、左手对应右键。跟随你自己的按键重映射。 |
| 绑定目标（手动） | `;` | 依次尝试准星目标、附近已加载角色、控制台选中人物、玩家自身。 |
| 解除绑定 | `←` | 已生效的体型变化保留。 |
| 切换档位 | `→` | 0.10× → 1.00× → 0.01× |
| 增大／缩小 | 鼠标滚轮，或 `↑` / `↓` | 两个方向都不可执行时，滚轮交还镜头。 |
| 重置体型 | `'` / `"` | 在设置中选择自然初始体型或基准 1.00×。 |

以上均可在 **设置 → 按键与输入** 及 INI 中重新绑定。

### 远程绑定规则

- 仅在手机 HUD 打开且手机拔出时进行射线探测。
- 手机所在手的攻击输入在输入钩子处被完整消费（按下、按住、抬起全阶段），原版法杖攻击、施法、投射物、音效与 `OnHit` 事件从不启动。
- 单次按下只探测一次，长按不连发。
- 另一只手完全不受影响：攻击、格挡、施法原样放行。
- 探测是纯只读物理查询：无伤害、无硬直、无冲击、无音效、无 AI 侦测、无敌对、无赏金、无法力／耐力／充能消耗，也不增长武器技能经验。
- 忽略自身命中；实体世界几何会遮挡射线，隔墙无法绑定。
- 未命中时保留原绑定，不清空。
- HUD 关闭时，手机所在手的原版法杖攻击仍被拦截——手机永远不会挥击或施法。

## GTS 兼容

- 检测到经验证的 SizeMatter NG（GTS）3.5.5.0 时，缩放通过 GTS V1 接口进行并遵守 GTS 个人上限。
- 未知 DIY 3.5.x 构建若提供兼容的 V1 接口，采用保守上限并加读回校验。
- 未安装 GTS，或启用 **缩放采用原生 SetScale** 时，直接写入 `SetScale`，引擎安全范围约 10×。
- 重置体型后控制权交还 GTS；本模组不调用 GTS 的恢复法术。
- 手机自身体型上下限独立于 GTS 个人上限与原生引擎上限。把某一侧设为 `0` 只关闭该侧的手机限制；任何情况下都不会写入 0 倍体型。

## 已知限制

- **第三人称自定义动画已暂停。** 第一人称持机动画随包提供（需 OAR）。第三人称使用原版法杖动画，手机全部功能照常可用。
- **第一人称自定义动画依赖 OAR。** 未安装时回到原版第一人称法杖动画。
- **本版本不自动发放手机**，需用控制台添加。
- **双手同时装两部手机被阻止**，若异常装上也立即停用 HUD。
- **4K PBR 机壳附加包是独立下载**，其游戏内观感尚未最终确认。
- **在有进度的存档上彻底移除本模组尚未验证。** 请在存档副本上测试。
- **实机验证矩阵。** 构建已由作者在实机游玩中确认可用，但 `docs/` 中逐项的 SE 1.5.97 / AE 1.6.1170 验收矩阵尚未全部签署。发现异常请反馈。
- 第三人称在镜头类模组（SmoothCam、自定义 FOV）下的准星对齐尚未测试。

## 从源码构建

需要 Visual Studio 2022 工具链、CMake 3.25+、提供 CommonLibSSE-NG 与 xbyak 的 `x64-windows-static-md` vcpkg 依赖，以及目标运行时的 Address Library 文件。

```powershell
.\build-m1.cmd
```

脚本会配置并构建 `ScalerPhone.dll` 及配套 PDB，然后运行 CTest。输出位于外围工作区的 `work/ScalerPhone/build-m1-nmake`。依赖与许可见 [docs/M0_Licenses.md](docs/M0_Licenses.md)，MO2 打包见 [tools/build_release.py](tools/build_release.py)。

关于「可复现」：**打包组装**是确定性的——对同一份 DLL、ESP 与资产重复执行打包脚本，产出的 ZIP 字节完全一致，发布包正是这样校验的。这与**编译**可复现不是一回事：换一台机器从源码重新编译 DLL 不会得到相同字节，因为工具链会把绝对路径与构建时间写进产物。发布包里的 DLL 是实机测试过的那一份；重新编译的结果会不同，不能当作同一产物。

无需游戏的离线校验：

```powershell
python -B m1/verify_loader.py <ScalerPhone.dll> <空目录>
python -B tools/check_languages.py
python -B m1/build_records.py --verify-dual assets/records/phase-b
python -B tools/build_release.py --dry-check
node --test m1/ui/PhonePresentation.test.cjs m1/ui/PhoneView.test.cjs
```

## 问题反馈

请附上：游戏运行时与 SKSE 版本、模组版本、GTS／SizeMatter NG 版本及 **Targets** 中显示的后端、是否安装 OAR 与 SKSE Menu Framework、复现步骤，以及 `Documents/My Games/Skyrim Special Edition/SKSE/ScalerPhone.log`。

## 鸣谢

- **Bethesda Game Studios**：天际特别版／周年纪念版、Creation Kit、Papyrus。
- **ianpatt 与 SKSE 团队**：SKSE64。
- **Ryan-rsm-McKenzie 及贡献者**：CommonLibSSE-NG（MIT）。GTS 分支同样为 MIT。
- **Sermitse**：Giantess Mod / GTS Plugin（Apache-2.0），本模组通过其公开 V1 接口集成。
- **QTR-Modding**：SKSE Menu Framework（GPL-3.0；仅通过公开 API 使用，不随包分发）。
- **PrismaUI-SKSE**：Prisma UI 框架（必需运行时依赖，不随包分发）。
- **ersh1**：Open Animation Replacer（GPL-3.0；可选运行时依赖）。
- **Victor Zverovich**：{fmt}；**Gabi Melman**：spdlog；**MITSUNARI Shigeo**：xbyak；**Kristofer Berggren**：rapidcsv；**Jean-loup Gailly 与 Mark Adler**：zlib。
- **nifly / PyNifly** 作者：离线模型与动画制作工具链（仅构建期使用）。

完整许可原文随包放在 `Notices/`，并见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## AI 使用披露

本模组大量使用 AI 编码智能体开发。需求、产品设计、功能决策、集成方向与实机测试由作者负责；C++ 插件、Papyrus 脚本、HUD 前端、构建与验证工具链及文档主要由 AI 智能体在该方向下完成，作者审阅结果并依据实机表现驱动修复。完整说明见 [AI_DISCLOSURE.md](AI_DISCLOSURE.md)。

## 许可

本项目尚未确定授权协议。源码公开供查阅与协作，除 GitHub 服务条款允许的范围外，未授权再分发或复用。素材与依赖的授权情况见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
