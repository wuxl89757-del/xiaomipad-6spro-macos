# sheng RAM touch and Wi-Fi diagnostic

This is a separate Linux diagnostic for the Xiaomi Pad 6S Pro (sheng), targeting the owner's 16 GB SKU. It provides the donor's Linux fbdev/evdev LVGL architecture, a bilingual Simplified Chinese default UI, touch direction and four-corner checks, Wi-Fi scan/join, DHCP, DNS and a bounded certificate-verified HTTPS probe. It reports live Linux MemTotal and online CPUs; it does not impose an 8 GB memory limit or equate the SKU's advertised capacity with usable RAM.

The source is prepared and host safety tests run. **Native ARM build, temporary boot, display, touch, USB and Wi-Fi remain unverified until their respective build/hardware results exist.** An image produced by CI is named `candidate`, not a tested installer.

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

The primary image proves an Android boot v0 wrapper containing `Image.gz` followed by the sheng DTB, with 4096-byte pages, kernel address `0x8000`, tags address `0x01e00000`, and no external ramdisk. It does **not** establish a safe external initrd address. The diagnostic therefore rebuilds that exact source and configuration, disables the internal UFS host, and embeds the new initramfs with `CONFIG_INITRAMFS_SOURCE`. It keeps the proven wrapper addresses and keeps external ramdisk address/size at zero. It replaces the original `root=PARTLABEL=userdata` command line with the RAM diagnostic command line.

The first build pass uses the staged RAM root so the actual XZ compression choice remains selected while producing the matching kernel and 20 selected modules in the pinned reference dependency closure. Its intermediate incomplete-root Image is never exported or booted. After adding those modules and notices, the second pass forces regeneration of both generated CPIO and compressed archive from the completed root. The parsed module/final configs must agree except for the documented initramfs source path, which is the same in both current passes. The builder checks every module's vermagic, runs `depmod`, verifies the resulting dependency closure, and never strips signatures, force-loads a module or bypasses a kernel module check. The upstream configuration has module signing and modversions disabled; the builder does not claim it contains signed modules.

The new v0 image is parsed back after packing. Its payload, every address, page size, command line, absent second stage/ramdisk, version and length are checked, and its size must be strictly below the actual 192 MiB boot partition. No untouched released ramdisk is used. No Apple/macOS binaries are downloaded or packaged.

The next candidate combines the requested proxy/keyboard follow-up with a separate loading-space experiment: the embedded initramfs uses the exact kernel's XZ recipe, while the outer kernel remains `Image.gz`. All root files are retained. This combination is not a single-variable causal test, and no target loader memory window or 96 MiB limit is established. The manifest records `initramfs_compression`, the actual compressed `kernel_image_gzip_bytes`, raw `kernel_image_file_bytes`, and ARM64-header effective `kernel_image_memory_bytes`; no size estimate is substituted for a rebuilt measurement. Native build/inspection and actual Linux entry remain gates.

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

The probe is fixed to `https://example.com/`, uses the bundled pinned CA roots and default TLS certificate validation, disables proxy inheritance, resolves DNS, times out after 12 seconds and accepts at most 64 KiB into `/run/sheng-diag/probe.bin`. It never uploads an SSID, device ID, public IP, credential or probe body.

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

The fixed probe child receives only a normalized proxy through capped 512-byte stdin JSON, never shell interpolation, command-line arguments or exported logs. Explicit proxy routing is honored even if ambient `NO_PROXY` exists. A proxy can resolve the origin name, so proxy-mediated HTTPS does not require a separate successful local lookup of `example.com`; its success is labelled **origin DNS by proxy**, not proof of local origin DNS. A proxy hostname itself still needs local resolution; an IP proxy endpoint avoids that requirement. The 12-second total child deadline, origin CA/hostname validation, fixed HTTPS endpoint, redirect refusal and 64 KiB RAM body limit remain in force.

CI runs the actual native headless LVGL pointer/keyboard tests before kernel compilation, including typing distinct password/proxy text, focus switching, slash/colon/digits, backspace, clear, masking, local protocol output and GUI-process restart restoration. It captures three lossless 3048×2032 PNGs and labelled synthetic-fixture metadata. These are public synthetic CI inputs, not device measurements or runtime credentials. The new interaction/render tests and physical proxy/keyboard behavior remain unverified until the corresponding CI/device results exist.

## Evidence still required

CI must first finish the native ARM kernel/modules build, package ELF/interpreter checks, Python imports, minimal BusyBox checks, native LVGL headless action test and image roundtrip/size checks. Then the owner-controlled hardware session must establish temporary ABL boot, actual memory/CPU report, absence of writable internal UFS, DRM fbdev/backlight, correct Novatek input transform/four corners, USB Type-C/ACM enumeration and control, matching live WCN7850 QMI/BDF selection, association, DHCP, DNS and verified HTTPS. The pinned board file is never replaced with an older/unknown BDF.

This stage has no installation actions. Connecting it to a real installer or partition-writing workflow is later work outside this diagnostic.
