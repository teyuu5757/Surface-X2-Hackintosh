# Surface Pro 13 吋第 12 版 X2 Elite · M2 原生 EL2

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**內部開發驗證。** [measured] [M0 與三輪 M1](surface-probe.md) 已在目標機執行。QEMU 中的完整 k27 核心通過原生 EL2 單核、主控台和計時器驗收，獨立的核心集合測試已註冊 AMFI 並執行 PID 1 的使用者態 `dyld`。M2 已在 Surface 實機通過冷開機驗收。保留 Windows、Linux 和 M1 的復原入口，虛擬機載荷嚴禁寫入實機開機碟。

## 硬體證據與開機條件

- [measured] 三次韌體入口均為 EL2，親和性為 0。GOP 為 BGRX8，2880 × 1920，行距 11520 位元組。最大一般記憶體區段為 13 GiB。裝置樹只發布開機核心及其 GICR 的 RD 與 SGI 兩個頁框。保留其餘 11 核的量測值，不啟動其他核心。
- [measured] Windows 報告有虛擬機器監視器。[處理器登錄對應](https://github.com/Dr-Noob/cpufetch/blob/master/src/arm/midr.c)中的 `CP 4039` 在 12 核上都給出 VH=0，`CP 4038` 與韌體的 MMFR0 不同。v1.2 沒有讀取 MMFR1。v1.3 實機讀數為 EL2、`VH=1`、`GIC=3`、`HCR_EL2=0x88000010`，即 E2H=0、TGE=1、VM=0。可用 `--require-vhe` 核對 `--m0`、`--m1` 輸入中的原始欄位和解碼。載入器仍會現場檢查入口狀態。
- [measured] Windows 讀取並驗證的 [GTDT](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 給出非安全實體、虛擬、非安全 EL2、虛擬 EL2 計時器中斷號 30、27、26、0。EL2 使用 CNTHP 和 PPI 26。EL1 對照使用 CNTV 和 PPI 27。實機已收到 13 次 IRQ 26。

## 交接與觀察點

[upstream] [Arm HCR_EL2](https://support.arm.com/documentation/111107/2026-06/AArch64-Registers/HCR-EL2--Hypervisor-Configuration-Register?lang=en) 定義 E2H 與 TGE。[inference] Surface 目標用 `-v cpus=1 sheng-smp=0 surface-m2=2` 明確選擇原生 EL2，要求入口已是 EL2、VH=1、VM=0。在 EL1 才能選擇 `surface-m2=1`。載入器不會自動降級。不帶參數建置仍保留國光的 X1E EL1 程式碼與輸出目錄。

1. [measured] Surface 版 DarwinBoot 僅接受主控台 GOP，從單一高位址一般記憶體描述符申請 4 GiB 與第一個 2 MiB 區塊的前綴。前綴由載入器持有。實際實體基址與 4 GiB 長度寫入 `boot_args` 和 `/chosen/dram-*`。最後一次記憶體配置圖必須確認整個配置屬於載入器。禁止重用 Yoga 的顯示記憶體位址。
2. [measured] 退出開機服務後，綠色橫條表示載入器開始交接。載入器關閉快取和 MMU，設定並讀回 E2H/TGE，直接跳至 EL2h。洋紅色方塊表示通過 `start_first_cpu` 入口檢查。兩者都不能證明 C 初始化成功。核心沿用 VHE 的暫存器別名，切至 SP0，例外返回使用 EL2 狀態。
3. [measured] QEMU 11.2 通過 EL1 和 EL2 交接、缺少參數、層級不符、無 VHE、舊 DRAM 位址和記憶體不足七項測試。另一項測試由 Xcode 組譯真實 k27 的 `__start`、`start_first_cpu`、頁表程式碼和 `set_mmu_ttb`。在替代 `arm_init` 的測試樁裡檢查高虛擬位址、4 KiB 分頁、TTBR1、SP0 和開機參數，並透過測試向量接收 IRQ 26、執行 ERET。QEMU 韌體已設 E2H=1。下文分別驗證完整核心的虛擬記憶體、驅動程式中斷和唯讀掛載。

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

## 在 QEMU 驗證 corecrypto 註冊和 BSD 初始化

[measured] 原基準版本延長執行時，虛擬記憶體對映程式碼在 GIC 就緒前呼叫了空的 `g_crypto_funcs`，在 `crypto_random_kmem_ctx_size` 發生資料中止，FAR 為 `0x150`。預設基準版本仍只驗證早期記憶體初始化。Surface 修補程式現在會在呼叫前明確指出缺少提供者。

[upstream] 選用測試使用單獨放在 `refs/apple-corecrypto` 的 [Apple corecrypto 原始碼](https://github.com/apple/corecrypto/tree/9612a959abb6eac0aac3ee6a7245c46365c9d81b)。依[內部使用授權](https://github.com/apple/corecrypto/blob/9612a959abb6eac0aac3ee6a7245c46365c9d81b/License.txt)，僅限下載後 90 天內在自有或受控裝置上做內部安全和功能驗證。保留授權聲明，不散布原始碼、靜態函式庫或含該元件的測試核心。BSD 測試另需將 [libpthread-539.100.4](https://github.com/apple-oss-distributions/libpthread/tree/1f4f5265b319111142f1bf3a27d4484ef5a98314) 放在 `refs/apple-libpthread`。指令稿不會自動下載這兩個元件。

若已有舊的 `kernel-el2`，先另存，再依上文準備更新後的原始碼和 DEVELOPMENT 基準版本。兩次測試建置分別在 `build/surface-m2` 下產生 `kernel-surface-crypto.macho` 和 `kernel-surface-pthread.macho`。請同時保留各自的 `.crypto-hmac.json` 建置紀錄及 `License-corecrypto.txt`。靜態檢查通過後仍需執行 QEMU。

```sh
python3 tools/surface-m2/tests/test_provider.py
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 --verify-corecrypto refs/apple-corecrypto
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-corecrypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case crypto
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case timer

JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pthread
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-search
```

[measured] 每次驗證使用新產生的暫存裝置樹亂數種子和私有 QMP 通訊端。觀察程式僅記錄狀態和計數，不記錄亂數產生器的內容。下表每列包含上一列的檢查。

| 測試 | 觀察到的進度 |
| --- | --- |
| `crypto` | 在 `InitIOKit` 與 `ConfigureIOKit` 之間啟動提供者。預設開機自我測試、XNU 註冊、PRNG、摘要和 HMAC 驗證通過。虛擬記憶體對映程式碼完成每個 CPU 的亂數環境初始化，達到 `crypto_stage=4`。 |
| `timer` | 開機核心在中斷控制器尚未就緒時先安裝處理函式，再啟用 GIC。ArmCpu 收到 CNTHP 中斷 26，分派完成後 `irq_phase=0`。 |
| `pthread` | 僅含 corecrypto 的版本會在後續 BSD 初始化時因缺少 pthread 表而 panic。第二個版本完成雙向回呼註冊，建立全域雜湊表和清理回呼。 |
| `root-search` | `IOFindBSDRoot` 已開始尋找裝置，實測 `root_searches=1`、`root_vnode=0`。測試環境尚未掛載根檔案系統，也未進入使用者空間。 |

這些結果只涵蓋單一模擬 CPU 的功能驗證。它們不代表安全認證、作業系統開機成功或 Surface 實機通過。

## 唯讀記憶體磁碟掛載與 VHE 切換

[measured] 預設載入器拒絕記憶體磁碟，`root-search` 保留原本沒有根裝置的對照。獨立的 `--root-test` 建置沿用 0009、0044 和 k27 的 `mockfs`。它只接受一個 16 KiB 的 N4KROOT v1 資料磁碟、空的 16 位元組 `/chosen/memory-map/RAMDisk` 欄位和固定 EL2 開機參數，額外指定 `rd=md0`。原版 EFI、裝置樹及 EL1 輸出保持獨立。測試版不會引入 USB 或 NVMe 驅動程式。

先完成上文的基準版本及選用建置，遵守相同的內部驗證授權。用新的 `kernel-el2-root` 目錄準備原始碼。EFI 輸出到 `efi-root`，核心為 `kernel-surface-root.macho`，保留建置紀錄及授權。以下前四步在 Linux 上執行，完整迴歸測試使用上文的 Mac 環境。獨立的 VHE 測試只需要 Clang、LLD、QEMU 和鎖定版本的 DarwinBoot 原始碼。

```sh
bash tools/surface-m2/prepare-kernel.sh --root-test build/surface-m2/k27
CLANG_BIN=/usr/lib/llvm-21/bin/ bash tools/build-unixnu-efi.sh --surface-m2 --root-test
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --root-test
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-root
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case root-mount
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root
python3 tools/surface-m2/tests/vhe_switch.py --cpu max --cpu max-v8 --cpu cortex-a76 --cpu neoverse-v1
```

[measured] `root-mount` 使用 BSD 記憶體裝置。當沒有父裝置、沒有註冊 IOMedia 類別且以記憶體磁碟作為根裝置時，IOKit 沒有待發布的媒體。此處理只在測試建置啟用。階段 1 確認裝置名稱，2 表示 `vfs_mountroot` 成功，3 確認根節點、唯讀旗標及檔案系統類型，4 表示透過 VFS 從 `/probe.bin` 位移 4092 讀完 8 位元組。主機將其與本次產生的亂數比對。QEMU 透過私有 Unix 通訊端設定執行中斷點，在 `bsd_utaskbootstrap` 入口核對 PC、EL2t 及無 panic。三個反例分別驗證損壞的映像檔、殘留的 RAMDisk 位址及使用預設載入器時都在退出韌體服務前拒絕。

[measured] 資料磁碟不含可執行的使用者空間。獨立的延長執行中，首個行程初始化時 `amfi` 為空，在 `IOCurrentTaskHasEntitlement` 發生資料中止。掛載驗收不包含 APFS、系統卷宗或使用者空間啟動。另一項獨立測試從 MMU 已關閉、`HCR_EL2=0x88000010` 開始，執行載入器原有的 `DarwinEnter` 組合語言程式。四種 QEMU CPU 均切至 E2H=1、TGE=1、VM=0，維持 EL2h 和 x0。實機診斷確認交接後執行於原生 EL2。

## M2 獨立螢幕診斷

[measured] `--checkpoint-test` 單獨連結內部驗證版 corecrypto 和 pthread，在 `setconf` 呼叫 `IOFindBSDRoot` 前同步印出結果並停止，等候人工關機。它不載入根磁碟、KC 或使用者態檔案。使用原生 EL2 EFI，選單預設進入 v1.3 探針，倒數 10 秒。按 `2` 選擇 M2。QEMU 中分別驗證了逾時回退和手動選擇，螢幕截圖儲存於 `build/surface-m2/checkpoint.ppm`。觀察器檢查 EL2t、無 panic、根裝置搜尋次數為零及主控台結論。

先建置上述預設 EFI 和內部驗證相依項目。將 Linux 的 `kernel-surface-checkpoint.macho`、同名 `.crypto-hmac.json`、`License-corecrypto.txt` 及 `efi/` 依原目錄放入 Mac 的 `build/surface-m2/`。使用實測 v1.3 版本的 M1。將 `M0`、`M1_V13`、`GTDT` 指向本機三份 JSON。打包程式只在本機新建 `build/surface-m2/checkpoint/`，不覆寫舊目錄，不部署到磁碟。前述內部使用授權同樣適用。

```sh
# Linux
bash tools/surface-m2/prepare-kernel.sh --checkpoint-test build/surface-m2/k27
JOBS=8 bash tools/stage1-kernel/build-xnu-x1e.sh --surface-m2 \
  --verify-corecrypto refs/apple-corecrypto --with-pthread refs/apple-libpthread --checkpoint-test

# macOS
python3 tools/surface-probe/build.py --vhe
python3 tools/stage1-kernel/verify_stage1.py --board surface-pro-x2e --require-checkpoint
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case fallback
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case checkpoint
python3 tools/surface-m2/checkpoint.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m2/checkpoint && shasum -a 256 -c SHA256SUMS)
```

**實機冷開機 [measured]**　Surface 2076 的最後畫面顯示 `SURFACE M2 PASS`、`CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096`、`arm_vm_init stage=3 crypto=4 GIC=1` 和 `CNTHP IRQ 26 count=13 CNTFRQ=19200000 Hz`。核心依設計停在搜尋根裝置之前。關機拔除外接碟後，機主確認 Windows 正常啟動。實機 M2 至此通過，後續的掛載與 EL0 結果仍屬獨立的 QEMU 測試。

## 原生 AMFI 和 PID 1 的 EL0 驗證

[measured] 資料碟對照缺少 AMFI。獨立的 `--kc-test` 使用 k27 本身的擴充啟動流程及靜態信任快取初始化，未連結前述驗證程式庫。保留 AMFI 相依項以及 Sandbox、Quarantine、EndpointSecurity、AppleSystemPolicy 等安全擴充後，核心註冊了 AMFI 和 CoreEntitlements。觀察器核對回呼表位址所屬的擴充、政策載入記錄、corecrypto 啟動自我測試和唯讀 md0 跨頁讀取。`amfi` 在 `load_init_program` 入口暫停，沒有外部信任快取。

[upstream] `kc.py` 從上文鎖定的 DroidVM 提交讀取指令碼，以分段請求取得 macOS 27.2 26B123 的清單及未加密 vma2 核心快取。核對成員及解壓縮摘要，最多連結兩次並檢查實際區段位址。集合包含自行編譯的 XNU 和 14 個擴充，每個擴充的 `__TEXT_EXEC` 與來源逐位元組一致。僅在暫時的 QEMU 裝置樹加入虛擬機身分及本機建置記錄摘要。

[measured] PID 1 測試另需 Mac 本機 26B131 的 `launchd`、`dyld` 及對應的系統靜態信任快取。核對兩個 arm64e 切片的 Apple 簽章、識別碼、摘要、清單和快取成員關係，原樣使用一個快取模組。EFI 比對完整映像與快取，拒絕映像損壞、快取遭更動或遺失。未新增信任項目，未開啟寬鬆啟動。產生的標頭檔、兩種 PID 1 EFI、核心集合、映像和快取僅供本機虛擬機測試，禁止提交、散布或寫入 T5。

沿用上文基線及 `--root-test` 建置。將 Mac 的 `kc-test/kc27.bin` 和 `kc-test/SurfacePid1.h` 同步到 Linux 的 `build/surface-m2/` 下對應路徑。再將 Linux 的 `kernel-surface-kc.macho`、`kc-test/{surface.kc,record.json}`、`efi-pid1/` 和 `efi-pid1-hcr/` 同步回 Mac。僅執行 `amfi` 時可省略 26B131 輸入及兩種 PID 1 EFI。

```sh
# macOS
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m2/tests/pid1.py

# Linux
bash tools/surface-m2/prepare-kernel.sh --kc-test build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-test
bash tools/build-unixnu-efi.sh --surface-m2 --pid1-hcr-test

# macOS
python3 tools/surface-m2/kc.py verify
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case amfi
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --case pid1-hcr
python3 -m unittest discover -s tools/surface-m2/tests
python3 tools/surface-m2/tests/qemu.py "$EDK2_CODE" --with-k27 --with-root --with-kc --with-checkpoint
```

[measured] QEMU 11.2 三次獨立啟動均記錄了 PID 1、104 次簽章頁面檢查，以及 18 至 19 個不同位置的 51 至 52 次系統呼叫往返。觀察器以第一個 EL0 返回位址和 `dyld` 入口確定載入基址，比對 `svc #0x80` 指令、EL0 至 EL2 的例外及返回同一 ELR 的 ERET。`pid1-hcr` 另在離開 UEFI、關閉 MMU 和快取後設定並回讀 `0x88000010`，再執行正常的 VHE 切換並達到相同驗收點。該測試只重現 HCR 初值，未模擬 Surface 韌體或 GICv4。

[measured] 觀測終點為具簽章的 `dyld` 在 EL0 執行。核心回報 `vm_shared_region_start_address() returned 0x1`。這張唯讀碟沒有 dyld 共享快取與完整系統卷，尚未證實進入 `launchd` 主函式或完成子行程回收，不能據此宣稱 M3、桌面或實機通過。

此結論僅適用於 M2 的 Apple dyld 測試磁碟。[M3](surface-m3.md) 使用兩個獨立的靜態測試程式，另外驗證子行程的回收狀態。
