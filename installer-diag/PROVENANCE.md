# Diagnostic source and binary provenance

This directory is independent of `preview/` and the existing preview build scripts/workflow. New diagnostic Python/C code is marked BSD-2-Clause-Patent. The donor copyright/license is preserved in `DONOR-LICENSE`; this code license does not grant rights to third-party kernels, packages or firmware.

## Verified primary prebuilt reference

Primary source: [ianchb/sm8550-mainline release 7.3.4](https://github.com/ianchb/sm8550-mainline/releases/tag/7.3.4), tag/commit `87ac0f2347eb433933841e6854950dd90e96e6b2`. GitHub's primary expanded-assets page supplied these SHA-256 digests; each selected asset was downloaded independently and matched locally:

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| `boot_sheng_singleboot.img` | 16,904,192 | `13d45dc0c31aab989df8a7c551c1801241e244539f0ae65378811496e7e32d12` |
| `linux-xiaomi-sheng.deb` | 274,477,340 | `9b396931f9a00486ebcf34b5f3e4d52e64bcf1c95a60e987fd92ecbb52cd3040` |
| `sm8550.config` | 255,410 | `cdb60fdfa86c8a16f0d146c961c8acf81be0a5d371e4c46c75526af055b92482` |

Safe parsing established:

| Component | Bytes | SHA-256 |
| --- | ---: | --- |
| `Image.gz-dtb_sheng` / boot kernel payload | 16,897,111 | `4199b520ba9b578632aa18323a5ff709f1be77358a723b93a89b0b9e5837c6fe` |
| `Image.gz` | 16,752,376 | `ce8464e1b42fb0ac748c6d046190149574a4fdc57bc205e8f57b5d46f77b5ebc` |
| uncompressed arm64 `Image` | 43,751,936 | `8a358de614d67198876441c8e6ae6710d96e2b6d36e360ceaeea564cf29c4792` |
| sheng DTB | 144,735 | `d0e4d4b375abecdba77cbeddd549dc48196d86c7644b910c468b3d4796a3ce83` |

The kernel release string is `7.3.4-sm8550-00104-g87ac0f2347eb`. Kernel payload, DTB and config match between the boot image and .deb. No released kernel/image/ramdisk was executed. The boot image contains no ramdisk. Its command line targets userdata and is explicitly discarded.

The source archive at the exact commit is 270,327,034 bytes, SHA-256 `a445dac4b623931bc35474b507afdadc7d6d4493253e9a8741dc22154665a615`. It is the source-build input; source license files `COPYING` and `LICENSES/preferred/GPL-2.0` are retained inside the image. DTS is BSD-3-Clause as marked by upstream. The unmodified source archive and this builder/config deltas are the corresponding source for this candidate.

Kernel deltas: disable UFS host/platform/QCOM and its QMP PHY, remove debug information, use a diagnostic local version, embed only the new initramfs and use XZ initramfs compression. The separate loading-space experiment changes the embedded archive's compression choice from gzip to XZ; outer `Image.gz` remains gzip. Exact kernel `usr/Makefile` maps this choice to `xzmisc`, and `scripts/Makefile.lib` supplies `--check=crc32 --lzma2=dict=1MiB`. The existing gzip and XZ decoder capabilities remain enabled. No memory limit, device identity, old DTS, foreign module ABI or module-check bypass is introduced.

The selected module list is the exact dependency closure of touch SPI/Novatek, ath12k Wi-Fi 7, WCN power sequencing/PCI power control, QRTR SMD/MHI, ADSP remoteproc and Qualcomm PD mapper. The closure is hash locked in `source-lock.json` and recalculated from the verified .deb. Builtin display, panel, backlight, I2C GENI, UCSI, DWC3, QMI and PMIC GLINK capabilities are retained from the primary config. The new image uses newly source-built modules from the same kernel/config, not the prebuilt modules.

## Firmware

The pinned [debian-sheng rootfs-lite reference](https://github.com/ianchb/debian-sheng/blob/a93aaa1eff77a2bf0552b8dafaa35c1e0880317f/.github/workflows/rootfs-lite.yml) uses `ianchb/sheng-firmware` with the coherent primary kernel. The selected firmware source is [ianchb/sheng-firmware](https://github.com/ianchb/sheng-firmware/tree/053da477a5c338ac28d7c1c869e8c3ff7ca24d11), commit `053da477a5c338ac28d7c1c869e8c3ff7ca24d11`. Individual file sizes and SHA-256 values are in `source-lock.json`. Firmware blobs are downloaded only by the build and are not committed to this public source tree.

Selected files cover WCN7850 `amss.bin`, `m3.bin`, `board-2.bin`, the original `Notice.txt`, the exact target Novatek image, ADSP/CDSP and their DTB/service data, A740 display/GPU-related firmware and IPA firmware. The primary DTS names the target Novatek and ADSP/CDSP firmware paths; its Wi-Fi node is PCI `17cb:1107`. The exact board file includes a `17cb:1107` entry with QMI chip ID 2 / board ID 255 and a PCI fallback. This is source compatibility evidence, not proof of the device's live QMI selection or calibration success.

The target Novatek image is 245,760 bytes, SHA-256 `750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59`. The WCN board file is 113,284 bytes, SHA-256 `4ac5529f811c81b575fbdb99f3ab72eb4c1561b6e309deaf7b177991666e4263`. No older BDF substitution is permitted.

Upstream does not specify a repository-wide firmware license. Its ath12k notice carries component notices and explicitly does not grant a general firmware license. Record firmware licensing as **unspecified upstream**, preserve its notices, and do not describe the firmware as BSD/GPL/project-owned. This diagnostic is prepared for the owner's authorized personal device testing; absence of a license file alone is not represented as proof that such use is prohibited. No firmware is placed in Git source or published as a project Release by this implementation.

## User space and donor

[yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/8ba1bacd308cd8c9f370867ffa0f331450a854c4), commit `8ba1bacd308cd8c9f370867ffa0f331450a854c4`, provides the reused LVGL `main.c` fbdev/evdev, axis calibration, headless harness, UI primitives/palette, and supplicant control-socket design. The diagnostic screens replace the donor installer screens and have only diagnostic actions. Donor copyright and BSD-2-Clause-Patent license remain intact.

LVGL 9.6.1, cJSON, Noto Sans CJK SC and their original licenses are copied from the donor's exact hash locks. LVGL is MIT, cJSON is MIT, Noto Sans CJK is SIL OFL-1.1. Their notices are retained inside the target image. Ubuntu Noble ARM64 target packages are the donor's pinned release-pocket packages; all URLs, versions and hashes are locked, with selected package copyright files preserved. No partitioning/filesystem/installer/cryptography/Apple packages are selected.

BusyBox 1.36.1 source SHA-256 is `b8cc24c9574d809e7279c3be349795c5d5ceb6fdf19ca709f80cde50e47de314`; it is compiled with a six-applet allowlist and its GPL license is retained. The [upstream wireless-regdb](https://git.kernel.org/pub/scm/linux/kernel/git/wens/wireless-regdb.git) commit is `da89bb8dac619847fb8dad91e1d4a5306a07b066`; exact `regulatory.db`, signed `.p7s` and ISC-style LICENSE blobs are hash checked. Kernel signed-regdb checking is retained.

Build host tools come from the supported Ubuntu 24.04 ARM64 runner and Ubuntu packages. They are recorded, not falsely presented as bit-for-bit pinned compiler/container inputs. All target-distributed package/source/firmware inputs are hash pinned. Fresh build timestamps intentionally support the explicit clock fallback, so independent rebuilds at different times have different image hashes.

## Optional proxy and keyboard follow-up

The optional blank HTTP proxy field and last-tapped-input keyboard semantics follow the same pinned donor's `boot/installer/ui/ui.c` and `tools/installer/setup_server.py`. The existing LVGL keyboard remains the implementation; no keyboard package, network dependency, CA, kernel/module or firmware input is added. The 40-pixel control-symbol fallback comes from Montserrat already bundled in the same pinned LVGL source archive, preserving readable built-in keyboard controls alongside the Noto CJK face.

The generated LVGL Montserrat fonts include Montserrat Project Authors' `Montserrat-Medium.ttf` and Fonticons, Inc.'s `FontAwesome5-Solid+Brands+Regular.woff` inputs. Both font inputs use SIL OFL 1.1. Their complete, unmodified notices are retained in `LICENSES/` and copied verbatim, after SHA-256 verification, to `/usr/share/licenses/` alongside all existing LVGL, cJSON, Noto CJK and donor notices. They come from the already pinned LVGL commit `a57f5f6880774798fed780267f0c7f7ed28e4973`:

| Source notice | Retained filename | SHA-256 |
| --- | --- | --- |
| [Montserrat OFL](https://github.com/lvgl/lvgl/blob/a57f5f6880774798fed780267f0c7f7ed28e4973/scripts/generators/built_in_font/font_license/Montserrat/OFL.txt) | `Montserrat-OFL.txt` | `41f82bb4d24b304f30f7136bc47abdd083782e4265c984160f5649d1e78ea49c` |
| [FontAwesome5 notice](https://github.com/lvgl/lvgl/blob/a57f5f6880774798fed780267f0c7f7ed28e4973/scripts/generators/built_in_font/font_license/FontAwesome5/LICENSE.txt) | `FontAwesome5-LICENSE.txt` | `de784a808496d49f5f80dd9d1d6e9a51cff712cfbc339e7c25155631ae3cdb5d` |

`runtime/proxy_config.py` is new project code for strict authority normalization. The fixed probe uses Python's existing HTTPS CONNECT support, with explicit per-session routing and the original origin certificate verification. Synthetic screenshots are rendered by the actual native headless UI; their P6-to-PNG conversion is lossless host Python standard-library code. They contain only public CI fixture values and are labelled accordingly.
