# M5 · USB 儲存與 macOS 27.3 開機

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**M5 · 暫時完成**

[measured] 實機已從外接 SSD 啟動 26C60 桌面，並透過第二個 USB-C 連接埠使用滑鼠。目前的單一桌面套件為 [Tablet r15](surface-m6.md)。

[inference] 後續個別複測實機 USB 鍵盤輸入、APFS Data 使用者檔案寫入與讀回、30 分鐘輕載和連續三次冷開機。整機流暢度仍待最佳化，自動旋轉歸入 M6。

**[measured] 2026-12-24 · Surface 2076 已從直連的 T5 進入 26C60 桌面，透過另一個 USB-C 連接埠的擴充座可以移動滑鼠游標。** 本階段延續 [M4](surface-m4.md) 的原生 EL2 VHE、12 核、12 GiB 記憶體視窗和 4 KiB 頁。

## 開機流程對照

M5 的相容性目標是透過軟體相容層和本機準備的系統映像檔驗證可操作桌面，涵蓋 WindowServer、USB 鍵盤滑鼠、APFS Data 讀寫與持續運作。

[upstream] 國光的 26C60 桌面流程從 Insyde UEFI 進入 UniXNU 和 DarwinBoot，再交接給 Gunyah 下的 EL1 XNU。系統磁碟先經 Apple 安裝程式建立，實機使用經 hosted 流程準備的副本和開發相容設定。[原版開機鏈](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-TW/architecture.md#L5-L16) · [原版系統磁碟說明](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-TW/install.md#L118-L129)

[measured] Surface 的 26C60 EL2 QEMU 診斷已掛載 System、Preboot 和 Data，並啟動 `launchd`。AppleImage4 通過 Cryptex 簽章、身分與版本策略驗證，隨後在防重播驗證記錄 `unable to obtain previous stage digest` 並拒絕掛載。獨立複測的 `pid1-hcr` 在 EL2 完成 104 次簽章頁面檢查並執行 Apple 簽署的 `dyld`。該複測涵蓋使用者空間的程式碼簽章。

[inference] 上述保留簽章驗證的診斷僅作為歷史實驗記錄。M5 沿用上游相容路線：準備腳本解除 System 卷封印並把 OS/App cryptex 內容鋪到 Preboot，核心以 `lp-sip0` 掛載未認證根卷並在 `launchd` 之前掛載 Preboot。dyld 直接從預鋪檔案找到共享快取，全程不請求 Cryptex graft、ignition blob 或上一階段摘要，該路徑在 EL1 與 EL2 下完全一致。Apple 的文件說明了 iBoot 如何發布 Cryptex 清單的驗證依據，即已停用實驗試圖滿足的機制。[Apple LocalPolicy 文件](https://support.apple.com/en-gb/guide/security/secc745a0845/web)

## 26C60 桌面相容性診斷

[upstream] 延續國光專案的 26C60 vma2 核心集合與 macOS 27.3 系統磁碟方案，使用 [xnulinux 原版系統磁碟準備腳本](https://github.com/AFK-surf/xnulinux/blob/4dd4027498bb24ceaf84b9903b94004a89b9d973/scripts/mk-macvm-disk.sh)。該腳本將 Cryptex 內容複製至 Preboot，補齊 live System 缺少的程式庫，安裝 CPU Metal 外掛程式和本地測試帳戶。

[measured] 兩組 26C60 核心集合均有 106 個成員，驗證保留的 Apple 驅動程式碼與原始集合一致。軟體 AES、EAN、CPU Metal 和 Ethernet 使用原版實作與中繼資料。原版 `X1ENVMeBlock` 將儲存介面標記為 `Virtual Interface` 和 `Internal`。Surface 僅對目前 USB 控制器下經 GPT 驗證的兩個開機分割區發布這兩個屬性，以符合原本的 live APFS 掛載路徑。QEMU 已以讀寫方式掛載 Preboot 和 Data，並從 Data 讀回 4096 位元組校驗檔案。TimeSync 原版服務順序等待 `X1EEthernet` 發布內建 en0。補齊該驅動後 QEMU 確認時鐘管理器完成註冊。測試環境保持離線。

[measured] 早期 Surface 顯示移植在 WindowServer 首次提交空交換請求時，於 `IOMobileFramebufferLegacy::dropSwap_gated + 0x100` 觸發核心異常。恢復原版佇列完成邏輯後，虛擬機完成首次空交換並繼續運作超過六分鐘。桌面版同時沿用該 GOP 驅動已完成畫面重複使用和暫存交換通知的邏輯。

[measured] WindowServer 首個 800×600 畫面採用 `&BGA` 格式，第 0 平面的列長為 3328 位元組，元素為 4 位元組。沿用原版 GOP 驅動的線性平面處理後，成功輸出 BGRA 畫面及蘋果圖形開機進度列。從單一 USB 映像檔開機的虛擬機在繪圖測試結束後也通過 Data 檔案讀回驗證。

[upstream] [DroidVM 首次登入紀錄](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/TODO.md) 描述了 loginwindow 持有圖形工作階段，導致桌面元件延遲啟動的情況。系統磁碟準備工具可將原版一次性 `--run` 工作安裝至獨立的準備映像檔副本。工作等待本地測試帳戶的 GUI 工作階段建立，留出 120 秒正常啟動時間，再用 `launchctl kickstart` 啟動缺少的 Dock、Finder 或 SystemUIServer。[measured] QEMU 中三個代理程式均已透過該工作啟動。

[measured] 隨後的 80 分鐘診斷啟動中，帳戶更新程式正常結束，loginwindow 回報 `ContinueAfterDesktopReady`。USB 滑鼠可移動可見游標，鍵盤快捷鍵開啟 Finder 的「前往檔案夾」面板與 Finder 視窗。停止後 Data 校驗檔案讀回通過。執行期間 Finder 的 LaunchServices 資料庫仍在初始化，WallpaperAgent 回報空拍桌布建立逾時。

[measured] 一輪並行的 12 核 TCG 測試在首次登入啟動服務期間，於虛擬機器時間 2743 秒觸發 ticket spinlock 逾時。[upstream] DroidVM 為由宿主機排程的虛擬 CPU 使用 `ml-timeout-lock-scale=40` 和 `ml-timeout-debug-ack-scale=100`。Surface 的 QEMU 啟動包沿用這兩個參數。[DroidVM 啟動參數](https://github.com/Droid-VM/macOS-DroidVM/blob/68afa90f8a39b41d1dfbfc30572a0a3b71986007/scripts/droidvm-app.py)。

[measured] 使用已完成原生首次登入的準備磁碟後，單一 USB 映像檔在 TCG 宿主機時間約 23 分鐘完成圖形啟動進度條、27 分鐘出現 Dock。系統回報 `LoginComplete`，顯示 Finder 選單及完整的「工具程式」目錄，USB 滑鼠移動游標，USB 鍵盤在 Spotlight 輸入字元。操作者在 80 分鐘結束觀察，期間未見核心 panic，獨立讀回 Data 中的 4096 位元組校驗檔案。首次登入服務初始化期間，應用程式圖示與 Spotlight 索引產生較慢，QEMU 鍵盤 0627:0001 跳出了鍵盤設定輔助程式。

[measured] 從已初始化的 Data 副本再次啟動，依原版鍵盤類型設定方式匹配 QEMU 0627:0001，系統也回報 `LoginComplete`。原版一次性任務透過 `open` 啟動終端機。TCG 宿主機時間 44 分鐘時，原生 macOS 桌布、Dock、狀態選單與軟體繪製的滑鼠游標均已實際顯示。

[measured] 互動觀察中，終端機顯示本地 zsh 提示符號，虛擬 USB 鍵盤執行 `echo surface-m5-desktop>m5-gui.txt`、`cat m5-gui.txt` 和 `sync`。終端機顯示預期內容，獨立唯讀的虛擬機器磁碟副本逐位元組驗證該檔案與 4096 位元組 Data 驗證檔案均通過。Data 卷也新建了 39507 位元組的終端機偏好檔案和 zsh 工作階段紀錄。

[measured] 本輪互動觀察在 30 分鐘驗收區間完成前停止。上述檔案讀回取自觀察期間的唯讀磁碟副本。

[measured] 2026-12-24，在 Apple M4 Pro 上以 QEMU 11.2.0 和 12 個 TCG 虛擬 CPU 啟動。確認 Finder、Dock 和 USB 輸入可用後，持續觀察桌面 30 分 3 秒。51 次 APFS 採樣均符合預期的卷掛載和 Data I/O 狀態，期間未見核心 panic。停止虛擬機器後，唯讀驗證 4096 位元組 Data 標記通過。啟動應用程式期間 Dock 曾將終端機標示為無回應，最終 `m5-gui.txt` 驗證失敗，互動驗收指令碼以狀態 1 結束。

[measured] 為減少 TCG 執行初次帳戶遷移的時間，使用 xnulinux 的 `tools/hosted/gui-user.py` 初始化獨立的原始安裝器磁碟副本，再透過 Apple Virtualization.framework 啟動。45 秒出現原生虛擬機器桌面，停止後 GPT 和 APFS Data 檔案系統驗證通過。原版準備腳本的 `SRC` 可使用已完成首次本地登入、且屬於同一 26C60 卷組的原生安裝器磁碟。

### 診斷映像檔建置紀錄

先依下方「系統磁碟驗證」使用自備的 26C60 IPSW 產生並驗證安裝程式磁碟。保留原始安裝映像檔及 `verified/`，在 Mac 上執行原版準備腳本。使用 xnulinux 的 `XnuCpuMetal.bundle`（實測使用 v2026.12.7），將 `GPU` 設定為其絕對路徑。使用已首次登入的安裝程式副本時，將 `SRC_DISK` 設定為其磁碟映像絕對路徑。

```bash
B="$PWD/build/surface-m5"
T="$PWD/tools/surface-m5"
mkdir -p "$B/empty-apps"
sudo -v
(
  umask 022
  cd refs/AFK-surf_xnulinux
  SRC="${SRC_DISK:-$B/vm-26C60/disk.img}" OUT_DIR="$B/macvm-original" \
    GPU="$GPU" APPS="$B/empty-apps" \
    bash scripts/mk-macvm-disk.sh
)
python3 -B "$T/desktop.py" "$B/macvm-original/mac.img" --workspace-copy "$B/macvm-workspace"
D="$B/macvm-workspace/mac.img"
python3 -B "$T/desktop.py" "$D" --identity-only
```

在 Linux 建置環境沿用 M2–M5 的原始碼、工具鏈和 SDK 標頭檔，同時準備原版 26C60 vma2 kernelcache（`build/26C60/kc-26C60-vma2.bin`）、本地 `26C60/machine.env` 及含 SMMU 長度欄位的 URS0 實測報告（本次為 `v35probe.json`）。網路標頭檔沿用原版建置採用的 IONetworkingFamily-188。

```bash
git clone --depth 1 --branch IONetworkingFamily-188 \
  https://github.com/apple-oss-distributions/IONetworkingFamily.git build/IONetworkingFamily-188
export X1E_KC_PROFILE=26C60
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt-apfs --build-kernel
python3 -B tools/surface-m5/collection.py --storage "$USB_REPORT"
```

將 `build/surface-m5/26C60/` 下的核心及兩組 `m5.kc`、`record.json` 按原路徑複製回 Mac，產生匹配的開機參數和裝置樹。

```bash
python3 -B "$T/desktop.py" "$D" --virt
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT"
```

將各自的 `SurfaceM5.h` 同步至 Linux 對應目錄，再建置 EFI。

```bash
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs
X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m5-storage
```

取回對應的 `efi/`，在 Mac 上產生兩組獨立的單一選項 ESP，先保留既有輸出目錄。

```bash
python3 -B "$T/desktop.py" "$D" --virt --stage "$B/26C60/virt-apfs/esp"
python3 -B "$T/desktop.py" "$D" --storage "$USB_REPORT" --stage "$B/26C60/storage/esp"
cp -c "$D" "$B/26C60/storage/surface-m5-26C60.img"
cp -c "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img"
```

在有 `sgdisk`（gdisk）及 `mtools` 的 Linux 環境，對共享的映像檔副本執行以下命令。組裝程式保留安裝程式的三個 GPT 分割區及 ID，追加 512 MiB ESP，逐項讀回驗證開機檔案。

```bash
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/storage/surface-m5-26C60.img" "$B/26C60/storage/esp"
python3 -B tools/surface-m5/desktop_disk.py "$D" "$B/26C60/virt-apfs/mac-26C60-virt.img" "$B/26C60/virt-apfs/esp"
```

在 Mac 上記錄 Surface 診斷映像檔的 SHA-256 摘要。

```bash
(cd "$B/26C60/storage" && shasum -a 256 surface-m5-26C60.img > surface-m5-26C60.img.sha256)
```

QEMU 從虛擬 USB 映像檔自帶的 ESP 開機，測試程式只向暫存副本開放寫入。

```bash
python3 -B tools/surface-m5/tests/run_desktop.py "$EDK2_CODE" "$B/26C60/virt-apfs/mac-26C60-virt.img" --timeout 2400 --seconds 1800
```

進行桌面互動驗收時，在測試命令中加入 `--gui --timeout 7200`。測試程式透過輸出目錄下的 `events.json` 接收 QMP USB 鍵盤及滑鼠事件批次。確認可見桌面與 USB 互動後，在本機輸出目錄建立 `desktop-ready`，開始計持續運作時間。在觀察期間透過虛擬機鍵盤將 `surface-m5-desktop` 和換行寫入 `~/m5-gui.txt`，結束後唯讀掛載虛擬機的 Data 卷驗證該檔案。

### 實機驗收

[measured] 2026-12-24，Surface 2076 從直接連接的 T5 啟動 26C60，內建螢幕顯示 Finder 選單和 macOS 桌布。同一次開機的後續照片顯示了 Dock、狀態列圖示和桌面小工具。鍵盤和滑鼠透過另一個 USB-C 連接埠上的 Type-C 擴充座連接，無法使用。

[inference] 首次進入桌面的版本僅接管 URS0 USB 控制器。開機時僅接受已實測的 SuperSpeed 連接狀態，T5 和鍵盤滑鼠共用同一個擴充座的接法需另行驗證開機。[控制器選擇](../../tools/surface-m5/SurfaceHost.cpp) · [開機連接檢查](../../tools/surface-m5/Stream.h)

[measured] T5 直接連接，鍵盤和滑鼠擴充座接在另一個連接埠。唯讀探針輸出 `M5 ROUTE PASS`。URS1 位址為 `0x0a800000`，連接遮罩為 `1`。Stream ID `0x1460` 唯一符合槽 4，`SMR=80001460`、`S2CR=03000003`，另外四條路由共用 CB3。xHCI 命令與狀態暫存器分別為 `0x00000000` 與 `0x00001019`，狀態位元 12 表示主控制器內部錯誤。[xHCI 5.4.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=363)

[measured] 主機模擬測試中，兩個控制器使用獨立的 DMA 上下文。URS1 路由切換失敗時，主控制器的上下文和路由維持原值。

[measured] 獨立輸入診斷復原並接管了 URS1，最終畫面為 `stage=5`、`step=0x30`。URS0 使用 CB106，URS1 使用 CB105。URS1 狀態為 `0x18`，共 47 次映射、146 次中斷投遞，上下文錯誤位元為零，列舉到一個 USB 裝置。GPT 檢查傳回零，鍵盤和滑鼠均未辨識。同一個擴充座接到 Mac 後辨識為 `05e3:0608` USB 2.0 集線器，其下有鍵盤、滑鼠和 HDMI Billboard 介面。滑鼠也會回報開機鍵盤介面。

[measured] 後續實機測試經 URS0 一次讀回並驗證了 T5 的 GPT 標頭，讀取錯誤與映射拒絕均為零。URS1 仍回報零個集線器連接埠和零個 HID 介面，唯一的 USB 裝置項目尚無 VID 和 PID 屬性。`PORT1=0x0e000e63` 表示已連接並啟用的高速 USB 2.0 連接埠處於 U3。[xHCI 4.15.2.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=256)

[measured] 主機暫存器模擬重播上述連接埠狀態，驗證驅動送出至少 20 毫秒的 Resume 訊號，並僅在連接埠仍處於 Resume 時請求 U0。開機階段的重試次數有限。USB 2.0 喚醒及鍵盤滑鼠輸入仍待實機確認。

[measured] 首個 26C60 雙埠桌面版保留 106 個成員。與首次進入桌面的版本相比，核心和 99 個 Apple 元件的可執行程式碼、裝置樹、信任快取及開機參數一致。在 QEMU 中新套件到達 EFI 交接點，混入舊核心集合後遭到拒絕。另行測試的虛擬 USB 控制器通過鍵盤滑鼠和磁碟讀取測試，以及缺少鍵盤、缺少滑鼠和資料損毀三種反例。

在 26C60 桌面建置中，為 `collection.py` 和 `desktop.py` 的 `--storage` 命令加上 `--urs1`，EFI 使用 `--surface-m5-storage-urs1`。雙埠版目錄為 `26C60/storage-urs1`。驅動程式等 URS0 註冊開機媒體通知後才啟動 URS1。建置前用 `export-headers.sh` 匯出同一套 SDK 內的 `USBDriverKit` 和 `IOKit` 標頭檔。

[measured] 首次雙埠桌面實測時已啟用根連接埠喚醒功能，擴充座上的鍵盤和滑鼠仍無反應。該次測試沒有擷取連接埠狀態，無法確定裝置辨識停在哪一步。

[upstream] Yoga 使用 [I²C HID](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/docs/zh-CN/architecture.md#L43-L44) 連接內建鍵盤和觸控板。針對外接 USB 裝置，[主機驅動程式](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L1298-L1318) 透過 `regWrite32` 嘗試阻止根連接埠進入 U3，並執行[喚醒執行緒](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L324-L328)。[PR #27](https://github.com/sqlsec/Snapdragon-Hackintosh/pull/27) 另處理了根連接埠已恢復而下游仍暫停的情況。該專案在 Yoga 上用網路卡和硬碟驗證下游修正。

[inferred] Surface 的下游連接埠也可能暫停。備用喚醒邏輯最多觀察 URS1 高速 USB 2.0 根連接埠 10 秒，主動喚醒最多三次。鍵盤和滑鼠事件驅動程式出現在兩個不同的下游連接埠後提早停止。確認中斷連線再接上即可重新啟動此流程。對直接連接的 `05e3:0608`，在首次讀取子裝置描述元前檢查對應連接埠，僅在連接、供電、啟用、暫停且沒有待處理的變更時要求恢復。

[measured] 主機模擬涵蓋複合滑鼠、兩個獨立連接埠、中斷後重新連線、URS0 隔離，以及共用驅動程式的 262,142 組狀態與變更位元。QEMU 使用獨立虛擬 USB 控制器。

[measured] 下游修正版在 Surface 冷開機和重新插入擴充座後，鍵盤與滑鼠仍無反應。從 T5 唯讀擷取的該次開機記錄顯示，URS1 進入 `stage=5`。系統在 `02100000` 首次讀取擴充座裝置描述元時要求 18 位元組，實際收到 0 位元組，錯誤為 `0xe00002ed`。該次記錄有 23 次控制器命令失敗。兩次喚醒結束狀態均為 `PORTSC=0x0e440e03`、`wakes=1`、`U0=0`。連結狀態遮罩分別為 `0x8089` 和 `0x8009`。

[measured] 重播上述狀態後重現提早退出。連接埠已啟用並處於 U0，PEC 仍記錄先前的停用事件。修正後兩組重播均通過。驅動程式僅在觀察恢復結果時接受此組合，保留連接埠寫入檢查。[xHCI 連接埠變更位元](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=291)

[inferred] 時序測試版在讀取根連接埠裝置描述元前等待 10 毫秒穩定期，最多等候 100 毫秒。僅當 URS1 已停止、確認獨佔路由、辨識為主機模式的 DWC3.1 或 3.2 且只有 USB 2.0 連接埠接上裝置時，才嘗試清除 USB 2.0 PHY 的 SUSPHY 和 ENBLSLPM。[USB 恢復時間](https://www.intel.com/content/www/us/en/developer/articles/technical/usb-resume-optimization-spec-minimum-delays.html) · [上游 PHY 設定](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-usb/X1EUsbXhci.cpp#L1764-L1774)

[measured] 時序測試版在 Surface 冷開機和重新插入後均記錄到 `wakes=3 U0=3`。PHY 暫存器維持 `0x102400`。讀取擴充座裝置描述元的 24 次要求均為要求 18 位元組、收到 0 位元組。7 次回報交易錯誤，其中 1 次發生在中斷連線時，另有 17 次逾時。前三次要求前均觀察到穩定 U0，且都在第一次控制器命令逾時前失敗。

[measured] 26C60 的連接埠物件透過 `setPortSC` 直接寫入暫存器。追蹤確認，指派位址後的 U3 寫入略過了控制器的 `regWrite32`。桌面候選版在 URS1 根連接埠 1 的高速裝置啟動前呼叫 `AppleUSBHostPort::setPowerFloor(3)`。啟動失敗、描述元缺失或不符、裝置移除時均釋放要求。辨識後僅為單一交易轉換器的 USB 2.0 擴充座 `05e3:0608` 保持連接埠運作。

[measured] 獨立 QEMU 10.0.13 模型模擬 480 Mb/s 單一交易轉換器擴充座，設定時保留 [xHCI 的 Hub 欄位](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=84)。在冷開機和重新插入兩輪中，首次讀取描述元前進入 U3 的次數從 2 降為 0。對照版和候選版均在系統 HID 層收到 F12 按下、放開和滑鼠右移、左移。另一次在候選版中注入單次交易錯誤，重現 `0xe00002ed`，系統自動重試成功。

[inferred] QEMU 在 U3 仍可傳輸資料。實驗確認了上一版漏掉暫停要求的原因，尚無法確定 Surface 回傳 0 位元組的根因。

[measured] 唯讀掃描 T5 的 23 個追蹤檔，找回時序測試中已知的全部 108 筆 AppleUSBXHCI 記錄，沒有對應的 EP0 原始傳輸事件。在 26C60 的九組 QEMU 測試中，將完成碼 4 注入 SETUP 或 DATA IN 階段，系統原生傳輸計數均為 0 位元組。注入 STATUS 階段時，原生計數為 18 位元組。三種情況下外層描述元長度均為 0。模擬環境可透過要求鏈起點與事件指標的相對位置識別出錯的 TRB。

[inferred] 實機現有記錄無法區分 SETUP 和 DATA IN。USB 2.0 匯流排交易錯誤可能來自逾時、無效封包識別碼或 CRC 檢查失敗。[xHCI 表 4-5](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf#page=178)

**一次開機收集 USB 記錄**

以 `desktop.py --storage <報告> --urs1` 產生、驗證和暫存桌面開機檔案時都加上 `--usb-trace`。這只會為本次建置增加 `IOUSBHostFamily-debug=0x4`，記錄兩個控制器的傳輸，包括開機磁碟。記錄量大，常規版省略該選項並重新建置 EFI。雙埠桌面驅動程式另為 URS1 根連接埠的前 32 次裝置描述元讀取保留摘要，約 60 秒後補寫已完成的早期記錄。摘要不含位址、按鍵或傳輸內容。

[measured] 在 26C60 QEMU 中，三次注入錯誤的原生事件和 URS1 摘要逐一吻合。冷開機和重連後，系統均收到鍵盤和滑鼠的兩次狀態變化。另一次在獨立 APFS 副本上啟用原生偵錯，停止虛擬機後唯讀掛載，讀回三部虛擬裝置的首次 18 位元組請求和完成事件。

[measured] 2026-12-24，Surface 2076 使用同時啟用連接埠電源修正和原生 USB 追蹤的 26C60 雙埠桌面版。先前擴充座上的滑鼠沒有反應，本次測試者確認能移動游標，滑鼠反應大致正常。整體系統仍有明顯卡頓。本次沒有測量影格率或輸入延遲，卡頓原因待查。尚未核對本次開機的實機傳輸記錄。

選擇 `M5 macOS 27.3 (26C60) + URS1 USB`。開機前將 T5 直連原本的連接埠，接有鍵盤和滑鼠的擴充座連接另一個埠。進入桌面後移動滑鼠，點選開啟文字編輯，輸入測試文字。如果可以，儲存並重新開啟檔案。即使鍵盤和滑鼠均無反應，也讓桌面執行約兩分鐘以便寫入記錄，無需重插擴充座或拍照。關機後再將 T5 接回 Mac。

唯讀掛載這次測試的 Data 卷，執行 `python3 tools/surface-m5/ep0_report.py <Data掛載點>/private/var/db/diagnostics`。不同開機工作階段分開編號。`xHCI` 列來自兩個控制器，僅在能比對請求鏈時標註階段。`URS1` 列來自位置 `02100000` 的原生完成記錄。結合 `Surface M5 URS1 EP0` 摘要的請求編號和時間核對。只有 `verified` 非零時才採用 `phase`，1、2、3 依序表示 SETUP、DATA IN、STATUS。`status` 高 8 位元是完成碼，低 24 位元是剩餘位元組數。缺少事件時無法判定階段。

獨立輸入診斷在建置核心集合和封裝時使用 `--storage <報告> --urs1`，在建置 EFI 時使用 `--surface-m5-storage-urs1`。測試經 URS0 讀回 T5 主 GPT 標頭，經 URS1 檢查按下及放開 F12，以及滑鼠向右、向左移動。兩項檢查都通過後顯示 `M5 URS1 INPUT + URS0 GPT PASS`。

實機驗收使用與 QEMU 桌面相同的上游相容映像檔。此前「Surface 映像檔需通過簽章與防重播驗證」的要求已取消：上游桌面流程掛載未封印根卷，不經過 graft 路徑。目前 26C60 映像檔的結果記錄在桌面相容性診斷中。

[inference] 實機測試使用邏輯磁區為 512 位元組的專用 T5。全磁碟寫入前備份 T5 的主備 GPT、整個舊 ESP 和所有資料，確認裝置型號及容量。目標磁碟較大時將備份 GPT 遷至其末尾。使用 URS0 介面和單次 USB 開機，按住音量減和電源鍵進入唯一的 M5 選項，保留原有 BootOrder 及 Windows/Linux 復原選項。

實機通過標準為三次冷開機均進入桌面，WindowServer 軟體合成正常，能用 USB 鍵盤和滑鼠操作，Data 中新增檔案能讀回，輕負載持續 30 分鐘，並可正常退出回 Windows。

## 歷史實機診斷結果與操作

[measured] T5 只保留一個 M5 選項，按 `1`、Enter 或等待 10 秒。舊九項及其專用檔案已從磁碟移除，儲存庫仍保留歷史建置工具。打包器只生成本機目錄。部署前備份外接磁碟的主備 GPT 與整個 FAT32 開機分割區，核對裝置型號、容量和分割區。不要改內部磁碟、韌體分割區或 BootOrder。

| 版本 | 結果與邊界 |
| --- | --- |
| v1 | [measured] `stage=3`。程式錯誤地限制為 128 項，在讀取路由前退出。 |
| v2 | [measured] `M5 ROUTE PASS`。URS0 的主機位址為 `0x0a600000`，連接掩碼為 2。186 個表項中有 17 個有效。SID `0x1420` 唯一命中槽 3，`SMR=80001420`、`S2CR=03000003`。另外 4 條路由共用 CB3。根磁碟仍為 `md0`。 |
| v3 | [measured] 結果畫面顯示 `M5 T5 READ INCOMPLETE`。第 7 步沒有選到獨立的轉換環境，對應次數為零。 |
| v3.1 | [measured] `stage=7 step=2`。6 個轉換環境已有路由，另 104 個已停用，因 TTBR 非零而跳過。未切換路由，未發起讀取。使用者確認正常回到 Windows。 |
| v3.2 | [measured] 選中 CB106。`step=0x14` 時 TCR2 寫入 `0x38001`、讀回 `0x38061`。原值已還原。 |
| v3.3 | [measured] CB106 通過 TCR2 和分頁表複查。`step=0x21` 時 SCTLR 寫入 `0x1027`、讀回 `0x27`。`restored=1`，路由仍指向 CB3。之後 Windows SSH 可用。 |
| v3.4 | [measured] 實機 `stage=5 step=0x30`，URS0 切至 CB106。35 次對應，89 次輪詢投遞，無拒絕或 SMMU 故障。`PORT2=0x0e001663`，`USB=0 disks=0`。未讀到檔案，之後正常回到 Windows。 |
| v3.5 | [measured] 實機 `M5 T5 READ 8192 PASS`。一次喚醒後觀測到 U0，`PORT2=0x0e001603`。USB、儲存介面、SCSI、區塊裝置與整顆磁碟各 1 個。63 次磁區讀取，`lastLBA=0x9e07`，`file=1`。讀取錯誤、對應拒絕與 SMMU 故障皆為零。 |

[measured] 實機使用提交 `2d6d21f` 的儲存診斷套件，根磁碟仍為 `md0`。僅驗證了一次冷開機的唯讀路徑，未涵蓋實機 APFS、寫入或鍵盤滑鼠驗收。

[upstream] [xHCI 4.19.1.1.12](https://www.intel.cn/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf#page=318) 定義 USB 3 連接埠的 U3 休眠及主機發起的恢復。[inference] v3.4 最後畫面顯示連接埠已連接且處於 U3，單張照片無法確認它何時進入休眠。

[measured] v3.5 僅對已接管的 URS0 第二連接埠檢查速度 ID 5 和連續 5 次 U3 取樣。重新核對控制器、路由和故障狀態後請求 U0，保留電源和喚醒位元。兩次請求至少間隔 250 個輪詢週期，最多 8 次。偵測到整顆磁碟後停止干預。`PLSmask` 按位元記錄鏈路狀態，`wakes` 是請求數，`U0` 是請求後觀測到 U0 的次數。`ifaces`、`mass`、`SCSI`、`blocks` 記錄驅動層次，`reads`、`lastLBA`、`readErrors` 記錄磁區讀取。所有數字均為十六進位。

[measured] v3.1 結果畫面使用十六進位，`TTBR=00000068` 是排除計數。該版本先判斷 TTBR，再檢查故障。因此 `faults=0` 無法證明這些轉換環境沒有故障。Windows 回報的 20 段實體記憶體最高到 48 GiB 邊界。

[measured] v3.2 先排除已佔用、啟用、有故障或正在同步的轉換環境，再保留可能指向低 64 GiB 記憶體的非零 TTBR。寫入前複查狀態，逐項讀回。失敗時檢查 `want`、`got` 和 `restored`。主機測試使用兩組模擬位址重現相同計數，並對十處寫入逐項注入故障。v3.2 實機最終選中了 CB106。

[upstream] [Arm SMMUv2 第 16 章](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=338)定義 TBI0 和 TBI1 的適用範圍。[ASIDPNE](https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062D_c_system_mmu_architecture_specification.pdf#page=318) 是針對廣播失效的提示。v3.4 在實測 40 位元輸入匯流排上只接受上述兩種 TCR2 值，使用 4 KiB 粒度。選用其他轉換環境未佔用的非零 VMID，要求 SCTLR 精確讀回 `0x27`，然後才能切換 URS0。

[upstream] [SMMUv2 暫存器定義](https://codebrowser.dev/linux/linux/drivers/iommu/arm/arm-smmu/arm-smmu.h.html)中 NUMSMRG 佔 ID0 的低 8 位。v2 按表長檢查兩個數組的邊界。v3 只允許實測的 URS0、停止狀態和精確匹配的路由。它保留 CB3，尋找未使用的轉換環境，僅將這一條流切到專用 IOMapper。32 MiB 是設備虛擬位址視窗，初始沒有有效資料頁。控制器只獲得已提交的緩衝區頁。沒有可用上下文或參數不符時停止。

[inference] v3 系列會臨時接管控制器，可能卡住。只接 T5，使用收集時的連接埠。完全關機，按住音量減再按電源，出現 Surface 標誌後松開。看到 `URS0 STORAGE` 後等約 30 秒。拍下從 `host` 到最後一行的全部字段。90 秒無進展則拍最後一屏，關機後拔盤再進 Windows。只有 `M5 T5 READ 8192 PASS` 表示從 USB 分支下的整顆磁碟設備唯讀打開，驗證 GPT 和兩份 FAT 後讀回全部 `M5CHECK.BIN`。此測試不會安裝系統。請確認 Windows 恢復情況。

## 建置與測試

[measured] 先完成 [M2](surface-m2.md)、[M3](surface-m3.md)、[M4](surface-m4.md) 的建置。核心集合沿用固定的 27.2 26B123 vma2 驅動程式，系統與三個信任快取來自 27.3 26C60。所有設備記錄、映像檔、廠商檔案和生成物均留在本機 `build/`。Windows 使用管理員 PowerShell 收集拓撲。

```powershell
powershell.exe -NoProfile -File .\tools\surface-m5\Collect-Usb.ps1 | Out-File -Encoding utf8 .\windows.json
```

將結果放入 Mac 的 `build/surface-m5/windows.json`。在 Mac 上運行以下命令。

```bash
bash tools/surface-m5/export-headers.sh
python3 -B tools/surface-m5/board.py build/surface-m5/windows.json
python3 -B -m unittest discover -s tools/surface-m5/tests
```

Linux 建置環境需有相同的 `headers/`、`windows.json` 和已固定的參考儲存庫。保留現有產物後建置新核心和三組互斥的核心集合。

```bash
bash tools/surface-m2/prepare-kernel.sh --m5
python3 -B tools/surface-m5/collection.py --virt --build-kernel
python3 -B tools/surface-m5/collection.py --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/collection.py --storage build/surface-m5/windows.json
```

將 `kernel-surface-m5.macho` 以及 `virt/`、`surface/`、`storage/` 下的 `m5.kc` 和 `record.json` 按原路徑複製回 Mac，生成唯讀記憶體磁碟和頭檔案。

```bash
python3 -B tools/surface-m5/package.py build --virt
python3 -B tools/surface-m5/package.py build --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py build --storage build/surface-m5/windows.json
```

將各自的 `SurfaceM5.h` 放回 Linux 原路徑，分別建置 EFI。

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt
bash tools/build-unixnu-efi.sh --surface-m5
bash tools/build-unixnu-efi.sh --surface-m5-storage
```

將各自的 `efi/` 複製回 Mac。先保留原有 `diagnostic/`。已有目錄可將 `stage` 換成 `verify`。僅將匹配硬體的目錄用於實機，`virt*` 專供 QEMU。

```bash
python3 -B tools/surface-m5/package.py stage --virt
python3 -B tools/surface-m5/package.py stage --usb build/surface-m5/windows.json
python3 -B tools/surface-m5/package.py stage --storage build/surface-m5/windows.json
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160
```

[measured] QEMU 的鍵盤與滑鼠已由 `IOUSBHostHIDDevice`、`IOHIDInterface` 和 `IOHIDEventDriver` 驅動。記憶體磁碟程式觀察系統解析後的 HID 元素，不占用 USB 介面。一次開機中確認了 F12 按下和放開、滑鼠雙向位移及 8192 位元組檔案讀回。12 個 USB 案例均通過，涵蓋缺少裝置、無關或不完整輸入、損壞媒體和四種開機檔案不符。桌面事件傳遞和實機輸入仍待驗證。

[measured] 將實機驗證合併成一次完整的檔案讀回。本機可先用 T5 備份複測。輸入是本機 ZIP 及同名 `.hash` 檔案，後者保存 ZIP 的 SHA-256 十六進位摘要。ZIP 僅包含 `primary.bin`（前 34 個磁區）、`secondary.bin`（末 33 個磁區）和 `esp.bin`（512 MiB）。命令在暫存目錄重建稀疏磁碟，原備份唯讀。v3.4 模型讀取了 62 個磁區並釋放所有對應。QEMU 另用虛擬 xHCI 從同一備份讀回 8192 位元組。v3.5 更新後的備份讀取了 63 個磁區，驗證了相同的 8192 位元組。實機結果與 v3.5 備份的讀取次數及檔案內容驗證一致。

```bash
python3 -B tools/surface-m5/tests/run_qemu.py "$EDK2_CODE" --timeout 160 --t5-backup "$T5_ZIP"
```

## 系統磁碟驗證

[measured] 使用 Apple 芯片 Mac、自備的 26C60 IPSW 和新的輸出目錄。安裝器創建 96 GiB 稀疏映像檔。唯讀檢查兩份 GPT、iSC、System、Data、Preboot、卷組、封印快照、啟用的簽名清單及信任快取。僅在虛擬機器停止時使用映像檔。

在 Linux 另執行 `python3 -B tools/surface-m5/collection.py --virt-apfs`，將 `virt-apfs/m5.kc` 和 `virt-apfs/record.json` 按原路徑複製回 Mac。此設定與 `virt/` 的 USB 記憶體磁碟診斷分開。

```bash
B=build/surface-m5
T=tools/surface-m5
xcrun swiftc "$T/install.swift" -o "$B/install"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/install"
"$B/install" "$IPSW" "$B/vm-26C60"
D="$B/vm-26C60/disk.img"
python3 -B "$T/system_image.py" "$D" "$IPSW" "$B/verified"
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified"
```

[upstream] [已安裝系統的開機屬性](https://github.com/Snapintosh/Snapintosh/blob/main/docs/FULL-INSTALL.md)區分系統卷、卷組和根快照。此路徑移除記憶體磁碟，將安裝器生成的簽名資料交給 APFS。將 `virt-apfs/SurfaceM5.h` 同步至 Linux，運行 `bash tools/build-unixnu-efi.sh --surface-m5-virt-apfs`，再取回對應的 `efi/`。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified"
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --clone --seconds 42 --timeout 150
```

[measured] 預設唯讀，`--clone` 只向暫存副本開放區塊裝置寫入。QEMU 中 78 個成員的核心集合通過根雜湊驗證。核心確認 System 封印快照為唯讀根卷（`stage=2`），又從同一卷組按角色分別唯讀掛載 Preboot 和 Data（`roles=3`）。PID 1 進入系統原有的 `launchd`，掛載後觀察 42 秒，未見 panic。

[measured] 早期 70 成員集合在 `libignition` 處停住，AMFI 等待 `AKSKernelServices` 和 `AppleCredentialManager`。先前的 78 成員集合加入了原版 `AppleVPKeyStore`、`AppleVPCredentialManager`、`AppleS8000AES` 及其相依項目。QEMU 記錄顯示 `AppleCredentialManager` 就緒和 `AMFI: finished: 1 1`。掛載後觀察 42 秒，PID 1 仍在 AppleImage4 的 `sysctl` 中等待。AppleImage4 與 AppleVirtualPlatform 都在等待 `IOAESAccelerator`。原版 AES 驅動程式需要 `aes,s8000`，目前 QEMU 裝置樹中沒有該裝置。

### QEMU 顯示

標準 `--virt-apfs` 核心集合新增第 79 個成員 `SurfaceDisplay`。它讀取 EFI 留下的主控台資訊，註冊單螢幕 `IOMobileFramebufferLegacy`。顯示介面固定為 26B123 驅動程式版本，系統磁碟使用 macOS 27.3。目前支援全解析度線性 BGRA 主畫面和預乘透明度的 BGRA 游標，未操作實機面板或顯示暫存器。

[measured] QEMU 回報 800 × 600、32 位元像素、每列 3200 位元組。軟體計時器目標為 60 Hz，前 60 次更新回呼完成時為 `registered=1 frames=0`。主機已驗證游標移動、邊緣裁剪和背景還原。APFS 開機結束時仍只有 PID 1，未觀察到 WindowServer 提交畫面，也未驗證實機顯示輸出。

### 在 QEMU 暫存副本上驗證 Data 寫入

先停止 27.3 虛擬機，沿用上面的 79 成員 `virt-apfs` 核心集合。在 Mac 上產生獨立的 EFI 標頭檔。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone
```

將 `virt-data/SurfaceM5.h` 同步到 Linux 的相同路徑，執行 `bash tools/build-unixnu-efi.sh --surface-m5-virt-data`，取回 `virt-data/efi/`。單獨使用 `--data-clone`。腳本核對映像檔與卷組，只把暫存副本交給 QEMU。開機前檢查和關機後讀回均在主機上唯讀掛載副本的 Data 卷。測試結束後刪除副本。

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --data-clone --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --data-clone --seconds 42 --timeout 150
```

[measured] 27.3（26C60）虛擬機中，System 封印快照和 Preboot 保持唯讀。Data 按卷角色掛載後起初也是唯讀，核心對同一卷發出 `MNT_UPDATE` 後可寫入。核心以獨佔方式建立檔案，寫入 4096 位元組，將資料同步到磁碟、關閉並重新開啟檔案，逐位元組驗證通過（`data_stage=4`）。兩次分別在根卷掛載後觀察 12 秒和 42 秒，結束 QEMU 後，Mac 都從副本讀回相同內容。來源映像檔的檔案識別碼、大小和修改時間未變。42 秒時 12 核上線，只有 PID 1，未見 panic。該測試只涵蓋虛擬機核心單一檔案寫入，Surface 上的 T5 僅驗證過讀取。

### AppleImage4 對照測試

[measured] 早期 71 成員探針在 AppleImage4 回報 `encryption failed`。目前 79 成員探針在原版虛擬平台驅動程式之外加入 `SurfaceVirtualAES`。XNU 的 corecrypto 通過 AES-CBC 128、192、256 位元已知答案測試及跨 4096 位元組邊界的解密測試。此驅動程式僅處理呼叫端提供的金鑰。硬體金鑰請求回傳 `kIOReturnUnsupported`，本次在掛載前停於 `AppleVirtualPlatformXART` 的 `Failed to derive xART key`。測試程式輸出 `aes=hardware-key-unsupported` 並以非零狀態結束。未提供替代裝置金鑰，未修改簽章驗證。

測試套件僅用於 QEMU，可能發生 panic。Linux 執行 `collection.py --virt-aes-probe`，把 `virt-aes-probe/` 下的 `m5.kc` 和 `record.json` 複製回 Mac。在 Mac 給上述 `virt_apfs.py` 命令加上 `--aes-probe`。將新目錄下的標頭檔同步至 Linux，建置 `--surface-m5-virt-aes-probe`，再取回該目錄的 `efi/`。兩條路徑的輸出分開儲存。

```bash
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-probe
```

[measured] 用同一套 26C60 安裝檔案做原生虛擬機對照。以下命令在支援 Virtualization.framework 的 Apple 晶片 Mac 上複製磁碟及輔助儲存，不連接網路，只擷取本行程的虛擬顯示視窗。第 30 秒出現圖形歡迎畫面，第 90 秒仍在設定輔助程式，未建立帳號。這項結果使用 Apple 原生韌體、核心與顯示裝置，無法作為 Surface 自編核心通過桌面驗收的依據。

```bash
xcrun swiftc "$T/tests/control.swift" -o "$B/control"
codesign --force -s - --entitlements "$T/virtualization.plist" "$B/control"
"$B/control" "$B/vm-26C60" "$B/control-results"
```

### 上游軟體 AES 相容性實驗

[upstream] 儲存庫已有 X Elite 的軟體 `IOAESAccelerator` 實作（`tools/stage1-kc/native-aes/`）。獨立的 `virt-aes-compat` 集合原樣重用 `X1ESoftwareAES.cpp`、`IOAESAcceleratorABI.h` 和 `X1EBlockModes.hpp`，沿用原 kext personality 和 ABI。非零裝置金鑰 selector 使用合成軟體金鑰，而非 Apple 硬體金鑰。這不是安全金鑰儲存或 SEP 實作；僅限不含個人資料的離線、可丟棄測試安裝。不引入 `X1EEAN`，不變更根雜湊、簽章清單、信任快取或原版 kext 程式碼檢查。

[inference] 使用獨立 provider 驗證能否跨越先前的 xART 錯誤。嚴格的 `virt-aes-probe` 與一般 `virt-apfs` 保留為獨立對照；RAM/Surface 封裝程式拒絕新成員。禁止在 Surface 實機或真實外接 SSD 上部署此實驗，且拒絕 `--clone`（即使是可丟棄的可寫入映像檔）；`--data-clone` 與 `--aes-compat` 互斥。三個 AES 原始碼檔案全部納入建置指紋。由於共用集合腳本變更，舊 M5 集合在封裝前需要重建，請勿沿用舊記錄。

Linux 建置 KC：

```bash
python3 -B tools/surface-m5/collection.py --virt-aes-compat
```

將 `virt-aes-compat/m5.kc` 和 `virt-aes-compat/record.json` 傳回 Mac 的相同路徑，使用已驗證的測試映像檔：

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat
```

將 `virt-aes-compat/SurfaceM5.h` 傳回 Linux，建置獨立 EFI：

```bash
bash tools/build-unixnu-efi.sh --surface-m5-virt-aes-compat
```

將其 `efi/` 目錄傳回 Mac，再驗證及觀察：

```bash
python3 -B "$T/virt_apfs.py" "$D" --metadata "$B/verified" --aes-compat --verify
python3 -B "$T/tests/run_apfs.py" "$EDK2_CODE" "$D" --metadata "$B/verified" --aes-compat --seconds 42 --timeout 150
```

[measured] 主機端 APFS 與設定測試 合併後 25 項通過（原有 17 項、AES 相容性測試 8 項）。`aes_compat=registered-synthetic` 僅表示合成金鑰 provider 已註冊；xART 與 Image4 的失敗標記分別回報，不將註冊視為 nonce 衍生成功或加密正確。根卷層級通過仍要求原有的 APFS 唯讀卷組、認證與 AMFI 檢查、12 核心、無 panic 和無程式碼簽章壞頁雜湊。此設定尚未實際建置原生 KC/EFI 或在 QEMU 開機；解決 AppleImage4 與進入 WindowServer 仍待驗證。

實機滑鼠移動已確認。鍵盤輸入、Data 檔案寫入和讀回、30 分鐘輕負載與三次冷開機仍待驗收。
