# M5 · USB 儲存與 macOS 27.3 開機

**[measured] 2026-12-24 · Surface 2076 已從 T5 讀回測試檔案。QEMU 已掛載封印的系統快照並進入系統自帶的 `launchd`。桌面尚未通過。** 本階段延續 [M4](surface-m4.md) 的原生 EL2 VHE、12 核、12 GiB 記憶體視窗和 4 KiB 頁。

## 開機流程對照

M5 的相容性目標是透過軟體相容層和本機準備的系統映像檔驗證可操作桌面，涵蓋 WindowServer、USB 鍵盤滑鼠、APFS Data 讀寫與持續運作。

[upstream] 國光的 26C60 桌面流程從 Insyde UEFI 進入 UniXNU 和 DarwinBoot，再交接給 Gunyah 下的 EL1 XNU。系統磁碟先經 Apple 安裝程式建立，實機使用經 hosted 流程準備的副本和開發相容設定。[原版開機鏈](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/359899021b9aefd60f2b47acd942dbb0fc907efa/docs/zh-TW/architecture.md#L5-L16)

[measured] Surface 的 26C60 EL2 QEMU 診斷已掛載 System、Preboot 和 Data，並啟動 `launchd`。AppleImage4 通過 Cryptex 簽章、身分與版本策略驗證，隨後在防重播驗證記錄 `unable to obtain previous stage digest` 並拒絕掛載。獨立複測的 `pid1-hcr` 在 EL2 完成 104 次簽章頁面檢查並執行 Apple 簽署的 `dyld`。該複測涵蓋使用者空間的程式碼簽章。

[inference] 目前軟體阻塞是上一開機階段的授權交接。相同開機策略與映像檔下僅切換 EL1/EL2 的 Cryptex 對照仍待驗證。Surface 桌面版仍缺少可供 AppleImage4 驗證的開機授權。Apple 的文件說明了 iBoot 如何從本機開機策略向 XNU 發布 Cryptex 清單的驗證依據。[Apple LocalPolicy 文件](https://support.apple.com/en-gb/guide/security/secc745a0845/web)

## 桌面相容性診斷

[measured] 互動觀察中，終端機顯示本地 zsh 提示符號，虛擬 USB 鍵盤執行 `echo surface-m5-desktop>m5-gui.txt`、`cat m5-gui.txt` 和 `sync`。終端機顯示預期內容，獨立唯讀的虛擬機器磁碟副本逐位元組驗證該檔案與 4096 位元組 Data 驗證檔案均通過。Data 卷也新建了 39507 位元組的終端機偏好檔案和 zsh 工作階段紀錄。

[measured] 本輪互動觀察在 30 分鐘驗收區間完成前停止。上述檔案讀回取自觀察期間的唯讀磁碟副本。

## 實機結果與操作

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

實機 Data 寫入、WindowServer、軟體繪圖、實機鍵盤滑鼠、30 分鐘輕負載與三次冷開機仍待驗證。
