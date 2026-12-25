# M7 · Adreno X2-85 與桌面流暢度

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**M7.1–M7.3 · 26C60 桌面試驗版 r6，已通過一次實機驗收。** 只有一個啟動選項。WindowServer 繼續使用 [CPU Metal][desktop] 和 GOP。獨立執行緒執行一次 GPU 測試，螢幕上不會出現測試色塊。

## 可以重用什麼

| 來源 | 可用部分 | 移植界線 |
| --- | --- | --- |
| [國光 X1-85][x1] | 沿用 [NativeAdreno 使用者端 ABI][abi]、緩衝區控制代碼、同步圍欄和主機測試 | [upstream] X1 固定了裝置編號、3 MiB GMEM 和 UBWC 參數。頁表演算法可以複測，位址寬度、上下文和電源時序要重新確認。 |
| [Metal 外掛程式][metal] | 沿用 Metal 前端、資源管理與像素迴歸工具 | [upstream] 目前的命令產生器針對 A740。需要支援 Gen8 的著色器編譯、描述元與 PM4 命令。 |
| [Linux Mahua][mahua]、[Surface 2076][board] | 作為 GPU、GMU、時脈、中斷和記憶體映射的規格參考 | [upstream] Omarchy 修補程式在 LCD 版驗證，另有 [X2-85 的 WebGL 記錄][oled]。Linux 驅動程式碼不移入 Darwin。 |

## 證據與限制

- [measured] 目標機為 X2-85，GOP 為 2880 × 1920、每像素 4 位元組。M5 的 Windows IORT 清單記錄了類型 3 的 0x03da0000、長度 0x40000。r15 的 [GPU0 檢查][acpi]僅驗證顯示視窗。Wi-Fi 的 SMMUv3 位於 0x15480000。
- [inferred] [完整畫面路徑][gop]先複製到桌面副本，再複製到 GOP，每幀合計 42.1875 MiB。只移動游標不會觸發這兩次全畫面複製。此數值不代表實際幀率或記憶體匯流排流量。
- [upstream] [硬體資源][soc]顯示 GPU 使用獨立 MMU-500。GPU 的串流 ID 為 0、1，GMU 為 5。[Gen8 目錄][gpu]對應 gen80100 的 GMU、SQE、AQE 三份韌體。[分片規則][slices]從 0x44060000 和實際啟用的分片推導裝置編號。三片時為 0x44060030、15.75 MiB GMEM。
- [measured] [唯讀檢查][probe]在[公開韌體樣本][sample]的 DSDT 中找到 0x03d00000 視窗，隨後三個原始中斷號為 332、336、333。樣本 IORT 的位元組總和除以 256 的餘數為 0x72，檢查已拒絕它。不能據此判定實機表損壞或授權存取硬體。

## 從 r1 實機記錄到 r2

- [measured] 同次啟動的 EFI 和核心日誌記錄了 `0x2700231f`、1,103 個已準備頁面和有效電源檔位表。r1 在第 5 步停止，`fail=9009`、`last=08000000`。故障碼等於暫存器偏移加一。偏移 `0x9008` 的 CXO_AON 沒有讀回第 0 位元。清理成功，此時尚未接管專用 MMU 或啟動韌體。初始兩次 CPU 畫面複製平均耗時 134.619 毫秒，樣本不足以推算桌面幀率。
- [upstream] [Glymur 時脈表][gates]依序列出 CB、CXO_AON 和 RSCC_XO_AON。[時脈控制器][cc]發出開啟請求，[分支狀態檢查][status]使用停鐘位元和 NoC 狀態欄位。[GMU 啟動流程][startup]和 [X2-85 匯流排設定][qsb]用於核對韌體啟動和訊息傳遞。
- [inferred] r1 的請求位元檢查可能誤拒絕已運行的時脈。r2 先發出三路請求再檢查運行狀態，保留鎖定與逾時檢查，記錄前後讀值。韌體記憶體核對後設定四路匯流排連接埠，解除重設前同步寫入日誌，訊息內容寫回後才更新佇列索引。解析器區分時脈故障、韌體就緒、HFI 就緒、訊息回應和兩個 MMU 上下文的錯誤。保留原 r1 日誌。
- [measured] 使用固定版本韌體和 r1 時脈讀值的模擬匯流排測試已通過，主機解析了依驅動程式實際格式產生的 45 份模擬日誌。

## r2 實機結果與 r3 頁表權限修正

- [measured] Surface 上的 r2 記錄到 `0x2701231f`，12 路時脈全部運作，PLL 已鎖定，3 個分片啟用（遮罩 `0x7`），GMEM 為 15.75 MiB。兩個 MMU 上下文皆已繫結，韌體讀回值為 `0x50020026`。GMU 啟動停在第 9 步，`ready=0`、`FSR=0x408`、`FSYNR0=0x50063`，尚未進入 HFI。清理成功，CPU 桌面可用。r2 沒有記錄故障位址。
- [upstream] Linux 為 [GMU 固定快取][priv]指定 `IOMMU_PRIV`，在[第一階段轉譯頁表][pte]中清除非特權存取位元。[故障狀態暫存器][fsr]的第 10–9 位元表示位址轉譯格式，單獨出現 `0x400` 不代表故障。
- [inferred] r2 的暫存器讀值指向特權取指時的第 3 級頁表權限故障。首要懷疑是快取映射權限，實際故障頁仍待確認。
- r3 在解除重設前檢查韌體快取、佔位區與除錯區的 1,031 個特權專用頁，以及 HFI、日誌和圖形區的 72 個共用頁。清理前分別儲存兩個上下文的首次故障。解析器在 `context_faults` 中回報 64 位元裝置位址（IOVA）、串流 ID、存取類型、頁表層級與頁面屬性。讀值不穩定時標記位址無效。三個中斷號均相符時，EFI 標記為 `0x2702231f`。
- [measured] 主機解析了 54 份 r3 模擬日誌，其中以模擬位址重現了 r2 的故障狀態。

## r3 實機結果與 r4 訊息回應

- [measured] r3 同一次啟動的 EFI 標記為 `0x2702231f`，韌體狀態為 `0x100`，HFI 狀態為 `1`，未偵測到有效的 MMU 故障。第一個效能表請求（`0x0010110f`）在 43 微秒後收到回應標頭 `0x0001030f`。r3 在第 11 步拒絕了編號 `0x0f`，尚未檢查回傳的請求與錯誤碼。沒有提交圖形命令。舊日誌中的 `bad=256` 是計數器初值。清理成功。
- [upstream] [HFI 格式][hfiheader]區分回應標頭、回傳的請求標頭及錯誤碼。[Linux][hfiack]檢查回傳的請求序號和韌體狀態。[Gen8 命令處理器][cpinit]初始化後等待閒置。
- [inferred] r3 對固定回應編號的檢查可以解釋本次停止。由於缺少回應內容，尚無法判斷韌體是否接受了效能表。
- [r4][protocol] 接受類型為 1 且編號為原命令編號或 `0x7e` 的回應。回傳的命令編號和請求序號必須相符，錯誤碼必須為零。每次通訊（含休眠請求）都同步寫一筆 `reply`。解析結果的 `replies` 保留原始字組、佇列索引、耗時與驗證結果。讀取範圍受佇列已發布長度和 19 個字組的上限約束，標記缺失或截斷的回應。
- `render_phase` 區分命令環初始化、等待閒置、提交、完成標記與讀回。驗收需確認 `checked=256`、像素與兩個保護區錯誤數皆為零、完成標記正確且還原成功。提早結束時 `checked=0`。三個中斷號相符時，EFI 標記為 `0x2703231f`。
- [measured] 主機解析了 72 份 r4 模擬日誌。重播 r3 實機回應標頭時使用了模擬內容。r1–r3 實機報告保持一致。

## r4 實機結果與 r5 命令處理器啟動

- [measured] Surface 上的 r4（`0x2703231f`）完成了 GMU 初始化與圖形核心供電。包括休眠在內的 6 次 HFI 通訊皆回傳了相符的請求標頭與零錯誤碼。第 17 步因 `secure=1` 停在命令提交前。讀寫指標與 `checked` 皆為零。清理成功。前四次 EFI 日誌皆記錄到 EL2 與相同的板載裝置標記（`0x100ff`）。
- [upstream] [高通的 Glymur 說明][platform]介紹了無需另外載入 ZAP 韌體的 EL2 筆記型電腦平台。[Linux Gen8 啟動流程][modes]先初始化命令處理器並等待閒置，再依平台選擇圖形模式。
- [inferred] r4 的模式檢查過早。r5 要求 ACPI 裝置清單、三個中斷號、GPU 路由、EL2、平台初始化結果、三個分片與實測 MMU 編號皆相符。完整 EFI 標記為 `0x2704235f`。
- r5 先只提交 10 個初始化字組。引擎已佔用、存在受保護區域、模式未知或讀回失敗都會停止測試。確認閒置並讀回一般模式後，才準備 16 × 16 離屏寫入。`engine_history` 的 7 個取樣點涵蓋入口、設定、初始化、模式讀回、提交前檢查、像素讀回與停機前狀態。提早結束時搭配 `render_phase` 與 `context_faults` 定位。
- [measured] 主機解析了 88 份 r5 模擬日誌。重播使用了 r4 實機的 6 筆完整回應，後續模式切換與寫入由主機模擬。在 94 個中間行末分別截斷日誌，解析器皆判定為未完成。

## r5 離屏讀回與 r6 停機

- [measured] r5 實機完成命令處理器初始化，模式從 1 切到 0。環形佇列讀寫指標均為 277，完成標記相符，256 個像素全部正確，兩處保護區均未改變。只收到 5 筆 HFI 回應，最終為 `cp=0 slumber=0 halt=1 released=0` 和 `restore=0`。日誌沒有記錄要求停機後的 SQE 讀值。
- [upstream] Linux 在[故障復原][recovery]時要求 SQE 停機。[GMU 正常停機][stop]先等閒置，再等待 [GBIF 兩階段回應][bus]、要求休眠、確認匯流排活動結束，最後重設 CM3。[Gen8 狀態暫存器][gxstatus]分別標記 GX 時脈關閉和電源關閉。
- [inferred] r5 要求 SQE 控制位元立即回傳停機要求，這項檢查擋住了休眠流程。原日誌無法判斷是回傳延遲，還是暫存器傳回了其他值。
- r6（`0x2705235f`）在 GPU 保持喚醒時核對佇列和完成標記，僅在故障復原時要求 SQE 停機。撤銷喚醒要求後，依序檢查用戶端與仲裁器回應，清除匯流排要求，核對第 6 筆 HFI 回應。連續兩次確認 GX 已斷電、忙碌位元清零後，再核對 CM3 重設、控制暫存器、串流路由、上下文、記憶體釋放和時脈復原。
- `drain_history` 記錄五個檢查點與耗時。`path` 為 0 表示引擎尚未啟動，1 為正常停機，2 為故障復原。`drain_error` 標出首次失敗。完整復原要求 `routes=7 sync=3 banks=3`、`released=1` 和 `restore=1`。即使停機失敗，`pixel_readback_verified` 也可單獨確認像素讀回。整輪驗收以 `cp-fill-verified` 為準。
- [measured] 主機依驅動程式格式解析了 104 份 r6 模擬日誌。重播符合 r5 的 7 次命令處理器取樣及前 5 筆回應，第 6 筆回應取自 r4。99 個截斷位置均判定為未完成，r1–r5 實機報告保持一致。
- [measured] r6 的 EFI 和核心日誌對應同一次 Surface 開機。命令處理器寫入的 256 個像素全部正確，兩處保護區完好。包含休眠在內的 6 筆 HFI 回應均通過檢查。驅動程式連續兩次確認 GX 斷電，重設 CM3，復原 3 條串流路由和 2 組上下文，釋放鎖定的記憶體並復原時脈。未記錄到 MMU 故障。解析結果為 `cp-fill-verified`，`restore=1` 且 `pass=1`。
- [measured] r5 在 45.075 毫秒時終止，未完成停機。r6 全程耗時 54.266 毫秒，從開始停機到最後一個復原檢查點耗時 7.957 毫秒。兩版各測一次，計時包含日誌同步寫入。Metal 效能和桌面幀率尚未測量。

## r6 在一次開機中驗證什麼

1. **M7.1 資源和基準**。EFI 將 DSDT、GPU0 視窗、中斷、IORT 路由和命令資料庫保留區的核對結果放到 `SURFLOG/M66.BIN` 的 board 高 32 位元。核心記錄主畫面複製次數、平均與尖峰耗時、超過 16.67 ms 的次數。計時範圍是畫面輸出複製，不含應用程式算繪。
2. **M7.2 供電與韌體**。[獨立執行緒][driver]最多等首幀 120 秒，再等 5 秒。僅在本機資源相符且首筆日誌同步寫入後，才讀取電源檔位、檢查時脈和使用狀態、建立 GPU 與 GMU 各自的[頁表][mem]，載入 GMU 並等待 HFI 回應。遇到既有串流映射或作用中的上下文即停止，不改 Wi-Fi 的 SMMUv3。
3. **M7.3 離屏寫入**。[命令處理器測試][trial]使用 SQE 和 AQE，在獨立的 16 × 16 緩衝區寫入固定顏色。逐一檢查 256 個像素、頁內保護區、佇列讀寫指標、獨立完成標記和故障狀態。只有停機與復原也通過才記為成功。無法確認 DMA 已停止或頁表已復原時，保留相關記憶體至重新開機。

## 建置與驗收

- [upstream] 本機準備 [linux-firmware][fw] 的 `gen80100_gmu.bin`、`gen80100_sqe.fw`、`gen80100_aqe.fw`。將 `SURFACE_M7_FIRMWARE` 指向這三個檔案的目錄，在 26C60 雙 USB + SAM 桌面的核心集合、EFI 和封裝步驟保持一致。[建置檢查][pin]核對長度和 SHA-256。韌體和產物僅限本機。省略該變數可建置原 CPU 桌面。
- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` 涵蓋 ARM64 編譯、ACPI、7 個原有 GPU 測試、[模擬裝置][sim]與日誌。ASan 和 UBSan 下通過 110 種故障情境、32 種資源條件不符測試。提供上述環境變數可用真實韌體重複模擬。M5–M7 共 112 項通過。QEMU 驗證了 USB 啟動、拒絕舊核心和 EFI 日誌寫回，未模擬 X2-85 執行。
- **複測步驟** 進入桌面，拖曳視窗，停留約 1 分鐘後正常關機。Data 上的 `/private/var/log/surface-m7-r6.log` 逐階段同步寫入，也用來防止同版重複執行。該檔案已存在時保留 CPU 桌面並跳過 GPU 測試。硬體無回應仍可能導致首輪開機卡住。
- 用[解析器][report]核對同一次啟動的兩份日誌。按下方命令在日誌副本目錄執行，路徑依實際位置調整。僅有 EFI 日誌時可省略第一個檔案。檢查 `last`、`status` 和 `efi.later_boot`。只有 `cp-fill-verified` 表示命令處理器寫入、讀回與清理皆通過。
- [計畫] 後續接入 Gen8 著色器、Metal 和 WindowServer，按[基準方法][bench]比較拖曳視窗幀率、1% low 與畫面輸出耗時，像素迴歸要求 21/21。目前沒有實機加速或幀率提升結論。

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r6.log --efi SURFLOG/M66.BIN
```

[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L118-L136
[desktop]: ../../tools/surface-m5/desktop.py#L138
[acpi]: ../../tools/surface-m6/TabletAcpi.h#L248-L249
[abi]: ../../tools/stage1-kc/native-gpu/NativeAdrenoABI.h
[probe]: ../../tools/surface-m7/AdrenoProbe.h
[tests]: ../../tools/surface-m7/tests/test_gpu.py
[bench]: benchmarks.md
[x1]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-gpu/X1EAdrenoService.cpp#L989-L1006
[metal]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage4-native-metal/build-bundle-on-mac.sh#L103-L111
[mahua]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/mahua.dtsi#L141-L147
[soc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/arch/arm64/boot/dts/qcom/glymur.dtsi#L4253-L4468
[gpu]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L1624-L1666
[slices]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L90-L125
[board]: https://github.com/omacom/omarchy-pkgs/blob/7330f3d46c5a4805b3a61ba89c4d103c5150eb47/pkgbuilds/linux-omarchy-dtbs/0132-arm64-dts-qcom-mahua-microsoft-surface-pro-12th-edition-Enable-GPU-and-HBR3.patch
[oled]: https://arewearmyet.com/models/microsoft-surface-pro-12th-edition/
[sample]: https://github.com/birkskyum/arewearmyet/blob/fc7b6a4dffb5751ce5d08a81f46acca32b97fee3/acpi/firmware/microsoft-surface-pro-12th-edition/SOURCE.md
[gates]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/gpucc-glymur.c#L524-L528
[cc]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/common.c#L351-L363
[status]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/clk/qcom/clk-branch.c#L40-L56
[startup]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c
[qsb]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a8xx_catalog.c
[priv]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1460-L1470
[pte]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/io-pgtable-arm.c#L476-L488
[fsr]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/iommu/arm/arm-smmu/arm-smmu.h#L183-L217
[protocol]: ../../tools/surface-m7/GpuProtocol.h
[hfiheader]: https://github.com/torvalds/linux/blob/a79543c10b2022bbe6bc557a4c2f945f3b959e9e/drivers/gpu/drm/msm/adreno/a6xx_hfi.h#L51-L72
[hfiack]: https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/adreno/a6xx_hfi.c.html#183
[cpinit]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L476-L522
[platform]: https://lore.gitlab.freedesktop.org/drm-ai-reviews/20260522-glymur-gpu-dt-v5-0-562c406b210c%40oss.qualcomm.com/
[modes]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L745-L779
[recovery]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L831-L854
[stop]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L1335-L1396
[bus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L1243-L1264
[gxstatus]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/registers/adreno/a6xx_gmu.xml#L108-L130
