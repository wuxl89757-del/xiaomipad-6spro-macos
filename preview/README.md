# sheng picker preview

This is a resident DXE **preview**, not a complete bootloader. It reuses the donor graphical renderer without changing its original bytes. The screen always carries:

`PREVIEW ONLY - NO OS BOOT / NO STORAGE WRITES`

Two OS cards show macOS and Android. Chinese is the default language. Up/left or volume up selects the previous card; down/right or volume down selects the next. Enter/power on either OS only changes the status acknowledgement. Enter/power on the language card toggles Chinese/English in RAM. Unknown keys do nothing. There is no automatic selection or countdown.

The wrapper uses the GOP mode already supplied by sheng, locates SimpleTextInput directly and registers Boot Services protocol notifications. It does not require `gST->ConIn`, console connection, a variable, or BDS. Stage this module last in APRIORI after GOP and a preview variant of ShengKeyInputDxe with `AddToConIn` and console connection removed. The normal input driver registers a console variable and therefore is unsuitable unchanged for this profile.

The DXE entry deliberately keeps its event wait loop resident. Missing input shows `NO INPUT - PREVIEW ONLY` and can recover when the protocol is installed. Input/event errors remain in the preview; they cannot return to another boot path. Missing or unusable GOP remains resident and can leave a blank screen. The unchanged renderer requires landscape at least 1600脳900; a portrait/smaller mode is not accepted. There is no independent text console fallback. A failed display/input smoke test requires recovery outside this module.

This module never accesses a filesystem or block device, writes NVRAM, changes slots, resets the system, installs anything, or loads/starts another image. Rendering uses GOP `Blt` without display-register writes. The DMA touch adapter owns the target clocks, four SPI pins, DMA pages and a checked SMMU stream mapping. Cleanup restores only its own resources after confirmed DMA inactivity; uncertain DMA targets remain allocated until reset. These guarantees concern this module; the separately reviewed firmware profile must exclude writing/boot paths too.

A successful build establishes compilation only. The preceding keyboard preview passed the user's display/key observation. The DMA/offscreen image from source `d064537`, CI run `52116386269`, subsequently received the user's independent report that touch works, the picture is stable, and volume/power keys remain functional. This is a menu-preview observation; Android/macOS launch, networking, recovery and storage compatibility remain separate untested paths.

## NT36532E touch adapter

`ShengTouch.c` uses the pinned, unmodified `ShengNovatekTouch` NT36532E protocol and THP core. This is separate from the donor's NT36536 report protocol. `touch/ORIGIN.toml` records all canonical Git blobs; `touch/upstream/LICENSE` and `NOTICE`, the existing donor licence, and `touch/target/LICENSE` and `touch/dma-source/LICENSE` must accompany distributions.

The default bus is a source-backed, strictly DMA-only GENI candidate. It uses the original core24d4779 gitlink QcomGeniSpi d73c35ba with target57c1065 board/resource facts, explicit physical page allocation/cache maintenance and exact source SID0xa3 SMMU planning. No FIFO or PIO fallback is compiled. See `touch/DMA_README.md` for derivation, deadlines, ownership, reset-confirmed quiescence, diagnostics and required gates. The separate GPIO helper remains available only to host models as a record of the first failed hardware approach.


Initialization proceeds as identify -> firmware download/reset validation -> firmware information/scanning -> fresh baseline and a clean idle frame -> contacts. Startup-held fingers require release before a press is admitted. Invalid/duplicate/unknown/auxiliary frames and baseline result`-1` never activate an entry; multiple fingers cancel the single-touch gesture until idle. The first tap on an unselected OS selects it, a second tap acknowledges it, and the language pill switches language. All actions stay in RAM. Coordinates are landscape long-axis x`0..30479`, short-axis y`0..20319`, with`20319-y` mirrored before GOP scaling, matching target`TouchProbe.cpp`; Android's portrait event axes are not substituted.

Every full frame is bracketed by separate live header peeks. The before, full-read and after headers must all be valid and agree on the existing counter, type, data type, CRC/marker and inverse words before baseline/core/filter state can change. The only full-frame admission helper requires all three samples. Rejections caused by inconsistent valid headers increment the visible `unstable` count, including on the failure screen. This is a necessary snapshot-consistency guard, not evidence that firmware latches matrix updates in a particular order. GPIO reads may admit no frames at all; the bounded timeout then restores pins and retains keys. The predicate must not be relaxed to manufacture touch readiness.

An ordinary 10 ms waitable timer wakes the resident application loop. No SPI/firmware/core work runs from a timer/protocol notify callback, `GetState`, or pointer `Reset`. The compatible `EFI_ABSOLUTE_POINTER_PROTOCOL` instance supplies queued press/move/release states through a normal event. The application consumes press edges and the unchanged renderer's hit-test/scale/resolve helpers. Keys are drained in bounded batches between 128-byte chunks and during protocol delays; the service hook never reenters touch polling. A touch failure releases its GPIO ownership and leaves the key loop running. The ASCII status reports initialization stage/failure; after readiness it shows initialization milliseconds, observed accepted-frame fps, the last full-frame milliseconds, rejected-frame count and unstable snapshot count. These are measurements, not assumed 120 Hz operation.

The source protocol bounds remain: TX64520bytes, RX8194bytes, frame5417bytes, matrix4800bytes, three download attempts, five identify attempts, and default ten reset retries. Large protocol/core state remains in a Boot Services pool; separate contiguous128KiB pages are the only DMA targets. The backend has finite monotonic wire-time+15ms transfer budgets, bounded cancel/abort/reset, and deliberately retains pages/resources when inactivity is uncertain. The existing60s startup bus limit,15s baseline/idle deadline and stale-stream cancellation/failure gates remain.

The previous GPIO image was tested and did not provide usable touch: the user observed baseline timeout4/0(-110), flicker and working keys. It could not read a full frame inside the source120Hz interval even at its ideal2MHz ceiling. The new DMA candidate preserves the strict before/full/after guard and must independently pass stable snapshots, baseline/idle, corners, press/release and key responsiveness. Do not infer hardware success from a compiled image or model tests. Keep hands off during baseline acquisition.


The public source tree intentionally contains no touch firmware blob or generated header. In CI, generate the header from the pinned public target firmware 245760-byte blob, SHA256 `750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59`:

```text
python preview/tools/generate_touch_firmware.py --firmware PATH/novatek_nt36532_n81a_fw_csot.bin --output BUILD/touch-generated/ShengTouchFirmware.h
```

`verify_firmware(path)` and `render(data)` expose the same strict verification and deterministic ASCII/LF rendering to staging. The header must be copied only into the disposable staged module at`generated/ShengTouchFirmware.h`. Its standard integer/memory names are provided by the UEFI-only`compat/` headers; the board DSC adds that directory to this component's include path.

## Host checks

From the source package root:

```text
python preview/tests/run_host_tests.py --require-compiler
python preview/tests/run_host_tests.py --firmware PATH/novatek_nt36532_n81a_fw_csot.bin --require-compiler --require-firmware
```

Python 3.11+ checks the existing four asset tests plus independently pinned touch import hashes, strict firmware rejection, status glyph/width coverage and the waitable-timer boundary. A C11 compiler (`CC`, `cc`, `clang`, or `gcc`) runs the existing navigation/layout checks, new frame/baseline/press-release/corner/key-parity and GPIO mode0/CS/RX/max-transfer/timeout/restoration model checks, and canonical upstream core/protocol tests. The post-fetch command requires the actual verified firmware and asserts that upstream parse/download/CRC/retry/failure model tests actually ran, so upstream's optional-firmware skip cannot pass that gate.

Without a configured compiler, the default runner reports the C checks as **UNRUN**. CI must use `--require-compiler`, which fails that condition. The host suite does not compile the DXE wrapper: the Project Mu AArch64 firmware build remains required. No firmware binary or hardware test is implied by the source package.

## Origin and licences

See `ORIGIN.toml` for the pinned donor commit and SHA-256 hashes. `UiPicker.c`, `PickerLogic.h`, `generated/PickerAssets.h`, `LICENSE`, and both `LICENSES` texts are copied byte for byte from canonical Git blobs; local attributes preserve LF bytes across checkouts. The local `PickerAssets.h` only forwards the include to the preserved generated path. The renderer retains its author label. Generated Noto Sans CJK SC bitmap glyphs retain their Adobe/Google copyright and OFL-1.1 notice; keep both licence texts with source and binary distributions.
