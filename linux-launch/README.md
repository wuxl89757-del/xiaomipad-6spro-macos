# sheng EFI Linux 诊断桥

这是独立的、自动启动固定 RAM Linux 诊断镜像的候选构建。它复用已验证的 Linux 输入和曾成功显示菜单的 UEFI v4 外层，不重新编译 Linux，也不初始化现有菜单、Novatek、GENI/DMA 或输入轮询。

原始 Linux 诊断镜像的直接 v0 临时启动曾被 ABL 以 `Load Error` 拒绝。固定输入是源码 `5732bcc` 的 `sheng-ram-diag-16gb-candidate`，artifact `17983087764`。[原始诊断构建](https://github.com/wuxl89757-del/xiaomipad-6spro-macos/actions/runs/52124476317)

桥接提交 `2f67478` 已通过 AArch64 构建。产物 `17986309090` 的 ZIP、文件清单、镜像 SHA256、v4 封装、嵌入 FD、固定 Linux 输入和 SecurityStub 的实际 PCD 依赖均已核对。[桥接构建](https://github.com/wuxl89757-del/xiaomipad-6spro-macos/actions/runs/52136909946)

`2f67478` 的 `sheng-efi-linux-bridge-16gb.img` 为 66,813,952 字节，SHA256 为 `3b7bc977f1685a5146261cb6e6e5ace242c78c8da3e7efc921e489cd4eefa037`。sheng 16 GB 重测照片显示 `L0 Success`，RAM 盘驱动注册了 Block I/O，随后启动器在 `L1 Compromised Data (SEC live evidence / x0 / map)` 停止。照片中的原始设备树地址是 `0xB5E4A000`，长度为 921,228 字节。整卷哈希校验、Linux EFI 镜像加载和 Linux 入口仍待验证。

当前诊断版会在 `L1` 分别显示 SEC 证据 HOB、x0 HOB、MMU 覆盖、实时设备树和 mailbox 的失败原因。EFI 内存图错误在 `L2` 显示。[运行时检查点](RUNTIME.md)

`c0cf87b` 的实机日志给出 `L1 live FDT parser code=6 idx=2 a=1880 b=0`，定位到 ABL 设备树 `/reserved-memory` 下一个只有 `size` 的节点。DXE 现按与 SEC 一致的方式处理合法的动态分配请求。固定 `reg` 区间和 FDT 预留表仍参与 EFI 内存图核对，预置 Linux DTB 仍只接受原有的 `linux,cma` 动态节点。[Devicetree 规范](https://devicetree-specification.readthedocs.io/en/latest/chapter3-devicenodes.html#reserved-memory-node)

`1ed1705` 实机重测读过了 `0x1880`，在更靠后的 `0x91280` 处返回 `L1 live FDT parser code=3 idx=3 a=91280 b=8`。实时设备树的内存属性检查现限于根节点、内存节点、`/reserved-memory` 及其直接子节点。其余节点仍检查 FDT 结构、属性边界和名称索引。下一轮日志会给出失败属性或结构检查的名称。

`79ec6af` 实机重测通过了 L1 的前置检查，随后显示 `L2 map conflict 6 0xA7000000..0xA7400000: No mapping`。这 4 MiB 位于 ABL 的保留范围，却被原桥接 profile 声明为可回收的 Boot Services 数据。桥接构建现将 ABL 交接区和 UEFI FD 发布为 EFI 保留内存，并保留固件所需的地址和缓存映射。DXE 继续按实时保留区核对实际的 EFI 内存图。

`79359b8` 实机重测越过了该保留区，随后显示 `L2 map conflict 5 0x8C0000000..0xC00000000: No mapping`。EFI 内存描述符现在可以由多个连续的 ABL 内存段共同覆盖。真实设备树和 SEC 准备的可用内存仍分别核对，下一轮的 `L2` 输出会区分这两种覆盖错误。[固定 Mu 版本的相邻描述符合并逻辑](https://github.com/microsoft/mu_basecore/blob/cfb93724a06ff86ff5ba971413368a7809ee42a5/MdeModulePkg/Core/Dxe/Mem/Page.c#L1626)

`920fa30` 实机通过初始 `L2`、`L4` 和两项 `L5` 哈希检查。在 `L6` 加入固定主线 DTB 后，EFI 描述符 42 与 DTB 的 `rmtfs-region@ccd00000`（`0xCCD00000..0xCCF80000`）重叠。桥接构建现保留这段 2.5 MiB 区域，供主线 DTB 的 RMTFS 节点使用。

`4b85d84` 实机通过 `L6 DTB reservations / configuration table`，随后标准 `LoadImage` 在 `L7` 返回 `EFI_ACCESS_DENIED`（`0x800000000000000F`）。启动器在 `StartImage` 之前停止，`L10` 日志显示已恢复 FDT。固定输入的 AArch64 PE 镜像证书表为空。[构建 52226976684](https://github.com/wuxl89757-del/xiaomipad-6spro-macos/actions/runs/52226976684) · [UEFI LoadImage 状态](https://uefi.org/sites/default/files/resources/UEFI_Spec_2_10_Aug29.pdf#page=277)

实际构建包含 SecurityStub 和 `RuntimeDxe`，变量接口仍使用固定 Mu 的占位实现。`GetVariable` 返回 `EFI_NOT_AVAILABLE_YET`，验证器因此读取不到运行时信任库 `db` 和撤销库 `dbx`。构建配置中的默认密钥 PCD 需要变量服务才能发布为运行时数据库。签名实机测试的前置条件是可读的受信任数据库，以及由其认可的签名方签发的 EFI 镜像。[Mu 运行时服务表](https://github.com/microsoft/mu_basecore/blob/cfb93724a06ff86ff5ba971413368a7809ee42a5/MdeModulePkg/Core/Dxe/DxeMain/DxeMain.c#L145) · [UEFI 镜像验证](https://uefi.org/specs/UEFI/2.11/32_Secure_Boot_and_Driver_Signing.html#uefi-image-validation)

## 固定输入与构建

[input-lock.json](input-lock.json) 同时锁定原始产物的仓库、源码、run、artifact ID、ZIP 字节数和 SHA256，以及原始 EFI Image、配套 DTB、配置和源码清单哈希。工具只读取该产物已有的内嵌 root/modules/firmware，不重建或替换它们。缺失或过期输入会停止，不会选“最新”产物或其他内核。

工作流 **Build sheng fixed EFI Linux bridge** 使用 Ubuntu 24.04、LLVM18、原有固定 Mu/固件/设备/核心版本及 OpenSSL gitlink。只有 `contents: read` 与 `actions: read` 权限；下载 API 使用内置 token，HTTPS 重定向到签名存储 URL 时明确去掉授权头，不记录 token 或签名 URL。已有同 SHA 的验证缓存可以离线使用。

```bash
python3 -m unittest discover -s linux-launch/tests -p 'test_build_*.py' -v
# 原生 C 模型也必须通过；完整工具依赖见独立 workflow。
python3 linux-launch/tests/run_host_tests.py --require-compiler
bash linux-launch/tools/build-linux-bridge.sh
```

默认中间目录为 `.build/linux-bridge`，必须全新且路径没有空格。缓存为 `.build/bridge-artifact-cache/<完整 ZIP SHA>/artifact.zip`。固定输入 artifact `17983087764` 的 GitHub 保留期截至 2027-01-03 15:10 UTC。到期后，可用 `BRIDGE_CACHE` 指向存有同一 ZIP 的缓存继续构建。可用 `BRIDGE_WORK` 指定隔离的构建目录。构建脚本独立于平板上的临时启动测试。

## 产物与检查

产物 `sheng-efi-linux-bridge-16gb` 包含外层镜像、`SHENG_EFI.fd`、manifest、输入锁、profile audit、完整 SHA256SUMS、阶段日志，以及 `profile/` 下实际生成的 DSC/FDF、模块 GUID/INF 哈希、SEC 证据补丁快照、实际库/PCD/DEPEX 构建报告和 SecurityStub DEPEX 字节。

FAT 是 128 MiB 的整卷 RAM FAT32，只含固定 `/boot/Image` 和 `/boot/sheng.dtb`；复制后逐文件读回。固定核心的 `ramdisk.py` 以 **TianoCompress --uefi** 编码 1 MiB 分块，再解码逐字节比较完整 FAT。新 payload-aware v4 packer 更新 BootShim ARM64 `image_size` 为 shim+3 MiB FD+4 KiB 填充后的 packed FAT，外部 Android ramdisk 仍为空。主线 DTB 只在 FAT 内，外层使用固定的 3221 字节 ABL dummy DTB。

清单分开记录原始 ZIP/boot/raw PE、PE 加载跨度、FAT 逻辑大小、packed 精确长度、末块末尾、8 字节对齐尾部、4 KiB mailbox 长度、外层解压跨度、gzip、dummy DTB、Android 头/填充/完整镜像的实际大小和哈希。完整镜像必须严格小于 **201326592** 字节；这不是对 ABL 解压窗口的推测。

独立 profile 为 SEC + 17 DXE，包括所需 RAM/DiskIo/Unicode/FAT、正常 SecurityStub 校验、HiiDatabase/GraphicsConsole 和最后的固定 launcher。没有 BDS、变量驱动、PartitionDxe、UFS、USB 存储、DarwinBoot、注册器或安装事务。原来的 preview/installer 构建和策略保持独立。

SEC 在同一个 MemoryMapLib 实例中观察完整 live-FDT 准备，并在实际 MemoryPeim/MMU 消费成功后发布版本化 80+40N 字节 HOB；fallback、未消费或非 packed mailbox 路径不发布成功证据。运行时仍独立验证实际 EFI 内存图及保留区，冲突必须停止。原始映射/保留策略、`ENABLE_SECUREBOOT=1`、条件 image verifier override 和正常 OpenSSL 映射保留。认证失败会原样停止，不换加载器或放宽策略。

源码锚点按 UTF-8/LF 文本规范化，以适应 Git 换行；输入锁另外保留上游原始 Git blob SHA256。共享 ABI 头在暂存时逐字节复制，生成的 artifact 头和所有二进制只保存在构建目录，不进入 Git。
