# M7 · Adreno X2-85 與桌面流暢度

**開發約定**　每項新功能動手前，先查[國光原專案](https://github.com/sqlsec/Snapdragon-Hackintosh)的對應實作。依功能需要，對照實機日誌核對硬體版本、記憶體對應和介面需求，區分實測與推斷。適配初期優先直接重用已確認相容的程式碼，保留授權聲明。記錄上游版本、重用位置和因硬體差異需要改寫的部分。

**M7.8 · 26C60 桌面版 r23，已實測，著色器加速仍待完成。** 單一開機選項，保留 [CPU Metal][desktop] 相容路徑和異常備援。其他周邊移到 M8。

## r23 · 擷取 AIR 與支援渲染格式

- [measured，r22 實機] 最後一個有效採樣點約在第 97 秒，累計完成 151 次索引送屏、150 次非同步翻頁、1578 次硬體游標更新。首幀送屏 49.475 ms，後續平均 8.369 ms。日誌沒有停機紀錄，無法判斷 CX 釋放。WindowServer 有 117 次頂點位元碼擷取失敗，43 次格式遭拒。WindowServer 和應用程式的著色器完成數均為零。
- [upstream / implementation] [擷取器][library23]參考國光 X1E 前端的內嵌 MTLB 處理和 [SnapMetal][snap] 的切片選擇、函式目錄及雜湊檢查。26C60 的 QuartzCore 程式庫含 21 個切片，選擇 air64 v13，依函式原名和階段擷取，檢查範圍與 SHA-256。X2-85 只執行由 air2ir3 產生、經 Snapintosh 驗證的固定程式。多輸出頂點函式可匹配一個實際使用的插值量。
- [implementation] [渲染適配器][layer23]支援 R8、RG8、RGBA8、BGRA8 的 UNORM 和 RGBA16Float。浮點目標按 960 列分段，保留延伸色域和寫入遮罩，整次繪製成功後才發佈。單張浮點輸入紋理上限為 2,764,800 像素。超限、啟用深度測試、多個有效色彩輸出和無法證明等價的 AIR 繼續由 XCM 處理。休眠與喚醒仍待實作。
- [measured，主機] 兩種架構共 68 組繪製對照通過。52 組按 8 位元通道比較，最大誤差 1。14 組格式測試逐位元組一致，涵蓋跨段、遮罩與第二段失敗回退。另 2 組使用 T5 的 QuartzCore 頂點函式與 SkyLight 片元函式組合，每組 4096 像素完全一致。該組合用於驗證擷取與繪製。
- [measured，r23 實機] 19 個執行採樣點涵蓋約 137 秒。GPU 送屏 787 幀，非同步翻頁 785 次，硬體游標更新 1844 次。2550 條命令未出現錯誤。首次送屏 48.505 ms，峰值 55.460 ms。扣除首幀，r22 與 r23 的平均送屏時間分別為 8.369 ms 和 7.978 ms。兩次負載不同，送屏計時不含應用程式和視窗合成耗時，無法推算幀率。日誌結束於執行階段，未驗證停機復原。
- [measured，r23 實機] WindowServer 成功擷取 125 次頂點和 16 次片元位元碼，擷取失敗為零。142 條管線中，109 條受阻於函式常數，15 條受阻於色彩寫入遮罩，13 條片元解析失敗，2 條混合模式不相容。其餘 3 條通過轉換，實際繪製時記錄了 3 次頂點資料讀取失敗。應用程式的 22 條管線中，12 條頂點解析失敗，7 條因格式或遮罩遭拒，3 條缺少片元函式。兩類用戶端均未提交或發佈實際著色器繪製，浮點目標回傳為零。
- [inferred] 優先核對混合型別函式常數、頂點緩衝區繫結和混合命令順序。QuartzCore 含同時使用布林和無號位元組常數的函式，目前外掛只接受布林值。日誌沒有逐函式名稱，無法將全部 109 次失敗歸為同一原因。
- [複測] 檢視同次啟動的 `routews/routeapp` 中的 `thin/fat/wrapped`、`vs/fs` 和拒絕原因。分別核對核心回傳的 `wsok/appok` 與外掛發佈的 `wcommit/acommit`。`halfok` 統計已回傳的浮點目標分段。清屏、自測和最終送屏不計入應用程式著色器。

## r22 · 持續繪製與首幀驗證

- [measured，r21 實機] 約 21.1 秒觸發定時停機。此前完成 70 次索引送屏、69 次非同步翻頁和 502 次硬體游標更新。CX 請求為 0、回應為 3，資源復原失敗。首幀 81.723 ms，其中讀回核對 70.779 ms。WindowServer 77 條、應用程式 14 條管線均未進入 GPU 著色器路徑。
- [implementation] **系統睡眠、GPU 閒置斷電和自動喚醒待實作**，後續獨立規劃。移除首輪定時停機、閒置停機和自動喚醒自測。服務只在暫停、退出、故障或接近 60,000 次提交上限時停止。最多記錄 60 個執行中快照，後期降低頻率並為退出日誌預留空間。
- [upstream] 參照國光 [X1E 正常停機][x1e21]、[Snapintosh][si] 的 X2-85 故障復原以及 Linux 的 [GMU 順序][stop]和 [A8xx 匯流排行為][bus]。正常路徑在命令完成後撤銷 OOB，等待 GMU 閒置，再處理 CX。`order=1` 核對新的 CX 回應和釋放，`2` 為故障時的 GX 攔截。若無外部請求、回應持續為 3 且已確認命令完成，`3` 走 GMU 停機路徑，不送出 CX 請求。必須獨立驗證 HFI 33、GX 從上電到連續兩次斷電取樣、AO 閒置、請求讀回和 CM3 重設。證據不全時保留 DMA 資源。
- [implementation] 沿用 [SnapMetal][snap] 區分管線宣告和實際輸出的方式，重用 [air2ir3][air] 產生的固定 GPU 程式。允許無副作用的輔助附件、停用的深度與模板狀態、部分通道寫入及同一命令緩衝區內最多 8 個連續算繪通道。部分寫入在私有影像中保留未選取的位元組。實際深度測試、多目標寫入、未支援的格式或指令仍走 XCM。失敗時依序重播尚未發布的部分。
- [measured，主機] 使用目標 SkyLight 函式庫和應用程式範例，arm64 與 arm64e 共 44 組對照，單通道最大誤差 1。全螢幕仍核對全部 22,118,400 位元組，省去暫存副本。Mac 一般記憶體交替測試各 31 次，中位耗時從 741 µs 降至 391 µs。Surface 的首幀、持續幀率和真實著色器涵蓋率待實測。
- [驗收] 檢查 `M7 service` 的 `ticks/quiet/firstus` 和 `M7 source` 的 `verifyus`。`pipews/pipeapp` 區分管線宣告、附件、佇列和重播。分別核對 `wsok/appok` 與 `wcommit/acommit`，排除桌面送屏、清屏和自測。只有執行中快照時查看 `live_checkpoint`，停機與復原保持未驗證。

## r21 · 停機、資源復原與著色器提交

- [upstream] 比對國光 `eaa3489` 的 [X1E 停機流程][x1e21]、[Snapintosh][si] `940eeb9` 的復原時序及 [Linux A8xx 匯流排規格參考][bus21]。沿用 [SnapMetal][snap] `8fe64cb` 與 [air2ir3][air] `55865cc` 建置並驗證的三組 GPU 程式。X2-85 的 GX 請求與回應採用字偏移 `0xa/0xb`，X1E 的偏移為 `0x16/0x17`。
- [implementation] [停機流程][trial]維持 GMU 圖形請求，先確認 GX 回應，再處理 CX。若 CX 請求為零而回應仍設定位元，最多做一次預先清除。確認歸零後重新驗證用戶端和仲裁器的請求、回應與釋放。舊回應不計入驗收。GX 釋放逾時、暫存器讀取錯誤或已有外部請求時保留映射和鎖定頁面。
- [implementation] [AIR 轉換器][air21]依名稱或索引解析明確指定的布林函式常數，摺疊已確定的分支，支援從四分量插值取出紋理座標。較長的三角形列表分批繪製，整批成功後才發布。未解析的常數、不支援的狀態、裝置忙碌或任一批失敗時，保留 CPU 備援。仍由 CPU 解析管線、整理資料並提交繪製。任意 Metal 程式和運算著色器尚未涵蓋。
- [measured，主機] 使用 26C60 的 SkyLight 程式庫及應用程式測試案例與 Apple GPU 比對。arm64 和 arm64e 共 28 組通過，最大通道誤差為 1，涵蓋基礎合成、淡入淡出、應用程式常數開關、長索引列表和中途備援。32 項前端計數打包成 16 個純量，傳送失敗保留待報值。主機已驗證介面上限和故障重試。
- [待實機] 同一次開機核對 `airws`、`airapp` 的 `eligible/special/packed` 與拒絕原因。分別要求 `wsok/appok` 和 `wcommit/acommit` 有對應的 GPU 回執與外掛寫回。檢查 `gxack` 位元 0 設定、`gxreq=0 gxclear=0 latch=3`、`halt=1 released=1 restore=1`，再確認第二輪喚醒、複製與畫面傳輸。r20 的卡頓與停機故障保留在下方作為基準。

## r20 · 實機驗收記錄

[measured] 對應原始碼 `f2a2739627`。Surface Pro 13 吋第 12 版，X2 Elite、Adreno X2-85、16 GB，內建螢幕 2880 × 1920。T5 啟動 26C60 桌面。第 28 筆 EFI 記錄與核心日誌相符，WindowServer 日誌確認同一版外掛。只記錄到一輪 GPU 工作階段。**M7.8 部分通過，桌面仍有卡頓。**

| 項目 | 實測結果 | 驗收範圍 |
| --- | --- | --- |
| Metal 連線與自測 | 通過 | 上傳讀回、填充、複製、固定三角形均通過。另完成 10 次 GPU 清屏。 |
| 最終畫面與顯示 | 通過 | GPU 處理 26 幀，26 次來源對應均已解除。對已合成畫面做了 24 次索引繪製，其中 23 次直接翻頁。全部路徑共提交 24 次非同步翻頁，24 次生效，無遺留請求。 |
| 硬體滑鼠 | 本輪通過 | 硬體游標更新 79 次，遺失 0 次。長時間連續性仍待驗證。 |
| 應用程式與 WindowServer 著色器 | 未通過 | 應用程式 13/13 次、WindowServer 65/65 次管線檢查均被前置條件拒絕。兩類 GPU 繪製和結果寫回均為 0。 |
| GPU 停機和資源復原 | 未通過 | 約 21.12 秒時依計畫觸發異常讀回測試。匯流排交握失敗，`halt=0`、`released=0`、`restore=0`。驅動程式保留 GPU 對應並停止再次啟動，桌面保留 CPU 路徑。 |
| 喚醒後恢復繪製 | 未執行 | 沒有第二輪 GPU 工作階段，首次複製自測不能用來驗收喚醒後的複製。 |

### 卡頓與測量範圍

[measured] r19 和 r20 各測一次。[顯示驅動程式](../../tools/surface-m5/SurfaceDisplay.cpp)的前 33 幀快照包含啟動階段。平均送屏耗時從 133.67 毫秒變為 110.88 毫秒，耗時至少 16.67 毫秒的幀從 33 幀變為 28 幀。GPU 路徑首幀從 79.56 毫秒變為 80.64 毫秒，r20 首幀來源資料驗證占 70.62 毫秒。首次索引繪製另有 62.79 毫秒的整幀驗證。

[measured] r20 GPU 工作階段的 26 幀平均送屏耗時 14.14 毫秒，首個檢查點之後的 20 幀平均 8.65 毫秒。兩個樣本都只計送屏。操作負載不同，無法據此計算桌面幀率、CPU 使用率或穩定提速幅度。

### 未解決問題與複測條件

1. **停機**　[measured] 釋放 GMU 圖形請求前已出現 `req=0 initialack=3`，重寫零後仍為 `redrive=1 clear=3 beforedrop=0`，報告為 `bus-in-use`。[inference] 提前讀取回應未解決故障。下一步對照 r17、r18 成功記錄，分階段採集 GX 和 CX 的請求、回應和時脈狀態。需確認資源釋放和復原均成功，再驗證第二輪喚醒、複製與送屏。
2. **著色器**　[measured] `wps=wstate=65`、`aps=astate=13`、`issued=0`。[管線檢查](../../tools/surface-m7/metal-plugin/SurfaceLayer.h)把多種拒絕原因合併統計，具體條件尚未確定。下一步拆分 AIR 讀取器、函式常數、像素格式、混合及深度模板檢查。分別核對應用程式的 `appok/acommit` 和 WindowServer 的 `wsok/wcommit`，要求有 GPU 完成和外掛寫回兩份證據。
3. **流暢度**　[PENDING_USER] 以上兩項通過後，依下方複測步驟和[基準方法][bench]在相同負載下重複測量拖曳視窗、捲動和 1% low。停機失敗時從 `pre_shutdown` 提取先前已確認的繪製，整輪仍記作 `stopped`。

r20 只有一個開機選項。[歷史 r8 修補檔](../../patches/efi/surface-m7/0001-r8-recovery.patch)未啟用。若無法進入桌面，先確認目標外接磁碟和備份相符，再從更新前的完整 EFI 備份還原對應的開機檔案，保留原有 CPU 外掛、Data 和其他開機選項。

### r20 實作與主機測試

- [上游與實作] 先對照國光 `eaa3489` 的 `X1EAdrenoCp.cpp`、`stage4-native-metal` 與[顯示程式碼][original15]。沿用 xnulinux `4dd4027` 的資源與命令佇列，在獨立外掛內解析 Metal AIR。重用 [SnapMetal][snap] `8fe64cb`、[air2ir3][air] `55865cc` 及 [Snapintosh][si] `940eeb9` 的命令驗證器。依 X2-85 的位址空間與著色器配置產生固定程式，核心只接受經檢查的資料。
- [實作範圍] 外掛實作了適用於一般應用程式和 WindowServer 的部分頂點及片段程式。支援單一繪製階段、BGRA8/RGBA8、三角形和矩形的矩陣轉換、顏色內插、紋理取樣、逐通道乘加與預乘透明度合成。可直接匯入線性 BGRA 的 IOSurface 第 0 平面。暫存和讀回仍用 CPU。複雜控制流程、多階段、運算和不相容狀態繼續走 CPU。整批繪製成功後才寫回，否則依原順序重播。
- [實測，Mac] 兩種架構合計 16 組[對照測試](../../tools/surface-m7/tests/layer_host.py)。顏色和失敗重播完全一致，紋理最大偏差為 1 個色階。21 組 r19/r20 相容路徑像素對照無差異，5 種寫入中斷復原通過。Mac GPU 驗證了等價程式，Adreno 命令只做了產生、驗證與模擬提交。

## r19 · WindowServer 寫回與非同步翻頁

- [measured] Surface 第 26 筆 EFI 記錄中，r18 確認 CB2、CB107 的兩階段位址轉換均未啟用。兩輪 GPU 工作階段共匯入 190 幀，直接翻頁 188 次，硬體游標更新 2,288 次，GPU 清屏 591 次。索引繪製請求 1 次，實際完成 0 次。兩輪繪製自測都通過，第二輪填充和複製自測未通過，日誌結束時 GPU 仍在執行。
- [measured] 各輪排除首幀，r18 平均送屏耗時 16.69 毫秒，r17 為 9.22 毫秒。r18 每次翻頁平均等待 9.60 毫秒。兩次操作負載不同。[推斷] r18 只查整張 IOSurface 的屬性，可能漏掉使用獨立平面的畫面。舊日誌無法確認具體哪一項不符。
- [實作] 沿用[國光][original15]對 `&BGA` 第 0 平面線性列寬和 16 列打包格式的處理，結合 [SnapMetal][snap] 逐平面查詢。將已完成的 WindowServer 寫回與實際送屏配對，核心獨立驗證 2880 × 1920 BGRA 配置並以唯讀方式對應。GPU 用 [air2ir3][air] 編譯的索引程式繪製已合成的畫面。`backing` 記錄來源命令類型，`final.draws` 和 `window.wsdraw` 分別統計最終畫面繪製和應用程式繪製。通用應用程式著色器和運算仍走 CPU。
- [實作] 最多允許一次待確認的翻頁。等待前一次游標更新生效後再寫入 VIG，顯示計時器核對刷新完成、幀計數推進和左右位址讀回。確認前禁止重用任一緩衝區。查看 `flip.posted`、`latched`、`pending`、`abandoned`、`waitus`。私有複製自測等待完成回呼，只接受本輪回執。暫時性失敗時換新佇列重試，像素不符時停止重試。
- [measured，主機] 149 項測試、144 份模擬日誌、r18/r19 外掛程式的 21 組像素比對和 5 項中斷復原通過。QEMU 到達 EL2。[待實機] 分別核對兩輪 GPU 工作階段的 `windowserver_final_pass_verified`、`indexed_scanout_flips`、`asynchronous_flip_verified`、`blit` 和 `panel.cmdack`，比較送屏耗時、游標連續性和畫面異常。

## r18 · CB2 位址轉換、DPU 12.2 和 WindowServer 最終畫面繪製

- [measured] Surface 上的 r17 在第 25 筆 EFI 記錄對應的兩輪 GPU 工作階段中，分別配對並釋放 65 和 61 幀。首幀驗證分別耗時 70.226 和 68.325 毫秒。WindowServer 完成 306 次 GPU 清屏，應用程式著色器繪製、翻頁和硬體游標移動均為 0。第一輪停機後恢復了畫面傳輸，第二份日誌結束時 GPU 仍在執行。
- [上游] 保留[國光][original15]唯讀檢查 APPS 的方式和分割畫面游標座標處理。[measured] 兩條顯示串流都指向 CB2，`CBAR=0x36b03`。[推斷] 依 [Arm SMMUv2 規範][arm18]，類型 3 的第二階段指向 CB107，VMID 為 3。CB107 的實際狀態還需實機讀取。[位址檢查][domain18]逐級驗證對應，包含第一階段頁表位址的第二階段轉換。支援未啟用的轉換階段、第一階段 4 KiB 頁表和第二階段 4/16 KiB 頁表。GOP 和預留顯示記憶體的全部位址都符合預期實體位址後，才允許直接掃描輸出。驅動程式不改共用 SMMU。
- [上游] [Glymur][catalog15] 的 DPU 12.2 由[圖層混合器][lm18]選擇來源，[控制器][ctl18]分別管理管線和資料讀取啟用狀態。[實作] 核對 LM0/1、兩路 VIG 和閒置圖層後才啟用硬體游標，支援共用和左右獨立兩種配置，結束時還原兩個遮罩和混合狀態。只切換到 GPU 已繪製完成的背景緩衝區，並核對幀計數推進、刷新完成和位址讀回。
- [實作] 用 [SnapMetal][snap]、[air2ir3][air] 和 [Snapintosh][si] 為 X2-85 產生三套固定命令，每套驗證 16 個重定位項目。[外掛程式][render15]將 WindowServer 寫回和目前鎖定、唯讀的 2880 × 1920 BGRA8 IOSurface 配對。GPU 用全螢幕索引繪製讀取已合成的畫面。首幀先在私有記憶體中逐位元組驗證 22,118,400 個位元組，再允許 GPU 直接繪製至待顯示的緩衝區。通用應用程式著色器和運算仍走 CPU 相容路徑。
- [measured，主機] 145 項測試、144 份日誌重播和 r17/r18 外掛程式的 21 組像素比對通過。模擬涵蓋三次索引繪製和兩次直接翻頁，首幀損壞時禁止翻頁。QEMU 到達 EL2 交接點。[待實機] 將 `M7 nested`、`mixer`、`final` 與 `zero_copy_flip_verified`、`hardware_cursor_verified` 交叉核對。最終畫面繪製 `windowserver_final_pass_verified`、應用程式繪製 `windowserver_draw_verified` 和完整 Metal 加速 `full_metal_rendering_verified` 分開驗收。

## r17 · 首幀、顯示路由與 GPU 自動喚醒

- [measured] r16 在 Surface 上匯入並解除映射 171 幀。首幀驗證耗時 3,424.657 毫秒，排除最慢的一幀後其餘 170 幀平均送屏 9.36 毫秒。DPU 計數器未推進，翻頁與硬體游標移動均為 0。WindowServer 發起 41 次測試，沒有成功回覆。日誌只記錄到第一輪執行中。
- [上游] 復用[國光][original15] `eaa3489` 的顯示位址檢查、計數器啟用與跨螢幕游標邏輯，結合 [SnapAdreno][beam17] `a2d43d0` 的掃描線取樣、[Snapintosh][intf15] 的 INTF5 配置與 Surface M5 的串流比對規則。[推斷] 同型號公開 IORT 樣本的校驗和為 `0x72`，僅用於提出候選路由。啟動時必須以本機校驗有效的 IORT 為準。
- [實作] `proof=31` 要求三項記憶體檢查與兩條顯示路由同時通過。唯讀檢查 APPS MMU-500 的 186 個槽與實際位址映射。確認面板與管線相符後，必要時啟用幀與行計數，核對掃描線回繞、翻頁生效與游標位置，結束時復原原有狀態。查看 `M7 apps`、`beam` 和 `dpu`。直接翻頁省去 CPU 整幀複製，GPU 仍需傳輸。
- [實作] 首幀批次讀取一次，在快取中逐位元組核對 22,118,400 位元組。對照 `service.firstus`、`service.checked` 與 `source.verifyus`。復用 [SnapMetal][fill17] 的填充命令，擴展混合繪製中的清屏。閒置時重試 Metal 自測，每輪獨立核對回覆。用 `wsclear` 與 `wsdraw` 區分實際工作與自測。通用著色器、索引繪製與運算仍走 CPU。
- [實作] 首輪執行約 20 秒後嘗試停機（`service.end=2`）。只有完整回收資源後才自動重啟 GPU。結合相鄰兩份日誌檢查 `automatic_resume_presented` 與 `gpu_wake_verified`。整機睡眠另測。
- [measured，主機] 142 項測試、144 份模擬日誌重播、r16 與 r17 外掛程式的 21 組像素對照均通過。模擬涵蓋兩次直接翻頁、游標跨中線、休眠後再次送屏與失敗備援。[待實機] 核實畫面與游標可見性、首幀耗時、加速涵蓋範圍和喚醒後送屏。

## r16 · WindowServer 顯示輸出與 GPU 喚醒

- [measured] Surface 上的 r15 完成 522 次提交。22 幀有變化，3 幀未變，平均每次顯示輸出 67.84 毫秒，其中讀取來源畫面占 61.60 毫秒。沒有確認 DPU 翻頁或硬體游標移動。唯一一次 Metal 繪製來自自測。第二輪 GPU 啟動時，韌體結果為 0x100，HFI 狀態為 1，驅動程式在擁有權檢查處停止。
- [上游] 沿用[國光][original15] `eaa3489` 的 `ioSurfaceID`、雙管線配置和 `X1EAdrenoGmu.cpp` 啟動順序。保留 [Snapintosh INTF5][intf15] `940eeb9`、[SnapMetal][snap15] `8fe64cb` 和 air2ir3 `55865cc`。26C60 在 X2-85 上只接受限定操作，基於 xnulinux `4dd4027` 的外掛單獨建置並保留原授權。
- [實作] SAM 在無線驅動程式重用記憶體前儲存 EFI 快照。顯示驅動程式重新核對開機批次、映射、作用中的管線和遞增的幀計數器。每次只把一幅固定在記憶體中的 2880 × 1920 線性畫面暫時唯讀映射到 CB0。每輪第一幅匯入畫面逐位元組比對。後續直接翻頁由 GPU 寫入非作用中的緩衝區，省去 CPU 搬運畫面和同步備份。收到 GPU 完成訊號、解除映射並同步 ASID 後才釋放頁面。退出時從最後生效的緩衝區還原。游標可裁掉全透明黑邊以適應兩側 128 × 128 圖層。
- [實作] 第一輪正常閒置停機後自動嘗試喚醒一次，此後由實際活動觸發。僅同次開機且上輪完整復原時簽發一次性憑證。重新檢查重設保持、GX 斷電和匯流排閒置，重新等待回應。驗收範圍限於 GPU 閒置休眠，整機睡眠另測。
- [驗收] 對照 `wake`、`gpu_wake_verified`、`handoff`、`source.direct`、`dpu.flips` 和 `dpu.moves`。直接翻頁省去 CPU 複製，仍有 GPU 傳輸。`window.matched` 表示 WindowServer 的 Metal 寫回與實際顯示輸出相符。`wsclear` 統計 GPU 填充，`wsdraw` 排除自測。混合算繪可使用 GPU 填充的條帶清除畫面。通用繪圖著色器和運算仍走 CPU 相容路徑，`full_metal_rendering_verified` 保持為假。
- [measured，主機] 模擬喚醒後匯入並解除 3 幅畫面的映射，直接翻頁 2 次。注入首幀錯誤後，驅動程式停止傳輸，等資源回收時才釋放頁面。剖析器拒絕了 8 組互相矛盾的紀錄。[待實機] 測量顯示輸出耗時並確認游標持續可見。

## r15 · 原生繪製、翻頁與硬體游標

- [measured] r14 最後一次完整取樣記錄了 3,513 次 GPU 提交，包含 32 次主畫面更新和 1 次畫面未變。33 次處理共用 91.001 秒，其中準備畫面用了 90.772 秒。WindowServer 回報相容路徑處理了 524 次渲染、25 次運算和 3 次複製。日誌在停機前結束，不能據這些計數推算 CPU 使用率或幀率。
- [upstream] 重用[國光顯示驅動][original15] `eaa3489` 的快取比較、雙 VIG 顯示輸出、左右 DMA 游標裁剪和備援邏輯。[Snapintosh][intf15] `940eeb9` 提供 INTF5 時脈及幀計數器定義。[Glymur 硬體目錄][catalog15]和[裝置樹][soc15]只作規格參考。X2 在 [DisplayBoard][board15] 獨立核對 SMMUv3，保留韌體設定，未沿用 X1 的串流表或上下文寫入。
- [實作] 備援路徑先依序讀取每列，再於快取內比較 16 列一組的畫面。準備期間保留舊游標。[SplitDisplay][engine15] 非同步更新游標，合併連續移動。面板配置、記憶體歸屬、兩條顯示串流或翻頁生效檢查失敗時保留原 GOP 路徑。
- [實作] EFI 嘗試預留兩個獨立的顯示緩衝區和兩張 128 × 128 游標圖。記憶體不足時可僅保留游標或全部改用備援。GPU 寫入背景顯示緩衝區，DPU 直接切換到該頁，省去最後一次寫入螢幕的複製。仍需讀取來源 IOSurface 並保留 CPU 復原副本，端到端零複製和通用 WindowServer GPU 合成待實作。
- [實作] [SurfaceRender][render15] 支援獨立的共享 BGRA8/RGBA8 清屏，以及由 [SnapMetal][snap15] `8fe64cb` 和 air2ir3 `55865cc` 產生的指定 64 × 64 BGRA8 管線。4,096 像素自測和應用程式繪製分別統計。混合編碼器、其他著色器和運算仍由相容路徑處理。
- [measured] 主機通過 140 項測試、290 次連續提交和 3 次命令環回繞、21 組參考像素比對，以及顯示確認延遲和缺失測試。[待實機] 核對 `M7 dpu`、`M7 native`。依 `route` 的 0、1、2 區分 GOP、僅硬體游標和雙緩衝翻頁。比較 `targets` 與 `flips`，檢查 `moves`、`reason`、`lost` 和 `drawack`。用 `fetchus`、`diffus`、`packus` 拆解耗時，與 r14 對照。應用程式繪製數扣除 `drawtest`。只有 `live_checkpoint` 時不能確認停機復原。

[measured] r13 實機通過 WindowServer 連線、16 KiB Metal 測試上傳和 67 幀主畫面傳輸。變更區塊共 68,408,832 位元組，佔這些全畫面的 4.62%。GPU 複製平均約 1.20 毫秒，含暖機的前 65 幀輸出平均 108.095 毫秒。兩者來自不同取樣範圍。一般上傳為 0，指標仍由 CPU 混合。

## M7.8 · GPU 顯示輸出與 Metal 命令

- [實作] [桌面傳輸][broker]將變更區域以每 16 行一組打包。連續區域最多分 8 次輸出，超過時合併為一個範圍。首次與備援後重繪全螢幕。相同畫面只計入 `unchanged`。GPU 在專用緩衝區混合預乘透明度指標，再覆蓋裁切後的可見區域。移動前用乾淨底圖恢復舊位置。
- [實作] 只有顯示驅動確認內建螢幕為 2880 × 1920、行寬 11,520 位元組且實體範圍連續、對齊並與專用記憶體無重疊，才將這 5,400 頁映射為 GPU 的固定螢幕目標。禁止執行，前後保留空頁。應用程式不能提供目的位址、頁表或命令流。GPU 不讀取螢幕。無法映射時由 CPU 寫入，初始化、資源忙碌或錯誤時可使用備援。
- [實作] [Metal 外掛][plugin]沿用 xnulinux 的資源與佇列。共享緩衝區的一般上傳、複製和填滿支援 16 KiB 至 4 MiB，尾端在核心專用區補齊。獨立複製和填滿在提交時依序執行。涉及其他編碼器、事件、未完成相依工作或不支援的資源時沿用相容路徑。一般著色器、運算與 WindowServer 內部視窗合成仍在 CPU 上。SnapMetal 和 air2ir3 已驗證的是固定三角形。
- [實作] 每輪最長 10 分鐘或約 8,192 條命令，從第二輪起，執行至少 28 秒且閒置 10 秒後可結束。確認停機、解除映射和資源復原後，桌面重新活躍可再次啟動。每輪獨佔新日誌 `surface-m7-r20.log` 或帶四位數後綴的檔案，共 2,048 個位置。寫入失敗或復原不確定時停止使用 GPU。
- [驗收] 核對 `M7 panel` 和 `M7 work`。螢幕完成標記、指標混合、Metal 命令自測、實際應用程式複製與填滿分別對應 `gpu_panel_fence_verified`、`gpu_cursor_composition_verified`、`metal_command_probe_verified` 和 `application_blits`。螢幕完成標記僅確認命令結束，畫面正確性需目測。外掛回報的 `legacyrender`、`legacycompute` 和 `legacyblit` 僅供診斷。整套 Metal 硬體繪圖仍未通過驗收。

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

## M7.4 · Gen8 二維算繪與桌面滑鼠圖層

- [upstream] [Surface Linux 裝置樹][board]提供主機板資訊，[原專案的影像複製測試][blitprobe]驗證快取同步順序。Gen8 命令欄位參考 [Mesa X2-85 設定][dev7]、[快取配置][cache7]、[暫存器定義][reg7]及 [Turnip 二維算繪流程][tu7]。原有 A740 Metal 元件需要另外移植。
- 完成 r6 寫入測試後，[二維算繪器][raster7]繪製四個重疊矩形，將結果複製到第二張紋理，再混合預乘透明度圖層。每輪核對兩次完成事件、4,096 個像素、來源影像和保護頁。GPU 僅映射專用記憶體。顯示驅動程式繼續使用 CPU 送屏。
- [滑鼠圖層交接][layer7]僅複製小塊前景和背景。工作執行緒最多提交 48 次，成功送屏 8 次後結束。畫面過期、指標隱藏、畫面旋轉或可見指標超出範圍時由 CPU 合成。顯示執行緒不等待 GPU。成功送屏 8 次且停機檢查通過後，相同的前景和背景可重用最後一塊合成結果。日誌不記錄桌面像素和指標位置。
- [measured] r7 實機通過 256 個像素的命令處理器寫入測試。首次二維算繪在 77 微秒後收到完成標記，讀寫指標均為 373。4,096 個像素全部不符，首像素預期 `0xff1b2345`，實測為零。滑鼠圖層未提交。復原時 SQE 控制值保持為 1，DMA 記憶體未釋放。
- [upstream] Linux 的 [X2-85 快取設定][cache8]、[算繪管線選擇][pipe8]和[晶片內顯示記憶體設定][gmem8]描述了硬體介面。[inferred] 快取初始化缺失或色彩寫回異常都可能導致 r7 校驗失敗，尚待實機確認。
- r8（`0x2707235f`）核對 UCHE、CCHE 和算繪管線的 15.75 MiB 晶片內顯示記憶體邊界，分別檢查[算繪完成和快取寫回][events8]。僅實色矩形的像素比較失敗時，再次核對閒置佇列、完成標記、映射、保護區和來源影像，然後以四個單紋素色塊重繪一次。重新初始化的目標必須逐像素通過相同檢查。`rectangle_path` 記錄成功的路徑。
- 滑鼠圖層去除透明邊距，按螢幕邊界裁剪，送屏前重新核對指標和背景。`cache8.rejected` 的位元值 1、2、4 分別表示無法使用、空白、過大。僅記錄預設圖案的像素樣本。復原路徑 3、4 分別用於像素錯誤和首次算繪前設定失敗，兩者都須確認引擎閒置。`pixel_error_recovered` 和 `setup_error_recovered` 單獨報告資源復原結果。
- [measured] r8 實機的實色矩形、紋理複製和透明度混合分別耗時 93、115、85 微秒，12,290 次像素比對全部一致。佇列讀寫指標均為 574，收到 6 筆 HFI 回應，正常停機後已釋放記憶體。滑鼠圖層等待逾時，`attempts=0 skipped=2`。這次沒有觸發像素錯誤復原。

## r9 · 獨立滑鼠圖層與異常復原

- [upstream] [X1E GOP 驅動程式][plane9]說明，缺少 `CursorPlane` 時 WindowServer 會把指標合入主畫面。[inferred] 這能解釋 r8 有桌面卻收不到獨立滑鼠圖層的現象。僅憑 r8 日誌還無法確認原因。
- r9（`0x2708235f`）在畫面緩衝區驅動程式啟動前先預留 CPU 緩衝區，再宣告獨立圖層。顯示執行緒將帶正負號的移動座標與圖層原點相加，處理隱藏和重新顯示，影像變化時由 CPU 繪製。`pointer` 記錄圖層提交、映射、清空、失敗、移動、擷取、畫面輸出和 CPU 繪製次數，`waited` 記錄額外等待的毫秒數。`cache8.rejected` 新增的位元值 8、16、32、64、128 依序表示隱藏、無影像、已旋轉、位於螢幕外、幾何參數無效。
- 滑鼠測試結束後，GPU 在獨立緩衝區複製一張刻意改動一個來源像素的測試圖。只有 `op=6` 允許第 0 個像素出現唯一差異，預期值為 `0xff1b2345`，讀回值為 `0xff13c8b2`。兩個完成標記、來源影像和保護區必須正確。`controlled_recovery_verified` 還要求 `path=3`、五個停機檢查點、六筆回應、映射與時脈復原及記憶體釋放全部通過。這項測試涵蓋繪製完成後的像素錯誤復原，不會刻意讓 GPU 當機。
- [measured] 主機解析了 134 份模擬日誌，另測了紋理重試和 5 種 CPU 備援情境。131 個截斷位置都判定為未完成，r1–r8 實機報告保持一致。同一台 Mac 上兩次像素測試的 21 項結果全部一致。
- [measured] r9 實機停在蘋果進度條。EFI 有兩筆 r9 記錄，最新一筆與核心日誌相符。主畫面至少完成兩幀，矩形、複製和混合分別耗時 131、102、124 微秒，12,290 次像素比對全部一致。最後一筆記錄是第 3 項繪製完成，後面沒有滑鼠提交、異常復原或停機記錄。[inferred] 啟動時協商獨立滑鼠圖層是疑點，現有日誌無法確定根因。

## r10 · 恢復桌面啟動

- 顯示驅動程式恢復[單圖層 GOP 模式][plane9]，由 WindowServer 將指標合入主畫面。背景執行緒從看到首幀起最多等待 75 秒。主畫面至少完成 12 幀且前 15 秒後有兩次不同的每秒取樣觀察到進展，才允許二維繪製和受控像素錯誤復原。逾時記錄 `gate.enabled=0` 和 `cpu-only`，跳過 GPU 試驗。獨立滑鼠圖層輸出暫緩。
- r10–r12 曾提供選用的 r8 復原選項。 [measured] 省去全零頁後，核心從 89,292,800 位元組縮至 65,156,392 位元組。[EFI 解碼器][pack10]在主機測試中逐位元組還原了原版核心。QEMU 兩項均到達 EL2 交接點，並分別拒絕了損壞的復原核心和裝置樹。復原標記以 `0x27f8` 開頭，不會啟用 r8 的 GPU 試驗。
- [measured] r10 實機啟動後，桌面進度檢查在第 42 秒記錄到 29 幀。矩形、複製和混合分別耗時 132、133、134 微秒，12,290 次像素比對全部一致。刻意製造一個像素的偏差後，走第 3 條復原路徑，7,795 微秒內完成五步停機檢查。此結果涵蓋 GPU 閒置但輸出錯誤的情形。GPU 完全當機後的復原仍待驗證。

## r11 · Gen8 著色器與 SnapMetal 離屏繪製

- [upstream] [SnapMetal][snap] 針對 X2-90，透過 IOGPU 呼叫 [SnapAdreno][sa]。[air2ir3][air] 透過 Mesa NIR 和 ir3 編譯 AIR。
- [measured] Mac 上的[擷取程式][mh]透過 air2ir3 為 X2-85 編譯一對 Metal 頂點和片段著色器，使用 ABI 6 和 `0x44070031`。實機資源檢查仍用 `0x44060030`。SnapMetal 依 6 個 CCU 和 15.75 MiB 晶片內記憶體產生命令。Mac 參考圖的 4,096 個像素與獨立的整數邊緣判定全部一致。[驗證程式][mv]沿用 Snapintosh 的[重定位與命令允許清單][sib]以及[雙執行緒提交順序][sring]。擷取時模擬 IB 介面可用，截取提交封包。Surface 只接收這份雜湊固定的繪製工作。
- [measured] Surface r11 的[離屏繪製][sm]耗時 173 µs，4,096 個像素全部符合預期，其中前景 1,152 個、背景 2,944 個。受控故障復原與資源釋放均通過。本輪 WindowServer 使用 CPU。

## r12 · 系統 Metal 和 WindowServer 畫面傳輸

- [實作] 沿用 IOAccelerator，為 r12 單獨載入 [xnulinux Metal 外掛程式][plugin]，沿用原 CPU 執行階段。使用預設快取的共用緩衝區呼叫 `newBufferWithBytes:length:options:` 時，16 KiB 至 4 MiB 且長度為 4 KiB 整數倍的上傳可走[固定複製介面][client]。一般應用程式的著色器、運算和視窗合成仍由 CPU 處理。SnapMetal 的固定三角形單獨驗收。
- [實作] 三角形驗證通過後，先逐位元組比對 2880 × 1920 的完整測試畫面。[傳輸模組][broker]獨占兩塊專用緩衝區，僅允許核心產生命令。應用程式記憶體和 GOP 顯示記憶體均不對應至 GPU。WindowServer 已合成的未旋轉畫面可交給 GPU 複製。CPU 核對整個畫面，按 256 位元組分塊將變動區域寫入 GOP。忙碌或出錯時走 CPU，切回 GPU 後第一幀完整寫入。
- [實作] WindowServer 透過 Metal 上傳 16 KiB 已知資料並回讀。單次日誌記錄校正、定期取樣、最終計數和停機復原。前 28 秒用於觀察，之後連續約 10 秒缺少互動即停機。執行上限為 8,192 次傳輸或約 10 分鐘，結束後由 CPU 接管。已有 r12 日誌時再次開機會略過硬體試驗。

- [measured] r12 實機完成 2880 × 1920 完整畫面 GPU 校正，耗時 1,201 µs。核心在授權前記錄了 69 次 WindowServer 用戶端建立，系統日誌有 54 筆明確拒絕開啟 `SurfaceMetalClient` 的記錄。Metal 探測、實際上傳和桌面 GPU 畫面傳輸均為 0。33 幀桌面畫面全部由 CPU 複製，平均耗時 134,069 µs。滑鼠圖層提供了 228 次影像和 1 次清空，原有條件會排除帶滑鼠影像的畫面。

## r13 · 加速器連線與滑鼠圖層相容性

- [實作] [IOAccelerator][accel13] 建立、掛接並啟動自己的用戶端，顯示驅動程式只提供核心內部的傳輸介面。系統依加速器歸屬檢查連線。此版本不申請全域沙盒豁免。遇到權限拒絕即停止重試。狀態呼叫、GPU 完成、資料送回和 Metal 回讀分別記錄。
- [實作] [顯示驅動程式][gop] 保留不含滑鼠的桌面底圖。局部更新前還原舊滑鼠區域，送出新畫面，再由 CPU 疊加目前指標。只有滑鼠變化時不提交完整畫面。旋轉、資源忙碌或回讀失敗時繼續使用 CPU。
- [measured] r13 實機已確認測試上傳回執與帶指標主畫面傳輸。停機與資源復原通過。

## r23 在一次開機中驗證什麼

1. **M7.1 資源和基準**。EFI 將 DSDT、GPU0 視窗、中斷、IORT 路由和命令資料庫保留區的核對結果放到 `SURFLOG/M66.BIN` 的 board 高 32 位元。核心記錄主畫面複製次數、平均與尖峰耗時、超過 16.67 ms 的次數。計時範圍是畫面輸出複製，不含應用程式算繪。
2. **M7.2 供電與韌體**。[獨立執行緒][driver]最多等首幀 120 秒，再依上述條件檢查畫面更新。僅在本機資源相符且首筆日誌同步寫入後，才讀取電源檔位、檢查時脈和使用狀態、建立 GPU 與 GMU 各自的[頁表][mem]，載入 GMU 並等待 HFI 回應。遇到既有串流映射或作用中的上下文即停止，不改 Wi-Fi 的 SMMUv3。
3. **M7.3 離屏寫入**。[命令處理器測試][trial]使用 SQE 和 AQE，在獨立的 16 × 16 緩衝區寫入固定顏色。逐一檢查 256 個像素、頁內保護區、佇列讀寫指標、獨立完成標記和故障狀態。只有停機與復原也通過才記為成功。無法確認 DMA 已停止或頁表已復原時，保留相關記憶體至重新開機。
4. **M7.4–M7.6** 先檢查二維繪製，再畫 64 × 64 三角形。兩筆 `M7 triangle` 記錄涵蓋提交前與讀回後。BV、BR 的完成標記都要相符，前景 1,152 像素、背景 2,944 像素，保護區和程式內容要保持不變。
5. **M7.7** 分別核對 GPU 完成標記、Metal 回讀和桌面畫面傳輸，結束後執行受控像素錯誤測試並復原資源。
6. **M7.8** 對照 20 秒前後及 1 分鐘後的送屏、游標和真實著色器提交。睡眠與喚醒留待後續獨立驗證。

## 建置與驗收

- [upstream] 本機準備 [linux-firmware][fw] 的 `gen80100_gmu.bin`、`gen80100_sqe.fw`、`gen80100_aqe.fw`。將 `SURFACE_M7_FIRMWARE` 指向這三個檔案的目錄，在 26C60 雙 USB + SAM 桌面的核心集合、EFI 和封裝步驟保持一致。[建置檢查][pin]核對長度和 SHA-256。韌體和產物僅限本機。省略該變數可建置原 CPU 桌面。
- 使用指定版本的 [Snapintosh][si]、[SnapMetal][snap]、[air2ir3][air] 和 Mesa 本機原始碼。[主機建置指令碼][mh]需要 arm64 Mac、Xcode Metal 工具、LLVM 22.1.8 靜態函式庫、zstd、pkg-config、Meson、Ninja 及 Mesa 的 Python 相依套件。它在三份韌體旁產生 `snap-x285-v1.bin`、`snap-window-v1.bin` 和 `snap-layer-v2.bin`，六份檔案都僅留在本機。若沿用含 `build/libAdrenoCompiler.dylib` 的 Mac 版 air2ir3 建置目錄，省略 `--mesa` 和 `--llvm`。

```sh
python3 -B tools/surface-m7/metal_host.py \
  --snapintosh refs/Snapintosh_Snapintosh --snapmetal refs/Snapintosh_SnapMetal \
  --air refs/Snapintosh_air2ir3 --mesa "$MESA_SRC" --llvm "$LLVM_PREFIX" \
  --firmware "$SURFACE_M7_FIRMWARE"
```

- 在 arm64 Mac 上用 27 SDK、指定版本的 xnulinux 和目標 Data 卷對應的 CPU 外掛程式建置。驗證簽章後，把新外掛程式放在目標 Data 卷 `/Library/GPUBundles` 下，與 `XnuCpuMetal.bundle` 並存，再切換 EFI 檔案。保留原 CPU 外掛程式，二進位檔僅供本機使用。

```sh
python3 -B tools/surface-m7/metal-plugin/build.py refs/AFK-surf_xnulinux \
  "$CPU_BUNDLE" "$OUT/SurfaceMetalR23.bundle"
codesign --verify --strict --all-architectures "$OUT/SurfaceMetalR23.bundle"
```

- [measured] `python3 -B -m unittest discover -s tools/surface-m7/tests` 涵蓋 ARM64 編譯、ACPI、7 個原有 GPU 測試、[模擬裝置][sim]與日誌。ASan 和 UBSan 下通過 164 種故障情境、32 種資源條件不符測試。提供上述環境變數可用真實韌體重複模擬。M5–M7 共 156 項通過。QEMU 驗證了 USB 啟動、拒絕舊核心和 EFI 日誌寫回，未模擬 X2-85 執行。
- [measured] 主機通過 6 種 Metal 上傳和 5 次 CPU 備援複製，參考影像 21/21 通過。重播 155 份模擬日誌，另測 294 次連續傳輸和 3 次命令環回繞。用模擬記憶體描述元測試用戶端，涵蓋兩次帶滑鼠的畫面傳輸、位置變化和清空。QEMU 只有一個 r23 選項並到達 EL2 交接點。主機測試無法驗證實機沙盒授權。
- **複測步驟** 啟動 r23，在桌面停留至少兩分鐘。開啟幾個應用程式、拖曳視窗、捲動頁面，讓游標穿過螢幕中線並移到四角。一分鐘後重複一次，最後正常關機。
- 用[解析器][report]比對同次開機的 EFI 記錄。比較每輪的 `round`、`active_cpu_frames`、`active_cpu_cursors`、`gpu_frame_mean_us` 和 `present_mean_us`。`hybrid-transfer-verified` 只說明測試上傳和主畫面傳輸通過，停機復原另查 `controlled_recovery_verified`。
- [待實機] 按[基準方法][bench]比較拖曳視窗幀率、1% low 和畫面輸出耗時，桌面流暢度提升仍待測量。

```sh
python3 -B tools/surface-m7/gpu_report.py surface-m7-r23.log --efi SURFLOG/M66.BIN
python3 -B tools/surface-m7/gpu_report.py --latest-desktop . --efi SURFLOG/M66.BIN
```

[accel13]: ../../tools/stage1-kc/native-display/X1ECpuMetal.cpp
[plugin]: ../../tools/surface-m7/metal-plugin/build.py
[client]: ../../tools/surface-m7/MetalClient.h
[broker]: ../../tools/surface-m7/MetalBridge.h
[driver]: ../../tools/surface-m7/GpuDriver.h
[mem]: ../../tools/surface-m7/GpuMemory.h
[trial]: ../../tools/surface-m7/GpuTrial.h
[sim]: ../../tools/surface-m7/tests/trial.cpp
[pin]: ../../tools/surface-m7/firmware.py
[report]: ../../tools/surface-m7/gpu_report.py
[fw]: https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/+/0364daaa28a266252de482995109d7baff1959e8/
[gop]: ../../tools/surface-m5/SurfaceScanout.h#L136-L197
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
[blitprobe]: ../../tools/stage4-native-metal/probes/native-metal/blit.cpp
[raster7]: ../../tools/surface-m7/GpuBlit.h
[plane9]: ../../tools/stage1-kc/native-display/X1EGopDisplay.cpp#L5256-L5260
[layer7]: ../../tools/surface-m7/CursorLayer.h
[dev7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_devices.py
[cache7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/fd6_gmem_cache.h
[reg7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/registers/adreno/a6xx.xml
[tu7]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/vulkan/tu_clear_blit.cc
[cache8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_catalog.c#L264-L305
[pipe8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L17-L65
[gmem8]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L780-L786
[events8]: https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_gpu_event.h
[pack10]: ../../tools/surface-m7/CompactKernel.h
[snap]: https://github.com/Snapintosh/SnapMetal/tree/8fe64cb8599dcb37e6d922eb9204477d60a7c719
[sa]: https://github.com/Snapintosh/SnapAdreno/tree/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e
[air]: https://github.com/Snapintosh/air2ir3/tree/55865cc84c1523d48fa469fff693c2164bf9c1b9
[si]: https://github.com/Snapintosh/Snapintosh/tree/940eeb95ba637528dc45ba098e6b8091163dd489
[sib]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib-command.c
[sring]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/adreno-ib.c#L61-L90
[sm]: ../../tools/surface-m7/GpuMetal.h
[mh]: ../../tools/surface-m7/metal_host.py
[mv]: ../../tools/surface-m7/metal_validate.c

[original15]: https://github.com/sqlsec/Snapdragon-Hackintosh/blob/eaa3489d52e7bc3b552530f6d96547f0ab8f8c2a/tools/stage1-kc/native-display/X1EGopDisplay.cpp
[intf15]: https://github.com/Snapintosh/Snapintosh/blob/940eeb95ba637528dc45ba098e6b8091163dd489/compat/dpu-intf.h
[snap15]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/harness/native-texture.m
[catalog15]: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_2_glymur.h
[soc15]: https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/boot/dts/qcom/glymur.dtsi
[board15]: ../../tools/surface-m7/DisplayBoard.h
[engine15]: ../../tools/surface-m7/DisplayEngine.h
[render15]: ../../tools/surface-m7/metal-plugin/SurfaceRender.h
[beam17]: https://github.com/Snapintosh/SnapAdreno/blob/a2d43d0c9d9d6b0035d3da9f361d7ccfa5bfd37e/src/AdrenoDisplayBeam.h
[fill17]: https://github.com/Snapintosh/SnapMetal/blob/8fe64cb8599dcb37e6d922eb9204477d60a7c719/AdrenoMetal/AdrenoFillCommands.m

[arm18]: https://documentation-service.arm.com/static/5f900d34f86e16515cdc08fb#page=247
[domain18]: ../../tools/surface-m7/DisplayDomain.h
[lm18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_lm.c
[ctl18]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_ctl.c

[x1e21]: ../../tools/stage1-kc/native-gpu/X1EAdrenoCp.cpp
[air21]: ../../tools/surface-m7/metal-plugin/SurfaceAIR.h
[bus21]: https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a8xx_gpu.c#L1243-L1264

[library23]: ../../tools/surface-m7/metal-plugin/SurfaceLibrary.h
[layer23]: ../../tools/surface-m7/metal-plugin/SurfaceLayer.h
