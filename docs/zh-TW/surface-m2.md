# Surface Pro 13 吋第 12 版 X2 Elite · M2 原生 EL2

**僅供開發與 QEMU 使用。** [measured] [M0 與兩輪 M1](surface-probe.md) 已在目標機執行。完整 k27 核心已連結，QEMU 中的實際 `arm_vm_init` 已在 EL2t 返回。尚未在 Surface 上執行 M2。請勿把測試程式或 M2 複製到開機碟。保留 Windows、Linux 與 M1 的復原入口。

## 硬體證據與開機條件

- [measured] 兩次韌體入口均為 EL2，親和性為 0。GOP 為 BGRX8，2880 × 1920，行距 11520 位元組。最大一般記憶體區段為 13 GiB。裝置樹只發布開機核心及其 GICR 的 RD 與 SGI 兩個頁框。保留其餘 11 核的量測值，不啟動其他核心。
- [measured] Windows 報告有虛擬機器監視器。[處理器登錄對應](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c)中的 `CP 4039` 在 12 核上都給出 VH=0，`CP 4038` 與韌體的 MMFR0 不同。v1.2 沒有讀取 MMFR1。[inference] 下次用唯讀 v1.3 第 1 頁確認裸機的 VH。若為 0，停止這條 VHE 路徑。請勿強制寫入 HCR。
- [measured] Windows 讀取並驗證的 [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 給出非安全實體、虛擬、非安全 EL2、虛擬 EL2 計時器中斷號 30、27、26、0。EL2 使用 CNTHP 和 PPI 26。EL1 對照使用 CNTV 和 PPI 27。實際 GIC 存取與中斷傳遞仍需實機驗證。

## 交接與觀察點

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) 定義 E2H 與 TGE。[inference] Surface 目標用 `-v cpus=1 sheng-smp=0 surface-m2=2` 明確選擇原生 EL2，要求入口已是 EL2、VH=1、VM=0。在 EL1 才能選擇 `surface-m2=1`。載入器不會自動降級。不帶參數建置仍保留國光的 X1E EL1 程式碼與輸出目錄。

1. [measured] Surface 版 DarwinBoot 僅接受主控台 GOP，從單一高位址一般記憶體描述符申請 4 GiB 與第一個 2 MiB 區塊的前綴。前綴由載入器持有。實際實體基址與 4 GiB 長度寫入 `boot_args` 和 `/chosen/dram-*`。最後一次記憶體配置圖必須確認整個配置屬於載入器。禁止重用 Yoga 的顯示記憶體位址。
2. [measured] 退出開機服務後，綠色橫條表示載入器開始交接。載入器關閉快取和 MMU，設定並讀回 E2H/TGE，直接跳至 EL2h。洋紅色方塊表示通過 `start_first_cpu` 入口檢查。兩者都不能證明 C 初始化成功。核心沿用 VHE 的暫存器別名，切至 SP0，例外返回使用 EL2 狀態。
3. [measured] QEMU 11.2 通過 EL1 和 EL2 交接、缺少參數、層級不符、無 VHE、舊 DRAM 位址和記憶體不足七項測試。另一項測試由 Xcode 組譯真實 k27 的 `__start`、`start_first_cpu`、頁表程式碼和 `set_mmu_ttb`。在替代 `arm_init` 的測試樁裡檢查高虛擬位址、4 KiB 分頁、TTBR1、SP0 和開機參數，並透過測試向量接收 IRQ 26、執行 ERET。QEMU 韌體已設 E2H=1。完整核心的早期虛擬記憶體測試見下文。驅動程式中斷與系統開機仍待驗證。

[measured] 第八項測試也執行了從核心修補程式編譯的 C 函式 `surface_m2_host_ready`，用 k27 的 `boot_args` 定義驗證交接。[inference] 完整核心偵錯時可讀取 `surface_m2_stage`。1 表示 C 入口檢查通過，2 表示 DRAM 與開機參數一致，即將進入 `arm_vm_init`，3 表示該函式返回後仍在 EL2。測試樁不會設定這些階段值。

## 重現

使用 Bash、Git、Python 3.9+ 與 C 編譯器。指令碼核對 [DroidVM 鎖定版本](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/configs/env.lock.json) 的 k27 原始碼樹，只套用國光的 0001、0002、0005、0031 和 Surface 修補程式。已有建置目錄需要另行保留。重新產生 ADT 時可用 `--m0` 和 `--m1` 指定本機清單與照片轉錄 JSON，另可用 `--gtdt` 指定解碼後的計時器摘要。

```sh
bash tools/surface-m2/fetch-sources.sh
bash tools/surface-m2/prepare-kernel.sh build/surface-m2/k27
python3 tools/stage1-kernel/surface_m2.py
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --adt-only
python3 tools/surface-m2/tests/test_adt.py
cc -std=c11 -Wall -Wextra -Werror tools/surface-m2/tests/window.c -o build/surface-m2/test-window
build/surface-m2/test-window
```

在裝有 EDK2 建置相依項目、Clang、LLVM、LLD 的 Linux 上建置 EFI。讓 QEMU 讀取 `build/surface-m2/efi/`，將 `EDK2_CODE` 指向 QEMU 的 `edk2-aarch64-code.fd`，按需設定 `CLANG` 和 `LD_LLD`。測試使用 TCG、暫時唯讀 FAT 和 8 GiB 客體記憶體。

```sh
bash tools/build-unixnu-efi.sh --surface-m2
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE"
```

在裝有 Xcode 的 Mac 上使用相同的 EFI 目錄與已準備好的原始碼執行第八項測試。此測試僅連結冷開機部分，使用測試版 assym 常數、堆疊和例外向量。可用 `--with-k27` 一起執行八項。記錄保存在 `build/surface-m2/qemu-*.log`。

```sh
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case k27
```

## 完整核心與虛擬記憶體測試

[measured] 在 ARM64 Ubuntu 24.04 中使用 Python 3.12 和 [LLVM 21](https://apt.llvm.org/) 建置。使用不含空格的 Linux 路徑，先完成上面的原始碼與 ADT 準備。設定 LLVM 套件來源後在專用環境安裝所列套件。預設工具鏈存放在 `build/surface-m2/linux-dvm`。也可指定準備好的 `DVM_DIR` 並略過準備指令碼。

[upstream] 這套 k27 工具鏈使用鎖定的第三方鏡像中的 `iPhoneOS26.5.sdk` 提供標頭檔和 arm64e 目標設定，編譯時指定 `XNU_TARGET_OS_OSX`。指令碼僅取出此版 SDK，依鎖定檔核對提交和 SDKSettings。它從 CLTools 套件擷取核心執行階段程式庫，從 KDK 擷取標頭檔，並產生 bin26、fakeroot 和 libfirehose_kernel.a。無需 IPSW、Darling 或手機驅動程式。所有下載與核心產物留在本機。

```sh
xargs -a tools/surface-m2/linux-packages.txt sudo apt-get install --no-install-recommends
python3 tools/surface-m2/prepare-linux.py --jobs 8
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case full
```

[measured] 完整連結產物是 22.85 MiB 的 arm64e Mach-O，未定義符號為 0。驗證器會拒絕第八項測試的替代核心。第九項測試載入同一份核心，僅在暫存 ADT 中替換 QEMU virt 的 GIC 位址和步幅，計數器設為 19.2 MHz。透過私有 QMP 通訊端讀取實際載入位址對應的 `surface_m2_stage`，確認數值為 3、PC 在高位址且狀態為 EL2t 後結束測試。記錄為 `build/surface-m2/qemu-full.log`。

[measured] 在獨立的延長執行中，`vm_map_store_crypto_init` 呼叫 `crypto_random_kmem_ctx_size` 時發生資料中止，FAR 為 `0x150`，`g_crypto_funcs` 為空，`armcpu_gic_ready` 為 0。[inference] 繼續開機前需要解決 corecrypto 在 EARLY_BOOT 前的註冊相依性。第九項通過僅證明早期虛擬記憶體初始化完成。
