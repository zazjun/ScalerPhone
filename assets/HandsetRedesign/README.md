# ScalerPhone v0.6.9 手机外观

标准 `Handset.nif` 与 `Handset1stPerson.nif` 各有 1,600 个三角形，机身与现代大屏整体采用 1.20× 比例。独立的 `ScalerPhoneScreen` 使用 `textures/ScalerPhone/Screen.dds`，中性灰白自发光 `(0.24, 0.24, 0.24)`、`specularStrength=0.0`、`sf1=0x80400000`、`sf2=0x00000001`。这是静态屏幕与 M5.4 GPU 动态上传共用的槽位。

标准与 PBR 版的两套 NIF 根节点均带有 `BSInvMarker`（`INV`）。`WEAP.WNAM` 加载 `Handset1stPerson.nif` 作为物品栏预览，使用 `rotX=1431`、`rotY=220`、`rotZ=3142`、`zoom=1.15`，使手机屏幕朝前、机身直立，略微偏转并后倾约 8°。`Handset.nif` 使用相同的 X、Y 和缩放，`rotZ=0` 用于补偿 `FitThirdPersonGrip` 的半圈旋转。调整只涉及预览标记，两个视角的持握几何与 ESP 原样使用。预览角度与构图待游戏内复核。

标准与 PBR 模型共用仓库内的 nifly 生成器。运行 `tools/asset_pipeline/mesh/redesign/build-redesign-mesh.cmd [构建目录]` 得到 `ScalerPhoneRedesignMesh.exe`。用 `<外观包输出目录>` 生成标准 NIF，另选附加包目录并追加 `--pbr` 可生成两套 PBR 覆盖 NIF。用 `--inspect <NIF...>` 只读显示资产信息，并核对上述两个文件名对应的 `INV` 参数。 [生成器源码](../../tools/asset_pipeline/mesh/redesign/BuildHandsetRedesign.cpp) · [构建命令](../../tools/asset_pipeline/mesh/redesign/build-redesign-mesh.cmd)

4K Community Shaders TruePBR 贴图由独立的 `tools/asset_pipeline/mesh/redesign/build_pbr_textures.py <附加包输出目录> --texconv <texconv.exe 路径>` 生成。输出三张 4096×4096 BC7 DDS（各 13 级 mip）及 `PBRNifPatcher/ScalerPhone/Case.json`，与上述两套 PBR NIF 共同组成独立覆盖层。正式发布目录只出标准完整包及其 SHA-256 清单。PBR 仅用于 `ScalerPhoneCase` 和 `ScalerPhoneCamera`，`ScalerPhoneScreen` 及其纹理路径沿用标准版。 [贴图生成器](../../tools/asset_pipeline/mesh/redesign/build_pbr_textures.py)

v0.6.7 的初次合并取自作者本人主导设计与开发的独立工程 `ScalerPhone_Handset_Redesign_v1.0`。该工程早期仅限本地合并与测试，属于阶段性开发约束，**已于 2026-12-08 由作者正式解除**：允许将作者有权分发的手机模型、贴图及设计成果用于 ScalerPhone 的公开发布。第三方内容仍遵循其原有授权条款。持握参考图仅供姿态对照。

### RC4 屏幕预览

`textures/ScalerPhone/ScreenPreview.png` 保留 RC3 的屏幕构图和图形，移除了需本地化的文字。M5 使用当前语言绘制这些文字，保留原材质和发光设置。`Screen.dds` 是同一渲染结果的英文静态回退。重新导出时，以 CTest 的 `RendererPreview/ScreenPreviewEnglish.bmp` 为输入，用 `tools/asset_pipeline/textures/build_textures.py` 的 `write_dds` 写入 512×1024 BGRA 和完整 11 mip。

RC5 从同一个预览渲染器导出英文和简体中文 BMP，分别编码为 `Screen.dds` 与 `Screen.zh-CN.dds`。中文覆盖包以 `textures/ScalerPhone/Screen.dds` 路径安装中文纹理，两套 NIF 使用同一个纹理路径。两张预览固定使用 9:00 AM。
