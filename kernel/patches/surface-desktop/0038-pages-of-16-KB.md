<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
<!-- Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors -->
# Pages of 16 KB: what depends on the size of a page

For patch `0038`, the boot argument `surface-pages=16`. The kernel and every program get pages of 16 KB, and each page is four entries in tables with pages of
4 KB. Whoever changes a driver later: a page of the *kernel* (`PAGE_SIZE`, what `getPhysicalSegment`, `ptoa` and page numbers mean) and a page of a
*device's table* (SMMU, Stage 2, NVMe, GPU: 4096 here) are two things.

**State:** what every start has since 27.3-1.0.17, on the Surface and in the emulator (`installer/desktop.py`, `page_args`). `SURFACE_PAGES=4` in the environment builds one with 4 KB.

How sure a row is: **followed** = the call was followed to its end and every constant looked up; **read** = the place itself was read; **inferred** = concluded.

## To be changed

| Place | With pages of 16 KB | Sure | State |
|---|---|---|---|
| `arm_init.c`, `commpage.c`, `vm_shared_region.c`, `mach_loader.c` | upstream had set 4 KB here | followed | in 0038 |
| `0024`, `pmap_forget_here()` | forgot one of four entries: a program could fault for ever | followed | in 0038 |
| `0024`, `pmap_enter_pte()` | four plain stores instead of an exchange that releases: another core could see a page before its zeros | followed | in 0038, with the argument |
| Apple's `write_pte_fast()` | wrote the first of the four first. A page that is taken away under its own lock (`pmap_page_protect`) could then overwrite three entries of the page that came next: a program would fault for ever | followed | in 0038: the first is written last |
| `vm_compression_limit=8388608` in the start line | Apple counts it in pages: 128 GB of addresses for compressed memory instead of 32, of 80 there are. The kernel ended before its zones were made | found in the emulator | in 0038: counted in 4 KB. The other arguments in the start line count megabytes, processors or nothing |
| `io_map.c`, devices before the memory is managed | counted the size of a device and not where it begins in its page: the next could have come over its end. Here that place was always 0 with 4 KB | followed | in 0038 |
| `0025`, `0032`, memory prepared around a fault | counted in pages what was meant in bytes | followed | in 0038 |
| `0036`, `pmap_adopt_outside_page()` | tried the first 4 KB of a page only | followed | in 0038 |
| `platform/smp/surface_m4.inc` | took the number of pages for units of 4 KB and called the start incomplete | followed | done, harmless with 4 KB |
| `platform/MoreMemory.h`, `MoreBoard.h` | handed over numbers of 4 KB pages, which the kernel refuses: 2.2 GB less. Now it gets whole pages of its own, of which every part may be taken | followed | done, `tests/platform/memory.cpp` with both sizes |
| `tests/storage/VirtBoard.h`, the emulator's taker of that memory | handed over numbers of 4 KB pages too: in the first runs with 16 KB 3 GB were missing | found in the emulator | done; `off WORK pages` looks at it |
| `drivers/storage/StorageMapper.inc`, `beside` | asked with such a number whether a page is ours: USB would refuse memory beside the window | followed | done |
| TurnipMetal `kernel/GpuCache.cpp`, `GpuCacheSetWriteCombined()` | counted page numbers in 4096: would have changed the cache attributes of other pages | followed | done, `patches/0015` of the GPU, host cases with both sizes |
| TurnipMetal `kernel/GpuMemory.cpp`, the driver's own buffers | as small as 4 KB: a page with somebody else's data in it would have become write-combined, and what was in the cache of it lost | followed | done, `patches/0015`: whole pages. On the Surface since 27.3-1.0.9 with pages of 4 KB, no change seen |
| Cacheable windows onto memory, next table | 16 KB are mapped where fewer are checked | read; that reading ahead into a neighbour can stop the machine is inferred | done: exact windows, `0040` and `platform/handoff/ExactWindow.h` |
| `tests/kernel/kc_guest.py`, `userspace/smp`, `userspace/storage` | expect 4096 | read | right as it is: these small starts have a line of their own without the argument, and so 4 KB |

## Cacheable windows onto memory that is not the kernel's

The processor may read ahead in these, so what is mapped has to be checked, not what was asked for. Rule: if any part of the 16 KB is neither surely ours nor
ordinary memory that nobody protects, the window is refused with a line in the journal. It is not mapped without the cache instead: the same page may be in use with it.

| Window | Size, place | Neighbours within 16 KB | Verdict |
|---|---|---|---|
| Wi-Fi's pool (`WifiBoard.h`) | 16 to 128 MB, on 16 MB (`WifiReserve.h`) | none | safe, followed |
| Display store and cursor (`DisplayBoard.h`, `ScanStore.h`) | 128 KB or 2708 x 16 KB, on 16 MB | none | safe, followed |
| External display's store (`ScreenHead.h`) | `M7_SCREEN_STORE`, on 16 MB | none | safe, place followed |
| Video, audio, NPU firmware (`HardBoard.h`, kind `Ram`) | fixed, all on 16 KB | none | safe, followed |
| Wi-Fi's events (`WifiBoard.h`, `eventsView`) | rounded to 16 KB before the check | checked with it | safe, followed |
| SMMU tables, directories and queues: `MoreBoard.h` (`view`), `DiskBoard.h` (`command`), `DisplayBoard.h`, `WifiBoard.h` (`memory`), `ProbeKernel.h` (`view`) | 8 bytes to 64 KB, anywhere | see below | exact window: nothing but the pieces of 4 KB that were asked for |
| Pages of the firmware's data that are added up: `MoreBoard.h` (`sum`) | whole pages of the kernel, up to 256 KB | all of it is checked to be readable (`plain`) | safe, followed |
| The picture of the start (`SurfaceDisplay.cpp`) | the panel's, 1350 x 16 KB, from the firmware | none: `picture=2/2` and zeros in the line `Surface M64 beside` | safe, measured with 27.3-1.0.15 |
| Firmware files from the loader (`X1EWifi.cpp`, `X1EBluetooth.cpp`, `GpuAddon`) | any size, on 16 KB in the loader's own piece, and what follows begins on 16 KB too (`DarwinBoot.c`, `Layout->Addon`, `Layout->Policy`) | none | safe, followed |

Windows onto registers are mapped as device memory. The processor does not read ahead there, and a larger window only shows more registers. The loader's record for switching
off (`SurfaceOff.cpp`, one page of 4 KB out of 64 that the loader reserves) is mapped in the same way; its tables have pages of 4 KB of their own (followed).

### Why exact windows and not a wider check

Counted on the Surface (`Surface M64 beside`, 27.3-1.0.10, with pages of 4 KB): what shares a block of 16 KB with the tables and queues.

| Place | Clean | Neighbours that are not |
|---|---|---|
| Tables of the apps SMMU (display), directory and device entries of the PCI Express SMMU (disk, Wi-Fi) | 12 of 12, 1 of 1, 1 of 1 | none |
| Tables of the PCI Express SMMU (`MoreMemory.h`) | 24 of 29 | 7 pages of 4 KB in reserved memory, `(0/8x7)`. For whom, the map does not say |
| The PCI Express SMMU's queues (disk, Wi-Fi) | 0 of 2 | 2 pages of the firmware's start data that it has closed itself, `(4/10x2)`: no reading allowed, or no translation. Probably guard pages of its allocator (inferred) |

- A wider check would refuse both queues. The internal disk's driver needs the command queue, so macOS would be without its disk.
- A table that cannot be read means that none of the firmware's data is taken, so these cannot be skipped either.
- To read the two closed pages once and catch the error would show whose they are, or stop the machine. It would save nothing.
- None of the neighbours lies in a piece that `glymur.dtsi` gives to another processor. That list begins at 0x81400000 and names neither the hypervisor nor the secure world.

The disk's and Wi-Fi's windows onto the queues stay open as long as their drivers run. The others are for one look, and `windows=0` at the end of the line `Surface M64 memory` says that
none of the platform driver's was forgotten.

## Safe as it is

| Place | Why | Sure |
|---|---|---|
| Internal disk (`NvmeDisk.h`, `DiskBoard.h`), Thunderbolt disk (`CableDisk.h`) | one contiguous buffer of the driver's own, data is copied; queues, PRP lists, Stage 2 and lent memory lie in the driver's own pieces | followed |
| USB (`StorageMapper.inc`, `Dma.h`) | the mapper belongs to its controller (`fIsSystem=false`), so IOKit adds the offset to our address and rounds nothing (`IODMACommand.cpp`, `fLocalMapperAlloc`); every 4 KB has an entry of its own | followed |
| Video (`VideoEngine.h`, `PictureCopy.h`) | pictures are copied; the unit's table takes steps of 4 KB of any longer piece | followed |
| NPU (`NpuBoard.h`, `NpuSession.h`), camera, sound, network ring | asked for in 16 KB already, tables in steps of 4 KB. 16 KB are no longer "more than a page", so the kernel stops asking for one contiguous piece | read |
| GPU memory of programs (TurnipMetal `GpuMemory.cpp`, `GpuUserClient.cpp`) | objects in whole pages; the page that programs read is 16384 bytes | followed |
| GPU, sparse textures (`backend/sparse.cc`) | the 4096 there is the GPU's page in a request to bind | followed |
| Display (`SurfaceDisplay.cpp`, `DisplayDomain.h`) | takes pieces of any length from 4 KB on | read |
| Wi-Fi's transfers (`X1EWifi.cpp`, `pDmaMap`) | only addresses inside the pool | followed; the ath12k objects were not read |
| Loader, `installer/` | the window's start and size and the pieces beside it are multiples of 16 KB; the kernel rounds the end of its data itself | followed |
| `drivers/usb/X1EUsbXhci.cpp` | not built | followed |
| Commpage with four entries | the function that changes its attributes writes all four; Apple's random place for its code page would not fit, and `CONFIG_ARM_PFZ` is off here | followed, in the binary too |
| `0010`, `0029`, `0030`, signatures | ask for the size at run time and do nothing with 16 KB | followed |
| Aperture rights, `ml_static_protect`, page tables, small windows | Apple's code for four entries, unchanged | read |

## On the Surface

Started with 16 KB for the first time as 27.3-1.0.16 on 2027-01-02, with the core and the drivers of 27.3-1.0.15. All drivers came up, and the programs of `diagnostics/pages.sh` found
nothing wrong on twelve cores, nor `fill` with 18 GB, of which 9 GB were swapped out and came back. Measured about 300 s after the start, the middle of three runs, both after the same
work: 16 KB of new memory 2466 ns with pages of 4 KB and 815 ns with 16; starting `zsh`, `perl` and `osascript` 2.58, 8.93 and 31.33 ms, and 2.25, 7.94 and 28.17. The kernel itself
needs about 270 to 300 MB less. Not compared yet: the disk and swap on the same evening, and making a thread, whose runs spread too far.

The whole start line is compiled into the loader, so the size belongs to a version and cannot be changed in the menu; the last one with 4 KB is 27.3-1.0.15. Nothing on the disk is known
to depend on the size from one start to the next (read); `tests/system/run_internal.py off WORK back` is the test for it, with 16 KB first and then 4 KB on the same disk (passed).

A reason of its own for 16 KB: Apple counts some limits in pages. Background programs may hold 50000 of them at the most before they are compressed (`VM_PAGE_BACKGROUND_TARGET_MAX`),
which is 195 MB with pages of 4 KB. With 16 KB it is a 25th of the memory, 655 MB here, as on a Mac of this size (read).

## Left as Apple has it

- `pmap_page_protect()` writes its note that a page is compressed before it has told the cores. In between another core can enter a new page at the same address, and for that
  moment a third one may still write to the old page. It takes an interrupt in just that place, and the program would have to give the address back and take it again
  meanwhile. Inferred, not tried; it is so with any size of a page and on a Mac.

## Signatures

With 16 KB a page and a signed block have the same size. Each page is compared with the file's signature before a program may use it, by Apple's own way; the tables
of digests for 4 KB (`cs_native4k_*`) are not made. A file that is signed in blocks of 4 KB is compared block by block. The rule is the same as with 4 KB.

## What programs see

`vm_page_size`, `hw.pagesize` and the commpage say 16384, and maps of programs and the shared region are in 16 KB. All follow the one switch.

## Swap and compressed memory

The key for swap files is made anew at each start (`swap_crypt_initialize`), so a file of an earlier start is never read, whatever the size was. The compressor asks for
the size at run time and has code for both; that for 16 KB has never run here. Its packed fields are made for 16 KB (`c_size` 14 bits, `c_offset` 16 bits in steps of
4 bytes, 22 bits for the 419430 pieces that 32 GB make, of 64 KB each; read). The routine that compresses 16 KB (`WKdm_compress_16k`) was tried on a Mac: about 36000 pages of 12 kinds, compressed
and restored, none wrong (measured).

## Not known

Apple's own extensions in the collection can only be judged from outside. They come from a system with pages of 16 KB. And Apple's code for four entries
last ran on devices of 2014, without what was added to the kernel since.
