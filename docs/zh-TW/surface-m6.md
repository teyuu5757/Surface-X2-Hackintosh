# M6 · Surface 2076 驅動程式重用評估

**[measured] M6.1 r2 電池圖示與供電切換通過實機驗收。** 2026-12-24，Surface 2076 的 26C60 桌面顯示電池圖示，拔除及重新接上充電器時狀態均正常更新。讀回 T5 記錄確認，同一次開機中第 44 次取樣斷電，第 46 次恢復，末次記錄為第 56 次。SAM 原始鮑率為 0，依 `SUBR/_INI` 選定 4 Mbps、RTS/CTS。末次記錄的逾時、重試和 CRC 錯誤均為 0。電量精度與續航估算仍待驗證。

## M6.6 · Tablet r11 的 Wi-Fi 串流表共用與對齊

[measured] r10 實機在第一次檢查串流表時回傳 `Alias`，未修改串流表，未提交同步命令。舊記錄缺少觸發衝突的目錄項目和位址範圍，無法確認實機屬於哪一種情況。

[upstream] [Arm SMMUv3 §5.1][r11-l1] 規定第二層串流表按自身大小對齊。硬體會忽略指標中落在表內的低位元。[§4.3.2][r11-range] 定義了按範圍使串流表快取失效的命令。

[measured] [r11 驅動程式][r10-domain]依硬體使用的基底位址檢查範圍，保留原始描述元供複核與還原。若其他目錄項目也參照 Wi-Fi 所在的表，驅動程式會在裝置無法存取的控制區複製 16 KiB，複核其餘 255 個項目，再[切換 Wi-Fi 所在的第一層目錄項目][r11-switch]。原表保持唯讀。目錄、佇列、DMA 記憶體池發生實際重疊，或複核發現其他項目變動時，驅動程式停止啟用 DMA。

[measured] 46 項 M5 和 37 項 M6 主機測試通過。用 r10 實機記錄搭配模擬目錄、記憶體和佇列，基準、共用和低位元偏移三種情境均通過安裝與還原，另五種危險情況均在提交命令前被攔截。QEMU 將記錄寫入測試 FAT 磁碟區並到達 EL2 交接前。r11 實機映射、掃描與連網均待驗證。

實測時用預設桌面選項。執行 `report.py` 查看 `aliases` 下的 `result`、`l1`、`l2`、`rounded`、`shared` 和 `moved`。`wifi_private_leaf` 僅表示獨立副本切換成功。另查 `transfer` 和 `network` 確認韌體傳輸、掃描與連網。

[r11-l1]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=206
[r11-range]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=168
[r11-switch]: ../../tools/surface-m6/WifiSmmu.h

## M6.6 · Tablet r10 的 Wi-Fi DMA 交接

[measured] r9 的 FAT 與核心記錄來自同一次開機。EFI 早期取樣時目標串流表的第一級項目為空。發布 Wi-Fi 就緒通知之前，核心已讀到僅啟用 Stage 2 的有效項目。根頁表屬於保留記憶體，後續 19 次取樣的韌體傳輸與硬體掃描均為零。兩次取樣無法確認寫入者。

[measured] r10 保留單一桌面入口。[交接取樣][r10-edge]在每次結束開機服務前後記錄目標串流表狀態和佇列位置，最多三輪。此時只暫存於已配置的記憶體，進入核心後寫入原有的雙階段記錄。執行 `probe.py` 查看 `exit_samples`、原始韌體修訂號及 IORT 結果。原有 FAT 記錄保留。

[upstream] [Arm SMMUv3][r8-arm] 定義了更新表項及使轉譯快取失效的順序。[Linux 的常規流程][r10-linux]在控制器層級初始化串流表及佇列。

[measured] 本機型的[驅動程式][r10-domain]先驗證現有對映涵蓋全部資料頁。如果根表位於已辨識的韌體保留區，或在可讀的表中找不到可用視窗，驅動程式才評估獨立的 Stage 2 網域。切換要求同一次開機的交接證據、唯一裝置路由、無衝突的保留記憶體宣告、停止匯流排主控、可寫的一般控制記憶體與兩次閒置 VMID 檢查。只更新 Wi-Fi 串流表項，開頭 2 MiB 保持在裝置對映之外。驅動程式不讀取保留頁表，不重設共用控制器。同步失敗會保持 DMA 關閉。只有在佇列與串流表狀態仍可信時才嘗試還原。

[measured] 46 項 M5 與 37 項 M6 主機測試通過。用 r9 的實機表項搭配模擬交接記錄及佇列，驗證了 126 MiB 資料視窗與原表項還原。QEMU 的 USB 測試抵達 EL2 交接前並成功寫入測試 FAT 記錄。實機對映、掃描、連線與開機耗時尚待驗證。

實機測試時按預設項目進入桌面，開啟 Wi-Fi，等待網路清單重新整理。若清單出現，嘗試連接已知網路，隨後正常關機。查看 `report.py` 的 `wifi_stage2_reused`、`wifi_private_stage2`、`cmdq`、`binding`、`transfer` 和 `network`，分別確認對映選擇、佇列、韌體傳輸、掃描與連線結果。

[r10-edge]: ../../tools/surface-m6/WifiHandoff.h
[r10-domain]: ../../tools/surface-m6/WifiPrivate.h
[r10-linux]: https://github.com/torvalds/linux/blob/v7.3/drivers/iommu/arm/arm-smmu-v3/arm-smmu-v3.c#L5581-L5604

## M6.6 · Tablet r9 雙階段 Wi-Fi 診斷

[measured] r8 的 18 次實機取樣均讀到 Stage 2 STE，根頁表存取在本機記憶體類型檢查處停止。`kind=0 rejected=8` 表示 EFI 保留記憶體，未實際讀取根頁表。映射是否連續、裝置讀寫權限及韌體交接前後是否改變仍待確認。

[measured] r9 保留單一桌面入口。[EFI 收集器][r9-efi]記錄已驗證的 MCFG、IORT 路由及 PCIe 組態。網卡組態標頭取自原有初始化前，SMMU 快照於原有 BAR 檢查還原命令字、嘗試預留記憶體後擷取。[核心收集器][r9-kernel]在 SAM 工作執行緒發佈 Wi-Fi 就緒通知前複測。[兩階段共用的探針][r9-path]記錄 CPU 狀態、橋接器視窗、SMMU 能力與錯誤、串流表和目標 STE。只檢查已驗證格式的頁表及本次 DMA 預留區，略過前 2 MiB。每階段頁表檢查預算 20 ms，韌體呼叫和磁碟 I/O 另計。保留記憶體只記錄描述元和可取得的 CPU 轉譯資訊，不讀取其內容。探針不發起 DMA 或位址轉譯命令。原有 Wi-Fi 驅動程式仍獨立檢查映射。

[measured] [EFI 記錄][r9-file]僅使用已驗證的 USB 啟動卷第 4 分割區上的 `SURFLOG/M66.BIN`。在外接 ESP 離線部署時預置 [probe.py][r9-reader] 的 `EMPTY` 範本，共 17 KiB。第一區塊為標記，其餘 16 個 1 KiB 區塊循環使用。缺少檔案、媒體唯讀或讀回失敗時繼續啟動。核心在 Data 的 `private/var/log/surface-m66-NN.bin` 儲存 EFI 副本和核心記錄，權限為 0600。摘要見原記錄的 `capture` 行，`saved=0` 表示寫入成功。下方命令依工作階段與 CRC 配對，可只提供一側。`--raw` 含實體位址，僅供本機分析。

[measured] 81 項主機測試通過。QEMU 從模擬 USB FAT32 啟動至 EL2 交接點，最後一次 EFI 擷取 49 µs，檔案操作 1,401 µs，驗證通過。模擬機沒有 Surface 網卡。[inference] 實機耗時及兩階段可讀範圍待測。預設啟動至桌面後等約 1 分鐘，正常關機再取盤。

```sh
python3 -B tools/surface-m6/probe.py --fat "$ESP" --data "$DATA"
python3 -B tools/surface-m6/report.py "$DATA"
```

[r9-efi]: ../../tools/surface-m6/ProbeEfi.h
[r9-kernel]: ../../tools/surface-m6/ProbeKernel.h
[r9-path]: ../../tools/surface-m6/ProbePath.h
[r9-file]: ../../tools/surface-m6/ProbeFile.h
[r9-reader]: ../../tools/surface-m6/probe.py

## M6.5 · Tablet r8 Wi-Fi 對映重用

[measured] r7 實機預留 128 MiB，第一層串流表和命令佇列權限檢查通過。此後 16 次取樣均為 `step=5 prior=13 fault=0x105`，硬體掃描為 0 次。舊記錄沒有記下頁表內容。

[upstream] 依據 [Arm SMMUv3 規格 §5.2][r8-arm]，低四位 13 代表有效且僅啟用 Stage 2。是否為 1:1 對映取決於實際頁表。

[measured] r8 的[頁表檢查][r8-walk]以唯讀方式存取 Wi-Fi 現有的 Stage 2 對映。先驗證實體位址，再於 4 GiB 以下尋找以 2 MiB 對齊的連續替代位址。預留區最前面的 2 MiB 留給 CPU。驅動程式檢查其餘所有緩衝區的位址、權限和記憶體屬性，在啟用匯流排主控前再次核對。重用對映時不修改串流表或命令佇列。無法確認現有 Stage 2 對映可用時，網卡 DMA 維持關閉。

[measured] `stage2.method` 為 0、1、2 時分別表示未選取、原址和替代位址。`direct` 和 `error` 分別說明原址檢查和最終選擇的結果。`walk` 記錄涵蓋量、複核次數、缺頁和權限拒絕。`wlan`、`transfer`、`network` 分別記錄啟動進度、韌體傳輸和掃描連線狀態。新欄位不包含位址或網路名稱。

[measured] 46 項 M5、32 項 M6 主機測試通過。使用 r7 的表格配置與模擬頁表測試 4、16、64 KiB 頁面，以及啟動途中對映變更。9 份舊記錄解析結果一致。QEMU 到達 EFI 交接點並拒絕舊核心。實機對映、掃描和連網待驗證。T5 的 5 個開機檔案已唯讀複核。主備 GPT、4 套備援套件、藍牙元件和 Data 保持不變。

[inference] 預設開機後，在系統設定開啟 Wi-Fi，嘗試加入已知網路並載入網頁。等待 20 秒再正常關機，方便寫入記錄。

[r8-walk]: ../../tools/surface-m6/WifiStage2.h
[r8-arm]: https://documentation-service.arm.com/static/63d7a2d5e4378a55c5e045b9#page=180

## M6.5 · Tablet r7 Wi-Fi

[measured] r6 實機首次預留 128 MiB 成功，三個韌體檔案通過校驗。28 次取樣均在第一層串流表檢查處停止，記錄為 `step=2 cause=5 rejected=4`。系統設定發起 4 次掃描，網卡實際掃描 0 次。藍牙應用程式發現 29 個不同的低功耗裝置，其中 18 個標記可連線。沒有連線或配對請求，r7 沿用 r6 藍牙元件。

[inference] 按實測的兩層表參數（寬度 19、分割 8），第一層表為 16 KiB。舊記錄無法區分區間邊界、保護屬性和記憶體類型，尚不能確定哪項導致拒絕。

[measured] [載入程式][r6-loader]細分屬性不一致的記憶體區間，逐頁查詢存取權和快取模式，在每次結束開機服務前核對最終記憶體配置表。[驅動程式][r5-dma]以唯讀方式檢查現有目錄，分別核對命令佇列和需要修改的表格項目是否可寫入。區間不連續、記憶體類型改變或權限無法確認時停用 DMA。`ranges` 記錄兩份記憶體配置表的區間數量和頁面統計，`access` 分別記錄第一層表和命令佇列的記憶體類型、權限及拒絕原因，不記錄位址。

[measured] 46 項 M5、31 項 M6 主機測試通過。使用實機表參數的模型通過讀表、同步、復原及拒絕寫入測試。8 份舊記錄的解析結果不變。QEMU 到達 EFI 交接點並拒絕舊核心。實機掃描和連網待驗證。T5 的 5 個開機檔案已更新並以唯讀方式複核。主備 GPT、4 套備援套件和藍牙元件保持不變，Data 卷僅以唯讀方式掛載。

[inference] 保持預設開機項目，進入桌面後開啟系統設定的 Wi-Fi 頁面，嘗試加入已知網路並載入網頁。無論是否成功，等 20 秒再正常關機。

[upstream] 參考 [UEFI 記憶體屬性協定][r7-attr]、[Arm PAR_EL1][r7-par] 和 [SMMUv3][r5-arm]。

[r7-attr]: https://uefi.org/sites/default/files/resources/UEFI_Spec_2_10_A_Aug8.pdf#page=2034
[r7-par]: https://support.arm.com/documentation/111107/2026-12/AArch64-Registers/PAR-EL1--Physical-Address-Register?lang=en

## M6.5 · Tablet r6 無線裝置聯測

[measured] r5 實機辨識出 WCN7850。核心收到的 DMA 記憶體從 r4 的 128 MiB 降到 0 MiB，未進入 SMMU 映射。系統設定發起 10 次掃描，全部在硬體掃描前失敗。藍牙收到 1,750 筆低功耗廣播報告，982 筆標記可連線，135 筆含名稱。計數可能重疊和重複。傳統藍牙完成 4 輪查詢，裝置結果為 0。未發起連線或配對。r5 記錄無法區分記憶體配置失敗和記憶體表驗證失敗。

[measured] [r6 開機程式][r6-loader]在已預留的空間內讀取記憶體表，檢查可寫入的資料區間，交接前清空暫存副本。[驅動程式][r5-dma]檢查表項歸屬，選取未佔用的位址空間識別碼並讀回頁表。前 2 MiB 僅供 CPU 使用，無法驗證映射時保持 DMA 關閉。[記錄工具][r5-reader]分別記錄記憶體預留 `reserve`、交接和頁表驗證 `domain`、同步與還原 `smmu`、韌體傳輸緩衝區 `transfer` 和網路活動 `network`。

[measured] [Surface Bluetooth][r5-app]在登入桌面後自動開啟，先查詢傳統藍牙，再不限服務類型地搜尋低功耗裝置，合併後續收到的名稱和可連線旗標。選取裝置並按下按鈕後才會要求傳統配對或低功耗連線。低功耗連線後只嘗試讀取標準裝置資訊或電量，安全提示由 macOS 管理。建立連線不能單獨證明配對成功。關閉應用程式即停止該程式的搜尋。`btair` 和 `btsecurity` 分別統計探索和配對事件。`report.py --picker <Data>` 讀取有大小上限的數字記錄，找不到時回查統一記錄。應用程式不記錄裝置名、位址、PIN 或金鑰。

[measured] 46 項 M5 和 30 項 M6 主機測試通過，涵蓋 14 個預留情境、25 種 SMMU 異常及藍牙事件解析。重播 7 份歷史記錄，結果一致。QEMU 到達 EFI 交接點並拒絕舊核心。應用程式簽章、離線介面和副本中斷還原驗證通過。連網和配對待實機驗證。T5 的 5 個開機檔案、簽章應用程式和登入項目已唯讀複核，主備 GPT 和 4 套還原套件均保留。

**一次開機 [inference]** 保持預設開機項目。讓已知裝置進入配對模式，允許藍牙存取，等待搜尋視窗執行最多 50 秒，嘗試配對或連線。再到系統設定嘗試加入熟悉的 Wi-Fi。最後等 20 秒再正常關機。

[upstream] 參考 [UEFI 記憶體描述元][r6-map]、[Arm 位址轉換檢查][r6-at]、[SMMUv3][r5-arm]、[Core Bluetooth][r6-cb] 和[傳統藍牙配對介面][r5-pair]。

[r6-loader]: ../../tools/surface-m6/WifiReserve.h
[r6-map]: https://uefi.org/specs/UEFI/2.10/07_Services_Boot_Services.html
[r6-at]: https://support.arm.com/documentation/111107/2026-03/AArch64-Instructions/AT-S1E2W--Address-Translate-Stage-1-EL2-Write
[r6-cb]: https://developer.apple.com/documentation/corebluetooth/cbcentralmanager

## M6.5 · Tablet r5 無線裝置聯測

[measured] 2026-12-25，r4 的 725 筆現場記錄中，Wi-Fi 連續 28 次停在 SMMU 位址轉換檢查。設定頁 4 次搜尋均回報錯誤，硬體掃描次數為 0。藍牙服務重新啟動後進入 PoweredOn，系統記錄 2,049 次低功耗廣播事件。設定頁開啟期間完成 4 輪傳統藍牙搜尋，未見進入配對流程的記錄。該期間未出現新增篩選規則失敗，無法據此認定清單空白的原因。

[measured] r5 在同一套 26C60 雙埠桌面中加入 [Wi-Fi 專用對映][r5-dma]。只接管 ACPI 已核對的 PCI4 網路卡資料流。檢查匯流排主控、表項歸屬、記憶體範圍和命令佇列，保留全域 SMMU 設定。單獨保留 2 MiB 存放控制結構，其餘空間按區塊對映。無法確認同步時停止啟動網路卡。補齊輪詢時的網路事件處理。

[measured] [藍牙適配][r5-bt]擴大主動掃描的接收時窗，補全事件遮罩，必要時將擴充報告中的完整傳統廣播轉交給舊版介面。配對由使用者確認。新增前景應用程式 [Surface Bluetooth][r5-app]，開啟時同時查詢傳統藍牙和低功耗裝置。傳統裝置可以發起配對，低功耗裝置可以要求連線。僅廣播的裝置無法連線。低功耗連線成功不代表已配對。

[measured] 108 個核心集合成員，46 項 M5 和 27 項 M6 主機測試通過。涵蓋 22 種 SMMU 異常、H4 訊框拆分、配對拒絕與加密事件。6 份歷史記錄重播一致。QEMU 到達 EFI 交接點並拒絕舊核心。應用程式簽章、離線介面檢查和副本中斷還原通過。備份主備 GPT、完整 EFI 和服務設定後，T5 的 5 個啟動檔與新應用程式已唯讀複核。原有 10 個無線檔案、服務開關、GPT 及 4 套回復套件不變。連線和配對待實機驗證。自動旋轉待實作。

**單次開機 [inference]** 預設啟動 `USB + Tablet r5`，進入桌面等 1 分鐘。搜尋 Wi-Fi 並嘗試加入熟悉的網路。讓已知的耳機或滑鼠進入配對模式，在系統設定中搜尋並嘗試配對。若清單仍空白，關閉設定頁，開啟「應用程式」中的 Surface Bluetooth，允許藍牙存取並等候 25 秒。只選擇自己認識的裝置。最後等 20 秒再正常關機。

[measured] [讀取工具][r5-reader]支援 512 KiB 的 r5 記錄。查看 `smmu` 的階段、同步和還原，`network` 的掃描和驗證用戶端，`btscan` 的可連線廣播及名稱計數，`btpair` 的連線、驗證和加密事件。`--picker` 從統一記錄單獨彙整應用程式計數，排除裝置名稱、位址和配對碼。用 [建置指令稿][r5-build]在 Mac 上產生應用程式。

[upstream] 採用 [Arm SMMUv3 規範][r5-arm]第 4–6 章、[藍牙 HCI 規範][r5-hci]及 Apple 的[裝置查詢][r5-inquiry]和[配對介面][r5-pair]。

[r5-dma]: ../../tools/surface-m6/WifiSmmu.h
[r5-bt]: ../../tools/surface-m6/BluetoothDiscovery.h
[r5-app]: ../../tools/surface-m6/SurfaceBluetooth.m
[r5-reader]: ../../tools/surface-m6/report.py
[r5-build]: ../../tools/surface-m6/build-bluetooth-app.sh
[r5-arm]: https://documentation-service.arm.com/static/66c5c097882fec713ef4a8ff
[r5-hci]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[r5-inquiry]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdeviceinquiry
[r5-pair]: https://developer.apple.com/documentation/iobluetooth/iobluetoothdevicepair

## M6.5 · Tablet r4 藍牙和 Wi-Fi 聯測

[measured] 2026-12-25，r3 實機收到 38 次藍牙低功耗廣播，發佈了 `/dev/cu.BLTH`，系統開啟次數為 0。Data 上的啟動設定停用了 `com.apple.bluetoothd`，也沒有安裝相容的 BlueTool。Wi-Fi 透過 64 位元 ECAM 辨識到 WCN7850，連線為 PCIe Gen3 ×2。EFI 只記錄了組態標頭，未確認 MHI。

[measured] r4 在同一個 26C60 雙埠桌面中啟用系統藍牙背景服務，安裝 [BlueTool 服務](../../tools/stage5-bt/x1e-bluetool.c)並補齊藍牙裝置樹節點。[Wi-Fi 驅動程式](../../tools/surface-m6/WifiBoard.h)重新核對 EFI 配置的位址、MHI、3 個韌體檔案和 DMA 記憶體。SMMU 正在轉換位址、拒絕直通或狀態不確定時停止初始化。驅動程式就緒後才啟動驗證用戶端，不預設任何網路或密碼。**自動旋轉待實作**，保留手動旋轉。

[measured] 108 個核心集合成員，46 項 M5 和 24 項 M6 主機測試通過。QEMU 通過無目標硬體的 EFI 交接檢查並拒絕舊核心。副本中斷後成功還原。備份主備 GPT、完整 EFI 和原啟動服務設定後，T5 的 5 個啟動檔、Data 的 10 個無線檔案和 4 個服務開關通過唯讀複核。兩份 GPT 和 4 套回復套件保持不變。無線檔案獨立重建後逐位元組一致。尚未實測配對或連線。

**單次開機 [inference]** 讓 `USB + Tablet r4` 自動啟動，進入桌面等 1 分鐘。開啟藍牙設定，讓附近裝置進入配對模式，嘗試配對。開啟 Wi-Fi 設定，查看清單並嘗試加入熟悉的網路。等 20 秒後正常關機。無需拍照或測試旋轉。

[判讀方式][r4-report] [inference] 依序查看 `btos` 的服務監聽與指令碼結果、`transport` 的開啟與雙向收發、`wlan.step` 和 `dma_gate` 的初始化進度、`network` 的掃描與連線狀態。看到廣播或熱點仍須單獨驗證配對和網路存取。

[measured] [建置工具][r4-build]使用 `--wpa-objects` 指定獨立編譯的 `out/wpa-macos`，用 `--firmware` 指定本機的 [WCN7850 hw2.0 檔案][r4-fw]和授權聲明，用 `--output` 指定新目錄。[安裝模組][r4-data]檢查檔案並備份原設定。獨立建置的 [Ath12kWifi][r4-ath] 版本由 `collection.py` 鎖定。廠商檔案與編譯產物留在本機。

[r4-report]: ../../tools/surface-m6/report.py
[r4-build]: ../../tools/surface-m6/build-services.py
[r4-data]: ../../tools/surface-m6/services.py
[r4-fw]: https://gitlab.com/kernel-firmware/linux-firmware/-/tree/main/ath12k/WCN7850/hw2.0
[r4-ath]: https://unixnu.com/drivers/ath12k-wifi

## M6.2–6.5 · Tablet r3 單次開機測試

[measured] 2026-12-25，r2 實機回報觸控和亮度可用。T5 上同一次開機的 543 筆紀錄包含 132 份觸控報告、9 次按下和 9 次放開，觸控錯誤為 0。4 次亮度請求全部讀回成功，讀到 9 路溫度。EFI 辨識到 WCN7850，核心停在 PCIe 根連接埠。藍牙標準 HCI 查詢有回應，板號為空。36 次搜尋未發現內建加速度計。ADSP 共用目錄有 GLINK 描述元和傳送佇列，缺少接收佇列。

[measured] r3 沿用 26C60 雙埠桌面，共 107 個核心集合成員。46 項 M5 與 20 項 M6 主機測試通過，涵蓋 64 位元位址、錯誤復原、被動掃描和方向報告。QEMU 在無目標硬體時到達 EFI 交接點，並拒絕 r2 核心。副本模擬中斷後成功復原。T5 已備份完整 EFI 和主備 GPT，更新 5 個啟動檔案後唯讀複核通過。GPT 與 4 套備援套件保持不變。未寫入系統或 Data 卷。

| r3 路徑 [measured] | 查看哪些紀錄 [inference] |
| --- | --- |
| Wi-Fi 依 EFI 分配的 BAR 檢查 MHI/BHI 啟動狀態。僅對符合條件且未開匯流排主控的裝置暫時啟用記憶體存取並復原。交接後核對控制器位址和 ACPI，分別支援 64 位元 ECAM 和低位址 CFG0。 | `wcn.phase`、`mem_restore`、`bridge.stop`、`wifi_after_handoff`、`wifi_same_bar`。未開啟 DMA、載入網卡韌體或連網。 |
| 藍牙沿用已執行的控制器，驗證 HCI 能力和本機位址後進行 1.5 秒被動接收。標準重設成功後交給 H4 和僅限 root 的 `/dev/cu.BLTH`。不寫廠商韌體，不記錄裝置位址、名稱或封包。 | `receive.phase` 定位掃描步驟。`bt_receive` 表示收到廣播，`bt_host_open`、`bt_host_io` 分別表示系統開啟和雙向通訊。配對仍待驗證。 |
| 自動旋轉辨識內建 HID 複合裝置中的直接方向、重力向量和三軸加速度。穩定 5 次且手指離開螢幕才請求轉向。僅查看 ADSP 保留區和佇列中繼資料。 | `queues`、`sources.source`、`motion.samples`、`auto_turn` 區分回傳佇列、感測器、讀值和顯示結果。未啟動完整 ADSP 韌體。缺少資料來源時不會自動旋轉。 |

[upstream] 對照 [Glymur 資源][soc]、[高通 PCIe 暫存器][parf]、[藍牙 HCI][hci-spec]和 [HID 感測器用法][hid-spec]。沿用[國光專案][yoga]的 BSD H4 和序列埠裝置程式碼。

**一次實測 [inference]** 讓唯一的 `USB + Tablet r3` 自動啟動。進桌面等 1 分鐘，打開藍牙設定觀察 30 秒。豎起平板，手指離開螢幕，左右各轉 90°，每次停 5 秒，轉回後試拖曳視窗和亮度。這次先不要長按左上角，以免與手動旋轉混淆。等 20 秒後關機。無線檢查自動記錄，不用輸入網路密碼或拍照。

## M6.2–6.5 · Tablet r2 實機測試套件

[measured] 2026-12-25，r1 的 340 筆記錄全部可讀。溫度 9 路共 99 個讀數。觸控螢幕重設後讀到 1468 位元組描述元，連續 25 次快照停在欄位解析，未發布指標。27 次面板快照均為 1188/4095，寫入 0 次。WindowServer 讀到對應的亮度值 18543，同時將螢幕識別為 `external-0`。EFI 發現網卡，核心在電源檢查停止。藍牙能讀版本，板號無效。ADSP 目錄只有 GLINK 描述與傳送項目。

[measured] r2 保留雙連接埠 USB 和電池功能。107 個核心集合成員、46 項 M5 和 19 項 M6 主機測試通過。以 r1 的座標位移、範圍及輸入長度建立 3 種描述元，舊解析器接受 1 種，新版接受 3 種。未取得實機原始描述元。QEMU 自動到達 EFI 交接點並拒絕舊核心。副本還原演練通過。備份完整 EFI 和主備 GPT 後，T5 更新了 5 個開機檔案。唯讀複核通過，GPT、系統、Data 和 4 套還原套件保留。

| r2 變更 [measured] | 待實機核對 [inference] |
| --- | --- |
| 觸控支援用法範圍、長欄位與二值按下旗標。缺少按下旗標時，只接受同一報告的觸點數。 | 查看 `finger.reason`、錯誤位置與 `hid` 長度統計。確認按下、放開和四角回應。 |
| 通過面板檢查後標為內建螢幕，啟動顯示時發布背光控制。支援右邊緣滑動。 | `backlight` 區分手勢、系統要求和失敗次數。`panel.writes` 只統計成功讀回的寫入。 |
| 重新檢查 ADSP 兩端的目錄，輪詢內建 HID 三軸加速度計。方向穩定 5 次後才要求旋轉。 | 上次未發現完整的感測器通路。若 `motion.step` 為 `no-accelerometer`，僅手動旋轉可測。未啟動 ADSP 韌體。 |
| 依據 [X2 PCIe4 電源狀態][gdsc]複查時脈、組態視窗與鏈路。藍牙在板號無效但允許繼續發命令時查詢標準 HCI 版本、功能和緩衝區。 | 比較 EFI 與核心讀數。核對 `pcie`、`edl` 和 `hci`。本版不提供 Wi-Fi 連線或藍牙配對。 |

**單次開機 [inference]** 預設啟動 `USB + Tablet r2`。進桌面等 1 分鐘，依序測試四角、拖曳視窗、系統亮度和最右邊緣中段上下滑。立起裝置，左右各轉 90°，每個方向停 3 秒。最後長按實體左上角 4 秒放開，單獨檢查手動旋轉。等 20 秒後正常關機，無線自動記錄。

## M6.2–6.5 · r1 · 單一桌面測試版

[measured] 2026-12-25，26C60 只提供一個 `USB + Tablet` 開機項目，預設等待 10 秒。保留雙連接埠 USB 和 M6.1 電源驅動程式。107 個核心集合成員通過建置檢查，主機通過 46 項 M5 與 18 項 M6 測試。QEMU 在缺少對應硬體時自動到達 EFI 交接點，拒絕舊核心集合。副本上的中斷還原與更新後驗證均通過。以下新增功能仍待實機測試。

| 項目 | 本版已實作 [measured] | 實機判準與限制 [inference] |
| --- | --- | --- |
| M6.2 溫度 | 讀取 [SAM 溫度通道][temps]遮罩，每輪最多查詢兩個通道。按通道發布十分之一攝氏度數值，記錄保留原始值與錯誤。 | 查看 `thermal.readings`。不將通道號碼當成 CPU 或電池標籤。 |
| M6.3 亮度 | 讀取 DP3 AUX 時脈、面板能力、模式和位元寬度。僅在現有 [DPCD][dpcd] 模式支援時接受亮度要求，寫入後讀回。 | 觀察螢幕變化並核對 `brightness_readback`。無滑桿時保留 `panel` 和 `dpcd`，不切換面板模式。 |
| M6.4 觸控與旋轉 | I²C9 依描述元解析單指，支援點按、拖曳及手動旋轉。供電時序須符合該機型 ACPI。記錄欄位配置與計數，省略觸點座標。 | 核對四角、按下、放開和 `manual_turn`。直向畫面置中留黑邊，重新開機回到橫向。`sensor` 僅檢查保留記憶體中的 ADSP 通訊目錄，自動旋轉尚未接通。 |
| M6.5 無線 | 核對 PCIe4 路由和裝置，藍牙僅在已供電且序列埠閒置時查詢版本與板號。 | `wifi_endpoint` 和 `bt_controller` 僅證明可見或有回覆。尚未啟用 Wi-Fi 連線、藍牙配對或韌體載入。 |

**單次開機操作 [inference]** 保留 T5 和鍵鼠擴充座原接法。進桌面等約 1 分鐘，若有亮度滑桿，稍微調低再調回。距四角邊緣約一指寬各點一次，拖曳視窗。按住螢幕實體左上角最靠邊處約 4 秒後放開，觀察旋轉和觸點位置。每次旋轉 90°。無回應也繼續等 20 秒再正常關機。溫度與無線自動記錄，無需拍照、配對或切換版本。

[upstream] [國光專案][yoga]提供 I²C、HID、背光和 AUX 實作。[linux-surface][lsam]、[Glymur][soc]、[同機型裝置樹][touch]及 [ACPI 樣本][acpi-sample]用於核對協定、位址和上電順序。[Surface Pro 專用的 ADSP 設定][model-dsp]與 Laptop 分開。Linux 和 Windows 資料僅作規格參考。

[measured] 本機用[微軟 26.091.14453.0 套件][msi]和[機型檔案清單][model-fw]核對了 5 個 ADSP 檔案，記錄了 8 個無線檔案的校驗值。以下選用指令檢查本機已解壓縮的檔案目錄。僅當該次開機的 ROM 和板號均符合時才給出藍牙候選檔案。廠商檔案不進入版本庫和開機套件。

```sh
python3 -B tools/surface-m6/firmware.py "$EXTRACTED"
python3 -B tools/surface-m6/report.py "$DATA" --firmware "$EXTRACTED"
```

## M6.1 · 26C60 雙連接埠桌面版

[measured] 2026-12-24，新增獨立的 [SurfaceSAM 驅動程式][driver]，保留 M5 雙連接埠 USB 與顯示驅動程式。107 個核心集合成員通過建置檢查。未啟用完整 USB 追蹤。46 項 M5 和 13 項 M6 主機測試通過。合成 ACPI、模擬 UART 和 SAM 回覆涵蓋資源衝突、逾時、損壞訊框、無效容量和電源切換。QEMU 驗證了沒有 SAM 時的 EFI 交接，並拒絕了舊核心集合。寫入 T5 前已備份主要及備援 GPT 與完整 EFI，更新後唯讀複核通過，GPT 未變。

[measured] 首次實機開機在 Data 卷留下了 8 組診斷記錄。每組都是 `acpi=1eb stage=0 tx=0 rx=0`，序列埠參數檢查未通過，尚未傳送 SAM 命令。舊版沒有記錄原始鮑率。

[measured] 在 Mac 上用[同機型另一版韌體的 ACPI 表][acpi-sample]重播，舊檢查回傳 `0x1eb`，r2 回傳 `0x1df`。該樣本的 UR23 鮑率初值為 0，`SUBR` 和 `_INI` 兩個分支都指向 4,000,000，格式為 8N1、RTS/CTS。分別改動速率、欄位偏移、分支常數、掛鉤名稱或指派目標，五個反例均遭拒絕。

[inference] 本機可能使用相同範本。r2 在存取序列埠前記錄 `uart`，包含原始速率、`SUBR`、選定速率、來源、格式旗標、同位檢查、控制線、收發緩衝區大小、描述元版本和拒絕原因。僅在確認 `SBUF`、`BAUD` 的位置、`SUBR`、`_INI` 和 `_CRS` 一致時才接受初值 0。報告中的 `effective` 是選定速率。實際時脈和 SAM 回覆細節需要另行核對。

[measured] r2 開機選單帶有 `SAM UART`。寫入前在副本上模擬中斷，上一版還原驗證通過。T5 更新後重新以唯讀方式掛載，核對了所有開機檔案、四套保留的開機套件及主要與備援 GPT。系統與 Data 卷未寫入。

[upstream] [序列埠與時脈][soc]、[GCC][gcc]、[腳位][tlmm]、[電池][pack]和[電源供應器][ac]僅供硬體和通訊協定規格參考。

[inference] [EFI 檢查][gates]辨識靜態 AML 資源，不執行 AML。僅在確認 SAM、UR23、序列埠範圍及 4 Mbaud 8N1 後嘗試 [GENI UART][geni]。驅動程式會設定所需的時脈、腳位和 FIFO，輪詢收發，不啟用 DMA。唯讀範圍指 [SAM 命令][frames]，僅查詢版本、主電池是否存在、容量、狀態與外接電源。交握、確認和重試均有限制。連續三輪取樣失敗後撤下過期讀數。

**一次開機驗收 [inference]** 保持 T5 與鍵鼠擴充座原位，接電開機，進入桌面約 1 分鐘後只拔除充電線 30 秒，再接回至少 30 秒。沒有獨立電源線時保留現有接法，先驗主電池。正常關機後取回 T5。無需輸入命令或拍照。

[measured] [獨立日誌][journal]每次開機新建 `private/var/log/surface-m61-NN.log`，最多 64 個檔案，每個不超過 64 KiB。只記錄數值，拒絕符號連結，不覆寫舊檔。以唯讀方式掛載 T5 的 Data 卷，在 Mac 上執行下列命令。也可將 [讀取工具][reader]的參數換成 Data 下的 `private/var/db/diagnostics`，單獨分析統一日誌。每次開機獨立判斷。

```sh
python3 -B tools/surface-m6/report.py "$DATA"
```

[inference] `ac-cycle-recorded` 表示同一次開機有可信讀數、驅動程式已發布電源屬性並記錄了兩次相反的供電切換。仍需人工確認選單顯示。滿電時接電但沒有充電可能正常。遇到 `blocked-*` 先檢查 `probe.missing` 和 `probe.step`，遇到 `query-*` 查看命令、收發計數、CRC 與逾時。

**本機建置**　沿用 [M5](surface-m5.md) 的 26C60 環境和準備磁碟，給 `collection.py` 與 `desktop.py` 的儲存命令都加上 `--urs1 --sam`，EFI 選擇 `X1E_KC_PROFILE=26C60 bash tools/build-unixnu-efi.sh --surface-m6-sam`。使用獨立的 `26C60/storage-urs1-sam` 目錄。

## 既有證據

- [measured] M0 的 Windows 清單包含 `ACPI\MSHW0084`、無線網卡 `17cb:1107` 和內建螢幕 `SDC423A`。ACPI 摘要未提供 SAM 的序列埠資源或觸控螢幕的 HID 報告描述元。
- [upstream] [Surface 序列通訊協定][protocol]將 `MSHW0084` 對應至 SAM。[同機型裝置樹][ec]指向 UART22（ACPI UR23）。[同機型電源說明][power]將主電池與外接電源交由 SAM 處理。另一次 [OLED 測試][oled]讀到的是觸控裝置的電量，無法據此確認主電池狀態。
- [measured] 比對[國光 Yoga 原始碼][yoga] `eaa3489`，下列 5 組[主機測試][tests]使用的 14 個上游檔案與本分支逐位元組相同。兩邊均通過 Clang ASan 和 UBSan 測試。上游新增的 [Wi-Fi 掃描快取通知][notify]單獨通過了原版測試，本分支尚未合併。

```sh
python3 -B -m unittest discover -s tools/surface-m6/tests -v
```

## 最初的重用評估

| 功能 | 原樣執行的主機測試 [measured] | 需要調整或核對 [inference] |
| --- | --- | --- |
| 電池與供電 | [電流換算與續航估算][battery] | 透過 SAM 讀取主電池與外接電源並發佈 [macOS 電源屬性][publish]。核對電量單位與估算精度。不使用 Yoga 的 ADSP GLINK 電池通道或固定 7720 mV 假設。 |
| 溫度 | 尚無 | 分別確認 SAM 溫度通道與 X2 晶片溫度通道的含義。停用 Yoga EC 風扇存取和 X1E 的 TSENS 位址表。 |
| 亮度 | 尚無 | 可沿用 [CoreBrightness 介面設計][backlight]。[OLED 使用 eDP AUX][panel]，先讀取面板能力，再確定亮度範圍與寫入方式。 |
| 觸控螢幕與旋轉 | [I²C HID][hid] 描述元、報告長度和異常輸入，使用合成資料 | 核對 [I²C9][touch] 與本機描述元，替換 Yoga 的 Goodix 固定格式。先驗證單點與四角，再驗證姿態感測器與旋轉後的座標。 |
| Wi-Fi | 訊號品質與[掃描策略][scan] | [WCN7850 / PCIe4][wifi] 與網卡 ID 相符。核對供電、重設、DMA、MSI 和板級韌體。GPL 的 ath12k 元件保持獨立建置。 |
| 藍牙 | [H4][h4] 的 BLE 掃描共存邏輯 | 核對 [UART14][bt]、時脈、啟用腳位和韌體初始化。此序列埠與 SAM 分開。 |

## M6.1 首輪實機驗收 [inference]

1. 從本機 ACPI 核對 SAM 的 UART、速率、流量控制和中斷。先以唯讀方式查詢控制器版本，驗證訊框、序號、應答和逾時處理。失敗時保留 M5 桌面並記錄錯誤。
2. 讀取主電池的剩餘容量、滿充容量、單位、充放電狀態與外接電源。要求來源明確、單位一致、滿充容量有效。缺漏或過期時顯示未知，接電和充電分開判斷。
3. 同一次開機期間記錄接電、拔除電源和重新接電的狀態變化。只保留去識別化結果，不記錄電池序號，不調整充電或風扇策略。

[yoga]: https://github.com/sqlsec/Snapdragon-Hackintosh/tree/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc
[notify]: https://github.com/sqlsec/Snapdragon-Hackintosh/commit/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a
[protocol]: https://docs.kernel.org/driver-api/surface_aggregator/ssh.html
[ec]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L1234-L1250
[power]: https://github.com/omacom/omarchy-pkgs/blob/a15ffe417bf528911596ee55ed1e1b66a16e5b7f/pkgbuilds/linux-omarchy-aarch64/README.md#L487
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[panel]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L638-L659
[touch]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L535-L560
[wifi]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L689-L723
[bt]: https://github.com/birkskyum/arewearmyet/blob/a230f00acdb2580cdb8156e41d6235331d20e6b1/device-trees/microsoft-surface-pro-12th-edition/mahua-microsoft-surface-pro-12th-edition.dts#L276-L315
[tests]: ../../tools/surface-m6/tests/
[battery]: ../../tools/stage1-kc/native-display/X1EBatteryPolicy.h
[publish]: ../../tools/stage1-kc/native-display/X1EBattery.h#L350-L378
[backlight]: ../../tools/stage1-kc/native-display/X1EBacklight.h
[hid]: ../../tools/stage1-kc/native-input/i2c-hid.c
[scan]: ../../tools/stage1-kc/native-wifi/WifiScanPolicy.h
[h4]: ../../tools/stage1-kc/native-bt/X1EBtH4.c
[driver]: ../../tools/surface-m6/SurfaceSAM.cpp
[reader]: ../../tools/surface-m6/report.py
[journal]: ../../tools/surface-m6/Journal.h
[frames]: ../../tools/surface-m6/Sam.h
[gates]: ../../tools/surface-m6/SamAcpi.h
[geni]: ../../tools/surface-m6/Uart.h
[ac]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_charger.c
[pack]: https://github.com/torvalds/linux/blob/master/drivers/power/supply/surface_battery.c
[gcc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-glymur.c
[soc]: https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[tlmm]: https://github.com/torvalds/linux/blob/master/drivers/pinctrl/qcom/pinctrl-glymur.c
[acpi-sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[lsam]: https://github.com/linux-surface/surface-aggregator-module
[temps]: https://github.com/torvalds/linux/blob/master/drivers/hwmon/surface_temp.c
[dpcd]: https://github.com/torvalds/linux/blob/master/include/drm/display/drm_dp.h
[model-dsp]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/linux-omarchy-dtbs/0022-arm64-dts-qcom-mahua-microsoft-surface-pro-12.patch
[model-fw]: https://github.com/omacom/omarchy-pkgs/blob/master/pkgbuilds/microsoft-surface-pro-12th-edition-firmware/PKGBUILD
[msi]: https://www.microsoft.com/en-us/download/details.aspx?id=108706
[gdsc]: https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gdsc.c#L56-L78
[parf]: https://github.com/torvalds/linux/blob/master/drivers/pci/controller/dwc/pcie-qcom.c
[hci-spec]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/host-controller-interface/host-controller-interface--hci--functional-specification.html
[hid-spec]: https://www.usb.org/sites/default/files/hut1_5.pdf
