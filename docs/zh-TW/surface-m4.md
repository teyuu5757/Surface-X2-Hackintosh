# M4 · 多核心與可用記憶體

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**[measured] 2026-12-24 · Surface 2076 的按鍵 4、5、9 實機通過，六組設定均在 QEMU 中通過。** [M3](surface-m3.md) 已記錄一次單核心實機開機和正常回到 Windows。M4 繼續使用原生 EL2、4 KiB 分頁和唯讀記憶體磁碟。未啟用頻率調節、內建 NVMe、APFS 系統卷宗或桌面。

## 實機驗收

[measured] 依結果畫面各記錄一次。按鍵 4、5 使用 4 GiB，第二個核心的親和編號分別為 `000100`、`010000`，核心與使用者空間均通過 2/2。按鍵 9 顯示 `registered=12 available=12`，兩個叢集的親和編號與裝置樹逐項相符。使用者確認測試後正常回到 Windows。按鍵 6、7、8 僅有模擬結果。

[measured] 三組均顯示 `SURFACE M4 PASS`。12 個核心均收到計時器中斷和跨核心回呼，完成繫結工作。PID 1 讀到 12,288 MiB，全部 12 個子行程結束碼為 42、訊號為 0。

## 外接媒體上的測試順序

[inference] 使用驗證過的外接診斷磁碟，保留原媒體備份與 Windows 復原選項。透過單次 USB 開機進入選單，保留現有 BootOrder。預設等待 10 秒進入 M1 v1.3，按 `2` 進入 M2，按 `3` 進入單核心 M3。先按 `4`。每次冷開機只選一組，成功後再逐步增加核心數或記憶體。保留每組結果畫面，結束後關機、拔除磁碟，確認 Windows 正常開機。

| 按鍵 | 設定 | Surface 實體核心編號 | 預期 CPU 數 | 記憶體範圍 | 使用者空間 MiB |
| --- | --- | --- | --- | --- | --- |
| 4 | A | 0、1 同叢集 | 2 | 4 GiB | 4096 |
| 5 | B | 0、6 跨叢集 | 2 | 4 GiB | 4096 |
| 6 | C | 0–3、6–9 | 8 | 4 GiB | 4096 |
| 7 | D | 0–11 | 12 | 4 GiB | 4096 |
| 8 | E | 0–11 | 12 | 8 GiB | 8192 |
| 9 | F | 0–11 | 12 | 12 GiB | 12288 |

[measured] 以 F 組為例，模擬結果畫面的最後幾行如下。每個核心的 `aff` 應唯一，`timer+` 至少為 2，`sgi+` 至少為 1，`ipi=1 work=1`。計數會隨負載變化。PID 1 印出結果後休眠，保留畫面。

```text
======== SURFACE M4   SMP + memory ========
PID=1 cpus=12 page=4096 RAM MiB=12288 check=3145740
EL0 probe + wait4 exit 42, signal 0: 12/12
SURFACE M4 PASS
```

[inference] 遇到 `firmware retained`，請先核對整個套件的檢查碼。大容量設定可能找不到足夠的連續一般記憶體，請記錄拒絕訊息並保留上次成功的結果。若停在 `PSCI CPU_ON`、異常重開機或顯示 `FAIL`，拍下含核心編號、親和性編號、傳回碼及最後記錄的完整畫面，停止增加核心或容量。下次可選單核心 M3 作對照。缺少結果畫面、只見啟動進度條或核心數不符都無法判定為通過。

## 實作與證據

- [measured] [設定表](../../tools/surface-m4/profiles.py)採用 M0、M1 和 GTDT 的量測值。兩組各六個核心，Aff2 分組，Aff1 區分組內核心，Aff0 為 0。GICD 在 `0x17000000`，第一個 GICR 在 `0x17080000`，間距 `0x40000`。B 組會跨過未啟動核心的重分配器頁框。兩組共用 SMP 排程策略，未假設效能等級。
- [upstream] k27 在 `ml_processor_register` 內啟動處理器。[次要核心入口](../../tools/surface-m4/secondary.inc)經 PSCI SMC64 CPU_ON 進入，確認 EL2 和 VHE 後設定 E2H、TGE，保持 VM=0。[驅動程式修補檔](../../patches/xnu-surface-m4/)為每個核心設定本機 GIC、實體計時器 IRQ 26 和 SGI 0。[核心檢查](../../tools/surface-m4/surface_m4.inc)等待所有核心註冊、進入排程器並收到初始 SGI，隨後逐核心繫結工作，以環狀順序發送跨核心呼叫，檢查實際接收核心、Aff2 到 Aff0、計時器增量及唯讀根掛載。
- [measured] [EFI](../../patches/efi/surface-m4/)在配置前及退出韌體服務前分別檢查[半開區間](../../tools/surface-m4/SurfaceRanges.h)。整段記憶體連同首個 2 MiB 區塊的前綴，必須先由一個一般記憶體描述元涵蓋，再由一個非執行階段載入器程式碼描述元涵蓋。拒絕保留區、重複對應、GOP 重疊、位址溢位或範圍不足。核心只接管連續區間。CRC 用於偵測核心和裝置樹混用。記憶體磁碟和僅含兩個自建程式識別碼的模組逐位元組核對。
- [measured] 4 KiB 小位址空間配置下，12 GiB 設定的預設壓縮集區會耗盡核心虛擬位址空間。M4 透過 `vm_compression_limit=1048576` 將該集區限制在 4 GiB。D、E、F 在最終版本在 QEMU 中首次通過時，XNU 管理的分頁數依序為 1,010,659、2,043,137、3,074,348。分頁數包含可用分頁，隨開機變化。12 GiB 是驗證範圍上限，其餘記憶體尚未驗收。
- [measured] 成功後唯讀 `kern.surface_m4` 的值為 `(MiB << 8) | CPU數`，失敗為零。[測試 PID 1](../../tools/surface-m4/init.c)核對分頁大小、核心數、記憶體、唯讀掛載和核心結果。每個核心對應一個子行程，每個子行程寫入並讀回 512 個私有分頁，執行 M3 探針並透過管線回報。父行程檢查所有 PID、結束碼 42、訊號 0 和寫入時複製隔離。逐核心執行由繫結的核心工作驗證，使用者行程由排程器分配。

## 本機重現

[upstream] 先完成 [M2](surface-m2.md) 與 [M3](surface-m3.md) 的工具鏈、固定輸入和本機診斷套件。保留 M3 的核心、KC、EFI、標頭檔、測試程式及 `diagnostic/`。在儲存庫根目錄執行指令。使用獲授權的本機輸入，產出僅供內部測試，禁止提交或散布。

1. 在 Linux 上使用全新目錄建置獨立的 k27 DEVELOPMENT 核心和 KC。保留 Linux 端的 M3 標頭檔、建置環境和核心配置參考。

```sh
bash tools/surface-m2/prepare-kernel.sh --m4 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m4
```

2. 將 `build/surface-m4/` 的 `kernel-surface-m4.macho`、`kc/` 按相對路徑放回 Mac。用 Xcode 建置測試程式、六個裝置樹及對應的標頭檔。

```sh
python3 tools/surface-m2/kc.py verify --m4
python3 tools/surface-m4/ramdisk.py
```

3. 將 `build/surface-m4/SurfaceM4.h` 按相同路徑放到 Linux 後建置 EFI。

```sh
bash tools/build-unixnu-efi.sh --surface-m4
```

4. 將 `build/surface-m4/efi/` 放回 Mac。沿用 M3 的量測檔案和 AArch64 EDK2 韌體變數。QEMU 11.2 的執行檔可用 `--qemu` 指定。

```sh
python3 -m unittest discover -s tools/surface-m4/tests
python3 tools/surface-m4/diagnostic.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m4/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m4/tests/run_qemu.py "$EDK2_CODE" --repeat 2 --hold 68
```

[measured] [封裝工具](../../tools/surface-m4/diagnostic.py)拒絕覆蓋既有目錄。既有套件可用同一指令加 `--verify` 檢查。重建核心、使用者空間或裝置樹後須重新產生標頭檔、EFI 和診斷套件。每次都保留 M1、M2、M3 原檔案，僅替換共用載入器及選單，並新增 M4 檔案。

[measured] [測試](../../tools/surface-m4/tests/)涵蓋 14 項主機測試。模擬器從暫存唯讀副本開機，檢查原生核心服務、唯讀根磁碟、各核心資料和 EL0 傳回暫存器。記錄及結果畫面位於 `build/surface-m4/logs/`。QEMU 使用 virt GICv4、連續的 Aff0 和邏輯分組。只有實機能確認 Surface 的稀疏 MPIDR 路由、韌體啟動次要核心與連續記憶體配置。

[measured] 上述指令共開機 25 次。六組各兩次，另有一次無偵錯器的 68 秒觀察、三個舊開機選項及九個異常案例。損壞的核心、記憶體磁碟或模組，錯誤的開機參數，缺少記憶體磁碟或裝置樹，互換同容量或不同容量裝置樹，以及記憶體不足，均在退出韌體服務前遭拒。另對 F 組執行六次專項複測。八次檢查暫存器的 F 組開機均通過，其中五次等到了較晚上線的核心。
