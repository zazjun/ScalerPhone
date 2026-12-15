# ScalerPhone 变更记录

## v1.0.2 (test candidate)

- Fixed undersized mouse-wheel steps in Delayed mode with GTS when the actor was still moving toward the previous target. The pause and resume timing is unchanged.
- Persist settings through direct INI file I/O and verify the final file before reporting success.
- Add configuration load and save diagnostics. Tested with standard Data and isolated MO2 virtual filesystem paths; in-game restart verification remains pending.
- Align the Size Scaler HUD and dynamic handset display with the v1.0.2 test candidate.

## v1.0.1 · 2026-12-13

- Fixed plugin loading with SKSE 2.2.8 on Steam Skyrim AE 1.6.1170, which could leave both the HUD and settings menu unavailable.
- Added a separate startup log for early plugin rejections.
- Updated the Size Scaler title on the HUD and live handset screen to 1.0.1.

## v1.0.0 · 2026-12-13

- Handheld character size control with a live handset screen and linked HUD, with GTS integration or standalone SetScale.
- Final first-person left/right grip, draw and sheath, walking, running, turning and sprinting. Left-hand hold and transfers use the relevant branches for right-hand sword, dagger, war axe, mace, staff or spell.
- Natural right-hand draw and sheath motion retained. Left-hand draw order follows the opposite-hand weapon motion without shifting its tracks. Dagger equipment type, FormIDs and save/configuration formats are unchanged.
- Restored the approved screen and HUD without an RC label. The app keeps the name Size Scaler 1.0.0.
- One package targets Steam SE 1.5.97 and AE 1.6.1170. The English Full includes only the required runtime, LICENSE and NOTICE; the optional Chinese overlay changes the ESP and static screen only.

## v1.0.0 RC5 · 2026-12-09

**新增（Added）**
- HUD 与实体动态屏可同步切换 12／24 小时制，默认 12 小时制。中文覆盖层同时提供中文 ESP 与中文静态屏；设置界面语言仍可独立选择。

**改进（Improved）**
- 游戏内设置入口改为 **Scaler Phone**。四个设置分页和目标页统一为暖金色，布局随窗口宽度调整。更新中英文标签与提示，保留目标诊断、设置即时生效及原有保存方式。
- 快捷键按字母、数字、功能键、方向与其他键分组排序；下拉框打开时定位到当前选项。默认重置键在菜单中显示为 `/`，实际按键不变。

**修复（Fixed）**
- 移除保存成功提示中不能稳定显示的符号。
- 手机收起时实体屏保留最后一帧，HUD 和缩放立即关闭；刷新纹理资源时保留原图备份及最后有效画面。

**变更（Changed）**
- 手机恢复匕首记录类型，左右手第一人称 OAR 使用匕首握姿。静态和动态初始化预览沿用同一构图，固定显示 9:00 AM。

作者已在游戏中验收本候选完整构建；SE／AE 逐项验收未签核。本记录不代表正式发布。

## v1.0.0 RC4 · 2026-12-09

- 实体屏幕在同一部手机的渲染资源刷新时保留原图备份，并用本次会话的上一张有效帧衔接新纹理。
- 收起期间保持实体屏当前画面，HUD 与缩放输入仍立即关闭。ESC／失焦期间使用暂停画面，恢复时重新确认 HUD 布局。
- 初始化预览沿用原图的配色、剪影和构图，文字支持当前语言及词库回退。默认静态 DDS 使用英文。
- SE 1.5.97／AE 1.6.1170 游戏内验证为 **NOT TESTED**。单手空魔法姿态待稳定复现。

## Development snapshot · 2026-12-08

首个正式版本，功能集合以 **v1.0.0 RC1** 为准。RC2／RC3 是在 RC1 之上的单功能修复，除此之外安装包内容与 RC1 逐字节相同。

- **功能（沿用 RC1）。** 单手 Staff 手机、手机 HUD、第一人称左右手自定义持机动画（OAR 可选）、远程只读射线目标探测、手动绑定与兜底解析、目标记忆、体型缩放与两种重置、设置即时应用与延迟落盘、GTS／原生双后端、中英双语 ESP 与 264 键语言库。
- **RC1 → RC3 的唯一差异：远程目标探测／手位攻击拦截修复。** 仅 `SKSE/Plugins/ScalerPhone.dll` 与 `ScalerPhone.pdb` 两个文件改变，其余 38 个包内条目与 RC1 逐字节相同（由逐条哈希比对确认）。对应 M1 用例由 182 项增至 187 项。
- **第三人称自定义动画保持暂停。** 正式包不含任何第三人称 OAR 目录或行为遮罩，打包校验会拦截；第三人称回退原版法杖动画，核心功能完整。
- **发布包文档修正。** 此前 RC 包的 `README.md` 实际是内部 M8.1 回归报告（含内部执行记录与本地路径），现已替换为面向玩家的说明；移除过期的 `M8.1_User_Acceptance_Guide.md`；`Notices/HandsetRedesign.md` 去除内网路径；新增 `THIRD_PARTY_NOTICES.md` 与 `AI_DISCLOSURE.md`。**未改动任何 DLL、ESP、脚本、模型、动画或贴图。**
- **发布包结构调整。** 主包改为默认提供英文插件 `ScalerPhone.esp`；中文插件作为独立覆盖层 `Size_Scaler_Smartphone_v1.0.0_Chinese_ESP.zip` 发布，无需改名替换。PDB 从玩家主包移出，单独放入 `Size_Scaler_Smartphone_v1.0.0_DebugSymbols.zip`；构建阶段仍强制校验 DLL 与 PDB 的 RSDS GUID/Age 配对。三份产物的 ESP 字节与 RC3 完全一致，仅位置与命名改变。
- **离线验证（本轮实测）。** CTest 5/5、M1 单测 187/187、加载器导出 19/19、语言库 264/264 ×2、Node HUD 2/2、双语 ESP 校验、出包预检 40 项、版本门禁、SE 1.5.97 静态运行时审计均 **PASS**；打包流程可复现，重建包与 RC3 逐字节一致。
- **AE 1.6.1170 静态审计本轮未复跑**，本机缺少对应 Address Library 与可执行文件，标记为 **BLOCKED**，结论沿用历史记录。
- **实机状态。** 核心流程已由作者在实机游玩中确认可用；逐项的 SE 1.5.97／AE 1.6.1170 验收矩阵仍为 **NOT TESTED**。

## v1.0.0-RC

- **Staff 手机。** 左右手均可单手装备，另一只手可用武器、盾牌或法术。手机能量不限，使用时不消耗魔法值、充能或耐力，也不提供技能 XP。保留 `ScalerPhone.esp`、手机 FormID `0x01000800`、既有 co-save 和 INI 配置版本 2，支持从 v0.6.x 升级。
- **远程绑定。** HUD 打开时，手机手的攻击／使用输入跟随游戏键位，触发 SKSE 原生即时只读 raycast。绑定静默、非敌对、无 `OnHit`，未命中保留旧目标。HUD 关闭时继续拦截手机的原版 Staff 攻击。
- **动画。** 第一人称收敛到 Staff 的左右手待机、行走与跑步，修复左手 `DW_ShieldAdjustment.hkx` 混合层造成的握姿偏移。安装 OAR 时启用自定义 1P 动作。无 OAR 的 1P 和所有 3P 使用原版 Staff 动画，手机功能完整。自定义 3P 暂停分发，`ScalerPhone_Handheld_AnimationPack_v1.0` 保留归档。
- **发布与验收。** Full RC 使用已验证的 Staff 双 ESP 与 1P OAR 资源。正式集成构建和最终发布包校验待执行。Skyrim SE 1.5.97 与 AE 1.6.1170 游戏内实测均为 **NOT TESTED**。

## Release-v0.6.12 · Audit Fix Release

- **P1-01、P1-02。** 接受重置时清除较早的滚轮与长按动作，保留后续输入及已排队的步长切换和解绑。Co-save 独立恢复 `TARG`、`ORIG` 与 `GRNT`，单条损坏记录不会抹掉其余有效数据。
- **P1-03、P1-04。** 原生与 GTS 自然重置等待预放置角色的 ACHR 索引并复核可信基准，拒绝把未经验证的外部 `SetScale` 当作自然值。基准 1.00× 重置继续可用。通过版本及指纹核验的 GTS 3.5.5.0 使用整体倍率上限，未知兼容 DIY 构建沿用保守上限与目标读回校验。
- **P2-01、P2-02、P2-03、P2-04。** 修复绑定目标临时卸载与确认删除的处理。首次装备授权在低帧率下复核当前手槽，过滤过期装备事件。授能计时器区分等待 DataLoaded 与初始化永久失败，隔离读档世代。两个方向均不可执行时，滚轮交还原版镜头并撤销过期滚轮输入。
- **P2-05。** 动态屏保留可安全恢复的纹理备份，在渲染目标恢复可用后还原各级 mip，并在资源身份变化或设备移除后丢弃失效备份。
- **P2-06。** v0.6.11 → v0.6.12 热修包包含最新版使用指南。发布与只读校验均虚拟叠加旧 Full 和 Hotfix，逐文件比较新版 Full，仅豁免热修专用说明和校验清单，并拒绝玩家 INI。
- **动态 FormID 原生写入冲突保护。** 以 Actor 实例身份隔离冲突标记与缩放观测，复用 FormID 的新对象可独立判定。
- **验收。** 审计阶段既有 CTest 记录为 5/5（M1 175/175）。v0.6.12 正式集成、产物及发布校验待运行。Skyrim SE 1.5.97 / AE 1.6.1170 游戏内实测均为 **NOT TESTED**。

## Release-v0.6.11 · M8.1 · 2026-12-07

- **体型上下限语义与 0 值禁用。** 「最小体型 / 最大体型」更名为「体型下限 / Lower Size Limit」（新默认 `0.10`）与「体型上限 / Upper Size Limit」（新默认 `100.00`），悬浮说明补充「设为 0 时不启用此限制。」／`Set to 0 to disable this limit.`。两项可独立设为 `0` 禁用，并与原生 `SetScale` 10× 引擎安全范围彻底分离；仍严格保留 GTS 个人上限与后端/引擎安全保护，绝不向后端写入 `0` 倍体型。升级保留老配置已存上限。
- **重置解耦与越界单向调整。** 重置体型（自然初始体型与「基准 1.00× / Base 1.00×」）在全链路解除手机自定义上下限及仅女性增大限制，继续遵守 GTS 个人上限与后端安全范围。角色低于下限或高于上限时改为方向性单向步长调整（不瞬间跳变至边界），修改上下限不主动改变角色体型；HUD 与实体屏独立显示 GROW/SHRINK 可用状态并抑制禁用方向反馈。
- **手机获取与首次装备授能。** 移除首次进游/读档自动发放手机机制（手机由玩家主动获取，不删除旧档已有手机）；**Size Scaler** 特殊能力改为仅在玩家首次实际成功单手装备手机（经真实槽位读回核验）时每档一次性授予，`GRNT` v3 兼容读取旧版 v1/v2 记录。
- **设置即时应用、延迟落盘与界面优化。** 合法编辑提交后立即通过安全游戏线程按字段应用（不逐项写盘、不无故重建动态屏或取消无关缩放任务）；自动保存开启时仅在关闭菜单时一次写入 INI，关闭时仅在当前会话生效；跨分页顶部新增常驻「保存设置 / Save Settings」按钮，仅验证写盘成功后显示绿色「设置已保存 √」。缩放分页重构为「缩放设置」（含「缩放参数」「缩放设置」分类），违规/冲突/保存失败提示精简为「修改无效 / 修改违规 / 快捷键已被占用 / 保存失败」（详细诊断保留在日志），官方中英文外置语言文件更新至 **263 键**（新增 `menu_step_large` 保持 `1.00×` 步长文案）。
- **验证。** `v0.6.11` 生产构建、CTest 5/5（M1 150/150）、加载器 19 项、Node HUD 2/2、语言校验 263/263、双 ESP、DLL/PDB RSDS 配对（Age 79）、版本门禁、隔离 USVFS（151/151）及 SE/AE 静态审计均 **PASS（离线）**，4 个 MagicMenu CTD 保护文件保持字节级不变。SE 1.5.97 / AE 1.6.1170 游戏内实机验收为 **NOT TESTED**。M8.1 回归报告 · M8.1 实机验收指南

## Release-v0.6.10 · M8 · 2026-12-06

- **设置和迁移。** Data 根提供只读 `ScalerPhone.defaults.ini`，可写用户 INI 位于 MO2 Overwrite 的 `SKSE/Plugins/ScalerPhone/ScalerPhone.ini`。迁移旧路径、数字语言及旧配置中省略的 0.01×／Smooth。编辑提交统一校验，冲突即时回退，覆盖隐含 F6 和方向键开关。写盘先暂存并验证再替换。
- **新配置默认值。** 英文、公制、延迟、最小 0.10×，仍允许配置 0.01× 等安全值。速率标签统一为「体型变化速率（倍/秒）」／`Size Change Rate (×/s)`。
- **语言和单位。** 开放 UTF-8 INI 语言目录，官方中英文各 262 键，第三方自动发现，缺键回退英文。设置、通知、HUD 与 DirectWrite 走同一文本键库。HUD 与实体屏都支持公制／英制估算身高，共用 26 组测试向量。
- **手机和特殊能力。** 初始手机继续按已有渠道取得。首次获得手机解锁能力，旧档一次迁移，`GRNT` v2 按存档隔离。手机 Value 1999、Weight 1、Damage 0、EitherHand。分发中文 `ScalerPhone.esp` 和可同名替换的英文 `ScalerPhone.espENG`。
- **装备安全。** Case B 原生互斥保持生效，双持未开放。双装备阻断包括免装备快捷键，明确识别旧手后才尝试卸装，带 250 ms 冷却与读回；装备事件撤销输入许可，清理会话门控并使双装备屏幕请求失效。
- **显式重置。** GTS 目标漂移恢复、有界写前复读、连续四个停滞 tick 停写并本地化提示。重置后 GTS 独立运行。保留无 GTS、强制原生、API 不兼容回退和非人形原生分支。
- **验证。** Phase H 生产构建、CTest 5/5、加载器 19 项、Node、双语 ESP、语言、PDB 配对、静态审计和出包 dry-check 均 **PASS（离线）**。v0.6.10 在 SE 1.5.97／AE 1.6.1170 的游戏内行为和正式 DLL 初始化均为 **NOT TESTED**。回归报告 · 玩家验收指南

## Release-v0.6.9.1 · MagicMenu CTD 热修

- HUD 关闭时的动态屏暂停路径曾在打开 MagicMenu 时进入不安全的 `RenderManagerLock`。热修移除该锁，经 `Main::Draw` 的有保护单消费者执行 D3D11 安装、更新及复原。生产者发布带代际的状态，过期帧安全丢弃，静态纹理仍可回退。
- **PASS（实机，用户确认）**仅记于 v0.6.9.1 的 MagicMenu CTD 修复。M8 对该路径的游戏内复测另行记录。崩溃调查
