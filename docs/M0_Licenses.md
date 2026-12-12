> Historical dependency worksheet; current terms are in [Third-party notices](../THIRD_PARTY_NOTICES.md).

# M0 依赖和素材许可

核对日期 2026-11-28。此表用于本地 M0 调查与复现。正式分发范围以实际采用的版本、文件及许可复核为准。

| 依赖或素材 | 本阶段来源与版本 | 使用及分发处理 |
|---|---|---|
| Skyrim / SKSE / Address Library | 本机 Skyrim SE 1.5.97、SKSE 2.0.20、SE Address Library v2 | 外置运行组件，由用户从各自发行渠道获取。本交付只包含版本、哈希和少量对照读数。 [SKSE 官方站](https://skse.silverlock.org/) · [SKSE 发行说明](https://github.com/ianpatt/skse64/blob/master/skse64_readme.txt) · [Address Library 作者页](https://www.nexusmods.com/skyrimspecialedition/mods/32444) |
| CommonLibSSE-NG-GTS | 本工作区 `x64-windows-static-md`，3.6.2。port pin `9d252878efe8e8e9f14f6a378f7f87a8dc7af0ce`，库 SHA-256 `5D7C289E604944BDF15CEBBFA09C8A78EE40F5084C7F98F28F9042CF3A5E1DF3` | MIT。M0 链接工作区已有的 Release 静态库，附版权及许可。正式运行时选择依据独立验证。 [锁定的源码](https://github.com/BingusEx/CommonLibSSE-NG-GTS/tree/9d252878efe8e8e9f14f6a378f7f87a8dc7af0ce) |
| 库传递依赖 | vcpkg 状态记录 fmt 12.1.0、spdlog 1.17.0、xbyak 7.28、rapidcsv 8.90 | fmt/spdlog 为 MIT 系列许可，rapidcsv BSD-3-Clause，xbyak 随原许可。版权文本取自当前已安装包。 |
| GTS | DIY 3.5.2.5 与基础 3.5.2.0，身份见 `game-files.json` | 本机源码 Apache-2.0，探针采用公开 V1 ABI 声明。GTS 继续作为可选单独安装组件。 [公开接口](https://github.com/Sermitse/GTS_Plugin/blob/main/src/API/External/GTSPluginAPI.hpp) · [源码许可](https://github.com/Sermitse/GTS_Plugin/blob/main/LICENSE) |
| SKSE Menu Framework | 本地实际 3.14.0.0，引用公共消费者 API 提交 `1dcb70179076aae4ab626f43c5baab2735ca5877`，ImGui 1.90.8 | 框架 GPL-3.0，消费者头 LGPL-2.1。探针通过公开导出动态接入，框架与其字体由测试环境供应。旧 2.x `.lib` SDK 属于另一套链接方案。 [框架许可证](https://github.com/QTR-Modding/SKSE-Menu-Framework-3/blob/master/LICENSE) · [消费者 API](https://github.com/QTR-Modding/SKSE-Menu-Framework-3-API/tree/1dcb70179076aae4ab626f43c5baab2735ca5877) |
| Prisma UI 及 Ultralight | 本地 1.4.1.0，公开头提交 `8594d7762a91635f40df9dde5bd4acd87fc71777` | 公开 API 头明确允许供 MOD 使用。框架采用自定义条款，改版公开分发需授权，Ultralight 有独立条款。由用户单独安装框架。探针的 HTML/CSS/JS 为本项目原创。 [Prisma 1.4.1 条款](https://github.com/PrismaUI-SKSE/framework/blob/1.4.1/LICENSE.md) · [公共头](https://github.com/PrismaUI-SKSE/framework/blob/8594d7762a91635f40df9dde5bd4acd87fc71777/src/PrismaUI_API.h) |
| OAR / Improved Camera / SmoothCam / Pandora | 活动版本见 P01，相机作者样例 V2 适用于 2.0.0.1829+ | 作为兼容对象。OAR 源码 GPL-3.0，Improved Camera 代码 MPL-2.0、公开接口样例 MIT。各自发行包及动画授权另行核对。 [OAR 许可](https://github.com/ersh1/OpenAnimationReplacer/blob/fdaed180f35b0e3ac85cd6c76bc6d33ffac3eab6/LICENSE) · [相机 API](https://github.com/TwistedModding/ImprovedCameraAPITest) |
| 参考图及剪影 | 用户提供的 `5.jpg`，见报告 SHA-256。剪影、机身、卡片由 CSS 绘制。 | 实图用于视觉对照，HUD 使用原创轮廓和运行时数据。 |
| 字体 | 测试实例使用自己的 MiSans 与中文 SWF。M0 HTML 选用系统字体回退。 | 产物没有附带字体。候选可分发字体 Noto Sans CJK SC 2.004，采用时随字体保留 OFL 1.1 文本。 [Noto Sans CJK 2.004](https://github.com/notofonts/noto-cjk/releases/tag/Sans2.004) · [OFL](https://github.com/notofonts/noto-cjk/blob/main/Sans/LICENSE) |
| 手机模型及动画 | 计划中的 Use Phone Animation 页面已隐藏，未见再分发授权。 | 后续采用原创简模、贴图和姿势，或选用许可可核验的素材。 [素材原页](https://www.nexusmods.com/skyrimspecialedition/mods/75941?tab=description) |
| xEdit 与 Caprica | 本机 SSEEdit 4.1.5f、本项目 Caprica 0.3.0 | 本阶段只读调查。xEdit 的记录描述用于解释 master 字段。 [xEdit 源码](https://github.com/TES5Edit/TES5Edit) · [Caprica](https://github.com/Orvid/Caprica) |

M5 候选为独立屏幕网格绑定本 MOD 所有的纹理和材质，只读同一显示状态，验证 D3D11 同设备资源、线程移交及释放。Prisma V1 没有公开输出 NIF 材质纹理的接口。 [D3D11 动态资源](https://learn.microsoft.com/en-us/windows/win32/direct3d11/how-to--use-dynamic-resources)

## 2026-12-02 补记（v0.6.9）

| 依赖或工具 | 许可或来源 | 用途及分发范围 |
|---|---|---|
| zlib 1.4 | zlib 许可，Jean-loup Gailly 和 Mark Adler 1995–2026 | 静态编入 `ScalerPhone.dll`，用于压缩记录的解码。完整包随附原版许可文本 `Notices/zlib.txt`。 [原文](../distribution/notices/zlib.txt) |
| nifly | GPL-3.0，本工作区 `work/ScalerPhone/nifly/LICENSE` | 离线构建 `tools/asset_pipeline/mesh/redesign` 的 NIF 生成器。发布包含手机 NIF 产物，生成器及 nifly 库仅用于开发。 |
| DirectXTex / `texconv.exe` | MIT | 离线压缩 4K BC7 贴图并生成 mip 链。工具由开发者自行获取。 [DirectXTex 许可证](https://github.com/microsoft/DirectXTex/blob/main/LICENSE) |
| NumPy / Pillow | NumPy 为 BSD-3-Clause，Pillow 为 HPND | `build_pbr_textures.py` 离线生成 4K 程序化材质。仅贴图产物随附加包交付。 [NumPy 许可证](https://github.com/numpy/numpy/blob/main/LICENSE.txt) · [Pillow 许可证](https://github.com/python-pillow/Pillow/blob/main/LICENSE) |
| Skyrim AE 1.6.1170 / SKSE 2.2.6 / AE Address Library | 各上游发行组件 | 由用户安装匹配版本，Address Library 文件为 `versionlib-1-6-1170-0.bin`。 [SKSE](https://skse.silverlock.org/) · [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444) |
| Community Shaders v1.6.0.0 TruePBR | 用户单独安装的可选渲染器 | 4K 附加包仅包含项目的程序化 DDS、两套手机 NIF 和 `Case.json`。 |
