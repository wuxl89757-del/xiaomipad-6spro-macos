# sheng RAM Install and Update preview

This separate Linux image opens Install and Update on the Xiaomi Pad 6S Pro (sheng) 16 GB SKU. It uses the existing fbdev and evdev touch path, scans and joins Wi-Fi, obtains an IP address and checks the project's public release feed over HTTPS. This preview reads release metadata in RAM.

ABL returned `Load Error` on the earlier v0 diagnostic. This candidate uses the same v4 envelope as the project's Fastboot-tested firmware builds. Direct Linux entry and on-device networking require a new hardware test.

## Build

Use the separate **Build sheng RAM touch and Wi-Fi diagnostic** GitHub Actions workflow. The standard `ubuntu-24.04-arm` runner is documented by GitHub for public repositories. It needs no user secrets and has read-only repository contents permission. Workflow dependencies use pinned official action commits. Target packages, source archives, firmware blobs, UI sources and regulatory database blobs are hash locked in `source-lock.json`; build-host Ubuntu tools are recorded in the artifact's package log and manifest.

For a native Ubuntu 24.04 ARM64 host with the dependencies listed in the workflow:

```text
python3 -m unittest discover -s installer-diag/tests -v
python3 installer-diag/build.py --work work/installer-diag-build --out dist/installer-diag --cache work/installer-diag-inputs
```

The builder requires a fresh work directory. It has no device commands and does not run any downloaded target image, released ramdisk, post-install package script or installer. Packages are parsed and selected files are copied, without `dpkg --install` or a package manager inside the target.

## Coherent kernel and transport

Primary release 7.3.4 at kernel commit `87ac0f2347eb433933841e6854950dd90e96e6b2` was downloaded and verified. The release image and Debian package have the same kernel payload, DTB and configuration. Their exact hashes and sizes are in [PROVENANCE.md](PROVENANCE.md).

The primary v0 image supplies the reference kernel and sheng DTB. The installer rebuilds their source, disables the internal UFS host and embeds the RAM root. Its v4 envelope contains `Image.gz` followed by the sheng DTB and has an empty ramdisk section. The kernel uses its own command line and built-in initramfs when the bootloader supplies a vendor ramdisk.

The first build pass uses the staged RAM root so the actual XZ compression choice remains selected while producing the matching kernel and 20 selected modules in the pinned reference dependency closure. Its intermediate incomplete-root Image is never exported or booted. After adding those modules and notices, the second pass forces regeneration of both generated CPIO and compressed archive from the completed root. The parsed module/final configs must agree except for the documented initramfs source path, which is the same in both current passes. The builder checks every module's vermagic, runs `depmod`, verifies the resulting dependency closure, and never strips signatures, force-loads a module or bypasses a kernel module check. The upstream configuration has module signing and modversions disabled; the builder does not claim it contains signed modules.

The builder checks the v4 payload, padding, empty ramdisk, version and length. The manifest records `initramfs_compression`, `kernel_image_gzip_bytes`, `kernel_image_file_bytes` and the ARM64 header's `kernel_image_memory_bytes`.

## RAM and storage boundaries

PID 1 is the new Python diagnostic runtime. It mounts only proc, sysfs, devtmpfs, configfs and bounded tmpfs (`/run` 96 MiB and `/tmp` 16 MiB). It has no persistent root, storage mount, automount, filesystem check, swap, partition operation, installer transaction, slot update or reboot helper.

The default source kernel has internal UFS host support disabled. The runtime additionally applies `BLKROSET(1)` and verifies `BLKROGET` for every enumerated non-RAM block object, including partitions, before optional operations, then repeats the guard during asynchronous discovery. It never clears read-only state. Failure prevents optional actions. Hardware initialization and firmware downloads into device processors are distinct from application storage writes.

BusyBox is compiled from pinned source with only `ip`, `ipaddr`, `iplink`, `iproute`, `modprobe` and `udhcpc`. The builder verifies this exact list. There is no hidden shell, `dd`, mount, mkfs, fsck, swap, partitioner, flashing or reboot applet in the multicall binary.

## USB diagnostics

The CDC ACM worker starts before optional touch and Wi-Fi module initialization. It waits and reports missing UDC, configfs/channel failure, or a bound gadget. Binding is not presented as successful host enumeration. Type-C/ADSP/PMIC GLINK and host enumeration require hardware evidence.

The local USB control channel accepts one JSON object per line, capped at 4096 bytes. Supported schemas are:

```json
{"op":"status"}
{"op":"logs"}
{"op":"scan"}
{"op":"join","ssid":"LOCAL INPUT ONLY","password":"LOCAL INPUT ONLY"}
{"op":"probe"}
{"op":"corner","corner":"top-left"}
{"op":"transform","value":"swap flipx"}
```

The corner enum is `top-left`, `top-right`, `bottom-left`, `bottom-right`. Transform is restricted to the eight swap/flip combinations. It restarts only the RAM GUI to reattach evdev. Unknown operations or fields are rejected. There is no arbitrary shell, executable, path, URL, storage or transaction operation.

`logs` exports only bounded constant diagnostic events, never raw kernel/supplicant/process text. `status` excludes device serials, SSIDs, BSSIDs and IP addresses. A local scan response contains network names for selecting a network; keep runtime output private and do not publish it. Join credentials are sent to the supplicant control socket in RAM, never stored in its configuration or echoed to a log. USB join responses expose boolean state, while the on-device UI can show the assigned IP.

## Network and clock

The supplicant control-socket design comes from the pinned donor. It supports open networks and WPA2/WPA3 Personal, not enterprise authentication. DHCP can update only the radio's address/routes and the resolver file in `/run`. A successful join does not assert internet access.

The update check reads the [project's public Releases API](https://api.github.com/repos/wuxl89757-del/xiaomipad-6spro-macos/releases?per_page=1) with the bundled CA roots. The response is limited to 64 KiB and 12 seconds and validated as a release list. An empty list indicates a reachable feed with no public releases.

A fresh, recorded build epoch is the fallback when the RTC is behind; the UI explicitly labels this clock source. This is not authenticated current time or proof of a working RTC. Certificates remain verified and may fail if the image becomes stale or the clock is otherwise wrong. No HTTP clock rewrite, `curl -k`, TLS bypass or silent certificate acceptance is used. Locale defaults to bilingual Simplified Chinese and timezone to `Asia/Shanghai`.

## Optional HTTP proxy and touch keyboard

The HTTP proxy field starts empty on every new boot. Empty means direct connection and does not inherit ambient proxy settings. Enter `host:port`, an IPv4 endpoint, bracketed IPv6 such as `[2001:db8::1]:8080`, or the equivalent `http://host:port` form. Only HTTP CONNECT proxies without authentication are supported; whitespace, controls, user information, paths, query/fragment, malformed hosts/ports, HTTPS proxy URLs and SOCKS URLs are rejected. No proxy certificate is installed or trusted automatically.

Tap SSID, password or proxy to select the field that receives the existing LVGL keyboard. `1#` opens digits and slash; `abc` returns to letters, colon and period. The visible Backspace and Clear controls edit the selected field. Password text remains masked and is erased from the UI after Join.

Proxy text is a private RAM draft while typing; Join or Probe validates and applies it. Ordinary status/errors leave the field unchanged, and GUI restarts restore the draft from the RAM owner. No proxy text is written to persistent storage. Proxy-enabled/type booleans are the only proxy information exported through status/logs; the local GUI can display its user's own endpoint. Blank Join/Probe input clears the accepted proxy and restores direct mode.

Existing `join` and `probe` request schemas remain accepted. A session proxy can also be configured explicitly, or supplied atomically to Join/Probe:

```json
{"op":"proxy","value":"proxy.example:8080"}
{"op":"probe","proxy":""}
{"op":"join","ssid":"LOCAL INPUT ONLY","password":"LOCAL INPUT ONLY","proxy":"proxy.example:8080"}
```

`{"op":"ui_proxy","value":"..."}` is a strict local-GUI-only draft operation and is rejected on USB. It does not enable networking or accept a malformed endpoint for use.

The update check child receives the normalized proxy through a 512-byte stdin JSON request. Direct mode resolves the feed host locally. In proxy mode the relay can resolve the feed host, and the UI labels the successful check as using a proxy. The probe validates the origin certificate and refuses redirects in either mode.

CI runs the actual native headless LVGL pointer/keyboard tests before kernel compilation, including typing distinct password/proxy text, focus switching, slash/colon/digits, backspace, clear, masking, local protocol output and GUI-process restart restoration. It captures three lossless 3048×2032 PNGs and labelled synthetic-fixture metadata. These are public synthetic CI inputs, not device measurements or runtime credentials. The new interaction/render tests and physical proxy/keyboard behavior remain unverified until the corresponding CI/device results exist.

## Evidence still required

CI must first finish the native ARM kernel/modules build, package ELF/interpreter checks, Python imports, minimal BusyBox checks, native LVGL headless action test and image roundtrip/size checks. Then the owner-controlled hardware session must establish temporary ABL boot, actual memory/CPU report, absence of writable internal UFS, DRM fbdev/backlight, correct Novatek input transform/four corners, USB Type-C/ACM enumeration and control, matching live WCN7850 QMI/BDF selection, association, DHCP, DNS and verified HTTPS. The pinned board file is never replaced with an older/unknown BDF.

This stage has no installation actions. Connecting it to a real installer or partition-writing workflow is later work outside this diagnostic.
