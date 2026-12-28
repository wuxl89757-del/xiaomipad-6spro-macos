# Fixed RAM Linux launcher runtime

This separate profile automatically attempts the exact pinned RAM diagnostic
through standard UEFI `LoadImage` / `StartImage`. It does not build or enter the
picker, initialize Novatek/SPI/DMA, create timers, discover storage/configuration,
write EFI variables or supply an external initrd. Build/profile instructions are
in README.md. The sheng 16 GB test passed L6 and stopped on the inherited
L7 image verification policy.

The only descriptor is the build-generated `mShengLinuxArtifact`, typed by
ShengLinuxArtifact.h. Fixed paths are `\boot\Image` and `\boot\sheng.dtb`;
the UTF-16 command line is `rdinit=/init ro console=tty0 loglevel=4 sheng.diag=1`.
Sizes and hashes bind raw Image/DTB, decoded FAT and exact packed bytes. The
packed file length, mailbox page-rounded length and SEC's page-rounded
reservation are separate values, including the possibly unaligned source base.

SEC evidence uses the exact revision1 80-byte header and 40-byte normalized
regions in ShengLinuxMemoryEvidence.h. It must be published from the same SEC
MemoryMapLib instance after successful consumption/MMU initialization; a DXE
library getter cannot qualify it. Runtime rejects missing/duplicate/fallback or
inconsistent evidence, reparses actual original-x0 FDT bytes, and checks every
Linux-usable WB EFI descriptor against live banks, prepared usable source
regions, live/mainline fixed reservations, source hardware cuts and boot inputs.
The bridge reserves the pinned mainline DTB's RMTFS range
`0xCCD00000..0xCCF80000` even if ABL disabled MPSS.
A direct live `/reserved-memory` child with a valid size and without `reg`
requests a dynamic allocation. The DXE summary counts assigned `reg` ranges
and the FDT reservation table. `alloc-ranges` describes eligible placement.
The separate mainline FDT policy allows the pinned reusable `linux,cma` request.

The launcher binds pinned GraphicsConsole on the exact SimpleFb GOP vendor
device path, checks the physical framebuffer/mode/stride did not change,
publishes genuine ConOut/StdErr and a persistent FirmwareVendor, and validates
table CRCs. Console setup precedes memory/volume hard stops. A console failure
uses only a bounded original hexadecimal GOP glyph display: `L` plus two hex
checkpoint digits, followed by sixteen hex EFI_STATUS digits. This error display
does not qualify a missing text console for Linux. If even the existing GOP or
Boot Services are invalid, only DEBUG output may be available.

Normal text checkpoints are L0 console/table, L1 SEC evidence, L2 actual memory
map/conflicting range, L4 owned read-only RAM/FAT, L5 file hashes, L6 mainline
DTB/reservations/table, L7 LoadImage, L8 loaded footprint/fixed options, L9 the
one StartImage attempt, and L10 returned/cleanup status. A visible error is a
stop. First failure stage/status are retained separately in diagnostics. Image
authentication uses the unchanged inherited SecurityStub/verification policy;
rejection has no alternate loading path.

The first sheng 16 GB retest of `2f67478` reached L0 and the RAM disk driver's
Block I/O registration. The launcher stopped at L1 with `Compromised Data`.
The updated L1 output shows HOB count and size, the exact unmapped input, the
live FDT parser's policy code and index, the DXE and SEC FDT counts, or the
mailbox span. EFI memory map failures report L2 with the failing operation.
The `c0cf87b` retest reached the live FDT parser and reported code 6 at depth 2
and offset `0x1880`. This identified a direct reserved-memory child containing
`size` without `reg`. The native fixture covers this ABL geometry together
with a fixed `reg` node and a reservation-table entry.

The `1ed1705` retest reached offset `0x91280` and reported code 3, index 3 and
value length 8. For the live tree, the parser interprets properties on the root,
memory nodes, the reserved-memory node and its direct children. Peripheral
properties and relative addresses on nested children still pass through the
structural token, string and length checks. L1 includes a failed property's
name or structural check when available. The pinned mainline parser still
checks its original property semantics.

The `79ec6af` retest completed the L1 evidence and live FDT checks. The L2
memory map check found that EFI exposed the live reserved range
`0xA7000000..0xA7400000` as write-back Boot Services data. The bridge profile
now publishes the 1 MiB handoff area and 3 MiB UEFI FD as reserved resources,
with their original addresses and write-back MMU mappings. Mu's GCD maps
these resource HOBs to `EfiReservedMemoryType` in `GetMemoryMap`. The native
model reproduces the observed overlap and accepts the reserved descriptors.

The `79359b8` retest passed that range and stopped in L2 on bank coverage for
the high EFI region `0x8C0000000..0xC00000000`. An EFI descriptor may span
adjacent live FDT bank entries. The policy now requires continuous coverage
across those entries and independently verifies the prepared SEC range.
The native model uses the reported range and rejects a page-sized gap in
either input, as well as an overlapping fixed reservation. L2 labels the
input that failed and reports the EFI descriptor index and the first
uncovered address.

The `920fa30` retest passed the initial L2 map check, the L4 RAM FAT check,
and both L5 file digest checks. On adding the mainline DTB's reservations at
L6, the map check flagged EFI descriptor 42 for overlap with the fixed RMTFS
range. The bridge now keeps the original RMTFS memory descriptor reserved
before constructing the EFI map. The L6 overlap check still runs on the actual
map after loading the DTB.

The `4b85d84` test passed the map and DTB reservation checks. Standard
`LoadImage` returned `EFI_ACCESS_DENIED` at L7. The pinned Mu DXE core
propagates this status from image authentication with an empty image handle.
The fixed AArch64 EFI Image has a zero PE certificate table address and size.
The L10 log reported FDT restoration. [Pinned Mu image authentication](https://github.com/microsoft/mu_basecore/blob/cfb93724a06ff86ff5ba971413368a7809ee42a5/MdeModulePkg/Core/Dxe/Image/Image.c#L1309)

The compiled DXE inventory contains SecurityStub and its verifier without a
variable services provider. Mu initializes `GetVariable` to a stub returning
`EFI_NOT_AVAILABLE_YET`. This leaves `db` and `dbx` unavailable to the
verifier, even though the board configuration defines default key PCDs.
The verifier reads the runtime databases for both signed and unsigned
images. A signed retest requires a working authorized database and a matching
EFI signing identity. [Mu runtime services](https://github.com/microsoft/mu_basecore/blob/cfb93724a06ff86ff5ba971413368a7809ee42a5/MdeModulePkg/Core/Dxe/DxeMain/DxeMain.c#L145) · [UEFI image validation](https://uefi.org/specs/UEFI/2.11/32_Secure_Boot_and_Driver_Signing.html#uefi-image-validation)

On a returned attempt, the shared handoff controller unloads any child,
restores the previous DTB table/CRC and frees its DTB pages only after safe
unload/restoration. Failed cleanup retains owned pages. The terminal DXE stays
resident in CpuDeadLoop after any return, so absent BDS or image unloading cannot
erase that state or invalidate retained options/context. It does not reset or
retry. Root's existing manual long-power exit is the recovery path. A successful
StartImage call or returned EFI_SUCCESS is not Linux entry evidence.

Run `python linux-launch/tests/run_host_tests.py --require-compiler` before
payload preparation, and then add `--require-dtb --dtb PATH` for the exact
matching DTB. Native tests compile the actual production policy and one-shot
handoff controller: malformed evidence, actual FDT geometry, all Linux-usable
types, overlaps/wrap, rmtfs/CMA, fixed stream short/trailing/error reads, table
CRC, exact path/artifact/mailbox contract, and authentication/options/final-gate
failures/cleanup retention. Missing compiler is explicitly UNRUN and is fatal
with the required flag. AArch64 build, actual standard-driver/security dispatch,
live memory compatibility and observed Linux/USB/network remain separate gates.

See NOTICE.runtime and ORIGIN.runtime.toml for exact derivative boundaries.
