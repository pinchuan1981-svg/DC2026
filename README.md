# 設計者前言

這是拖延症患者最嚴厲的福音，特別針對暑假作業都要拖到最後一天，老師走進教室收作業前一小時比賽才剛開始的各位。請注意，本應用程式並無法治好你的拖延症，他只會在死線快到前提醒你該加速了。

# AI使用聲明
本專案從code到README.md都是依靠Gemini 4 Neon跟Gemin 4 hydrogen完成，敝人只負責提供落地用的基礎概念與使用邊界等非程式碼的設計。如果有任何與程式碼相關的問題，請恕本人只能依靠AI來協助回答。

另外，敝人無法保證資安方面的防護設計，如果是在敝人帳號(pinchuan1981-svg)外的github帳號看到或者在其他網站看到，請盡量不要
下載，敝人無法對不在敝人github帳號外的來源的程式資安防護背書。

# 關於DeadlineTimer（死線倒數計時器 V1.0）

一款為 Windows 打造的輕量級桌面懸浮死線倒數計時器。採用 **C++20 + Win32 + DirectX 11 + Dear ImGui** 靜態編譯，具備逐像素透明獨立卡片、階梯式壓迫感視覺系統與動態降頻渲染；同時內建完整的跨行程雲端同步契約，為後續串接 Python 同步工人（Google Calendar／Tasks／iCal）預留無痛擴充介面。

* **極致輕量**：Release 靜態連結（`/MT`）單一執行檔約 **1.15 MB**，免安裝額外 VC++ 執行庫即可獨立運行。
* **低資源常駐**：採用按需動態中文字體圖集與上傳後即時釋放 CPU 緩衝策略，含 DX11 硬體加速常駐記憶體穩定約 **33 MB**。
* **動態降頻省電**：平靜期鎖定 **1 FPS** 精準對齊系統時間（跨電腦休眠自動補償）；僅於最後 1 小時 `Panic` 階段升頻至 **24 FPS** 營造視覺張力。

---

## 核心特色

### 1. 漸進式壓迫感與逐像素透明 HUD
* **獨立懸浮卡片**：透過 Win32 DWM 全透明畫布呈現獨立圓角卡片，卡片間隙透出桌面桌布，支援高 DPI 自動縮放與滑鼠左鍵自由拖曳（自動記憶視窗座標）。
* **階梯式雙通道透明度**：依剩餘時間自動切換五個等級，卡片底色與純黑文字透明度各自獨立運作：
  * **Calm（> 1 週）**：高透明無框質感，極低視覺干擾（顯示「個月／週」）。
  * **Warning（≤ 1 週）**：半透明琥珀黃底（顯示「天」）。
  * **Critical（≤ 24 小時）**：高明度警示紅底，整秒等寬 `HH:MM:SS`（1 FPS）。
  * **Panic（≤ 1 小時）**：亮紅高實底、邊框呼吸脈衝、微幅震動與 **24 FPS** 裝飾性小數跳動（`HH:MM:SS.xx`）。
  * **Overdue（已逾期）**：自動收攏至頂端「純白底黑字」可展開／收合抽屜，不佔用下方進行中卡片的顯示上限。
* **等寬防抖雙字體**：標題採微軟正黑體粗體（`msjhbd.ttc`），倒數數字獨立採 Consolas 粗體（`consolab.ttf`），高速刷新時數字完全不左右晃動。

### 2. 完整本地管理與防誤刪機制
* **全功能本地 CRUD**：獨立多視窗（Multi-Viewport）彈出「新增／編輯死線」、「全部死線總管」與三頁籤「設定」視窗，不受主 HUD 尺寸裁切。
* **右鍵快捷順延**：提供 `+1 小時`、`+1 天`、`+1 週` 單鍵順延；已逾期項目順延時自動自目前系統時間起算，立即脫離逾期抽屜回到進行中清單。
* **全面標籤化復原**：標記完成與刪除皆採狀態標籤切換（`Completed` / `Deleted`），可隨時於總管頁籤搜尋並一鍵「復原為進行中」，僅於回收桶二次確認後才物理清除本地資料。
* **原子寫入防毀損**：所有組態與本地死線存檔皆採暫存檔原子替換，避免異常斷電造成 JSON 檔案損壞。
* **系統匣與滑鼠穿透**：點擊工具列圖釘即可啟用滑鼠穿透（`WS_EX_TRANSPARENT`），並統一透過 Windows 右下角系統匣圖示右鍵選單解除穿透或結束程式，不佔用全域快捷鍵。

---

## 系統架構（積木式模組切分）

本專案遵循單一職責（SRP）、指令查詢分離（CQS）與 Fail-Fast 契約驗證原則，將 C++ 端切分為五個高內聚積木，並將核心邏輯與 GUI 渲染完全解耦：

| 積木模組 | 檔案 | 職責 |
| :--- | :--- | :--- |
| **積木 01** | `block01_contracts.hpp/.cpp` | 系統常數、階梯透明度與色票、跨語言資料契約（V1.0 SSOT）、領域例外、`ISyncWorker` 介面與 Fail-Fast 核驗 |
| **積木 02** | `block02_storage.hpp/.cpp` | `config.json`、`locales/zh_TW.json`、`local_deadlines.json` 與唯讀雲端快照之 JSON 序列化、原子寫入、去重合併與 `MockSyncWorker` |
| **積木 03** | `block03_engine.hpp/.cpp` | 100% 無副作用純函式計時引擎：負向整秒地板計算、逾期分離、優先級排序、HUD 截斷、格式化與本地 CRUD／順延狀態轉換 |
| **積木 04** | `block04_visual_mapper.hpp/.cpp` | 純函式視覺映射器：將時間與壓迫等級映射為唯讀 `HudRenderModel` 與動態幀率決策（1 FPS / 24 FPS） |
| **積木 05** | `block05_app_controller.hpp/.cpp`<br>`block05_hud_host.hpp/.cpp` | 無頭應用控制器、背景防重入同步協調器、Win32/DX11 透明宿主視窗、按需動態字體圖集、系統匣與 Dear ImGui 介面 |

### 專案目錄結構

```text
DC2026/
├── CMakeLists.txt
├── include/deadline/          # 積木 01 ~ 05 標頭檔
├── src/                       # 積木 01 ~ 05 實作檔與 Win32 進入點 (main.cpp)
├── tests/                     # 5 項 CTest 自動化契約與單元驗證測試
├── locales/
│   └── zh_TW.json             # 外部化繁體中文語系檔（程式碼零硬編碼中文）
└── worker/                    # 預留給 Python 按需雲端同步工人 (sync_worker.py)
```

> 註：`config.json` 與 `data/local_deadlines.json` 將於首次啟動程式時自動建立，已於 `.gitignore` 中排除以保護個人行程與本機設定。

---

## 建置與執行指南

### 環境需求
* **作業系統**：Windows 10 / 11 (x64)
* **編譯器**：Visual Studio 2022 或 Visual Studio 2022 Build Tools（需含 MSVC C++20 工具組）
* **建置工具**：CMake 3.21 以上（內建於 VS Build Tools，或獨立安裝）
* **網路連線**：首次 `Configure` 時 CMake 會透過 `FetchContent` 自動下載 `nlohmann/json`（v3.11.3）與 `Dear ImGui`（v1.91.3-docking）；若需離線建置，亦可預先置於 `third_party/` 目錄。

### 1. 設定與編譯 Release 靜態單檔

於專案根目錄開啟 PowerShell（若使用 Visual Studio Build Tools，請從 Developer PowerShell 執行，或將 `cmake` 替換為完整路徑）：

```powershell
# 1. 產生建置專案（x64）
cmake -S . -B build -A x64

# 2. 編譯 Release 版本（含核心函式庫、主程式與 5 支測試檔）
cmake --build build --config Release --target ALL_BUILD -j
```

編譯完成後將於 `build\Release\DeadlineTimer.exe` 產出獨立執行檔。

### 2. 執行自動化測試（CTest）

```powershell
ctest --test-dir build -C Release --output-on-failure
```

預期輸出 5 項測試全數通過（`Block01ContractVerification` 至 `Block05HostVerification`，`100% tests passed`）。

### 3. 啟動桌面程式

```powershell
Start-Process .\build\Release\DeadlineTimer.exe
```

* 若使用 **VS Code** 開發，可直接安裝 `C/C++` 與 `CMake Tools` 擴充套件，選取 `Visual Studio Build Tools - amd64` 套件後按 `F7` 一鍵建置並執行 `CMake: Run Tests`。

---

## 基本操作說明

* **移動 HUD**：按住卡片或頂部工具列空白處拖曳即可移動，放開後自動寫回 `config.json`。
* **懸停工具列**：滑鼠移入 HUD 頂部自動顯示同步狀態燈號與五顆快捷鈕：`[+]` 新增、`[≡]` 全部死線總管、`[↻]` 手動同步、`[⚙]` 設定、`[📌]` 啟用滑鼠穿透。
* **卡片互動**：
  * **左鍵雙擊**：開啟編輯視窗。
  * **右鍵點擊**：開啟編輯、快捷順延（`+1 小時` / `+1 天` / `+1 週`）、標記已完成、軟刪除與開啟來源連結。
* **解除滑鼠穿透／關閉程式**：於 Windows 工作列右下角系統匣圖示按右鍵操作。

---

## 開發進度與路線圖

* [x] **V1.0 C++ 桌面端核心與介面**：完成積木 01～05、高 DPI 逐像素透明 HUD、本地增刪改與回收桶復原、動態中文字集記憶體最佳化與 Release 靜態單檔建置。
* [ ] **V1.0 Python 雲端同步工人（`worker/sync_worker.py`）**：依既定 CLI／Exit Code 與 `data/deadlines.json` Schema 契約，串接 iCal 秘密網址或 Google Calendar／Tasks 單向同步。
* [ ] **V2.0 雙向同步擴充**：啟用 `pending_ops.json` 離線異動佇列與 `Dirty`／`PendingDelete` 狀態回寫機制。