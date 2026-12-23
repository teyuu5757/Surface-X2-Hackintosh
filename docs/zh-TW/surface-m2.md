# Surface Pro 13 吋第 12 版 X2 Elite · M2 原生 EL2

**僅供開發與 QEMU 使用。** [measured] [M0 與兩輪 M1](surface-probe.md) 已在目標機執行。M2 在 QEMU 執行了 k27 的冷開機組合語言程式碼。完整核心尚未連結，尚未在 Surface 上退出 UEFI 開機服務。請勿把測試程式或 M2 複製到開機碟。保留 Windows、Linux 與 M1 的復原入口。

## 硬體證據與開機條件

- [measured] 兩次韌體入口均為 EL2，親和性為 0。GOP 為 BGRX8，2880 × 1920，行距 11520 位元組。最大一般記憶體區段為 13 GiB。裝置樹只發布開機核心及其 GICR 的 RD 與 SGI 兩個頁框。保留其餘 11 核的量測值，不啟動其他核心。
- [measured] Windows 報告有虛擬機器監視器。[處理器登錄對應](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c)中的 `CP 4039` 在 12 核上都給出 VH=0，`CP 4038` 與韌體的 MMFR0 不同。v1.2 沒有讀取 MMFR1。[inference] 下次用唯讀 v1.3 第 1 頁確認裸機的 VH。若為 0，停止這條 VHE 路徑。請勿強制寫入 HCR。
- [measured] Windows 讀取並驗證的 [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 給出非安全實體、虛擬、非安全 EL2、虛擬 EL2 計時器中斷號 30、27、26、0。EL2 使用 CNTHP 和 PPI 26。EL1 對照使用 CNTV 和 PPI 27。實際 GIC 存取與中斷傳遞仍需實機驗證。

## 交接與觀察點

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) 定義 E2H 與 TGE。[inference] Surface 目標用 `-v cpus=1 sheng-smp=0 surface-m2=2` 明確選擇原生 EL2，要求入口已是 EL2、VH=1、VM=0。在 EL1 才能選擇 `surface-m2=1`。載入器不會自動降級。不帶參數建置仍保留國光的 X1E EL1 程式碼與輸出目錄。

1. [measured] Surface 版 DarwinBoot 僅接受主控台 GOP，從單一高位址一般記憶體描述符申請 4 GiB 與第一個 2 MiB 區塊的前綴。前綴由載入器持有。實際實體基址與 4 GiB 長度寫入 `boot_args` 和 `/chosen/dram-*`。最後一次記憶體配置圖必須確認整個配置屬於載入器。禁止重用 Yoga 的顯示記憶體位址。
2. [measured] 退出開機服務後，綠色橫條表示載入器開始交接。載入器關閉快取和 MMU，設定並讀回 E2H/TGE，直接跳至 EL2h。洋紅色方塊表示通過 `start_first_cpu` 入口檢查。兩者都不能證明 C 初始化成功。核心沿用 VHE 的暫存器別名，切至 SP0，例外返回使用 EL2 狀態。
3. [measured] QEMU 11.2 通過 EL1 和 EL2 交接、缺少參數、層級不符、無 VHE、舊 DRAM 位址和記憶體不足七項測試。另一項測試由 Xcode 組譯真實 k27 的 `__start`、`start_first_cpu`、頁表程式碼和 `set_mmu_ttb`。在替代 `arm_init` 的測試樁裡檢查高虛擬位址、4 KiB 分頁、TTBR1、SP0 和開機參數，並透過測試向量接收 IRQ 26、執行 ERET。QEMU 韌體已設 E2H=1。真實 C 初始化、完整 locore、ArmCpu 驅動及系統開機仍未驗證。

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

完整連結需要 Linux 上已準備好的 `DVM_DIR`，包括 bin26 的 target-clang、target-clang++、gunyah-linux.mk、fakeroot、KDK 標頭檔、libfirehose_kernel.a 和 IIG 輸出。此入口仍在開發，相依項目齊備後才能驗證連結。完整檢查要求實際 VM 與平台符號，會拒絕上述測試樁。

```sh
bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e
```
