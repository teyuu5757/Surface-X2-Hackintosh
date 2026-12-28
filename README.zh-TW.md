<h1 align="center">Snapdragon SurfaceDarwin</h1>

<p align="center">
  <b>Surface Pro 13 吋第 12 版 · Darwin / macOS 27 原生開機移植</b><br>
  Snapdragon X2 Elite · Adreno X2-85 · 16 GB RAM · 512 GB NVMe · OLED 2880 × 1920
</p>

<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <b>繁體中文</b>
</p>

<p align="center">
  <a href="docs/zh-TW/surface-probe.md">M0 / M1 實機診斷</a> · <a href="docs/zh-TW/surface-m2.md">M2 建置與驗證</a> · <a href="docs/zh-TW/surface-m3.md">M3 記憶體磁碟</a> · <a href="docs/zh-TW/surface-m4.md">M4 多核心與記憶體</a> · <a href="docs/zh-TW/surface-m5.md">M5 USB 與 APFS</a> · <a href="docs/zh-TW/surface-m6.md">M6 平板體驗</a> · <a href="docs/zh-TW/surface-m7.md">M7 GPU 加速</a> · <a href="CONTRIBUTING.zh-TW.md">參與貢獻</a>
</p>

本專案的目標是讓 Surface 從 UEFI 直接啟動 XNU，最終進入可操作的 macOS 桌面。`surface-pro-x2e` 僅針對搭載 Snapdragon X2 Elite 的 Surface Pro 13 吋第 12 版。XNU 採用原生 VHE EL2 開機路徑，保留 EL1 路徑作對照。`main` 保留上游程式碼，方便後續同步。

> [!IMPORTANT]
> **M7 進行中 · WindowServer 和一般應用程式已用上 GPU（rc27）**
>
> [measured] Surface 已從三星 T5 啟動 26C60 桌面。XNU 在原生 EL2 VHE 下執行 12 核心，內建螢幕顯示 Finder 和 Dock。另一個 USB-C 連接埠可透過擴充座接入滑鼠。實機已驗證電池與外接電源切換、觸控、亮度調整及 Wi-Fi 連線。
>
> [measured] QEMU 已通過 USB 鍵鼠互動、30 分鐘桌面觀察和執行 80 分鐘後的 Data 離線讀回。
>
> [measured] 從 rc18 起，WindowServer 經原生路線在 Adreno X2-85 上合成：蘋果的 Metal 前端接 Mesa 的 Turnip Vulkan 驅動程式，再接我們自己的核心提交介面。rc27 桌面和 Dock 顯示正確，一般應用程式也用上 GPU，反覆開關視窗沒有再卡死，GPU 最高 572 MHz。指標和手動拖曳視窗流暢，自動拖曳平均 59.3 FPS，1% 低幀 29.5 FPS，未達 B 級。這條路線上睡眠和喚醒沒有處理。
>
> [M5 USB 與 APFS](docs/zh-TW/surface-m5.md) · [M6 平板體驗](docs/zh-TW/surface-m6.md) · [M7 GPU 加速](docs/zh-TW/surface-m7.md) · T5 目前只有一個桌面開機選項。下文 M1–M4 的按鍵編號僅適用於舊版診斷套件。

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

## 八個開發階段

| 階段 | 目前進度 [measured] | 驗收目標 [inference] |
| --- | --- | --- |
| **M0** · 機型確認 | **已完成** · 已蒐集 Windows 硬體清單和 ACPI 摘要。 | 核對完整 SKU、CPU、記憶體、磁碟磁區大小、UEFI 版本和安全開機狀態。 |
| **M1** · 韌體探針 | **實機通過** · 三輪冷開機均處於 EL2，v1.3 確認支援 VHE。 | 複測開機核心、時脈、顯示緩衝區和記憶體配置，確認能回到 Windows。 |
| **M2** · 首次核心輸出 | **實機通過** · 單核、4 KiB 分頁、IRQ 26 計數 13，已正常回到 Windows。 | 在 Surface 上看到 `SURFACE M2 PASS`，確認單核、4 KiB 分頁、計時器中斷次數大於零，並能回到 Windows。 |
| **M3** · RAMDisk | **實機功能通過** · 已記錄一次 `SURFACE M3 PASS`，隨後正常回到 Windows。 | PID 1 啟動 `probe.bin`，`wait4` 回收同一個子行程，結束碼 42、訊號 0，確認能回到 Windows。連續三次冷開機另列為穩定性複測。 |
| **M4** · 多核與可用記憶體 | **實機功能通過** · 同叢集雙核、跨叢集雙核及雙叢集 12 核心分別通過按鍵 4、5、9 的測試。 | 從同叢集雙核擴展到跨叢集全 12 核。逐核驗證 IPI 與計時器，擴展可用記憶體時避開保留區。 |
| **M5** · 可操作桌面 | **暫時完成** · T5 開機、內建螢幕桌面和第二個 USB-C 連接埠的滑鼠輸入已通過實機測試。 | 從外接 SSD 啟動以上游 hosted 流程準備的 APFS 系統卷（未封印根、`lp-sip0`、預鋪 cryptex 內容）。驗證 WindowServer 軟體繪圖、USB 鍵盤滑鼠、檔案讀回、30 分鐘輕負載和三次冷開機。 |
| **M6** · 平板體驗 | [**本輪收尾**](docs/zh-TW/surface-m6.md) · 電源、觸控、亮度及 Wi-Fi 實機可用，已收到藍牙低功耗廣播。 | 自動旋轉待實作。藍牙配對、Wi-Fi 自動重新連線與持續傳輸留待複測。鍵盤蓋及其觸控板延期。 |
| **M7** · GPU 加速 | [**進行中 · 原生路線，rc27**](docs/zh-TW/surface-m7.md) · [measured] WindowServer 由 GPU 合成，桌面和 Dock 顯示正確，一般應用程式也用上 GPU。自動拖曳視窗平均 59.3 FPS、P95 17.3 ms、P99 17.7 ms，1% 低幀 29.5 FPS，未達 B 級。 | 第一條路線（自己產生 GPU 命令，r1–rc5）實機拖曳視窗 1.1–2.0 FPS，已擱置。原生路線，均為實機 [measured]：離屏算繪逐像素一致（rc8–rc14）；WindowServer 切到 GPU（rc18）；GPU 位址視窗擴到 3 GiB，解決記憶體耗盡當機（rc19）；按 Linux 的做法寫入紋理排列暫存器，修好 Dock 亂碼（rc20）；GPU 頻率 310 → 572 MHz，每個命令緩衝快 1.68 倍，但幀率沒有提高（rc21）。非同步提交、按負載調頻和溫度保護已實機執行，但拖曳視窗時 GPU 在 915 MHz 停擺（rc22）。頻率封頂 572 MHz，其他應用程式上 GPU（rc23）；上下文重設與 Linux 對齊後沒有再卡死，首次測到拖曳視窗的幀率（rc24）；指標幾乎跟上每次刷新（rc27）。待做：拖曳視窗中剩餘的停頓、572 MHz 以上的檔位、停擺恢復、睡眠喚醒。 |
| **M8** · 其他裝置 | 待開發 | 攝影機、音訊、內建 NVMe（先唯讀）、影片編解碼、NPU、USB4。 |
| **後續獨立階段** · 電源管理 | 待實作 | 系統睡眠、GPU 閒置斷電、喚醒和恢復顯示。 |

## 實機與模擬器各自驗證了什麼

- **Surface 實機 [measured]**　完整 SKU 為 `Surface_Pro_13in_12th_Ed_Snapdragon_2076`，UEFI 版本為 `7.4560.155`。M1 測得 19.2 MHz 計數器和 2880 × 1920 的 BGRX8 顯示緩衝區。韌體入口為 `HCR_EL2=0x88000010`，支援 VHE，進入時 `E2H=0`。
- **M2 實機 [measured]**　診斷畫面顯示 `CurrentEL=2 E2H=1 TGE=1 CPU=1 page=4096`、`arm_vm_init stage=3 crypto=4 GIC=1`。19.2 MHz 計時器觸發了 13 次 IRQ 26，核心依設計停在搜尋根裝置前。
- **M3 實機 [measured]**　照片顯示 AMFI 與 Sandbox 已載入，`mockfs` 根磁碟唯讀，單核心、4 KiB 分頁。[測試 PID 1](tools/surface-m3/userspace/init.c) 在 EL0 執行 `/probe.bin`，XNU 與 `wait4` 的回收結果一致，均為 PID 2、狀態 `0x2a00`。兩個靜態程式無需 dyld 共享快取。尚未驗證連續三次實機冷開機。
- **M4 實機 [measured]** 三組均顯示 `SURFACE M4 PASS`。12 個核心均收到計時器中斷和跨核心回呼，完成繫結工作。PID 1 讀到 12,288 MiB，全部 12 個子行程結束碼為 42、訊號為 0。
- **M4 模擬 [measured]** QEMU 已通過[六組多核心測試](tools/surface-m4/profiles.py)。按鍵 6、7、8 僅在模擬器中驗證。
- **M4 迴歸 [measured]**　[M4 測試套件](tools/surface-m4/tests/)通過 14 項主機測試和 31 次模擬開機，包含 9 次拒絕異常輸入、6 次額外的 12 GiB 複測和 1 次無偵錯器的 68 秒觀察。
- **迴歸測試 [measured]**　2026-12-24 的 [M2 測試套件](tools/surface-m2/tests/)通過了 25 項主機單元測試和 25 項 QEMU 測試案例。[M3 測試套件](tools/surface-m3/tests/)通過了 13 項主機測試和 14 次 QEMU 開機，其中 8 次驗證異常輸入會遭拒。

## Surface 實測記錄

下表只填寫這台 Surface 的實測結果。空白表示尚未驗收。韌體識別到的硬體和 QEMU 測試結果不計入 macOS 驅動程式支援。

<details>
<summary><b>硬體與系統功能</b></summary>

| 項目 | 實機狀態 | 測試版本與備註 |
| --- | --- | --- |
| CPU 多核與時脈調整 | 12 核心通過 | M4 · 兩叢集各 6 核心，時脈調整待測 |
| 記憶體與穩定性 | 12 GiB 範圍通過 | M4 · 4 KiB 分頁，全容量與長期穩定性待測 |
| Adreno X2-85 · Metal / OpenCL | WindowServer 經 Metal 由 GPU 合成；離屏 Metal 場景逐像素一致 | rc27 · 自動拖曳視窗平均 59.3 FPS，仍有停頓，未達 B 級。一般應用程式可用 GPU，OpenCL 未測 |
| 內建 OLED · 亮度與更新率 | 亮度調整通過 | M6 · 內建螢幕已顯示桌面，更新率待測 |
| 內建 NVMe / APFS |  |  |
| 外接 SSD / APFS | 從 T5 進入桌面 | 26C60 · 已讀回 Data 上的診斷記錄，使用者檔案讀寫待複測 |
| 鍵盤蓋與觸控板 |  |  |
| 觸控螢幕與手寫筆 | 觸控通過 | M6 · 手寫筆待測 |
| USB 周邊與儲存裝置 | T5 讀回通過，滑鼠可移動 | URS0 讀回 8192 位元組。URS1 透過擴充座接入滑鼠，鍵盤待實機驗證 |
| Wi-Fi | 實機可用（測試者回報） | M6.6 · Tablet r15 · 26C60 · 自動重新連線與持續傳輸待測 |
| 藍牙 | 低功耗掃描可用 | M6.5 · r15 · 系統配對待驗證，診斷工具改為手動開啟 |
| AirDrop |  |  |
| 揚聲器與麥克風 |  |  |
| 電池、充電與溫控 | 電池圖示和外接電源切換通過 | M6 · 已擷取溫度，溫控策略與續航待測 |
| 前後相機 |  |  |
| Hexagon NPU |  |  |
| 影片硬體編解碼 |  |  |
| 外接顯示器與觸控 |  |  |
| Thunderbolt / USB4 |  |  |
| 睡眠與喚醒 | 待實作 | 後續獨立階段 |
| iPhone 鏡像輸出、並行與接力 |  |  |
| App Store 的 iOS / iPadOS App |  |  |

</details>

<details>
<summary><b>效能與流暢度</b></summary>

| 測試項目 | macOS | 同機 Windows | 比較與測試條件 |
| --- | --- | --- | --- |
| Geekbench 7 · CPU 單核 |  |  |  |
| Geekbench 7 · CPU 多核 |  |  |  |
| Geekbench 7 · Metal 純 GPU |  |  |  |
| Geekbench 7 · Metal 與 NPU 協作 |  |  |  |
| Geekbench 7 · OpenCL |  |  |  |
| 拖曳視窗 · 平均 FPS |  |  |  |
| 拖曳視窗 · 1% low FPS |  |  |  |
| 單幀超過 16 ms 的比例 |  |  |  |
| 多個 App 啟動時拖曳視窗 · 平均 FPS |  |  |  |
| GPU 顯示記憶體頻寬（GB/s） |  |  |  |
| CPU 記憶體頻寬（GB/s） |  |  |  |

</details>

## 開發入口

| 路徑 | 用途 |
| --- | --- |
| [`tools/surface-probe/`](tools/surface-probe/) | Windows 蒐集工具和唯讀 EFI 探針 |
| [`tools/stage1-kernel/surface_m2.py`](tools/stage1-kernel/surface_m2.py) | 單核 Apple 裝置樹（ADT）產生與驗證 |
| [`patches/efi/surface-m2/`](patches/efi/surface-m2/) | DarwinBoot 交接、記憶體視窗和虛擬機測試修補檔 |
| [`patches/xnu-surface-m2/`](patches/xnu-surface-m2/) | XNU 原生 EL2、開機階段標記和中斷處理 |
| [`tools/surface-m2/`](tools/surface-m2/) | 核心建置、螢幕診斷打包和虛擬機核心集合 |
| [`tools/surface-m2/tests/`](tools/surface-m2/tests/) | 主機單元測試、VHE 切換和 QEMU 迴歸測試 |
| [`tools/surface-m3/`](tools/surface-m3/) | 測試 PID 1、探針、唯讀記憶體磁碟與三個開機選項的診斷套件 |
| [`tools/surface-m4/`](tools/surface-m4/) | 核心群組設定、記憶體範圍檢查、九個開機選項的診斷套件與模擬測試 |
| [`tools/surface-m5/`](tools/surface-m5/) | 雙埠 USB 桌面、APFS 開機、端點 0 記錄分析和 QEMU 測試 |
| [`tools/surface-m6/`](tools/surface-m6/) | 平板驅動程式、Wi-Fi 啟動與掃描、藍牙及實機記錄分析 |
| [`tools/surface-m7/`](tools/surface-m7/) | Adreno X2-85 識別、GMU 啟動、離屏測試與日誌解析 |

在儲存庫根目錄以 Python 3.9 或更新版本執行主機單元測試。完整建置相依項目和模擬器測試案例見 [M2 驗證指南](docs/zh-TW/surface-m2.md)。結果畫面範例與實機驗收步驟見 [M3 指南](docs/zh-TW/surface-m3.md)。[M4 指南](docs/zh-TW/surface-m4.md)列出按鍵 4–9 對應的設定與逐核心驗收方法。

```sh
python3 -m unittest discover -s tools/surface-m2/tests
python3 -m unittest discover -s tools/surface-m3/tests
python3 -m unittest discover -s tools/surface-m4/tests
python3 -m unittest discover -s tools/surface-m5/tests
python3 -m unittest discover -s tools/surface-m6/tests
python3 -m unittest discover -s tools/surface-m7/tests
```

> [!WARNING]
> 僅使用外接媒體並在有人在場時進行診斷，保留原有系統和復原入口。請勿在 Surface 上執行上游機型的分割或部署指令碼。虛擬機專用 EFI、核心集合、信任快取和測試映像僅供本機驗證，不得寫入實機開機碟。

## 上游與授權

本分支源自國光（sqlsec）的 [Snapdragon Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)。感謝 [UniXNU](https://github.com/UniXNU)、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)、[Snapintosh](https://github.com/Snapintosh)、[xnulinux](https://github.com/AFK-surf/xnulinux)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa) 和 [Apple XNU](https://github.com/apple-oss-distributions/xnu) 等上游專案。也感謝 [lenzhang](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[yzddmr6](https://github.com/yzddmr6)、[CyberK1911](https://github.com/CyberK1911) 和 [mccding](https://github.com/mccding) 的貢獻。更多來源見[相依項目清單](tools/fetch-refs.sh)。

原創程式碼採用 [MIT 授權條款](LICENSE)。第三方程式碼保留各自的授權條款與著作權聲明，詳見 [NOTICE](NOTICE)。本儲存庫不散布 Apple 系統檔案或廠商韌體。
