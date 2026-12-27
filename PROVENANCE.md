# 来源和范围

本仓库是小米平板 6S Pro（sheng）16 GB 的**固件图形菜单预览**，不是已完成的双系统移植。

| 输入 | 固定版本 | 用途 |
| --- | --- | --- |
| [UniXNU/uefi-sheng](https://github.com/UniXNU/uefi-sheng) | `f8cd5789f33614fabee0901fbb512b050efbaa58` | sheng SEC、内存、CPU、显示交接、按键与 BootShim |
| [UniXNU/UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) | `57c106525f340cb869d4f6f98501bc7a1fcbc054` | `dts/sheng.dts` 和 `scripts/build-uefi-sheng.sh` 构建契约 |
| [UniXNU/UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common) | `507be685956d29a7e0f256f44547b732618c5375` | 设备源映射锁定的 SM8550 DTS include |
| [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) | `8ba1bacd308cd8c9f370867ffa0f331450a854c4` | 未修改的界面绘制、布局逻辑与生成素材；不使用其硬件启动路径 |
| Project Mu | 固件 gitlink，详见 `source-lock.json` | EDK II 基础源码与构建工具 |

参考 UniXNU 核心 `24d4779e28a6536f18d42bdcb1ea5ce8f5a09009` 的 v4 固件运输检查方式；本项目使用单独的小型 v4 打包器并检验全部输入，不克隆或构建该核心。

`tests/fixtures/upstream/` 是上述固件固定版本的实际源码测试副本；`upstream-anchors.json` 使用按 LF 规范化的源码 SHA256，Windows 的 checkout 换行不会改变检查含义。
暂存时先验证全部锚点，再裁剪继承的 Components 段并生成明确的 DSC/FDF 模块名单。
唯一删除的非 Components 映射是未使用的 `UniXNULib`，避免为菜单预览获取完整核心包；保留内存代码需要的 `FdtLib`。
RuntimeDxe 使用局部 DebugLib/ReportStatusCodeLib Null 映射，避免日志库引入变量服务。
SPMI 采样头文件和采样/过滤/按键映射代码不改；仅移除控制台变量登记、ConnectController 及相应依赖。

新脚本为 BSD-2-Clause。固件副本保留各文件的 BSD-2-Clause-Patent、BSD-3-Clause 等 SPDX；固件上游完整 BSD 通知保存在 `LICENSES/uefi-sheng.txt`。
界面原文和素材的完整来源及字体 OFL 许可由 `preview/ORIGIN.toml`、`preview/LICENSE` 和 `preview/LICENSES/` 保留。
构建清单也附带本地许可证通知，以随镜像保存来源信息。

触控扩展从固定 `ShengNovatekTouch` 提交 `3a7a0be1334fbebaea5081400e2d5481de4a26b4` 导入纯协议和核心源码；原始 Apache-2.0 `LICENSE` 与 `NOTICE` 保留在 `preview/touch/upstream/`，精确来源及文件哈希见 `preview/touch/ORIGIN.toml`，并写入镜像清单。
控制器固件输入单独来自固定设备源码中的 `firmware/novatek/novatek_nt36532_n81a_fw_csot.bin`，245760 字节 / SHA256 `750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59`。该二进制不作为本仓库源文件提交；构建在 `.build/` 生成确定性头文件，暂存前重新生成并逐字节比对。
触控仅链接进现有最后一个 DXE：模块白名单仍为 SEC 加 11 个 DXE，原始绘图代码及其哈希不改，没有新增文件系统、变量、外部镜像或联网模块。
按键硬件基线 `80b9914` / CI run `52108030699` 已由用户确认。GPIO 触控镜像 `ee9fd37` 虽通过 C/AArch64 CI，用户实机结果为 `Touch Failed 4/0 (-110)`，不能记为触控成功。

新 SE-DMA 候选以核心 `24d4779e28a6536f18d42bdcb1ea5ce8f5a09009` 实际 `drivers/QcomGeniSpi` gitlink `d73c35bae52f2404477c352239920ca5df8fba01` 为依据；同核心 `components.toml` 的 `eac47baefe6a5d2368a70351e6ad1b6361bedbe2` 是较旧目录值，不用于本候选。
目标 `57c1065:package/SmmuBypass.h` 与 d73 的原始源码/许可证保存在 `preview/touch/dma-source/`；`preview/touch/DMA_ORIGIN.toml` 单独记录新输入，原有 12 个触控输入哈希保持不变。
编译的 `ShengTouchDma*` 是经过修改的严格 DMA 端口，原始 `GeniSpi.c` 仅作来源参考。构建清单分别记录原始输入与修改后编译文件的哈希，并附带 d73、目标与 Apache 许可证通知。
暂存仅在固定 MemoryMapLib 中补充四个 GCC 4 KiB 设备页，原有 78 个区域与动态内存逻辑不改；容量头和 ARM 表零终止消费代码也纳入固定锚点。已有 ARM CacheMaintenanceLib 映射保留，无安全库替换或新增 DXE。
DMA 触控与重绘版 `d064537` 已通过 CI run `52116386269`，用户确认临时菜单“触摸可用，画面稳定”，音量/电源按键正常。CI 清单保留构建时的硬件状态，实机观察单独记录；独立 Linux 联网诊断尚未完成上机测试。

Actions 的 checkout 与 upload-artifact 均使用经官方公开 Git ref 验证的完整 commit SHA；没有 release、凭据、账户或设备自动化。
