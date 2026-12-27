# sheng picker preview

This is a resident DXE **preview**, not a complete bootloader. It reuses the donor graphical renderer without changing its original bytes. The screen always carries:

`PREVIEW ONLY - NO OS BOOT / NO STORAGE WRITES`

Two OS cards show macOS and Android. Chinese is the default language. Up/left or volume up selects the previous card; down/right or volume down selects the next. Enter/power on either OS only changes the status acknowledgement. Enter/power on the language card toggles Chinese/English in RAM. Unknown keys do nothing. There is no automatic selection or countdown.

The wrapper uses the GOP mode already supplied by sheng, locates SimpleTextInput directly and registers Boot Services protocol notifications. It does not require `gST->ConIn`, console connection, a variable, or BDS. Stage this module last in APRIORI after GOP and a preview variant of ShengKeyInputDxe with `AddToConIn` and console connection removed. The normal input driver registers a console variable and therefore is unsuitable unchanged for this profile.

The DXE entry deliberately keeps its event wait loop resident. Missing input shows `NO INPUT - PREVIEW ONLY` and can recover when the protocol is installed. Input/event errors remain in the preview; they cannot return to another boot path. Missing or unusable GOP remains resident and can leave a blank screen. The unchanged renderer requires landscape at least 1600×900; a portrait/smaller mode is not accepted. There is no independent text console fallback. A failed display/input smoke test requires recovery outside this module.

This module never accesses a filesystem or block device, writes NVRAM, changes slots, resets the system, installs anything, or loads/starts another image. It calls no touchscreen interface. Rendering uses GOP `Blt`; it does not write display/MMIO registers directly. These guarantees concern this module; the separately reviewed firmware profile must exclude writing/boot paths too.

A successful build establishes compilation only. A successful hardware smoke test can establish that the pinned sheng firmware presents a suitable framebuffer and working keys. Neither establishes Android/macOS boot support, handoff correctness, recovery compatibility, safe installation, or storage compatibility.

## Host checks

From the source package root:

```text
python preview/tests/run_host_tests.py --require-compiler
```

Python 3.11+ checks actual RLE payload boundaries, all preview-text glyphs and their fit in the minimum notice band, sorted glyph lookup, recorded file hashes, and independent canonical Git hashes of all three renderer imports. With a C11 compiler (`CC`, `cc`, `clang`, or `gcc`), the runner also compiles and executes real `PreviewState.h` and imported `PickerLogic.h` checks: wraparound, volume/arrow/Enter mapping, RAM-only acknowledgement, language switching, sheng 3048×2032/donor/minimum layout bounds, non-overlap, hit boundaries, and invalid modes. The layout assertions were adapted from donor `test_picker_layout_touch_and_assets`; no touch driver is included.

Without a configured compiler, the default runner reports the C checks as **UNRUN**. CI must use `--require-compiler`, which fails that condition. The host suite does not compile the DXE wrapper: the Project Mu AArch64 firmware build remains required. No firmware binary or hardware test is implied by the source package.

## Origin and licences

See `ORIGIN.toml` for the pinned donor commit and SHA-256 hashes. `UiPicker.c`, `PickerLogic.h`, `generated/PickerAssets.h`, `LICENSE`, and both `LICENSES` texts are copied byte for byte from canonical Git blobs; local attributes preserve LF bytes across checkouts. The local `PickerAssets.h` only forwards the include to the preserved generated path. The renderer retains its author label. Generated Noto Sans CJK SC bitmap glyphs retain their Adobe/Google copyright and OFL-1.1 notice; keep both licence texts with source and binary distributions.
