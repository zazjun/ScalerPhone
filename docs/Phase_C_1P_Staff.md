> Historical design only. See [current first-person coverage](First_Person.md).

# ScalerPhone v1.0 第一人称 Staff 动画

Phase B 的两个语言版本均把 `ScalerPhone.esp` 的 WEAP `0x000800` 定义为 `EitherHand`、`kStaff`（DNAM 类型 8），并保留 `WNAM` 第一人称模型。Phase C 的 Data 根是 `assets/animations/1p_staff`。其中两个 OAR 子模组各按对应手位匹配玩家装备，第三人称沿用原版 Staff 动画。

## 原版行为图与替换叶

源为你自己游戏目录中的 `Data/Skyrim - Animations.bsa`（可用环境变量 `SCALER_ANIMATIONS_BSA` 指定）里的 `meshes/actors/character/_1stperson/`。在原版和本机 Pandora 输出中，`0_master.hkx` 的手位选择器都在索引 8 进入 Staff 路由。左右待机由 `LHStaff_BoneSwitchGen` 和 `RHStaff_BoneSwitchGen` 取同侧 Staff 轨，另一只手继续通过原图求姿态。

| 1P 子模组 | 原版叶 | 帧数 | 时长（秒） |
| --- | --- | ---: | ---: |
| `1P_Right_Staff` | `staffright_idle.hkx` | 121 | 4.000000000 |
| | `staffmagicright_1stp_walk.hkx` | 351 | 11.666666985 |
| | `staffmagicright_1stp_run.hkx` | 251 | 8.333333015 |
| `1P_Left_Staff` | `staff_idle.hkx` | 121 | 4.000000000 |
| | `staffmagic_1stp_walk.hkx` | 351 | 11.666666985 |
| | `staffmagic_1stp_run.hkx` | 251 | 8.333333015 |

`magicbehavior.hkx` 中的 `MRh_Ready_MSG[8]` 和 `MLh_Ready_MSG[8]` 复用各自的 Staff idle。移动时，`StaffMagicRight_1stP_Direction_Blend` 和 `StaffMagic_1stP_UpperBodyLHandBlend` 按 `SpeedDamped` 取表中的走跑叶，慢走和普通走共用同一文件。左手单持走 Staff 手位分支。右手配法术时，由 `MagicReadyLocomotion_1stP_Staff_BoneSwitch` 叠加左手 Staff 走跑姿态。右手配近战时，原图保留右手近战层，Staff 根部仍从左手 `staff_idle.hkx` 取 Staff 姿态。上述路由是行为图的静态解析。

`staffmagic_walkarm.hkx` 存在于 BSA，原版 1P 行为图无该叶引用。`staffmagic_runarm.hkx` 进入 `1HM_Weap_SprintForward_MSG[0]` 的 `i1stPerson=0` 分支。`i1stPerson=1` 的相应左手冲刺分支引用已有的 `staffmagic_1stp_run.hkx`。Staff 拔出、挥击和瞄准施法使用其他叶，例如 `staffright_equip.hkx`、`stfmagicright_readyloop.hkx` 和 `stfmagic_readyloop.hkx`，这些动作继续走原版。

## 左手翻背

旧匕首动画 `SP-1P-L-Idle-DW1HM1HMIDLE` 的左手关节和 `Shield` 已按 WNAM 模型计算。第 136 帧在直接 HKX 前向运动学中，屏幕法线与朝相机方向的点积约为 +1.0000，手机顶沿与相机上方向的点积为 +0.9980。实际行为图在左手匕首分支运行 `DualWieldShieldBone_BoneSwitchGen`。该节点绑定 `ShieldOnly`，覆盖轨来自 `DW_ShieldAdjustment.hkx`，其唯一骨骼绑定是索引 42。将该轨代入同一帧，屏幕点积变为 −0.9077，顶部点积仍为 +0.9955。代入结果复现了用户报告的翻背且顶部朝上的特征。相对归档 `Shield` 姿态的角差约 159.7°，轴接近手机局部 Y。

`Handset1stPerson.nif` 的根节点和三块网格的局部矩阵均为单位阵，玻璃仍位于模型 +Z 面。两份几何之间的烘焙变换是 `C = T(0, 1.50, −0.35) · Rz(180°)`，所以 3P 几何的上方 −Y 转成 WNAM 几何的上方 +Y，屏幕法线 +Z 保留。原版 HKX 和 XPMSSE NIF 的 `SHIELD`、`WEAPON` 都匹配各自的左右掌挂点。两者在各自掌坐标中的静止旋转相差约 180° Rz，+Z 均映射到掌局部 −Y。XPMSSE 的 CME/Pre 包装链静止矩阵为单位阵。

切换到 Staff 后，左手非施法根分支由 `LHStaffOnly` 的 `Staff_Idle` 提供轨道。写入本分支的 `Shield` 采用 `W = wrapper⁻¹ · grip⁻¹ · C⁻¹`。对每帧，设 `H` 为左掌世界矩阵，挂上 WNAM 后 `H · wrapper · W · C = H · grip⁻¹`，把手机保持在同一校准掌位和朝向。左手 `Shield` 平移为 `(0.355397, −3.032702, 8.842080)`，旋转四元数 XYZW 为 `(0.579767, −0.407092, 0.405768, 0.577493)`。右手直接复用归档 r11 右手拟合和 `Weapon` 求解。左手拇指三节的方位角和仰角微调分别为 `(−2°, 0°)`、`(0°, +2°)`、`(0°, +4°)`，其余四指沿用归档的左手拟合。

## 重建与回读

`tools/asset_pipeline/animation/build_1p_staff_anims.py` 以只读方式加载动画归档的 r11 拟合及原版 BSA。它把每条 Staff 原片按原始帧数和时长取样，以 SE64 interleaved HKX 输出。左右各授权 21 条旋转轨，只有对应的 `Weapon` 或 `Shield` 允许平移。回读验证两条相机轨、对侧及其他受保护旋转和平移，核对全部缩放和绑定、浮点轨、注释及 root motion。左拇指按归档记录的 1P 手部 NIF 原始蒙皮逐帧测量。723 个左手帧中，拇指顶点进入 case、拇指穿越玻璃、指尖与 case 三角重叠的计数均为零，指尖到 case 的最小距离为 0.302625 模型单位。

在 ScalerPhone 源码目录执行以下命令。去掉 `-- --verify-only` 会重新生成并逐片验证，再发布到 Phase C 目录。

```powershell
& blender -b --factory-startup --python-exit-code 5 --python tools/asset_pipeline/animation/build_1p_staff_anims.py -- --verify-only
```

OAR 根路径为 `meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone/`。子模组优先级为右 100、左 101。条件为 `IsForm(Skyrim.esm | 14)` 与 `IsEquipped(ScalerPhone.esp | 800, Left hand)`，`Left hand` 在右手为 `false`、左手为 `true`。全部三个配置均通过 UTF-8 JSON 和路径校验。

实机 OAR 命中、运行时混合权重、装备实例挂点、肉眼朝向与手指间隙为 **NOT TESTED**。本机 MO2 配置仍启用旧实验包，Phase C 目录可单独用于后续发布验证。
