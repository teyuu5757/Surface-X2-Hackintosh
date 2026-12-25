# M3 · 從唯讀記憶體磁碟啟動 PID 1

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**[measured] 2026-12-24 · M3 實機功能和 QEMU 驗證均通過。** [M2](surface-m2.md) 在 Surface 上停在搜尋根裝置之前。M3 繼續啟動至 EL0，驗證實際的 `fork`、`execve`、行程間通訊和 `wait4`。範圍為 Surface 2076、原生 EL2、單核、4 KiB 分頁與 4 GiB 記憶體視窗。未包含內建 NVMe 驅動程式、APFS 系統卷宗或桌面。

[measured] 已記錄一次實機結果畫面，顯示 `SURFACE M3 PASS`、唯讀根磁碟、PID 1 回收 PID 2、結束碼 42、訊號 0。機主確認隨後正常進入 Windows。連續三次實機冷開機尚未驗證。下文三次 QEMU 開機另外計數。

## 結果畫面與實機驗收

[measured] 三次獨立的 QEMU 開機都得到以下結果。子行程編號由核心分配，驗收只要求各處一致。

```text
init pid=1  hw.ncpu=1  hw.pagesize=4096
statfs64 /  type=mockfs  root=1  readonly=1
Surface M3: PID 1 reaped pid=2 status=0x2a00
fork pid=2  /probe.bin pid=2  ppid=1
wait4 pid=2  exit_code=42  sig=0
SURFACE M3 PASS
```

[inference] 使用經過驗證的外接測試媒體，在有人在場時進行一次性開機。保留 Windows、復原入口與原媒體備份。10 秒逾時後進入 M1 v1.3，按 `2` 進入 M2，按 `3` 才進入 M3。程式印出結論後休眠，畫面持續顯示。拍下完整結果，關機拔除外接碟，確認 Windows 正常啟動。若要另測穩定性，可單獨記錄連續三次冷開機。出現 `FAIL`、異常重新開機或停在早期記錄時，記錄最後畫面並停止連續測試。請勿更改 BootOrder 或寫入內建磁碟。

| 最後看到的內容 | 排查方向 [inference] |
| --- | --- |
| `firmware retained` | 核對整個目錄的總和檢查碼、選單、ADT、驅動程式、KC 和記憶體磁碟版本。 |
| `BSD root: md0` 後沒有 PID 1 | 記錄載入 `/sbin/launchd` 前後的輸出、AMFI 訊息和任何 panic。 |
| `statfs64` 失敗 | `1` 表示根掛載或唯讀旗標不符，`2` 表示檔案系統類型不符，負值表示系統呼叫錯誤。 |
| `wait4` 或探針錯誤 | `120` 為跨頁資料錯誤，`121` 為父子關係錯誤，`122` 為管線寫入錯誤，`126` 為複製描述元失敗，`127` 為執行失敗。訊號非零也判定失敗。 |

## 開機流程與範圍

- [measured] 獨立建置的 k27 DEVELOPMENT 核心與 14 個擴充功能組成 KC。沿用 [M2 的固定輸入與連結檢查](../../tools/surface-m2/kc.py)，逐位元組核對擴充功能 `__TEXT_EXEC`。新增的 [wait4 觀測點](../../patches/xnu-surface-m3/)在回收後記錄 PID 和狀態，保留系統呼叫的原始結果。
- [measured] 唯讀 N4KROOT 包含兩個自行編譯的靜態程式。[測試 PID 1](../../tools/surface-m3/userspace/init.c) 使用 `/sbin/launchd` 路徑，不依賴 Apple 的 launchd、dyld 或共享快取。它用 `statfs64` 檢查根掛載，透過管線接收[探針](../../tools/surface-m3/userspace/probe.c)回報的 PID、PPID、核心數和分頁大小。核心透過 VFS 從位移 4092 跨頁讀取 8 個位元組，探針也會檢查映射的兩段資料。
- [measured] 兩個程式都使用本機 ad hoc 簽章與 4 KiB SHA-256 CodeDirectory。專用的 80 位元組靜態信任模組只含本次的兩個 CDHash。[EFI](../../patches/efi/surface-m3/) 逐位元組核對記憶體磁碟和模組。此開發環境顯示開發者模式已啟用，AMFI 和 Sandbox 已載入，寬鬆啟動旗標為零。這些檢查不代表 Apple 簽章或正式環境安全認證。
- [measured] [裝置樹](../../tools/surface-m3/surface_tree.py) 沿用 Surface 的 GICD `0x17000000`、開機核心 GICR `0x17080000`，省略虛擬機身分欄位。建置記錄的 SHA-384 摘要用於識別本機建置。只有 QEMU 暫存副本改用 virt 的 GIC 配置。測試未模擬 Surface 韌體或 GICv4。

## 本機重現

[upstream] 先依 [M2 指南](surface-m2.md) 準備鎖定的原始碼、Linux 工具鏈、基礎核心、M2 螢幕診斷、M1 v1.3 與對應授權。所有指令均在儲存庫根目錄執行。使用本機合法取得的相依項目，僅供內部驗證。禁止提交、散布產生的二進位檔案，或將 M2 虛擬機測試檔案寫入實機開機媒體。

1. 在裝有 Xcode 的 Mac 上準備 KC 輸入並建置測試程式。此路徑不讀取主機系統信任快取。

```sh
python3 tools/surface-m2/kc.py fetch
python3 tools/surface-m3/build.py
```

2. 保持相對路徑，將 `build/surface-m2/kc-test/kc27.bin` 與 `build/surface-m3/SurfacePid1.h` 複製到 Linux。首次建置使用全新的 `build/surface-m3/kernel-el2`。更新現有建置時先另存舊目錄。

```sh
bash tools/surface-m2/prepare-kernel.sh --m3 build/surface-m2/k27
JOBS=8 python3 tools/surface-m2/kc.py build --m3
bash tools/build-unixnu-efi.sh --surface-m3
```

3. 將 Linux 上 `build/surface-m3/` 下的 `kernel-surface-m3.macho`、`kc/` 和 `efi/` 依相同路徑放回 Mac。`M0`、`M1_V13`、`GTDT` 指向本機蒐集的三個 JSON 檔案，`EDK2_CODE` 指向 AArch64 EDK2 韌體。需要 QEMU 11.2，可用 `--qemu` 指定執行檔。

```sh
python3 -m unittest discover -s tools/surface-m3/tests
python3 tools/surface-m2/kc.py verify --m3
python3 tools/surface-m3/media.py --m0 "$M0" --m1 "$M1_V13" --gtdt "$GTDT"
(cd build/surface-m3/diagnostic && shasum -a 256 -c SHA256SUMS)
python3 tools/surface-m3/tests/qemu.py "$EDK2_CODE" --repeat 3 --hold 68
```

[measured] [打包工具](../../tools/surface-m3/media.py) 僅產生 `build/surface-m3/diagnostic/`，拒絕覆寫現有目錄。現有套件可在相同打包指令加上 `--verify` 複驗。修改測試程式後須重新建置 EFI 和診斷套件。測試在暫存的唯讀 FAT 上執行，記錄儲存於 `build/surface-m3/logs/`。

[measured] [測試套件](../../tools/surface-m3/tests/) 通過 13 項主機測試與 14 次 QEMU 開機。三次 M3 啟動透過執行中斷點讀取 EL0 結果並與核心回收記錄交叉驗證。另一次不使用除錯器，在第 1、34、68 秒核對結果畫面與計時器。兩次檢查 M1 和 M2 入口。其餘八次分別測試記憶體磁碟損毀、模組錯誤或缺失、位址欄位缺失或非零、參數錯誤、未指定記憶體磁碟和核心類型不符，都在結束韌體服務前遭拒。
