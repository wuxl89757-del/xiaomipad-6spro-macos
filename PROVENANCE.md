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

Actions 的 checkout 与 upload-artifact 均使用经官方公开 Git ref 验证的完整 commit SHA；没有 release、凭据、账户或设备自动化。
