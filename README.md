# 小米平板 6S Pro 图形选择器预览

这是 **sheng / Snapdragon 8 Gen 2 / 16 GB 的固件菜单预览**，尚未完成 Android/macOS 双系统启动支持。
菜单借用 OnePlus Pad 2 Pro 项目的中英双语界面，在 sheng 原有 UEFI 显示和按键基础上运行。
选择 Android 或 macOS 只显示预览提示，不启动系统。菜单不安装系统、不访问存储、不改变槽位、不写 NVRAM。

固件使用 sheng 的内存保留、CPU/GIC、ABL 帧缓冲交接和 SPMI 按键代码。
独立构建配置只保留 SEC、DXE Core、PCD、RuntimeDxe、CpuDxe、ArmGicDxe、时钟、DevicePath、SimpleFb、按键输入和最后运行的预览驱动。
按键驱动的控制台变量注册被移除；界面直接查找 SimpleTextInput。BDS、变量驱动、文件系统、分区、UFS、USB 存储、RAMdisk、DarwinBoot 和系统加载器均不进入此预览。

## GitHub Actions 构建

在仓库的 **Actions → Build sheng picker preview → Run workflow** 启动；推送 `main` 也会启动。
无需 secrets，工作流只有 `contents: read` 权限，不自动发布 Release。
Ubuntu 24.04 上使用系统 Python 3.12 和明确指定的 LLVM/Clang/LLD 18；不依赖 runner 默认的 Swift 工具链。

构建前先运行主机检查，然后抓取 [source-lock.json](source-lock.json) 锁定的 sheng 固件、设备 DTS、SM8550 DTS 和固件 gitlink 指定的 Project Mu 源码。
不会抓取或构建 macOS/XNU，也不包含 Apple 二进制或 OnePlus 的硬件固件。
所有裁剪和按键修改只发生在 `.build/preview/` 的独立副本；上游内存、显示、CPU 代码和安全库映射保持原样。
安全构建标志沿用 sheng 契约；此预览没有加载外部镜像的路径。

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
# Ubuntu 24.04，安装工作流所列依赖并启用 Python venv 后：
bash scripts/build-preview.sh
```

构建目录须没有空格。重复构建请使用新的 `BUILD_ROOT`，例如 `BUILD_ROOT="$PWD/.build/run2" bash scripts/build-preview.sh`。
构建脚本不执行任何 fastboot、刷写、切槽或设备操作。临时启动仍需先核对真实设备、镜像 SHA256 和恢复方式。
CI 编译成功只证明此源码可以构建；屏幕、按键和返回 Android 的结果需要独立的 sheng 实机记录。

## 来源与许可

完整来源、锁定版本、改动范围和许可证见 [PROVENANCE.md](PROVENANCE.md)。
界面来源和字体许可见 [preview/ORIGIN.toml](preview/ORIGIN.toml) 与 [preview/LICENSES](preview/LICENSES)。
新构建脚本使用 BSD-2-Clause；导入源码按其原有 SPDX 与许可证分发。
