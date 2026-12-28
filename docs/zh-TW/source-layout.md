# 原始碼配置

原始碼按作業系統的功能分目錄：修 Wi-Fi 去 `drivers/wifi/`，修 GPU 去 `drivers/gpu/`，對應的測試在 `tests/` 下的同名目錄。目錄用途見 [README](../../README.zh-TW.md)。

M 編號只用於路線圖、里程碑、Git 歷史與標籤，以及測試記錄和歷史文件。以下名字裡的 M 編號沒有改，因為改了會影響開機或舊日誌的解碼：開機參數、驅動程式識別碼、日誌檔名，以及 `build/` 裡的目錄名。

## 從舊目錄找到新位置

`git log --follow <檔案>` 能看到搬遷前的歷史。

| 舊目錄 | 現在的位置 |
| --- | --- |
| `tools/surface-probe` | `diagnostics/surface-probe/` |
| `tools/surface-m2` | `kernel/`, `boot/` |
| `tools/surface-m3` | `userspace/`, `installer/`, `kernel/` |
| `tools/surface-m4` | `platform/smp/`, `userspace/`, `installer/`, `boot/` |
| `tools/surface-m5` | `drivers/usb/`, `drivers/storage/`, `drivers/display/`, `installer/`, `kernel/` |
| `tools/surface-m6` | `platform/`, `drivers/wifi/`, `drivers/bluetooth/`, `drivers/touch/`, `drivers/sensors/`, `drivers/display/`, `installer/`, `diagnostics/` |
| `tools/surface-m7` | `drivers/gpu/`, `drivers/display/`, `diagnostics/` |
| `tools/surface-m*/tests` | `tests/` |
| `tools/stage1-kernel` | `kernel/` |
| `tools/stage1-kc` | `kernel/`, `drivers/`, `third_party/snapdragon-hackintosh/stage1-kc/` |
| `tools/stage5-wifi` | `drivers/wifi/` |
| `tools/stage5-bt` | `drivers/bluetooth/bluetool/` |
| `tools/frame-pacing` | `diagnostics/frame-pacing/` |
| `tools/stage4-*`, `stage5-camera`, `macos`, `perf-suite`, `cdsp-npu`, `usb4` | `third_party/snapdragon-hackintosh/` |
| `patches/efi` | `boot/patches/` |
| `patches/xnu-*`, `patches/drivers/Arm*` | `kernel/patches/` |
| `patches/drivers/Ath12kWifi-*` | `drivers/wifi/patches/` |

## 跨功能的檔案

- `platform/SurfacePlatform.cpp` 保管開機程式交接的記憶體表和共用時脈，並轉交各驅動程式的日誌行，別的驅動程式透過 `platform/Platform.h` 取用。
- `diagnostics/SurfaceJournal.cpp` 替 SAM、藍牙、觸控和無線檢查寫日誌；這幾項各是獨立的驅動程式。
- `drivers/usb/SurfaceHost.cpp` 同時處理 USB 和開機磁碟的儲存對映。
- `drivers/gpu/SurfaceGPU.cpp` 是 GPU 自己的服務，啟動它的工作執行緒。它連結在顯示擴充裡，因為兩者共用一個結構（`SurfaceGPU.h`）。
- `drivers/display/SurfacePanel.cpp` 處理面板亮度和觸控驅動程式的請求，與同一擴充裡的顯示驅動程式分開。

## 上游程式碼

`third_party/snapdragon-hackintosh/` 是國光專案（eaa3489）中 Surface 尚未使用的部分。用到的目錄已移進 `drivers/`、`kernel/` 等處，保留原來的授權聲明；`drivers/wifi/patches/` 是 GPL-2.0，單獨存放。合併上游時，Git 會按重新命名找到新位置。

## 建置和檢查一個候選版本

在儲存庫根目錄執行，參數是候選目錄，韌體放在其中的 `firmware/`：

```sh
D=build/surface-m7/desktop-rcNN
zsh scripts/release/tests.sh "$D"
bash scripts/release/kernel.sh "$D"
bash scripts/release/plugin.sh "$D"
bash scripts/release/usb.sh "$D"
```

寫入開機磁碟的指令碼含有磁碟識別碼，不進儲存庫。
