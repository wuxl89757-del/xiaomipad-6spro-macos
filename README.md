# 小米平板 6S Pro 图形选择器预览

这是 **sheng / Snapdragon 8 Gen 2 / 16 GB 的固件菜单预览**，尚未完成 Android/macOS 双系统启动支持。
菜单借用 OnePlus Pad 2 Pro 项目的中英双语界面，在 sheng 原有 UEFI 显示和按键基础上运行。
选择 Android 或 macOS 只显示预览提示，不启动系统。菜单不安装系统、不访问存储、不改变槽位、不写 NVRAM。

已验证的按键基线为源码 `80b9914` / CI run `52108030699`：用户确认中英界面显示和音量/电源按键操作成功。
首版 GPIO 触控镜像 `ee9fd37` 已通过主机/C/AArch64 CI，但用户实机观察为 `Touch Failed 4/0 (-110)`，触控未工作，按键正常。
严格 GENI SE-DMA 与重绘版 `d064537` 已通过 [CI run 52116386269](https://github.com/wuxl89757-del/xiaomipad-6spro-macos/actions/runs/52116386269)；用户实机确认“触摸可用，画面稳定”，并确认音量/电源按键正常。这项结果限于临时菜单预览，尚未完成 Android/macOS 系统启动测试。
联网属于独立的 [RAM Linux 诊断环境](installer-diag/README.md)。直接启动该诊断镜像时，ABL 曾返回 `Load Error`。随后加入的 [EFI Linux 诊断桥](linux-launch/README.md) 已在 sheng 16 GB 上通过 `L6` 的主线设备树保留区复查。当前实机停在 `L7`，标准 UEFI `LoadImage` 返回 `EFI_ACCESS_DENIED`。

固件使用 sheng 的内存保留、CPU/GIC、ABL 帧缓冲交接和 SPMI 按键代码。
独立构建配置只保留 SEC、DXE Core、PCD、RuntimeDxe、CpuDxe、ArmGicDxe、时钟、DevicePath、SimpleFb、按键输入和最后运行的预览驱动。
按键驱动的控制台变量注册被移除；界面直接查找 SimpleTextInput。BDS、变量驱动、文件系统、分区、UFS、USB 存储、RAMdisk、DarwinBoot 和系统加载器均不进入此预览。

## GitHub Actions 构建

在仓库的 **Actions → Build sheng picker preview → Run workflow** 启动；推送 `main` 且改动预览源码、测试、脚本、固定输入或此工作流也会启动。
单独修改根目录说明文档或 `installer-diag/` 不会重建此固件。
无需 secrets，工作流只有 `contents: read` 权限，不自动发布 Release。
Ubuntu 24.04 上使用系统 Python 3.12 和明确指定的 LLVM/Clang/LLD 18；不依赖 runner 默认的 Swift 工具链。

构建前先运行主机检查，然后抓取 [source-lock.json](source-lock.json) 锁定的 sheng 固件、设备 DTS、SM8550 DTS 和固件 gitlink 指定的 Project Mu 源码。
不会抓取或构建 macOS/XNU，也不包含 Apple 二进制或 OnePlus 的硬件固件。
所有裁剪、按键修改和 GCC 映射补充只发生在 `.build/preview/` 的独立副本；原有板级内存区域、显示、CPU 代码和安全库映射保留。
安全构建标志沿用 sheng 契约；此预览没有加载外部镜像的路径。

触控沿用目标 NT36532E 的纯协议/核心及固件身份，DMA 候选源于历史核心实际 gitlink 指定的 QcomGeniSpi `d73c35ba`，不是目录中较旧的 `eac47bae`。
构建只新增 `0x00100000`、`0x00118000`、`0x00123000`、`0x00152000` 四个 4 KiB GCC `NS_DEVICE` MMIO 页；QUP/TLMM/SMMU 原有映射不扩大。
固定描述符由 78 个变为 82 个，仍在 128 项容量内；暂存检查保留 ARM 表的零终止项和动态表上限保护。
DMA 候选在应用 TPL 使用独立连续物理页、已有 ARM CacheMaintenanceLib 与目标 SmmuBypass 规划；不增加 GIC/FIFO/PIO/变量或存储模块，失败时保留按键操作。
控制器固件来自固定设备提交的 `firmware/novatek/novatek_nt36532_n81a_fw_csot.bin`，长度 245760 字节，SHA256 为 `750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59`。
它只在 CI/本地构建的 `.build/` 下生成 C 头文件，再复制到暂存固件；生成文件不进入公开源码。
基础检查先于 fetch；fetch 后必须再运行真实固件协议/C 编译测试和生成头一致性暂存测试，随后才编译固件。

成功构建的 `sheng-picker-preview-16gb` artifact 包含：

- `sheng-picker-preview-16gb.img`：Android boot header v4，空 ramdisk。
- `SHENG_EFI.fd`：基址 `0xA7100000`，长度 `0x300000`。
- `manifest.json`、`SHA256SUMS` 和各阶段日志。

打包程序会重新检查写出的镜像，与 BootShim、FD、DTB 逐字节比对，并拒绝额外内容、错误头部或非零填充。
DTB 的 `/reserved-memory/splash_region` 必须为 `label=cont_splash_region`、`reg=<0 0xb8000000 0 0x2b00000>`。
镜像上限取实际 boot 分区的 **201326592 字节**。失败的构建可能只有日志，不代表已产生可测试镜像。

## 本地检查和构建

```bash
python3 -m unittest discover -s tests -v
python3 preview/tests/run_host_tests.py --require-compiler
# 已有固定设备固件时，执行与 CI 相同的 fetch 后门禁：
python3 preview/tests/run_host_tests.py --firmware /path/to/novatek_nt36532_n81a_fw_csot.bin --require-compiler --require-firmware
SHENG_TOUCH_FIRMWARE=/path/to/novatek_nt36532_n81a_fw_csot.bin python3 -m unittest discover -s tests -p test_touch_staging.py -v
# Ubuntu 24.04，安装工作流所列依赖并启用 Python venv 后：
bash scripts/build-preview.sh
```

构建目录须没有空格。重复构建请使用新的 `BUILD_ROOT`，例如 `BUILD_ROOT="$PWD/.build/run2" bash scripts/build-preview.sh`。
构建脚本不执行任何 fastboot、刷写、切槽或设备操作。临时启动仍需先核对真实设备、镜像 SHA256 和恢复方式。
CI 编译成功只证明此源码可以构建；屏幕、按键和返回 Android 的结果需要独立的 sheng 实机记录。
触控初始化阶段、启动耗时、帧吞吐和坐标角点也需要记录；构建清单对新镜像仍标记 `hardware_tested=false`。

## 来源与许可

完整来源、锁定版本、改动范围和许可证见 [PROVENANCE.md](PROVENANCE.md)。
界面来源和字体许可见 [preview/ORIGIN.toml](preview/ORIGIN.toml) 与 [preview/LICENSES](preview/LICENSES)。
新构建脚本使用 BSD-2-Clause；导入源码按其原有 SPDX 与许可证分发。
