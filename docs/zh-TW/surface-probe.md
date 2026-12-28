# Surface Pro 13 吋第 12 版 X2 Elite · M0 與 M1

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

兩項工具獨立執行，僅供調查硬體，不會啟動 macOS。請勿將 Yoga 的安裝、部署、NVMe 探測或記錄指令碼用於 Surface。只連接本次使用的 USB 開機媒體。

**[measured] 目標機基準**　機主提供的 Windows 輸出顯示 SKU 為 `Surface_Pro_13in_12th_Ed_Snapdragon_2076`，X2 Elite @ 4.03 GHz，12 核心 12 執行緒，UEFI `7.4560.155`，Adreno X2-85 驅動程式 `32.0.147.10`。三星 `MZ9L8512HFLU-00BMV-SAMSUNG` 的邏輯磁區為 512 B，實體磁區為 4096 B。機主確認 16 GB、512 GB、OLED。韌體與驅動程式版本是對照值，更新後可能不同。

| 公開資料 [upstream] | 本機對照與待測項目 |
|---|---|
| [微軟 SKU 表](https://learn.microsoft.com/en-us/surface/surface-system-sku-reference)顯示第 11 版和第 12 版消費機均可能以 2076 結尾 | 完整 SKU 確認為第 12 版，無法只依尾碼識別 |
| [同代商務版規格](https://learn.microsoft.com/en-us/surface/tech-specs/surface-pro-13inch-12thedition-snapdragon)列出 12 核心 X2 Elite、16 GB 和 512 GB 選項，以及 2880 × 1920 OLED | 設定與這些選項相符。SSD 磁區由 Windows 回報，GOP 模式由 M1 實測 |

## M0 · 在 Windows 收集資料

1. 將 `SurfaceProbe-M0-M1-arm64.zip` 解壓縮到可寫入的空白資料夾。以一般權限在該目錄開啟 Windows PowerShell 5.1 或 PowerShell 7。先檢查指令碼，將兩個雜湊值與 `SHA256SUMS.txt` 比對。一致後再執行最後一行。清單只能檢查檔案是否一致，無法驗證來源。

```powershell
Get-FileHash .\Collect-Surface.ps1, .\EFI\BOOT\BOOTAA64.EFI -Algorithm SHA256
Get-Content .\SHA256SUMS.txt
.\Collect-Surface.ps1
```

2. 檢查目前目錄新增的 `surface-m0-日期-時間.json`。也可用 `.\Collect-Surface.ps1 -OutputPath .\surface-m0-run2.json` 指定新檔名。指令碼會拒絕覆寫舊檔。若系統原則阻擋執行，請記下錯誤並停止，保留現有原則。
3. 核對 `target2076`、記憶體、顯示卡、NVMe、`secureBoot`、系統磁碟區保護狀態與 `unavailable`。`candidate` 表示完整 SKU、CPU 型號、12 核心與 GPU 相符。`different` 或 `incomplete` 需要檢查。相符無法證明面板類型、開機相容性或磁碟寫入安全性。`null` 代表未知。保護狀態 `off` 無法證明磁碟未加密。
4. [upstream] [Confirm-SecureBootUEFI](https://learn.microsoft.com/powershell/module/secureboot/confirm-securebootuefi) 需要系統管理員權限。若此項未知，可由有權限的系統管理員在 PowerShell 中單獨執行 `Confirm-SecureBootUEFI` 並記錄布林值。無需以管理員權限重跑整份指令碼。

指令碼只輸出選定的欄位，包括裝置型號 ID、錯誤碼及 [Windows 可提供的 ACPI 表格](https://learn.microsoft.com/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemfirmwaretable)摘要。`APIC` 與 `FACP` 會先檢查總和檢查碼。缺表不代表沒有該硬體。指令碼不會上傳資訊，不匯出原始韌體、裝置執行個體路徑、序號、MAC、磁碟區識別碼或修復金鑰。**分享前請人工檢查 JSON 與照片，遮蓋個人資訊。**

## M1 · 從 USB 隨身碟單次開機

**此 EFI 未簽署。** [upstream] [Surface UEFI 安全開機原則](https://learn.microsoft.com/zh-tw/surface/manage-surface-uefi-settings)可能阻擋載入。製作開機媒體時無需變更安全開機。安全開機啟用時，這個未簽署的版本通常無法執行。變更設定可能觸發 BitLocker 修復。先備份重要資料，從另一台裝置確認能取回適用的 [BitLocker 修復金鑰](https://support.microsoft.com/zh-tw/windows/security/encryption/find-your-bitlocker-recovery-key)，金鑰僅由機主保管。保留原有 Windows 和 Linux 開機項目。

僅在裝置原則允許、修復條件已確認且 M0 相符時進行以下測試。保持安全開機啟用時需使用韌體信任的簽署版本。若機主選擇暫時關閉安全開機，應在 Surface UEFI 手動操作，記下原本的設定並在測試後立即還原。請勿清除 TPM、刪除金鑰或變更開機順序。原則受限、狀態不明或出現簽章錯誤時停止。

1. 把解壓縮後的 `EFI` 資料夾複製到**空白 FAT32 隨身碟根目錄**，確認路徑為 `\EFI\BOOT\BOOTAA64.EFI`。請勿覆寫修復磁碟機、內建 EFI 系統分割區或原有開機程式。拔除其他 USB 裝置。
2. [upstream] 依[微軟的 USB 單次開機說明](https://support.microsoft.com/zh-tw/surface/drivers-firmware/boot-surface-from-a-usb-device)關機後插入隨身碟，按住降低音量按鈕，按下並放開電源按鈕，看到標誌下方出現旋轉的點後放開降低音量按鈕。
3. 用手機拍下四頁。每頁約 15 秒，預設輪播兩輪，約 120 秒後返回韌體。若鍵盤可用，`N` 或空白鍵前進，`P` 後退，`Q` 或 `Esc` 離開。按鍵不會延長總時限。
4. 返回韌體後選原有 Windows Boot Manager，或關機拔掉隨身碟後正常開機。若原則拒絕、螢幕無輸出、反覆重新開機或出現修復提示，停止重試，記錄最後可見現象，請勿拍攝金鑰。第一次正常返回 Windows 後才做第二次冷開機。

| 頁 | 拍攝重點 | 後續用途 [inference] |
|---|---|---|
| 1 | CurrentEL、開機核心 MPIDR、CNTFRQ、分頁粒度欄位、GOP 模式、行距及畫面緩衝區 | 選擇 EL1 / EL2 交接路徑。`first handle` 未確認對應內建螢幕，`BltOnly` 無法證明有線性畫面緩衝區 |
| 2 | 記憶體配置圖版本、各類容量、最大的六段一般記憶體，不含結束位址 | 比較兩次冷開機的配置。每段為獨立描述元，未嘗試配置 |
| 3 | ACPI 根表、拒絕數、GICD、首個 GICR 區間（如有）、ITS 數量及最多 16 個已啟用核心各自的 MPIDR 與 GICR 位址 | 與 M0 的 APIC 交叉核對，無法單憑核心數推斷叢集編號 |
| 4 | FADT 的 PSCI 旗標、GTDT 中斷、IORT / PPTT、DSDT 指標及最多八個 MCFG 區段 | 核對中斷與匯流排線索。表格存在無法證明裝置可用 |

v1.2 的第 3、4 頁共用一次 ACPI 解析結果。若 `rejected` 非零，請拍下整行。`first #` 是首個被拒項目在根表中的序號，從 1 開始。接著顯示資料表簽章與原因。無法安全讀取表頭時顯示 `----`，異常字元顯示 `?`。`null pointer` 表示空指標，`header range` / `body range` 表示表頭或整張表無法落在單一允許讀取的記憶體描述元內。`length` 表示長度超出 36 B 至 1 MiB，`checksum`、`layout` 和 `duplicate` 分別表示檢查碼錯誤、表格結構異常和 APIC 或 MCFG 重複。無法單憑計數判定韌體損壞。

[upstream] 程式透過 [UEFI](https://uefi.org/specs/UEFI/2.11/04_EFI_System_Table.html) 主控台顯示，只解析記憶體描述元允許範圍內的 [ACPI](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 摘要。記憶體配置圖緩衝區為 256 KiB。超限、異常或缺少的資料可能顯示為無法使用。程式不執行 AML、不掃描裝置暫存器、不寫入磁碟或韌體變數、不切換顯示模式，也不呼叫 `ExitBootServices`。

## 驗收與重新建置

**[measured] 首次實機測試**　v1.1 顯示全部四頁，機主確認已正常返回 Windows。開機核心位於 EL2，親和性為 0，計數器頻率為 19.2 MHz。GOP 為 2880 × 1920、行距 2880 像素、BGRX8。最大單段一般記憶體為 13 GiB。12 對 MPIDR / GICR 和 8 個 MCFG 區段均與 M0 相符。XSDT 共 18 項，拒絕 1 項，v1.1 未記錄原因。

**[measured] 第二輪實機**　v1.2 四頁照片確認 EL2、開機核心、計時器、分頁粒度、GOP、最大的六段一般記憶體、全部 12 對 MPIDR / GICR 與 8 段 MCFG 和首輪相同。記憶體描述符總數從 319 變成 315。之後 Windows SSH 可用。第 3、4 頁均為 `first #2 RGRT length`。Windows 讀到 [RGRT 法規圖形資源表](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html) 長 2,343,266 位元組，總和檢查碼為零，超過探針的 1 MiB 上限。保留限制。[M2](surface-m2.md) 不使用該表。

**[measured] 選用唯讀探針**　預設建置保留 v1.2。用 `python3 diagnostics/surface-probe/build.py --vhe` 將 v1.3 另外輸出至 `build/surface-probe/v1.3/`。第 1 頁增加 `ID_AA64MMFR1_EL1` 的 `VH`、GIC 介面欄位，僅在 EL2 讀取 `HCR_EL2`。請拍全第 1 頁。QEMU 已驗證 EL1、EL2 有 VHE 和 EL2 無 VHE 時的輸出與退出。

**[measured] 第三輪實機**  v1.3 冷啟動的四頁讀數已核對。開機核心位於 EL2，`ID_AA64MMFR1_EL1=0x1000110111312122`，`VH=1`，GIC 介面欄位為 3。`HCR_EL2=0x88000010`，`E2H=0`、`TGE=1`、`VM=0`。315 個記憶體描述元、GOP、12 對 MPIDR / GICR 和 8 段 ECAM 與第二輪相同。RGRT 仍因長度上限被略過。此探針只讀取暫存器，未切換 E2H。

從存放庫根目錄執行。建置需要 Python 3.9+、Clang 和 `lld-link`（也支援 Rust 工具鏈附帶版本，或設定 `CLANG` 和 `LLD_LINK`）。產物位於 `build/surface-probe/`。無需 `machine.env`。測試另需 PowerShell、支援 ASan / UBSan 的 Clang 和 `qemu-system-aarch64`。將 `EDK2_CODE` 指向 QEMU 隨附的 `edk2-aarch64-code.fd`。

```sh
python3 diagnostics/surface-probe/build.py
pwsh -NoProfile -File tests/diagnostics/collector.ps1
T=diagnostics/surface-probe
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$T/efi" "$T/efi/facts.c" tests/diagnostics/facts.c -o build/surface-probe/test-facts
build/surface-probe/test-facts
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE"
python3 tests/diagnostics/probe_qemu.py "$EDK2_CODE" --el 2 --automatic
```

[measured] 在 Mac 上使用模擬 Windows 資料和合成韌體表格測試。QEMU 11.2 的 EL1 無 GOP 和 EL2 有 GOP 兩種情況都能翻頁並離開到韌體選單。EL2 無按鍵測試通過兩輪自動翻頁與離開。測試未連接實體磁碟。
