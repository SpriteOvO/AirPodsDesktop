# AAP 通道存取：方案研究與方案 C 設計

狀態：研究與設計文件，2026-11-30。本文件只做研究，沒有安裝、修改或執行任何會改變系統狀態的東西；唯一在實機上做過的事是一次唯讀的裝置查詢。

**決策紀錄（2026-11-30）：研究階段推薦方案 A，專案擁有者看過後選定方案 C，並決定原型直接使用開發機內建的 Intel 轉接器，不另購 dongle。** 本文件的其餘內容仍是決策前的版本：第 1、2 節的推薦與比較以 A 為結論，方案 C 的內容只有 3.4–3.6 節表格中的 C 欄與 5.2 節的通用 dongle 版步驟。針對內建 Intel 的方案 C 設計與第 0 階段步驟見第 8 節，它取代 5.2 節。

開發機轉接器（唯讀查詢結果）：Intel(R) Wireless Bluetooth(R)，`USB\VID_8087&PID_0033`，Intel 套件 `oem117.inf` 版本 24.40.11.1，service `BTHUSB`，lower filter `ibtusb`；單一 function、非 composite，掛在 `USB\ROOT_HUB30` 下。

方法說明：本文由五份研究筆記彙整而成，筆記的來源都是一手文件（Microsoft Learn、Bluetooth Core 5.4、各專案的 README／原始碼／issue）。FPNDev/wpods 及其衍生專案、MagicAAP driver 依 clean-room 原則刻意排除，沒有閱讀、搜尋或引用。引用以 `[代號]` 標示，對應第 6 節的來源清單。沒有直接來源的判斷一律標「（推論）」；筆記中憑記憶寫下、但當次沒有重新讀到原文的規格內容標「（未重新查證）」並附應查的章節。

## 1. 摘要與推薦

**推薦方案 A：專案自有的最小 KMDF Bluetooth profile driver。** driver 掛在 BthEnum 產生的 PDO 上，用 BRB 開啟 L2CAP PSM 0x1001，再以 device interface 把通道原樣交給 app，本身不解析 AAP。這是 Microsoft 文件唯一記載的 classic L2CAP client 作法：`BRB_L2CA_OPEN_CHANNEL` 帶位址與 PSM，經 `IOCTL_INTERNAL_BTH_SUBMIT_BRB` 送出 [M4] [M6] [M7]。Windows 的 user-mode API 只有 RFCOMM（Winsock `AF_BTH`、WinRT Rfcomm）與 LE，沒有 classic L2CAP [M1] [M2] [M5]；UMDF 也不行，因為 BRB 走 internal IOCTL、內含 kernel callback 指標，而送 internal IOCTL 的 WDF 方法標明 KMDF only [M4] [M7] [M16]。

**為什麼是 A：** BthPort 本來就同時服務多個 L2CAP client（HidBth、BthPan、RFCOMM、BthPrint）[M2]，CID、signalling identifier、ACL credit 都由它配置，我們的通道只是多一個 client（推論）。Profile DDI 與 transport 無關 [M15]，所以 USB、PCIe、UART 的 radio 都適用，音訊（A2DP／HFP）完全留在 inbox stack。driver 不存在或載入失敗時，損失的只有 AAP 功能（推論）。

**A 的風險集中在一道外部關卡：Microsoft 簽章。** Windows 10 1607 起，新的 kernel driver 必須經 Dev Portal 簽章，建立帳號需要 EV 憑證 [S1] [S2] [S3]。簽章有兩條路：

| 路徑 | 現況 | 來源 |
|---|---|---|
| WHCP（HLK 測試後簽章） | Microsoft 明文要求的正式路徑；軟體／filter driver 也適用，26H1 HLK 的適用測試由 22 項增為 41 項 | [S5] [S6] [S8] |
| Attestation signing | 仍有文件且 2026-04 更新過，但標為「for testing purposes only」，不能上 Windows Update 零售通道，Windows Server 2016 以上不接受 | [S4] [S5] |

**政策有一處文件互相矛盾，必須如實呈現：** 2026 年 4 月的 Windows Driver Policy 說預設只載入「WHCP 通過並簽章」的 driver 加上一份 allow list，全文沒提 attestation [S6] [S7]；同月更新的 Learn 頁面仍寫 attestation 簽章「indicates that Windows trusts the driver」[S5]；usbip-win2 在 2026-04-21 發行了 attestation 簽章的 x64 版本 [U3]。沒有任何 Microsoft 來源明說 attestation 在 24H2／25H2／26H1 被擋或不被擋。因此設計以 WHCP 為目標，attestation 只當過渡。

**誰能拿到簽章：** EV 憑證實務上只發給經驗證的法人，最低門檻是獨資商號（推論，依 [S2] [S12]）。Azure Artifact Signing 幫不上忙：它不發 EV 憑證、只做 user-mode 簽章，個人開發者限美國與加拿大 [S9] [S10]。零成本的可能路徑是 OSSign 贊助：usbip-win2 透過它取得了 attestation 與 WHCP 簽章 [U1] [U3] [S17]，但它的受理條件未知。

**備援方案 C（WinUSB 接管 + USB/IP + usbip-win2）：** 只有在簽章關卡確定過不了時才啟用，而且只做成使用者自行選用、限單純 USB dongle 的功能。理由見第 2 節。

**這個結論與專案擁有者先前的方向一致**（自有 KMDF L2CAP driver）；這次是從筆記獨立推回同一個結論。

**CLAUDE.md 現有敘述的判定：** 「AirPods use random non-resolvable BLE addresses, so a device cannot be identified by address」照字面是錯的。有硬體證據的兩個機型（AirPods Pro 3、Pro 2 USB-C，firmware 9A348）每個 Proximity Pairing 廣播位址都是 resolvable private address，而且能用 AAP 取得的 IRK 解析，12 個位址全數成立 [P16]。位址每 4–8 分鐘輪替 [P16]，所以「不能用固定位址識別」這個實務結論只對沒有 IRK 的主機成立。建議改寫（後續工作，本次不修改 CLAUDE.md）：

> AirPods advertise from rotating resolvable private addresses (one per pod, a new one every few minutes). Without the pair's IRK an address cannot identify a device; with the IRK obtained over AAP (opcodes 0x30/0x31) it can. The classic-Bluetooth `device_address` binding and the `StateManager` heuristics remain the path when AAP is unavailable.

舊機型（AirPods 1／2／3、Pro 1、Max）沒有任何來源驗證過位址類型 [P16] [P20]。

## 2. 方案比較表

LOC 欄全部是粗估（推論）。

| 項目 | A 自有 KMDF profile driver | B BTHUSB 下方 filter driver | C WinUSB 接管 + USB/IP + usbip-win2 | D user-mode stack 取代 Windows stack | E 其他（第二支 dongle、vendor HCI、第三方已簽 driver） |
|---|---|---|---|---|---|
| 可行性 | 高。Microsoft 文件記載的唯一路徑 [M4] [M6]；未知數是 PDO 如何產生（第 3.3 節） | 低。Microsoft 沒有任何文件支持或反對第三方 filter 注入 ACL [M2]；要在 BthPort 以為獨佔的 link 上跑影子 L2CAP（推論） | 中低。各半邊各有先例，但找不到把 WinUSB 抓下的 adapter 餵回 inbox stack 的專案 [U22] [K4]；注入正確性無先例（推論） | 低。可行但等於重寫音訊堆疊 | 第二支 dongle：技術上可行，AirPods 是否接受第二個 host 的 AAP 未知（推論）。Vendor HCI：不可行，無 ACL 路徑 [M17] |
| 需要的簽章或權限 | Microsoft 簽章的 kernel driver（WHCP 優先）；EV 憑證＋Partner Center，或贊助者 [S1] [S3]。安裝需系統管理員 | 與 A 相同 | 不寫 kernel code，但 INF 的 catalog 仍需受信任簽章：x64 可用一般 Authenticode，ARM64／S mode 要 WHQL [S13] [S14]；否則 Zadig 式自簽 root 注入 [S15]。另依賴 usbip-win2 的 Microsoft 簽章 [U1] | 虛擬音訊裝置是 kernel driver，簽章負擔回到原點（推論） | 第二支 dongle：同 C 的 INF 簽章 |
| 對使用者的風險 | driver bug 會 bugcheck；driver 不在時藍牙照常（推論）。還原：`pnputil /delete-driver … /uninstall` [U15] | 同 A，再加 BthPort credit 計數漂移導致 link 卡死（推論） | service 或 usbip-win2 沒在跑就完全沒有藍牙，含登入前、Safe Mode、WinRE（推論，依 [U16] [U17]）；usbip-win2 有未結的 BSOD issue、安裝會重啟所有 USB hub 並要求重開機 [U1] [U2] [U5] | 該 radio 上的音訊端點、配對 UI、其他藍牙裝置全部消失（推論，依 [K4]） | 第二支 dongle：內建藍牙不受影響，但要多買硬體、另外配對 |
| 轉接器相容性 | 全部 transport [M15]。bthecho 範例只聲明支援以 `bth.inf` 安裝的 Generic Bluetooth Radio [M12] | 僅 USB；Intel／Realtek／Qualcomm 已在同一位置裝了自己的 filter（推論） | 僅單純 USB dongle。需要 firmware download 的控制器（Intel 等）[U19] [U20] 與 PCIe／UART／SDIO radio [U23] 無法處理；Intel AX201 在 usbip-win2 上列舉失敗的 issue 自 2024-10 未結 [U4] | 僅專用 dongle [K2] [K4] | 第二支 dongle：僅單純 USB dongle |
| 維護成本 | 低到中。程式小；每次改 binary 要重新送簽，WHCP 每版要跑 HLK（推論，依 [S1] [U3]） | 高。隨 Windows 更新與 vendor filter 變動 | 高。四個活動元件；跟隨 usbip-win2 的不相容 API 變更 [U2]；Windows Update 可能把 vendor driver 排回去（推論，依 [U16]） | 很高 | 中到高 |
| 授權 | 自寫，GPL-3.0。bthecho 是 MS-PL [M14]，只能參考閱讀，不可複製進本專案 | 同 A | usbip-win2 BSD-2-Clause，可與 GPL-3.0 併用；已簽 binary 只能原樣再散布 [U1]。btproxy 是 GPL-2.0-or-later [U22] | BTstack 授權第 4 條限個人非商業用途，與 GPL 不相容 [K1]；Bumble Apache-2.0，但是 Python、alpha [K3] | 依賴第三方已簽 driver：授權與再散布條件不可控，不可行（推論） |
| 預估程式量（推論） | driver 1,500–2,500；`apd_aap` 1,500–2,500；transport 500–800 | kernel 5,000–8,000 | user-mode 8,000–15,000（USB/IP server、WinUSB、HCI/L2CAP proxy、service、IPC） | 膠合 10,000 以上，另加虛擬音訊 driver | 6,000–12,000（含最小 HCI/L2CAP stack） |
| 結論 | **推薦** | 被 A 完全支配：簽章成本相同，多了 C 的多工風險，且只支援 USB | **備援**，限 opt-in、限單純 USB dongle | 否決 | 否決（第二支 dongle 留作實驗選項） |

補充判斷：

- **B 沒有 A 沒有的好處。** BRB 介面已經提供合法的 L2CAP client [M4]。B 只在 A 的 PDO 問題完全無解時才值得重新考慮（推論）。
- **C 的「不寫 kernel driver」只是「不寫我們自己的」。** 使用者的藍牙會硬性依賴兩個第三方 kernel driver（`usbip2_ude`、`usbip2_filter`）[U1]。SCO 通話音訊走 1 ms 節奏的 isochronous 端點，USB/IP 本身不同步 frame [U9]，Windows 會丟棄遲到的 isochronous 封包 [U12]，這是最高風險、也是使用者最有感的路徑（推論）。
- **D：** Windows 的 A2DP／HFP 端點由 Microsoft 的 kernel profile driver 建在自己的 stack 上；radio 改綁 WinUSB 後這些端點消失，要補回來就得寫虛擬音訊 driver（推論；筆記沒有讀到 Microsoft 對端點建立方式的一手說明）。
- **E：** Windows 藍牙 stack 只支援一個 radio [M19]（該頁日期為 2017，沒有找到針對 Windows 11 24H2／25H2 的新說法）。沒有找到更新的 user-mode L2CAP API [M5]。`IOCTL_BTH_HCI_VENDOR_COMMAND` 只送 vendor OGF 的 HCI command，沒有 ACL 資料路徑 [M17]。

## 3. 技術設計

### 3.1 AAP 協定摘要

協定事實取自 GPL 來源，使用時必須註明：LibrePods（GPL-3.0-or-later）[P1] [P2] [P3] [P5] [P22]、LinuxPods（GPL-3.0）[P9]–[P18]、CAPod issue（repo GPL-3.0）[P19]、furiousMAC/continuity（GPL-2.0）[P21]。位元組配置屬於事實；proximity key 的配置源自 LibrePods 的 GPL 程式碼 `proximity_keys.py`，本專案引用時要標示出處。位移從 L2CAP SDU 第一個位元組起算，由 0 開始。

**Transport**

| 項目 | 內容 | 來源 |
|---|---|---|
| 通道 | classic（BR/EDR）L2CAP connection-oriented channel，PSM 0x1001（4097），Linux 上用 `SOCK_SEQPACKET` | [P1] [P9] |
| 位址 | 連到 AirPods 真正的 public MAC，不是 BLE 廣播位址 | [P16] |
| Service UUID | `74EC2172-0BAD-4D01-8F77-997B2BE0722A`，在 d4rken 的測試腳本中與 PSM 0x1001 並列；LibrePods 的 Qt app 以 UUID 連線 | [P19] [P7] |
| L2CAP mode | 沒有來源明寫。推定 Basic mode（推論：BlueZ 預設 basic 可用；Android 的失敗訊息指向 ERTM 協商） | [P19] |
| MTU | 觀察到最大封包 572 bytes；唯一明寫的值是 Bumble 腳本的 2048。預設 672 足以容納所有觀察到的封包（推論） | [P9] [P5] |
| 連線時間 | 133–673 ms；ACL 斷線時 L2CAP connect 會 page 裝置並拉起 ACL（Linux 行為） | [P10] |
| 安全性 | 沒有來源測過未加密的連線。LibrePods 的腳本先 `conn.encrypt()` 才開通道。應假設需要已配對且加密的 ACL（推論） | [P5] |
| RFCOMM | Apple 在 AirPods（H1、H2）上關閉了 RFCOMM | [P19] |

**不可丟棄 pending 的 connect：** Pro 3 會把被放棄的 connect 完成成一條「孤兒」通道，AAP session 留在第一條，第二條上的 handshake 得不到回應，之後關掉孤兒會連帶關掉活著的連線 [P10]。driver 的開啟流程必須可取消但不可遺棄：取消時等開啟完成再正常關閉。

**啟動順序**

| 步驟 | 方向 | 位元組 | 說明 | 來源 |
|---|---|---|---|---|
| 1 Handshake | host → pods | `00 00 04 00 01 00 02 00 00 00 00 00 00 00 00 00`（16 bytes） | 不送的話 AirPods 不回任何封包。欄位意義無文件 | [P1] [P19] |
| 2 等待回應 | pods → host | 開頭 `01 00 04 00`；Pro 3 為 18 bytes：`01 00 04 00 00 00 01 00 03 00 00 00 00 00 00 00 00 00` | **必須等到回應才送下一個封包。** 回應前送出的東西會被丟掉，之後也不補答。剛連上的 Pro 3 在 1.04–1.23 s 回應；固定延遲 500 ms 的作法失敗 | [P9] |
| 3 訂閱通知 | host → pods | `04 00 04 00 0F 00 FF FF FE FF`（`FF FF FF FF` 也可） | 收 ear detection、noise control、battery 等通知的必要條件。**AirPods 5 實測：`FF FF FE FF` 下不送 battery 0x04，`FF FF FF FF` 才送（8.21）；建議一律用 `FF FF FF FF`** | [P1] [P3]；8.21 實測 |
| 4 Host capabilities | host → pods | `04 00 04 00 4D 00 FF 00 00 00 00 00 00 00`（14 bytes） | 啟用 Adaptive 模式與播放中的 Conversational Awareness；沒有回應 | [P1] [P9] |
| 5 取 key（選用） | host → pods | `04 00 04 00 30 00 05 00` | 見下方 proximity keys | [P5] [P15] |

Pro 3 在新連線上送出的順序：handshake 回應時主動送 0x2B；0x0F 之後送 battery 0x04（+146–188 ms）、0x08、0x0C、0x0E、0x2E、ear 0x06；0x30 之後 350–385 ms 送 0x31；再過 1.4–1.5 s 送「startup dump」（0x02、device info 0x1D、21 筆 0x09 設定、0x53、0x55、0x17）。在 dump 之前不知道 noise-control 模式與名稱 [P9]。Handshake 回應的位元組只有 Pro 3 的紀錄。

**Framing 與 opcode**

Handshake 之後，雙向每個封包都是 `04 00 04 00` + 16-bit little-endian opcode + payload [P2] [P3]。所有逐位元組記錄的封包中 opcode 高位元組都是 `00` [P9]。

| Opcode | 接收方 | 意義 | 來源 |
|---|---|---|---|
| 0x0004 | Host | Battery report | [P3] |
| 0x0006 | Host | Ear detection | [P3] |
| 0x0008 | Host | Primary pod（LibrePods 文件未列） | [P14] |
| 0x0009 | 雙向 | Control command（設定） | [P3] [P2] |
| 0x000C | Host | 使用中的裝置 | [P9] |
| 0x000E | Host | Audio source（00 無／01 通話／02 媒體） | [P3] [P9] |
| 0x000F | Accessory | Notification register | [P3] |
| 0x0010／0x0011 | Accessory／Host | Smart routing relay／response | [P3] |
| 0x0017 | 雙向 | Head tracking 等，多用途 | [P1] [P3] |
| 0x0019 | Host | Stem press（配置無文件） | [P3] |
| 0x001A | Accessory | Rename（見下方分歧） | [P1] [P18] |
| 0x001D | Host | Device information（連線時主動送，無法請求） | [P4] [P1] |
| 0x002B | Host | 已知 host 清單 | [P3] [P9] |
| 0x002E | Host | 已連線裝置清單 | [P3] |
| 0x0030／0x0031 | Accessory／Host | BLE keys request／response | [P3] |
| 0x004B | Host | Conversational awareness 等級 | [P1] |
| 0x004D | Accessory | Host capabilities | [P3] |
| 0x004F | 雙向 | Information req/res（文件註明「不能用，即使用 Apple 的 DID」） | [P3] |
| 0x0053 | 雙向 | EQ／headphone accommodation | [P3] [P1] |

**來源分歧：**

- Rename：LibrePods 的 AAP Definitions 寫 opcode 0x1A，它的 opcode 表寫 0x001E。LinuxPods 記錄兩個 LibrePods app 實際送的是 0x1A，在 Pro 3 上有效；0x1E 沒試過 [P1] [P3] [P18]。採用 0x1A。
- Battery：LibrePods 的逐位元組表把 component `02` 標為 Left，但同一份文件的 component 表寫 02 = Right。LinuxPods 依 component 表解讀，並在 Pro 3 上以 primary-pod 封包驗證 [P1] [P13]。採用 02 = Right。
- `12 3A …`（充電盒音效）與 `12 18 …`（自訂 transparency）在 LibrePods 文件中沒有標準 header [P1]，視為未驗證，不依文件實作。

**Control command 0x09**

固定 11 bytes：`04 00 04 00 09 00 [id] [d1] [d2] [d3] [d4]`，設定與回報同形。布林值是 `01` = on、`02` = off，不是 0／1 [P2]。本專案會用到的識別碼（全部出自 [P2]，除非另註）：

| Id | 名稱 | 值 |
|---|---|---|
| 0x0D | ListeningMode | 1 off、2 noise cancellation、3 transparency、4 adaptive |
| 0x1A | ListeningModeConfigs（長按循環） | bitmask：Off 0x01、ANC 0x02、Transparency 0x04、Adaptive 0x08 |
| 0x1B | OneBudANCMode | 01／02 |
| 0x1F | Chime Volume | 0–100。Pro 3 的 dump 回報 `50 50`，可能是兩個位元組（推論，依 [P12]） |
| 0x26 | Adaptive Volume Config | 01／02 |
| 0x28 | Conversation Detect config | 01／02 |
| 0x2E | AutoANC Strength | 0–100，僅 Adaptive 模式有效；Pro 2 firmware 7A305 加入 [P1] |
| 0x34 | Allow Off Option for Listening Mode | 01／02 |
| 0x0A | Ear Detection | 01／02 |
| 0x01 | Mic Mode | 00 自動、01 右、02 左 |

易混淆處（筆記已更正）：0x17 是 DoubleClickInterval，不是 chime volume；0x1C 是 CrownRotationDirection，不是 one-bud ANC；0x24 是 Call Management Config，不是 adaptive volume [P2]。

行為重點：

- **Off 模式有前置條件。** Pro 3（model id 0x2027）與 Pro 2 USB-C（0x2024）拒絕單獨的 `0D 01`（錯誤提示音，模式不變）；必須緊接在 `04 00 04 00 09 00 34 01 00 00 00` 之後送。AirPods 4 ANC（fw A3055）接受單獨的 Off [P11]。
- **模式 echo 不是可靠的 ack。** Pro 3 在每次變更後約 1 s echo `0D`，有時先送一筆舊模式的過期回報；AirPods 4 ANC 大約四次只 echo 一次；只有一耳配戴時會短暫回報 `0D 01` 再於約 50 ms 後回復 [P11]。0x4B 也會在每次模式變更前後出現，不能當 ack [P11]。UI 應顯示「已送出、等待確認」並設逾時，而不是假設成功（推論）。
- 解析時一定要檢查 byte 6：其他設定的值看起來會像 noise mode [P12]。
- 0x1A 的設定「可能在每次連到新的（Apple）裝置時被覆寫」，非 Apple host 要自己保存並重送 [P1]。

**Battery 0x04、ear 0x06、primary pod 0x08**

| 封包 | 配置 | 來源 |
|---|---|---|
| Battery | `04 00 04 00 04 00 [count] ([component] 01 [level] [status] 01) × count`。component：02 右、04 左、08 盒。level 0–100 直接是百分比。status：00 未知、01 充電、02 放電、04 未連線；Pro 3 另見 05（開蓋盒內、96–100%） | [P1] [P13] |
| Battery 注意 | status 04 時 level 是佔位值（`00` 或 `FF`），不是 0%。Pro 3 的 count 恆為 3，順序是 primary pod、另一耳、盒 | [P13] |
| Ear | `04 00 04 00 06 00 [primary] [secondary]`。00 配戴、01 未配戴、02 盒內開蓋、03 盒內關蓋（關蓋後約 4 s 才到） | [P1] [P14] |
| Primary pod | `04 00 04 00 08 00 PP 00 SS TT`（10 bytes）。PP：01 左為 primary、02 右；SS：01 secondary 可達、00 在關蓋盒內 | [P14] |

Ear 封包只給 primary／secondary，要搭配 0x08 才能對應左右；角色切換時新順序的 0x06 會比 0x08 早 0–87 ms 到 [P14]。測試向量（出自 LinuxPods，GPL-3.0）：`04 00 04 00 04 00 03 04 01 4e 02 01 02 01 4f 02 01 08 01 00 04 01` = 左 78%、右 79%、盒不在 [P13]。

**Proximity keys 0x30／0x31**

回應共 47 bytes：`04 00 04 00 31 00 02`，接著每把 key 為 `[type] 00 [len] 00 [key bytes]`；type 0x01 = IRK，0x04 = ENC_KEY，各 16 bytes，IRK 在前 [P5] [P15]。封包混在其他連線初期封包中到達，要掃描而不是假設順序。Key 跨連線穩定，在同一台電腦上解除配對再配對後仍相同 [P15]。已驗證機型只有 Pro 3 與 Pro 2 USB-C（firmware 9A348）[P15]。

- **IRK 解析 RPA：** 封包裡的 IRK 是 LSB-first，`ah()` 要 MSB-first，必須反轉位元組；不反轉什麼都解不出來 [P15]。RPA 寫成 `AA:BB:CC:DD:EE:FF` 時，prand = `AA BB CC`（最高兩個 bit 為 `01`），hash = `DD EE FF`；`AES-128(IRK, 0^104 || prand)` 的低 24 bit 等於 hash 即解析成功 [P16]。規格定義：`ah(k, r) = e(k, r') mod 2^24`，`r' = padding || r` [B4]；位址子類型由最高兩個 bit 決定，0b01 resolvable、0b00 non-resolvable、0b11 static [B3]。padding 為 0 與規格附錄的範例資料屬（未重新查證，Vol 3 Part H Appendix D）。
- **ENC_KEY 解密廣播：** AES-128-ECB，單一 block，無 IV、無 padding；密文是 25-byte Proximity Pairing payload 的 bytes 9–24 [P17]。對應到本 repo 固定 27-byte 的 `ProximityPairing` 封包（type `07` + length `19` + payload），密文是最後 16 bytes，即 bytes 11–26（推論）。Pro 3 的 134／134 與 Pro 2 USB-C 的 96／96 則廣播都解得開 [P17]。ECB 用於 Proximity Pairing 另有學術文獻佐證 [P20]。

| 明文 byte | 內容（[P17]） |
|---|---|
| 0 | 連線狀態（低 nibble 等於明文 payload byte 8） |
| 1 | 發送端 pod：bit 7 充電中，bits 0–6 電量 % |
| 2 | 另一耳：同上；`ff` = 未知 |
| 3 | 盒：同上；`ff` = 未知 |
| 4–6 | 已連線（或上次連線）host 位址的末三 bytes |
| 7–9 | 這副耳機真實 MAC 的末三 bytes；除非兩耳都在盒內，否則為 `00 00 00` |
| 10–15 | 未知 |

驗證規則：bytes 7–9 等於 MAC 末三 bytes 或 `00 00 00` 才接受；不要用舊的「byte 4 == 0x2D」檢查，它會拒絕正確的解密結果 [P17]。左右仍須用明文的 `broadcastFrom` 判斷，因為明文裡的是「發送端／另一耳」（推論）。

**非 Apple host 的限制**

核心功能（handshake、通知、battery、ear、noise control、CA、rename、keys）在預設 Device ID 的 host 上可用 [P1] [P18]。助聽器、多裝置連線、Loud Sound Reduction 等功能據報取決於 host 的 Device ID SDP record 是否帶 Apple 的 vendor ID 0x004C；Linux 上改過之後可能要重新配對，而且 AirPods 可能在短時間後斷線 [P6] [P7]。Windows 的 DID record 由 Microsoft stack 發布，沒有找到支援的修改方式；只開 L2CAP 通道的 profile driver 不會改變它（推論）。這是 Windows 上的未解項目，本設計不處理。

**實際驗證過的機型**

| 機型 | 驗證範圍 | 來源 |
|---|---|---|
| AirPods Pro 3 | 絕大多數擷取：handshake 回應、0x08、keys、解密、Off 前置條件、startup dump | [P9] [P11] [P15] |
| AirPods Pro 2（USB-C） | LibrePods 文件的基準（fw 7A305）；keys／IRK／解密（fw 9A348）；Off 前置條件 | [P1] [P15] [P11] |
| AirPods 4 ANC | 四種模式可用、單獨 Off 可用、echo 不可靠 | [P11] |
| AirPods 2 | 從 Android 連上 AAP | [P19] |
| Pro 1、AirPods 3、Max、Beats | 「可能可用，沒人試過」 | [P15] [P19] |

### 3.2 資料流與執行緒

```
AirPods ── ACL ── radio ── BthPort (HCI/L2CAP/SDP) ── BthEnum ── BTHENUM\{service GUID} PDO
                                                                        │
                                                          ApdAap.sys (KMDF, FDO)
                                                          BRB_L2CA_OPEN_CHANNEL / BRB_L2CA_ACL_TRANSFER
                                                                        │ device interface
                                    ┌───────────────────────────────────┘
                                    ▼
        Core::Aap::Transport (apd_core, std::jthread, overlapped I/O)
                                    │ whole SDUs
                                    ▼
        Aap::Session (apd_aap, pure state machine)
                                    │ events
                                    ▼
        Core::AirPods::Manager ── Qt signals ──▶ ApdApplication::ConnectAirPodsManager()
                                                          │ *Safely signals
                                                          ▼
                                            MainWindow / TrayIcon / TaskbarStatus
```

**Driver 端**（作法參考 bthecho 的結構 [M13]，只參考、不複製，因為它是 MS-PL [M14]）：

1. `EvtDriverDeviceAdd`：以 `WdfFdoQueryForInterface` 取得 `GUID_BTHDDI_PROFILE_DRIVER_INTERFACE`，以 `IOCTL_INTERNAL_BTHENUM_GET_DEVINFO` 取得遠端位址 [M13]。
2. 每個 file object 一條通道 [M13]。建議 `EvtDeviceFileCreate` 只建立 context，由明確的 IOCTL 開通道，理由是 page 與 L2CAP 連線可能花數百毫秒到數秒 [P10]，而且 app 需要區分 `CONNECT_RSP_RESULT_PSM_NEG`／`SECURITY_BLOCK`／`NO_RESOURCES` [M7]（推論）。
3. 開通道：`BRB_L2CA_OPEN_CHANNEL`，`Psm` 寫死 0x1001，`BtAddress` 取自 PDO，MTU 範圍下限至少 672、上限 2048（推論，依 [P9] [P5]），callback 旗標含 `CALLBACK_DISCONNECT` [M7]。Microsoft 建議 `IncomingQueueDepth` = 10 [M6]。Outgoing client 不需要 `BRB_REGISTER_PSM`，那是 server 端用的；0x1001 不在 Windows 保留的 PSM 清單中 [M8]（推論）。
4. 讀取：continuous reader 模式，持續送 `BRB_L2CA_ACL_TRANSFER` 讀取 [M4]，結果放進有上限的佇列；`ReadFile` 一次取走一個完整 SDU。佇列滿時停止送新的讀取 BRB，讓 BthPort 自己的 queue 與 L2CAP 產生背壓（推論）。
5. 寫入：`WriteFile` 一次一個完整 SDU，轉成一個 `BRB_L2CA_ACL_TRANSFER`；同時未完成的寫入數設上限。
6. 所有 request 都可取消；file cleanup、D0 exit、surprise removal、遠端斷線 indication 都走同一條關閉路徑。

**App 端：**

- `Core::Aap::Transport` 擁有一條 `std::jthread`。迴圈用 `WaitForMultipleObjects` 等讀取完成、寫入完成、stop 三個事件；停止時 `CancelIoEx`。GUI thread 永遠不碰這個 handle。
- `Aap::Session` 是純狀態機：輸入是「transport 已開」「收到 SDU」「時間前進」，輸出是「要送的 SDU」與事件。時間由外部注入，方便測試。

| 狀態 | 進入時動作 | 離開條件 |
|---|---|---|
| `Closed` | 無 | transport 開啟 |
| `HandshakeSent` | 送 16-byte handshake | 收到 `01 00 04 00…` → `Subscribing`；逾時（建議 5 s，推論）→ 關閉並退避重連 |
| `Subscribing` | 依序送 0x0F、0x4D、0x30 | 收到第一筆 0x04 → `Ready` |
| `Ready` | 處理通知、送 control command | transport 關閉 → `Closed` |

- `AirPods::Manager` 持有 session，在 transport thread 上以 mutex 保護呼叫，再發出 Qt signal（新增例如 `AapStateUpdated`、`ListeningModeChanged`）。扇出點維持在 `ApdApplication::ConnectAirPodsManager()`，連到 GUI 類別的 `*Safely` signal。跨 queued connection 的新型別要 `qRegisterMetaType`（依 CLAUDE.md 的既有慣例）。
- 重連退避：1、2、4…最多 60 s（推論）。

### 3.3 最大的技術未知：PDO 從哪裡來

BthEnum「為已連線遠端裝置支援的每個 service 建立一個 PDO」，硬體 ID 形如 `BTHENUM\{ServiceGUID}_VID&…`，相容 ID 為 `BTHENUM\{ServiceGUID}`；stack 支援 SIG 定義的與自訂的 GUID [M2] [M9]。Vendor profile 要用自己的 GUID 並在自己的 INF 中引用 [M10]。由此得到三條候選路徑，依優先順序：

| 路徑 | 條件 | 狀態 |
|---|---|---|
| P-1：SDP 已發布 AAP UUID | AirPods 的 SDP record 含 `74EC2172-…`，BthEnum 自動產生 `BTHENUM\{74ec2172-…}` PDO，INF 直接比對 | UUID 與 PSM 的關聯有來源 [P19]；SDP record 內容沒有任何來源貼出（推論）。A0 步驟驗證 |
| P-2：`BluetoothSetServiceState` | 以 `BLUETOOTH_SERVICE_ENABLE` 對該 GUID 啟用 service | 文件說參數是「remote device 上的 service GUID」，不支援的 GUID 回 `ERROR_SERVICE_DOES_NOT_EXIST` [M11]。GUID 不在 SDP 時能否產生 PDO，文件沒說 |
| P-3：local service devnode | 用 `BluetoothSetLocalServiceInfo` 建一個本機 service 節點（bthecho server 的作法 [M12] [M9]），driver 掛上去後以明確的 `BtAddress` 對外開通道 | `_BRB_L2CA_OPEN_CHANNEL` 沒說 `BtAddress` 必須等於 PDO 的位址 [M7]；沒有文件描述這種用法，需要硬體測試（推論） |

多副已配對的 AirPods 會產生多個 PDO，各自一個 device interface instance（推論，依 [M2]）。App 以 interface 的裝置位址屬性對應到 `device_address` 設定。

### 3.4 關鍵問題：方案 A 的對應問題與方案 C 的解法

專案擁有者列的關鍵問題是針對 C 寫的。下表對每一項給出 A 的對應問題與解法，並簡述 C 的答案（C 是備援，研究結果都在筆記裡）。C 欄除非另附來源，都是筆記中的設計推論。

| 問題 | 方案 A 的對應問題與解法 | 方案 C 的解法 |
|---|---|---|
| ACL buffer flow control 與 NOCP 計數 | 由 BthPort 負責，我們不碰 HCI credit（推論，依 [M2]）。我們的工作是背壓：有上限的讀取佇列、有上限的未完成寫入、可取消的 request | 攔截 `HCI_Read_Buffer_Size`（0x1005 [B5]）的 Command Complete，把 `Total_Num_ACL_Data_Packets` 減去保留量 K 再回給 host。每個 handle 維護 owner tag FIFO（HOST／PROXY），依 per-handle 順序規則 [B1] 拆分並改寫 `Number_Of_Completed_Packets`（event 0x13 [B5]）。`Disconnection_Complete` 時清空該 handle 的 FIFO 並歸還 proxy credit，因為 host 會自行假設 buffer 已釋放 [B1]。若 host 啟用 controller-to-host flow control [B1]，proxy 吞掉的封包要自己送 `HCI_Host_Number_Of_Completed_Packets`（opcode 0x0C35，未重新查證，HCI §7.3.40；啟用命令 0x0C31，未重新查證，HCI §7.3.38）。`Total_Num_ACL_Data_Packets` 是 controller 全域值而非 per-handle 屬（未重新查證，HCI §7.4.5） |
| 避免與 Windows 衝突：CID、signalling identifier、fragment 不交錯 | BthPort 配置 CID 與 identifier 並負責分段；不需要做任何事（推論，依 [M2]） | 見表後說明 |
| `HCI_Reset`、睡眠／喚醒、firmware 重載 | 這些在 A 看來是 PDO 的電源轉換、surprise removal 與遠端斷線 indication。D0 exit 與 file cleanup 時關閉通道；app 看到 I/O 失敗後退避重連，重跑 handshake | Reset（0x0C03 [B5]）成功、`Hardware_Error`（0x10 [B5]）、USB 重新列舉、睡眠喚醒時丟棄全部 proxy 狀態，等 host 下一次 `HCI_Read_Buffer_Size` 再重新套用保留量。Reset 不產生 `Disconnection_Complete`、flow control 回到預設屬（未重新查證，HCI §7.3.2）。Vendor firmware 載入是另一個難題：proxy 要自己實作各家的下載協定，或讓原 vendor driver 綁到虛擬裝置上 [U19] [U20] |
| Windows 要移除裝置時釋放 handle | App 以 `CM_Register_Notification` 註冊 `DEVICEHANDLE` 通知，收到 `CM_NOTIFY_ACTION_DEVICEQUERYREMOVE` 立即關閉 handle 並回 `ERROR_SUCCESS` [U14]，所以解除配對與停用 radio 不會被我們擋住。callback 內不做阻塞工作 [U14]。driver 端處理 surprise removal | 相同機制；service 在 query-remove 時關閉 WinUSB handle 並關閉 USB/IP socket，讓虛擬 adapter 消失。USB/IP 沒有「裝置移除」訊息，只能關 TCP [U8] |
| 虛擬 adapter 序號與已配對裝置節點 | 不適用。對應問題是 3.3 節的 PDO 產生方式：是否有 `BTHENUM\{service GUID}` PDO、多副 AirPods 對應多個 PDO。這是 A 的頭號技術未知 | 沒有序號的 dongle 在虛擬 HCD 上會得到新的 device instance；usbip-win2 0.9.7.8 加了覆寫序號的 API，但 0.9.8.0／0.9.8.1 的發行 binary 中壞掉 [U2]。配對資料能否跨 instance 保留未驗證 |
| Composite USB 裝置與 isochronous（SCO）pipe | 不適用。A 與 transport 無關 [M15]，音訊完全留在 inbox stack | Composite 裝置由 usbccgp 列舉各 function，INF 必須綁 `MI_xx` 節點而不是 parent [U13]。Interface 1 有 alternate setting 0–6（9–63 bytes，1 ms 間隔）[U21]，host 會動態切換 [U19]；要把 `SET_INTERFACE` 轉成 `WinUsb_SetCurrentAlternateSetting`。WinUSB 支援 isochronous [U11]，但時序風險高 [U12] |
| 敏感資料不進 log | driver 看不到 link key。但 AAP 的 proximity key（IRK、ENC_KEY）是機密：不記錄 0x31 的 payload；`Helper::ToString` 對 key 型別輸出遮蔽字串；持久化用 DPAPI 加密並把設定標為 `Impl::Sensitive`（3.7 節）。driver 的 trace 只記長度與狀態，不記 SDU 內容 | 除上述外，link key、PIN、LTK、IRK 全部以明文經過 HCI，必須依 opcode／event code 遮蔽，見下表 |

**C 的 CID／identifier／fragment 規則（筆記更正後的事實）：**

- Inbound B-frame 帶的是接收端的 CID，所以 proxy 與 Windows 共用的只有 local CID 空間（推論）。Local CID 從 0xFFFF 往下配，同時嗅探 host 的每一次配置；dynamic range 是 0x0040–0xFFFF [B2]。
- Identifier 選在離 host 計數器遠的位置並跳過 0x00（0x00 是非法 identifier [B2]）。Core 5.4 的回收規則是「其他 identifier 都用過之後才可回收」[B2]；筆記確認 5.4 的 §4 中沒有「360 秒」這種說法。
- **未知 CID 上的資料與未知 identifier 的 response 會被靜默忽略** [B2]，不會引來 Command Reject。
- **真正的危險是對端主動發出、指向 proxy CID 的 request：** Configuration Request 與 Disconnection Request 若到達 Windows，它必須回 Command Reject「Invalid CID」[B2]，對端會把通道當成已死。Proxy 必須攔下並自己回應。
- CID 0x0001 上的一個 C-frame 可以帶多個 command [B2]，所以過濾不是丟整個 frame：要重組、移除自己的 command、修正 L2CAP Length、重新分段。
- 絕不在 start fragment 與它的 continuation 之間注入；只能在 host 的 PDU 完整送完後插入自己的整段 fragment。fragment 不可交錯的明文規定屬（未重新查證，L2CAP §7.2.1；PB flag 語意見 HCI §5.4.2）。PB flag 常數（`ACL_START_NO_FLUSH 0x00`、`ACL_CONT 0x01`、`ACL_START 0x02`）取自 Linux header [B5]。
- Windows 對未知 CID／identifier 的實際行為與它的配置策略沒有任何一手文件，必須以 HCI capture 實測。

**C 必須遮蔽的 HCI command 與 event：**

| 類別 | 項目（opcode／event code） | 來源 |
|---|---|---|
| BR/EDR command | `Link_Key_Request_Reply` 0x040B、`PIN_Code_Request_Reply` 0x040D、`User_Passkey_Request_Reply` 0x042E、`Remote_OOB_Data_Request_Reply` 0x0430、`Read_Stored_Link_Key` 0x0C0D、`Read_Local_OOB_Data` 0x0C57 | [B5] |
| LE command | `LE_Start_Encryption` 0x2019、`LE_Long_Term_Key_Request_Reply` 0x201A、`LE_Add_Device_To_Resolving_List` 0x2027 | [B5] |
| Event | `Link_Key_Notification` 0x18、`Link_Key_Request` 0x17、`PIN_Code_Request` 0x16、`User_Passkey_Notification` 0x3B、LE Meta subevent 0x05 | [B5] |
| 未重新查證 | `Write_Stored_Link_Key` 0x0C11（HCI §7.3.9）、`Return_Link_Keys` event 0x15、`LE_Encrypt` 0x2017、`LE_Generate_DHKey` 0x2026 與 subevent 0x09、LE Meta event code 0x3E | 筆記憑記憶，需對照 HCI §7 |
| ACL payload | SMP 的 CID 0x0006（LE）[B2] 與 0x0007（BR/EDR）[B2] 上的內容 | [B2] |

最簡單的安全策略：只記方向、opcode 或 event code、長度、狀態位元組；release build 不寫任何 HCI dump（推論）。

### 3.5 故障復原：當機、更新、解除安裝

| 情境 | 方案 A | 方案 C |
|---|---|---|
| 元件當機 | kernel code 的 bug 就是 bugcheck。緩解：driver 維持最小（不解析協定、不配置可執行記憶體）、Driver Verifier、SDV／CodeQL、HLK；HVCI 規則是 NX pool、無 W+X section、section 對齊 0x1000 [M22] [M23]。App 當機時 file cleanup 會關閉通道 | service 當機等於沒有藍牙。需要 watchdog，並保證能退回原生 driver；usbip-win2 自己的重連第一次固定等 30 s [U6] |
| 更新 | DriverVer 沒變就跳過重裝。通道開著時替換 driver 可能需要重啟裝置節點或重開機（推論） | 要先 detach 虛擬 adapter 再換；Windows Update 可能以較新日期的 vendor package 取代接管用 INF（推論，依 [U16] [U17]） |
| 解除安裝 | `pnputil /delete-driver <oemNN.inf> /uninstall` [U15]。有沒有這個 driver，藍牙都照常運作（推論） | 依筆記的還原順序：`usbip.exe detach -all` → `pnputil /enum-drivers` → `pnputil /delete-driver oemNN.inf /uninstall /force` → `pnputil /remove-device "<instance id>"` → `pnputil /scan-devices` [U1] [U15]。這個順序未在實機測試 |

### 3.6 IPC 與安全邊界

**方案 A 沒有 LocalSystem service，也沒有 named pipe。** 對等的邊界是 device interface：

- INF 以 SDDL 限制 device interface 的存取對象（建議：系統管理員、SYSTEM、互動式使用者）。SDDL 的確切寫法筆記沒有來源（推論），實作時對照 Learn 的 INF 安全性文件。
- driver 寫死 PSM 0x1001，不接受呼叫端指定 PSM 或位址，所以它不能當成通用的 L2CAP 開啟器。這一點直接對應 vulnerable driver blocklist 的風險：blocklist 的對象包含「不是惡意、但繞過 Windows 安全模型而可被利用」的行為 [S16]。
- 每個 IOCTL 都驗證輸入與輸出緩衝區長度；SDU 長度不得超過協商的 MTU。
- 同一個 PDO 同時只允許一個開啟者（第二個 `CreateFile` 回 `STATUS_ACCESS_DENIED` 或 sharing violation），避免兩個程式搶同一條通道（推論）。
- 佇列有上限，佇列滿時施加背壓而不是配置更多記憶體。

**方案 C 的對應設計（若有一天要做）：** LocalSystem service 與每位使用者的 app 之間用 named pipe，pipe 的 ACL 只允許互動式登入的使用者與系統管理員；訊息格式為固定 header（版本、型別、長度）加 payload，長度先驗證再讀取；命令採 allow-list（開通道、關通道、送 SDU、查狀態），service 不提供任意 HCI 或任意 PSM 的入口（推論）。

### 3.7 對應到 repo 的分層

以下除標明「已在檔案中確認」者外都是提案。

```
apd_support ──▶ apd_domain ──┬──▶ apd_aap ──▶ apd_core ─────────┐
                             │                                  ├──▶ apd_gui ──▶ AirPodsDesktop (exe)
                             └──▶ apd_presentation ─────────────┘

Driver/ApdAap (WDK, 獨立建置)  ··· 只透過 Driver/Public/ApdAapPublic.h 與 apd_core 共享契約
```

| Target | 新增內容 | 可依賴 |
|---|---|---|
| `apd_aap`（新，純 static library） | AAP framing、封包 parse／serialize、session 狀態機、proximity key 解析、`ah()` 的 RPA 解析、Proximity Pairing 解密。AES-128 以函式或介面注入，不 include 任何平台 crypto API | `apd_domain`、`apd_support` |
| `apd_core` | `Core::Aap::Transport`：`AapTransport.h`、`AapTransport_abstract.h`、`AapTransport_win.h`／`AapTransport_win.cpp`（SetupAPI／CfgMgr32 找 device interface、`CreateFile`、overlapped I/O、`CM_Register_Notification`）；BCrypt 的 AES provider；`AirPods::Manager` 整合；新設定 | `apd_aap`、`apd_domain` |
| `apd_presentation` | noise-control 模式等先成為 `MainWindowViewModel` 的狀態與 `MainWindowPresentation` 的欄位 | `apd_domain` |
| `apd_gui` | widget 只負責呈現 presentation struct | `apd_core`、`apd_presentation` |
| `Driver/`（頂層目錄，獨立作品） | KMDF driver、INF；用 WDK 建置，不在主 CMake 圖內，不連結任何 app target | 無 |

- `apd_presentation` 只能依賴 `apd_domain`（CLAUDE.md 的分層規則），所以 view model 需要的列舉（例如 listening mode）應放在 `apd_domain`（`Source/Core/Base.h` 旁），`apd_aap` 也用同一份（提案）。
- 檔案慣例沿用已在檔案中確認的 `Bluetooth.h`／`Bluetooth_abstract.h`／`Bluetooth_win.h`／`Bluetooth_win.cpp` 組合；`_win.cpp` 只在 `if (WIN32)` 內加入來源清單（CLAUDE.md）。
- 共享契約只有一個小型公開 header：device interface GUID（實作時產生，本文不預先指定）、IOCTL 代碼、輸入輸出結構、契約版本號。
- **設定：** 在 `SETTINGS_FIELDS` 加欄位，例如 `aap_enabled`（bool，有 `OnApply`，並在 `ApplyObserver` 加方法、由 `ApdApplication` 實作）、`aap_proximity_keys`（DPAPI 加密後的 blob，標 `Impl::Sensitive{}`）、`aap_listening_mode_configs`（要重送的 0x1A 值 [P1]）。`Impl::Sensitive{}` 已在 `Source/Core/Settings.h` 確認存在，現用於 `device_address` 與 `tray_quick_connect_device_id`；`kFieldsAbiVersion` 目前是 1。新增欄位不需要 bump（CLAUDE.md：只有 key 的名稱或型別不相容變更才 bump）。
- **若有一天要做 C：** `apd_hci`（純 HCI／L2CAP codec 與 proxy 狀態機）、`apd_usbip`（純 USB/IP codec）、獨立的 service 執行檔持有 WinUSB 與 socket 程式碼。
- **測試：** 新增 `AapProtocolTests`，使用 `QCoreApplication`，在 `Tests/CMakeLists.txt` 註冊。現有四個 suite 的註冊方式與 Qt Test runtime 的部署迴圈已在檔案中確認；新 suite 要加進那個 `foreach` 清單。測試向量取自筆記記載的封包位元組，並在測試檔註明出處與授權：handshake 與回應 [P1] [P9]、battery 範例 [P1] [P13]、0x08 [P14]、0x31 配置（用假 key，不用真實 key）[P15]、Off 前置條件 [P11]、byte 6 判別 [P12]。`ah()` 用規格的範例資料驗證 [P16] [B4]。純邏輯測試不需要藍牙 radio 或 driver。

### 3.8 對 CPack／NSIS 安裝程式與 `Core::Update` 的影響

**已在檔案中確認的現況：**

- `CMakeLists.txt` 的 installer 區段在 `APD_GENERATE_INSTALLER` 下使用 CPack NSIS，monolithic install。掛鉤點是 `CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS`、`CPACK_NSIS_EXTRA_INSTALL_COMMANDS`、`CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS`；`CMake/*.nsh.in` 片段經一個 `foreach` 以 `configure_file` 展開後串進去（目前有 `InstallerCloseRunningApp`、`InstallerMigration`）。
- `install(DIRECTORY "${APD_BINARY_OUT_DIR}/" …)` 排除檔名含 `Test`／`test`、`Mock`、`Fixture`、`Harness`、`Validation`、`Simulator` 等字樣的檔案。driver 套件的檔名要避開這些字。
- `Docs/Release.md`：`v*.*.*` tag 產生 draft release，內含 NSIS installer 與 portable ZIP；installer 簽章是選用的（PFX secrets）；`win32-bridge` 是同一份 installer 的別名，兩者 SHA-256 必須相同。
- `Source/Core/Update.cpp`：從 GitHub asset 的 `digest` 欄位取 `sha256:` 值，`Details::VerifyFileSha256` 在執行前驗證下載檔；`ReleaseInfo::CanAutoUpdate` 要求 64 字元的 SHA-256。

**未在檔案中確認：** NSIS installer 是否以系統管理員權限執行（CPack 範本的預設值沒有查）。

**提案：**

| 項目 | 設計 |
|---|---|
| 安裝掛鉤 | 新增 `CMake/InstallerDriver.nsh.in`，加入現有的 `foreach` 清單，接在 install commands：`pnputil /add-driver "$INSTDIR\Driver\ApdAap.inf" /install` [U15]。需要提升權限。NSIS 是 32-bit 程式，`$SYSDIR` 會被導向 SysWOW64，要用 `$WINDIR\Sysnative\pnputil.exe`（推論） |
| 解除安裝掛鉤 | `pnputil /delete-driver <oemNN.inf> /uninstall` [U15]。`oemNN.inf` 的名稱在安裝時記錄下來，或解除安裝時由 `pnputil /enum-drivers` 的輸出找回 |
| Portable ZIP | 不能帶 driver。AAP 功能必須優雅降級；執行時以 device interface 是否存在做功能偵測，不存在就隱藏或停用相關 UI，其餘功能照舊走 BLE 廣播 |
| Driver 套件來源 | Microsoft 簽章的套件無法在 GitHub Actions 內產生（EV token、Partner Center 提交 [S4]）。它成為釘選版本、驗證雜湊的 release 輸入：repo 內放一份鎖定檔（版本、各檔 SHA-256），CI 下載後驗證再放進 `Build/Binary/Driver/` |
| 版本 | driver 有自己的版本與 DriverVer，與 app 版本脫鉤；契約版本號寫在公開 header 裡，app 在開啟時檢查 |
| 重裝判斷 | DriverVer 未變就跳過 `pnputil`，避免每次 app 更新都動到 driver |
| 更新時通道開著 | `InstallerCloseRunningApp` 已經會先關閉執行中的 app，通道隨之關閉；若仍需替換 driver，可能要重啟裝置節點或重開機（推論） |
| 信任錨 | updater 現有的 SHA-256 驗證維持不變。driver 包在 installer 裡，由同一個雜湊涵蓋；driver 本身另有 Microsoft 簽章 |
| 安裝失敗 | driver 安裝失敗不應讓整個 app 安裝失敗；記錄結果，app 啟動時以功能偵測呈現狀態 |

## 4. 風險清單

| # | 風險 | 可能性 | 影響 | 緩解 | 決策者 |
|---|---|---|---|---|---|
| R1 | 簽章關卡與政策模糊：2026-04 政策只說 WHCP＋allow list [S6] [S7]，Learn 仍說 attestation 受信任 [S5]，attestation 被標為測試用途 | 高 | 致命（A 無法出貨） | 以 WHCP 為目標；向 Partner Center 支援詢問 attestation 現況（A1）；C 為備援 | 專案擁有者 |
| R2 | 法人／EV 資格：EV 憑證只發給經驗證的法人；Hardware Dev Program 文件全以組織為對象 [S2] [S3]；Artifact Signing 不發 EV、個人限美加，台灣不在組織清單內 [S9] [S10] | 高 | 致命 | 登記獨資商號（SSL.com 有對應產品 [S12]）；或 OSSign 贊助 [S17]；EV 約每年 US$250–360（概略值，[S11] [S12]） | 專案擁有者 |
| R3 | PDO／SDP 列舉未知：AAP UUID 是否在 SDP、`BluetoothSetServiceState` 能否為未列出的 GUID 建 PDO [M11] | 中 | 高（要改走 P-3 或重新評估 B） | A0 唯讀檢查先行；準備 P-2、P-3 兩條備案 | 開發者 |
| R4 | AirPods 的安全需求與對非 Apple host 的行為未知：沒有來源測過未加密連線 [P5]；Android 曾因 channel type 協商失敗 [P19] | 中 | 高 | A4 實測；driver 在既有已配對加密的 link 上開通道，不自行發起認證 | 開發者 |
| R5 | Kernel bug 導致 bugcheck | 低到中 | 高（使用者資料遺失、信譽） | 最小 driver、Driver Verifier、SDV／CodeQL、HLK、HVCI readiness [M22] | 開發者 |
| R6 | AAP 無官方文件，可能隨 firmware 改變；handshake 回應只有 Pro 3 的紀錄 [P9] | 中 | 中 | 解析寬鬆、未知 opcode 忽略；功能逐機型開啟；協定邏輯全在 user mode，改動不需重新送簽 | 開發者 |
| R7 | 授權衛生：app 是 GPL-3.0；bthecho 是 MS-PL [M14]，不可複製；協定事實來自 GPL 來源 | 中 | 中 | bthecho 只閱讀；協定來源在原始碼與文件中標示出處與授權；不取用無授權的 repo（例如 tyalie 的 Kaitai 定義） | 專案擁有者 |
| R8 | 與其他開啟同一 PSM 的軟體共存（例如其他 AirPods 工具的 driver） | 中 | 中 | 開啟失敗時回報明確狀態並退避，不強搶；UI 提示可能的衝突（推論） | 開發者 |
| R9 | 機密處理：IRK 與 ENC_KEY 能追蹤並解密該副耳機的廣播 | 中 | 中 | 不記錄、`ToString` 遮蔽、DPAPI、`Impl::Sensitive`；診斷匯出時排除 | 開發者 |
| R10 | Device ID 閘控的功能在 Windows 上做不到 [P6] [P7] | 高 | 低（僅進階功能） | 不承諾這些功能；列為未解問題 | 專案擁有者 |
| R11 | driver 被列入 vulnerable driver blocklist [S16] | 低 | 高 | PSM 寫死、device interface ACL、IOCTL 面最小化 | 開發者 |
| R12 | WHCP 的維護成本：每次 binary 變更要重跑 HLK；usbip-win2 的歷史是認證版本之間夾雜 attestation 版本 [U3] | 高 | 中 | driver 做到幾乎不需改版；協定邏輯留在 app | 專案擁有者 |

## 5. 第 0 階段計畫

**安全規則（專案擁有者訂定）：本任務只做研究。下列每一個會碰到實機的步驟都只是列出來等待核准，本次沒有執行任何一項。** 原型程式放在獨立分支的 `Tools/` 下（例如 `Tools/AapProbe/`），不進入任何產品 target。任何紀錄都不得包含真實的 link key、IRK 或 ENC_KEY。

### 5.1 Track A（主線）

**A0：唯讀檢查，不改變系統**

| 項目 | 內容 |
|---|---|
| 指令 | `pnputil /enum-devices /connected /class Bluetooth` [U15]；`Get-PnpDevice -Class Bluetooth \| Where-Object InstanceId -like 'BTHENUM\*' \| Format-List FriendlyName,InstanceId,Status`（推論：筆記未引用此 cmdlet 的文件）。另寫 `Tools/AapProbe` 的 user-mode SDP 傾印小工具，列出已配對 AirPods 的全部 service record；使用的 API 需先在 Learn 上確認（推論） |
| 會改變的系統狀態 | 無 |
| 還原指令 | 不需要 |
| 通過 | 看到 `BTHENUM\{74ec2172-0bad-4d01-8f77-997b2be0722a}…` 節點，或 SDP 中有該 UUID 且 protocol descriptor 指向 PSM 0x1001 |
| 不通過 | 兩者皆無 → 在 A3 改測 P-2 與 P-3 |

**A1：非技術關卡，與 A0 並行**

| 項目 | 內容 |
|---|---|
| 動作 | 向 OSSign 詢問贊助條件 [S17]；確認獨資商號＋EV 憑證＋Partner Center 的資格 [S2] [S12]；向 Partner Center 支援詢問 attestation 簽章的 driver 在 2026-04 政策下是否仍可載入 [S6] |
| 會改變的系統狀態 | 無（對外詢問需專案擁有者核准後自行寄出） |
| 還原指令 | 不需要 |
| 通過 | 至少一條取得 Microsoft 簽章 driver 的路徑獲得確認 |
| 不通過 | 三條皆無 → 啟動 Track C |

**A2：開發機準備。只在專用測試機、或以 USB passthrough 接一支備用 dongle 的 VM 上做，絕不在日常使用的機器上做。** 關閉 Secure Boot 與開啟 test signing 是開發者專屬的狀態，永遠不會要求使用者這樣做。

| 步驟 | 指令 | 會改變的系統狀態 | 還原指令 |
|---|---|---|---|
| 建立還原點 | `Checkpoint-Computer -Description "pre-AapProbe" -RestorePointType MODIFY_SETTINGS`（推論） | 新增一個還原點 | 不需要 |
| BitLocker | `manage-bde -status`；若啟用，先備份復原金鑰，再 `Suspend-BitLocker -MountPoint "C:" -RebootCount 2`（推論）。警告：變更 Secure Boot 或開機設定可能觸發復原金鑰畫面（推論） | BitLocker 保護暫停 | `Resume-BitLocker -MountPoint "C:"`（推論） |
| 安裝 WDK | 依 Visual Studio／WDK 安裝程式 | 新增開發工具 | 由「應用程式」解除安裝 |
| 關閉 Secure Boot | 在該測試機的 firmware 設定介面操作。test signing 通常需要 Secure Boot 關閉（推論，筆記標明此點沒有來源） | Secure Boot 關閉 | 回 firmware 介面重新開啟 |
| 開啟 test signing | `bcdedit.exe /set testsigning on`，重開機 [U1] | 開機設定變更，桌面出現測試模式浮水印 | `bcdedit.exe /set testsigning off`，重開機（推論） |
| 安裝測試憑證 | 把測試憑證加入該機的 Trusted Root 與 Trusted Publishers [S13] | 兩個憑證存放區各多一張憑證 | `certutil -delstore Root <thumbprint>`；`certutil -delstore TrustedPublisher <thumbprint>`（推論） |

通過：測試機能載入 test-signed 的範例 driver。不通過：無法進入測試模式 → 換機器或改用 VM。

**A3：安裝 test-signed 的原型 driver**

| 項目 | 內容 |
|---|---|
| 指令 | `pnputil /add-driver ApdAap.inf /install` [U15]；`pnputil /enum-drivers` 記下發布名稱 `oemNN.inf`；`pnputil /enum-devices /connected /class Bluetooth /drivers` 確認綁定 |
| 會改變的系統狀態 | Driver Store 多一個套件；符合的 `BTHENUM` 節點載入 `ApdAap.sys` |
| 還原指令 | `pnputil /delete-driver oemNN.inf /uninstall /force`，再 `pnputil /scan-devices` [U15] |
| 通過 | driver 載入、裝置節點無錯誤代碼；**A2DP 播放與 HFP 通話在安裝前後都正常**；解除安裝後藍牙行為與安裝前相同 |
| 不通過 | 沒有可綁定的節點 → 依序試 P-2（`BluetoothSetServiceState` 啟用；還原為同一 API 以 `BLUETOOTH_SERVICE_DISABLE` 呼叫 [M11]）與 P-3（local service 節點；還原為移除該 local service）。音訊受影響 → 立即還原並停止 |

**A4：開啟 PSM 0x1001 並完成 handshake**

| 項目 | 內容 |
|---|---|
| 指令 | `Tools/AapProbe` 開啟 device interface → 開通道 → 送 16-byte handshake [P1] → 等回應 → 送 `04 00 04 00 0F 00 FF FF FE FF` [P1] → 觀察通知 |
| 會改變的系統狀態 | 與 AirPods 多一條 L2CAP 通道；不寫入任何設定（不送 0x09、不送 rename） |
| 還原指令 | 關閉程式即關閉通道 |
| 通過 | (1) 開通道成功並記下協商的 MTU；(2) 約 2 s 內收到開頭為 `01 00 04 00` 的回應（Pro 3 實測 1.04–1.23 s [P9]）；(3) 送出 0x0F 後 1 s 內收到開頭為 `04 00 04 00 04 00` 的 battery 通知（實測 +146–188 ms [P9]）；(4) 全程音訊不中斷；(5) 關閉通道後 AirPods 仍保持連線 |
| 不通過 | 開通道回 `CONNECT_RSP_RESULT_PSM_NEG`／`SECURITY_BLOCK`／`NO_RESOURCES` [M7]，或 5 s 內沒有 handshake 回應。記下結果碼，對應 R4 |

**A5：HVCI readiness**

| 項目 | 內容 |
|---|---|
| 指令 | `verifier /flags 0x02000000 /driver ApdAap.sys`，重開機，重跑 A3、A4 [M22] [M23]；再於測試機開啟 memory integrity 後載入 driver |
| 會改變的系統狀態 | Driver Verifier 對該 driver 啟用 code integrity 檢查；memory integrity 開啟 |
| 還原指令 | `verifier /reset`，重開機；memory integrity 依原狀態還原 |
| 通過 | 無 verifier bugcheck；memory integrity 開啟時 driver 可載入、A4 仍通過 |
| 不通過 | 任何 code integrity 違規 → 修正後重測。test-signed driver 能否在 memory integrity 開啟時載入需實測（推論） |

### 5.2 Track C（備援，只在 A1 不通過時執行）

依專案擁有者描述的順序：先做不過濾的最小透明轉送，確認 Windows 藍牙音訊仍正常，再開 PSM 0x1001 取得第一個 AAP 回應。

| 步驟 | 指令／動作 | 會改變的系統狀態 | 還原 | 通過／不通過 |
|---|---|---|---|---|
| C0 資格預檢（唯讀） | `pnputil /enum-devices /connected /class Bluetooth /drivers` [U15]。確認是單純 USB dongle：不需 firmware download（非 Intel／Realtek／MediaTek／Broadcom patchram／Qualcomm [U19]）、非 composite（`bDeviceClass` 為 0xE0 [U21]） | 無 | 不需要 | 三項皆符合才繼續；否則該機器不適用 C |
| C1 備份 | 建立還原點（同 A2）；記下目前 driver 的 INF 名稱、版本、instance id | 新增還原點 | 不需要 | 資訊已記錄 |
| C2 安裝 usbip-win2 | 安裝釘選的、註明 Microsoft 簽章的 x64 release [U3]。**副作用：安裝與移除都會重啟所有 USB 裝置並要求重開機** [U1] [U2] | 新增兩個 kernel driver、一個虛擬 HCD | 以其解除安裝程式移除，重開機 | 安裝後所有 USB 裝置恢復正常 |
| C3 暫存 WinUSB INF | `pnputil /add-driver ApdTakeover.inf /install` [U15]；INF 比對 `USB\VID_xxxx&PID_yyyy` [S14]；catalog 需受信任簽章 [S13] | 該 dongle 的 function driver 換成 `winusb.sys`，**此時系統沒有藍牙 radio** | 5.3 節的還原順序 | dongle 出現在「Universal Serial Bus devices」 |
| C4 透明轉送 | 啟動原型 USB/IP server（不過濾），`usbip.exe attach -r 127.0.0.1 -b <busid>` [U1]。loopback attach 沒有一手來源確認 | 虛擬 adapter 出現並由 inbox BTHUSB 驅動 | `usbip.exe detach -all` [U1] | 藍牙 radio 重新出現、配對仍在、A2DP 正常、HFP 通話音訊無明顯破音。任一不成立 → 不通過 |
| C5 注入 | 啟用 credit 保留與 CID／identifier 規則，開 PSM 0x1001，送 handshake | 與 A4 相同 | 關閉注入 | 與 A4 相同的判準，且 Windows 的音訊與其他藍牙裝置不受影響 |
| C6 還原演練 | 完整執行 5.3 節的還原順序 | 回到原生 driver | — | 藍牙完全恢復、配對仍在 |

### 5.3 救援：藍牙完全失效時

以下順序由筆記引用的 `pnputil` 語法與 libwdi FAQ 組成，**整體未在實機測試**。方案 C 在內建 Intel radio 上的還原已於 I9 以腳本實測（8.22）：`Uninstall-BridgeTask.ps1` → `Restore-IntelDriver.ps1` → 重開機。

1. **停掉我們的元件。** Track C：`usbip.exe detach -all` [U1]，停止 proxy service。Track A：關閉 app。
2. **Device Manager 路徑** [U18]：找到該裝置（Track C 在「Universal Serial Bus devices」下；Track A 在「Bluetooth」下）→「解除安裝裝置」→ 勾選「刪除此裝置的驅動程式軟體」→「掃描硬體變更」或重新插拔。
3. **`pnputil` 路徑** [U15]：
   ```
   pnputil /enum-drivers
   pnputil /enum-devices /connected /class USBDevice /drivers
   pnputil /delete-driver oemNN.inf /uninstall /force
   pnputil /remove-device "USB\VID_xxxx&PID_yyyy\<instance>"
   pnputil /scan-devices
   ```
   Track A 只需要第 1、3、5 行。
4. **「回復驅動程式」**（`DiRollbackDriver`）不可靠：Windows 只保留一份備份 driver，沒有備份時回 `ERROR_NO_MORE_ITEMS` [U24]。
5. **Safe Mode：** 開機進不去或一載入就 bugcheck 時，進 Safe Mode 後執行第 3 步（推論；筆記沒有 Safe Mode 指令的來源）。注意 Track C 在 Safe Mode 下本來就沒有藍牙。
6. **System Restore：** `rstrui.exe`，選 A2／C1 建立的還原點（推論）。
7. **關閉 test signing（僅測試機）：** 先移除所有 test-signed driver，再 `bcdedit.exe /set testsigning off` 並重開機，然後重新開啟 Secure Boot、恢復 BitLocker。usbip-win2 的 README 警告：test-signed 的 driver 還裝著時不要關閉 test signing [U1]。
8. **Driver Verifier：** 若在 A5 之後開機 bugcheck，`verifier /reset` 後重開機。

## 6. 來源清單

存取日期均為 2026-11-30。頁面日期取自筆記記錄的 `ms.date`／更新日期。

**Microsoft：藍牙 API 與 driver**

| 代號 | 來源 | 備註 |
|---|---|---|
| M1 | [Bluetooth and socket](https://learn.microsoft.com/en-us/windows/win32/bluetooth/bluetooth-and-socket) | 2025-03 更新 |
| M2 | [Bluetooth Driver Stack](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-driver-stack) | 2025-07 |
| M3 | [Introduction to Bluetooth Profile Drivers](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-profile-drivers-overview) | 2024-01 |
| M4 | [How to Use the Bluetooth Driver Stack](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/using-the-bluetooth-driver-stack) | 2024-01 |
| M5 | [Bluetooth - Windows apps](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/bluetooth) | 2026-05 |
| M6 | [Creating a L2CAP Client Connection to a Remote Device](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/creating-a-l2cap-client-connection-to-a-remote-device) | 2024-01 |
| M7 | [_BRB_L2CA_OPEN_CHANNEL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthddi/ns-bthddi-_brb_l2ca_open_channel) | 2021-11 |
| M8 | [_BRB_PSM](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthddi/ns-bthddi-_brb_psm) | 2018-04 |
| M9 | [Installing a Bluetooth Device](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/installing-a-bluetooth-device) | 2026-04 更新 |
| M10 | [Bluetooth Host Radio Support](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-host-radio-support) | 2025-03 |
| M11 | [BluetoothSetServiceState](https://learn.microsoft.com/en-us/windows/win32/api/bluetoothapis/nf-bluetoothapis-bluetoothsetservicestate) | 2018-12 |
| M12 | [bthecho README](https://github.com/microsoft/Windows-driver-samples/tree/main/bluetooth/bthecho) | MS-PL，僅供參考閱讀 |
| M13 | [bthecho bthcli/sys/client.c](https://github.com/microsoft/Windows-driver-samples/blob/main/bluetooth/bthecho/bthcli/sys/client.c) | MS-PL，僅供參考閱讀 |
| M14 | [Windows-driver-samples LICENSE](https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/LICENSE) | MS-PL |
| M15 | [Transport Bus Driver guidelines](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/transport-bus-driver-for-bluetooth-power-control-handling-guidelines) | |
| M16 | [WdfIoTargetSendInternalIoctlSynchronously](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfiotarget/nf-wdfiotarget-wdfiotargetsendinternalioctlsynchronously) | KMDF only |
| M17 | [IOCTL_BTH_HCI_VENDOR_COMMAND](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthioctl/ni-bthioctl-ioctl_bth_hci_vendor_command) | 2018-04 |
| M19 | [Bluetooth FAQ](https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-faq) | 2017 的舊頁 |
| M22 | [Driver Compatibility with HVCI](https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/driver-compatibility-with-device-guard) | 2023-03 |
| M23 | [Implement memory integrity compatible code](https://learn.microsoft.com/en-us/windows-hardware/drivers/driversecurity/implement-hvci-compatible-code) | |
| M24 | [WinUsb_ReadIsochPipeAsap](https://learn.microsoft.com/en-us/windows/win32/api/winusb/nf-winusb-winusb_readisochpipeasap)、[WinUsb_WriteIsochPipeAsap](https://learn.microsoft.com/en-us/windows/win32/api/winusb/nf-winusb-winusb_writeisochpipeasap)、[WinUsb_RegisterIsochBuffer](https://learn.microsoft.com/en-us/windows/win32/api/winusb/nf-winusb-winusb_registerisochbuffer)、[Getting set up to use Windows Devices.Usb](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/getting-set-up-to-use-windows-devices-usb) | 2026-11-30 讀取 |

**簽章與散布**

| 代號 | 來源 | 備註 |
|---|---|---|
| S1 | [Driver Signing Policy](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/kernel-mode-code-signing-policy--windows-vista-and-later-) | 2024-08 |
| S2 | [Register for the Hardware Developer Program](https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/hardware-program-register) | 2026-08 |
| S3 | [Driver code signing requirements](https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-reqs) | 2026-08 更新 |
| S4 | [Attestation sign Windows drivers](https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-attestation) | 2026-04 更新 |
| S5 | [Driver signing options](https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/driver-signing-offerings) | 2026-04 更新 |
| S6 | [Windows IT Pro Blog: Advancing Windows driver security](https://techcommunity.microsoft.com/blog/windows-itpro-blog/advancing-windows-driver-security-removing-trust-for-the-cross-signed-driver-pro/4504818) | 2026-03 發布，2026-10 更新 |
| S7 | [The Windows Driver Policy](https://support.microsoft.com/en-us/windows/the-windows-driver-policy-ecd2a78c-750c-415d-93f2-e37302ce0443) | 筆記只取得摘要，非逐字 |
| S8 | [HLK testing updates for software and filter drivers](https://techcommunity.microsoft.com/blog/windowsdriverdev/hlk-testing-updates-for-software-and-filter-drivers/4495781) | 2026-02 |
| S9 | [Artifact Signing FAQ](https://learn.microsoft.com/en-us/azure/artifact-signing/faq) | 2026-11 |
| S10 | [Artifact Signing quickstart](https://learn.microsoft.com/en-us/azure/artifact-signing/quickstart) | 2026-11 更新 |
| S11 | [SSL.com EV code signing](https://www.ssl.com/products/software-integrity/code-signing/ev/) | 價格為搜尋摘要，概略值 |
| S12 | [SSL.com sole-proprietor EV](https://www.ssl.com/products/software-integrity/code-signing/ev-sole-proprietor/) | 同上 |
| S13 | [PnP device installation signing requirements](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/pnp-device-installation-signing-requirements--windows-vista-and-later-) | |
| S14 | [WinUSB installation](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb-installation) | 2025-03 |
| S15 | [libwdi Certification Practice Statement](https://github.com/pbatard/libwdi/wiki/Certification-Practice-Statement) | |
| S16 | [Microsoft recommended driver block rules](https://learn.microsoft.com/en-us/windows/security/application-security/application-control/app-control-for-business/design/microsoft-recommended-driver-block-rules) | 2026-10 更新 |
| S17 | [OSSign GitHub org](https://github.com/ossign) | ossign.org 內容未能讀取 |

**usbip-win2、WinUSB、USB/IP、PnP**

| 代號 | 來源 | 備註 |
|---|---|---|
| U1 | [usbip-win2 README](https://github.com/vadimgrn/usbip-win2) | BSD-2-Clause |
| U2 | [usbip-win2 releases](https://github.com/vadimgrn/usbip-win2/releases) | |
| U3 | [usbip-win2 releases API](https://api.github.com/repos/vadimgrn/usbip-win2/releases?per_page=8) | 各版簽章註記 |
| U4 | [usbip-win2 issue #93](https://github.com/vadimgrn/usbip-win2/issues/93) | Intel AX201 |
| U5 | [usbip-win2 issue 搜尋 "bluetooth"](https://github.com/vadimgrn/usbip-win2/issues?q=bluetooth) | 含 #209 BSOD |
| U6 | [usbip-win2 wiki: How automatic reattachment works](https://github.com/vadimgrn/usbip-win2/wiki/How-automatic-reattachment-works) | |
| U8 | [Linux kernel USB/IP protocol](https://docs.kernel.org/usb/usbip_protocol.html) | |
| U9 | [Linux drivers/usb/usbip/usbip_common.h](https://github.com/torvalds/linux/blob/master/drivers/usb/usbip/usbip_common.h) | GPL-2.0，僅引用事實 |
| U11 | [WinUSB 桌面 app 的 isochronous 傳輸](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/getting-set-up-to-use-windows-devices-usb) | |
| U12 | [How to transfer data to USB isochronous endpoints](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints) | |
| U13 | [Enumeration of USB composite devices](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/enumeration-of-the-composite-parent-device) | |
| U14 | [CM_Register_Notification](https://learn.microsoft.com/en-us/windows/win32/api/cfgmgr32/nf-cfgmgr32-cm_register_notification) | |
| U15 | [PnPUtil command syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/pnputil-command-syntax) | |
| U16 | [How Windows ranks driver packages](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/how-windows-ranks-driver-packages) | |
| U17 | [Identifier score](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifier-score--windows-vista-and-later-) | |
| U18 | [libwdi FAQ](https://github.com/pbatard/libwdi/wiki/FAQ) | |
| U19 | [Linux drivers/bluetooth/btusb_main.c](https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btusb_main.c) | GPL-2.0，僅引用事實 |
| U20 | [Linux drivers/bluetooth/btintel.c](https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btintel.c) | GPL-2.0，僅引用事實 |
| U21 | [Bluetooth Core 5.4 Vol 4 Part B, USB Transport Layer](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host-controller-interface/usb-transport-layer.html) | 筆記經摘要工具讀取 |
| U22 | [BlueZ tools/btproxy.c](https://github.com/bluez/bluez/blob/master/tools/btproxy.c) | GPL-2.0-or-later |
| U23 | [Linux drivers/bluetooth 目錄](https://github.com/torvalds/linux/tree/master/drivers/bluetooth) | |
| U24 | [DiRollbackDriver](https://learn.microsoft.com/en-us/windows/win32/api/newdev/nf-newdev-dirollbackdriver) | |
| U25 | [usbip-win2 wiki: v.0.9.8.1](https://github.com/vadimgrn/usbip-win2/wiki/v.0.9.8.1) | 2026-11-30 讀取 |
| U26 | [OSSign/vadimgrn--usbip-win2](https://github.com/OSSign/vadimgrn--usbip-win2) | 沒有 release |
| U27 | [Linux drivers/bluetooth/btmtk.c](https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btmtk.c) | GPL-2.0，僅引用事實；2026-11-30 經摘要工具讀取 master |
| U28 | [Bluetooth: btusb: mediatek: add MT7922 subsystem reset（v5）](https://lists.infradead.org/pipermail/linux-mediatek/2024-May/079180.html) | 2024-05 的 patch 討論 |

**Bluetooth Core 5.4 與 user-mode stack**

| 代號 | 來源 | 備註 |
|---|---|---|
| B1 | [Core 5.4 Vol 4 Part E (HCI)](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host-controller-interface/host-controller-interface-functional-specification.html) | 僅讀到 §1–§4.6 |
| B2 | [Core 5.4 Vol 3 Part A (L2CAP)](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host/logical-link-control-and-adaptation-protocol-specification.html) | 僅讀到 §1–§6.1.4 |
| B3 | [Core 5.4 Vol 6 Part B (Link Layer)](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/low-energy-controller/link-layer-specification.html) | §1.3 |
| B4 | [Core 5.4 Vol 3 Part H (SMP)](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host/security-manager-specification.html) | §2.2 |
| B5 | [Linux include/net/bluetooth/hci.h](https://raw.githubusercontent.com/torvalds/linux/master/include/net/bluetooth/hci.h) | GPL-2.0，僅作 opcode 佐證 |
| K1 | [BTstack LICENSE](https://raw.githubusercontent.com/bluekitchen/btstack/master/LICENSE) | 非商業授權 |
| K2 | [BTstack README](https://raw.githubusercontent.com/bluekitchen/btstack/master/README.md) | |
| K3 | [Bumble README](https://raw.githubusercontent.com/google/bumble/main/README.md) | Apache-2.0 |
| K4 | [Bumble Windows platform](https://google.github.io/bumble/platforms/windows.html) | |

**AAP 與 BLE**

| 代號 | 來源 | 授權 |
|---|---|---|
| P1 | [LibrePods docs/AAP Definitions.md](https://github.com/librepods-org/librepods/blob/main/docs/AAP%20Definitions.md) | GPL-3.0-or-later |
| P2 | [LibrePods docs/control_commands.md](https://github.com/librepods-org/librepods/blob/main/docs/control_commands.md) | GPL-3.0-or-later |
| P3 | [LibrePods docs/opcodes.md](https://github.com/librepods-org/librepods/blob/main/docs/opcodes.md) | GPL-3.0-or-later |
| P4 | [LibrePods docs/device-info.md](https://github.com/librepods-org/librepods/blob/main/docs/device-info.md) | GPL-3.0-or-later |
| P5 | [LibrePods extras/proximity_keys.py](https://github.com/librepods-org/librepods/blob/main/extras/proximity_keys.py) | GPL-3.0-or-later（程式碼） |
| P6 | [LibrePods README](https://github.com/librepods-org/librepods/blob/main/README.md) | GPL-3.0-or-later |
| P7 | [LibrePods linux/README](https://github.com/librepods-org/librepods/blob/main/linux/README.md) | GPL-3.0-or-later |
| P8 | [LibrePods android/README](https://github.com/librepods-org/librepods/blob/main/android/README.md) | GPL-3.0-or-later |
| P9 | [LinuxPods aap/session.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/session.md) | GPL-3.0 |
| P10 | [LinuxPods linux/l2cap.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/linux/l2cap.md) | GPL-3.0 |
| P11 | [LinuxPods aap/noise-control.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/noise-control.md) | GPL-3.0 |
| P12 | [LinuxPods aap/settings.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/settings.md) | GPL-3.0 |
| P13 | [LinuxPods aap/battery.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/battery.md) | GPL-3.0 |
| P14 | [LinuxPods aap/ear.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/ear.md) | GPL-3.0 |
| P15 | [LinuxPods aap/keys.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/keys.md) | GPL-3.0 |
| P16 | [LinuxPods ble/addresses.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/ble/addresses.md) | GPL-3.0 |
| P17 | [LinuxPods ble/proximity-pairing.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/ble/proximity-pairing.md) | GPL-3.0 |
| P18 | [LinuxPods aap/rename.md](https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/rename.md) | GPL-3.0 |
| P19 | [d4rken-org/capod issue #215](https://github.com/d4rken-org/capod/issues/215) | repo GPL-3.0 |
| P20 | [Celosia & Cunche, "Discontinued Privacy", PoPETs 2020(1)](https://www.petsymposium.org/popets/2020/popets-2020-0003.pdf) | 學術論文 |
| P21 | [furiousMAC/continuity proximity_pairing.md](https://github.com/furiousMAC/continuity/blob/master/messages/proximity_pairing.md) | GPL-2.0 |
| P22 | [LibrePods LICENSE](https://github.com/librepods-org/librepods/blob/main/LICENSE) | GPL-3.0 |

**本機唯讀查詢**

| 代號 | 來源 | 備註 |
|---|---|---|
| L1 | 開發機上的 `Get-PnpDevice`、`Get-PnpDeviceProperty`、`C:\Windows\INF\oem117.inf`、Driver Store 目錄列表、`HKLM\SYSTEM\CurrentControlSet\Services\ibtusb` | 2026-11-30，未改變系統狀態 |

第 8 節另引用：[U1] 的 client-only 敘述與協定版本、[U2] 的 0.9.8.1／0.9.7.2 release notes、[U4] 的 issue 內容（AX201 8087:0026，未讀附件）、[U19] 的 `0x8087, 0x0033` 對應 `BTUSB_INTEL_COMBINED`、[U20] 的影像類型與 Intel Reset 註解。btusb 的 ACPI reset 與 btintel 的 `_PRR`／`_RST` 是摘要工具讀到的，未逐字核對。

**本 repo 中讀過的檔案**（用於 3.7、3.8 節）：`CLAUDE.md`、`CMakeLists.txt`（installer 區段）、`CMake/InstallerCloseRunningApp.nsh.in`、`Tests/CMakeLists.txt`、`Docs/Release.md`、`Source/Core/Update.h`、`Source/Core/Update.cpp`（SHA-256 相關部分）、`Source/Core/Settings.h`（欄位與 `Impl::Sensitive`）、`Source/Core/Bluetooth_abstract.h`。

## 7. 未解問題

| # | 問題 | 怎麼回答 |
|---|---|---|
| Q1 | BthEnum 會不會為遠端 SDP 沒列出的 GUID 建立 PDO？`BluetoothSetServiceState` 對這種 GUID 的行為？[M11] | A0、A3 的實驗 |
| Q2 | 掛在 local service devnode 上的 driver 能否以 `BtAddress` 對任意已配對裝置開 L2CAP 通道？[M7] | A3 的 P-3 實驗 |
| Q3 | AirPods 的 SDP record 內容：是否有 `74EC2172-…`，protocol descriptor 是否指向 PSM 0x1001？ | A0 的 SDP 傾印 |
| Q4 | AirPods 對 PSM 0x1001 的加密與配對要求；L2CAP mode、協商的 MTU | A4 記錄開通道結果與協商值；可行時加 HCI capture |
| Q5 | Attestation 簽章的 driver 在 2026-04 政策下，於 24H2／25H2／26H1（Secure Boot＋HVCI 開啟）是否仍載入？[S5] [S6] | A1 詢問 Partner Center 支援；在乾淨的零售設定機器上測一個 attestation 簽章的 driver |
| Q6 | OSSign 的受理條件、費用、容量 [S17] | A1 直接詢問 |
| Q7 | 個人（無商業登記）能否通過 EV 驗證與 Hardware Dev Program 的問卷？台灣的獨資商號需要哪些文件？[S2] | A1 詢問 CA 與 Partner Center |
| Q8 | 無專屬硬體的 Bluetooth profile driver 在 HLK 屬於哪個類別？INF 的 `Class=Bluetooth` 會不會強制套用藍牙測試類別？HLK 實驗室的硬體需求與所需時間？[S8] | 查 WHCP playlist；詢問 OSSign 或 usbip-win2 維護者的經驗 |
| Q9 | Windows 上能否變更 host 的 Device ID vendor ID 以解鎖受閘控的功能？閘控是在配對時、SDP 時，還是每個 AAP 命令檢查？[P6] [P7] | 目前無來源；列為後續研究，不在本設計範圍 |
| Q10 | 未測機型：AirPods 1／2／3、Pro 1、Max、Beats 的 handshake 回應、key 取得、位址類型 [P15] [P16] | 取得硬體後以 `Tools/AapProbe` 逐一記錄；app 可記錄廣播位址最高兩個 bit 做統計 |
| Q11 | 未重新查證的 Core Spec 章節：HCI §5.4.2（PB flag）、§5.4.3（SCO 封包）、§7.3.2（Reset）、§7.3.38–§7.3.40（controller-to-host flow control 的 opcode）、§7.4.5（`Read_Buffer_Size`）、§7.7.19（NOCP）、§7.3.9；L2CAP §6.2（RTX／ERTX）、§7.1（lockstep）、§7.2.1（分段）；Vol 3 Part H Appendix D | 直接讀 Core 5.4 PDF。只在要做 C 時才是必要條件 |
| Q12 | usbip-win2：能否 attach 到 127.0.0.1？睡眠／休眠／喚醒行為？instance id 與 port 如何決定、序號覆寫何時修復？[U2] [U6] | 讀 `usbip2_ude` 原始碼或實測（僅 Track C） |
| Q13 | Windows 是否啟用 controller-to-host flow control、是否使用 `HCI_Flush`？它對未知 CID／identifier 的實際行為與 CID 配置策略？[B1] [B2] | HCI capture（僅 Track C） |
| Q14 | 另一個軟體已開啟 PSM 0x1001 時，第二次 `BRB_L2CA_OPEN_CHANNEL` 的結果？AirPods 是否接受同一 host 的兩條 AAP 通道？[P10] | A4 之後的共存測試 |
| Q15 | AirPods 是否接受來自第二個 host（第二支 dongle）的 AAP，而音訊留在另一條 link？ | 僅在重新考慮方案 E 時測試 |
| Q16 | 配對資料在 radio 換到新 device instance 後是否保留？（方案 C） | Track C 的 C4 |
| Q17 | 0x0F 與 0x4D 尾端位元組的語意（疑為 bitmask）、handshake 欄位意義、0x31 的 key 是否會因重設或更換 Apple ID 而輪替 [P9] [P15] | 擷取比對；不影響第一版 |
| Q18 | NSIS installer 目前是否以系統管理員權限執行；32-bit NSIS 呼叫 `pnputil` 的路徑導向 | 讀 CPack 產生的 NSIS 腳本並在測試機驗證 |
| Q19 | Windows 藍牙 stack「只支援一個 radio」在 Windows 11 24H2／25H2 是否仍成立？[M19] | 找較新的 Microsoft 說明或實測 |

## 8. 方案 C：內建 Intel 8087:0033 版（決策後新增）

本節在 2026-11-30 決策後寫成，取代 5.2 節的通用 dongle 版步驟。本機事實出自當天的唯讀查詢（`Get-PnpDevice`、`Get-PnpDeviceProperty`、讀 `C:\Windows\INF\oem117.inf`、列出 Driver Store 與服務登錄），以 [L1] 標示；這些查詢沒有改變系統狀態。本節同樣只是設計，**8.5 節的每一個實機步驟都要等專案擁有者核准才執行。**

### 8.1 這台機器的實況

| 項目 | 內容 | 來源 |
|---|---|---|
| Hardware ID | `USB\VID_8087&PID_0033&REV_0000`、`USB\VID_8087&PID_0033` | [L1] |
| Compatible ID | `USB\COMPAT_VID_8087&Class_E0&SubClass_01&Prot_01` 起，到 `USB\Class_E0&SubClass_01&Prot_01`、`USB\Class_E0` | [L1] |
| Instance ID | `USB\VID_8087&PID_0033\5&2AF8BBA2&0&14`，是位置衍生的，代表裝置沒有 USB 序號 | [L1] |
| 位置 | `PCIROOT(0)#PCI(1400)#USBROOT(0)#USB(14)`，同時有 ACPI 路徑 `ACPI(_SB_)#ACPI(PC00)#ACPI(XHCI)#ACPI(RHUB)#ACPI(HS14)`，所以這個 USB port 有 ACPI companion | [L1] |
| 子節點 | `BTH\MS_RFCOMM`、`BTH\MS_BTHBRB`、`BTH\MS_BTHPAN`、`BTH\MS_BTHLE` | [L1] |
| 綁定的套件 | `oem117.inf`（原名 `ibtusb.inf`），DriverVer 07/02/2026 24.40.11.1；比對 `USB\VID_8087&PID_0033&REV_0000`／`REV_0001` 與 `PID_0043`；`Include=bth.inf`、`Needs=BthUsb.NT`，所以 function driver 是 inbox BTHUSB，Intel 只加 lower filter `ibtusb` | [L1] |
| 韌體 | 套件只有 `ibtusb.inf`、`ibtusb.cat`、`ibtusb.sys`（8,273,864 bytes），沒有獨立的韌體檔。韌體應是內嵌在 `ibtusb.sys` 裡（推論：依檔案大小與套件內容） | [L1] |
| 復原機制 | INF 的 `Recovery.HW.AddReg` 寫入 `PrrDuration = 0xA0`。名稱對應 ACPI `_PRR`（power resource for reset），表示 ibtusb 會用 ACPI 做硬體重設（推論）。Linux 對 Intel 控制器同樣先試 ACPI reset 再退回 GPIO（未重新查證，btusb 的 `btusb_intel_reset()`）[U19]，btintel 也有 `_PRR`／`_RST` 與 DSM 的重設路徑（未重新查證）[U20] | [L1] [U19] [U20] |
| 其他 HW 設定 | `VsMsftOpCode = 0xFC1E`（Microsoft HCI 擴充）、`Sco Support Type = 0`（語意無文件）、TileLite 相關值；INF 的 install section 有 `Reboot` | [L1] |
| Windows Update 的節奏 | Driver Store 裡有 21 個 `ibtusb.inf_amd64_*` 套件，另有 `oem118`、`oem121`、`oem138` 三個 INF 也比對 `PID_0033`。Intel 套件會頻繁經由 Windows Update 到來，任何接管設計都要假設它會被重新排名（推論，依 [U16]） | [L1] |
| 相關服務 | `bthserv`、`BthAvctpSvc`、`BTAGService` 皆為 Manual 且執行中；`ibtusb` 服務 Start=3（demand） | [L1] |

**Linux 對同一顆晶片的事實：** btusb 把 `0x8087:0x0033` 標為 `BTUSB_INTEL_COMBINED` [U19]。btintel 以版本資料中的影像類型區分 bootloader（0x01）與 operational firmware（0x03）；控制器已在 operational 時回 `Firmware already loaded` 並跳過下載 [U20]。錯誤復原用的 Intel Reset 註明「會造成 BT 控制器重新列舉」[U20]；正常開機路徑下載完韌體後是否重新列舉，讀到的部分沒有寫（Q21）。

**usbip-win2 只有 client：** README 寫明它是「USB/IP Client for Windows」，server 端只說明 Linux [U1]。所以 Windows 端把實體 radio 匯出的 USB/IP server 必須由本專案自己寫，這在 5.2 節本來就是原型元件，這裡確定沒有現成品可用。它要求 server 支援協定 1.1.1 [U1]。最新版 0.9.8.1 的 release notes 沒有簽章說明，0.9.7.2 註明 attestation 簽章 [U2]，安裝前要逐版確認。

### 8.2 原 C0 預檢的結果

5.2 節的 C0 要求「不需 firmware download、非 composite」。這顆轉接器非 composite（單一 function，parent 是 `USB\ROOT_HUB30`），但屬於需要下載韌體的 Intel 控制器，所以 **原 C0 判定不通過**。專案擁有者選擇仍以它做原型，因此下面的設計把韌體、ACPI 重設、Windows Update 這三個 Intel 特有的問題當成一級需求，而不是排除條件。

### 8.3 設計決策

**D1：韌體由誰下載**

| 選項 | 作法 | 判斷 |
|---|---|---|
| F-1（採用） | 虛擬裝置回報與實體完全相同的 descriptor，Windows 依 hardware ID 把 `oem117.inf` 綁上虛擬裝置，**由 Intel 自己的 ibtusb 經過透明轉送下載韌體**。我們的 server 在下載期間完全不解析、不注入 | 不碰 Intel 的韌體與下載協定，授權上最乾淨。未知數是 ibtusb 在沒有 ACPI companion 的虛擬裝置上能否啟動、以及 `_PRR` 復原路徑失效時的行為（推論；Q20） |
| F-2（備案） | 開機時讓實體裝置照常由 ibtusb 載入韌體，之後在不斷電的情況下把實體換綁 WinUSB | 韌體在換綁過程中是否保留、ibtusb 卸載時會不會把控制器重設回 bootloader，都沒有來源；每次睡眠喚醒都要重來（推論） |
| F-3（否決） | Server 自己實作 Intel 下載協定 | 韌體內嵌在 Intel 的專有 driver binary 中，取出與再散布都不可行；還要追 Intel 的協定變動 |

**D2：只接管實體 instance，不讓虛擬裝置也被 WinUSB 綁走**

虛擬裝置的 hardware ID 與實體完全相同。若接管用的 INF 以 `USB\VID_8087&PID_0033` 比對，Windows 會把它也排到虛擬裝置上，結果兩邊都是 WinUSB、系統沒有藍牙（推論，依 [U16] [U17]）。設計：

- 接管 INF（暫名 `ApdHciBridge.inf`，`Include=winusb.inf`）**只比對 compatible ID `USB\Class_E0&SubClass_01&Prot_01`**，簽章又是自簽 Authenticode，所以在自動排名中一定輸給 Intel 的 hardware ID 比對與 WHQL 簽章（推論，依 [U16] [U17]）。新出現的虛擬裝置因此照常拿到 `oem117.inf`。
- 實體 instance 以「指定 driver」的方式強制選用：開發期用 Device Manager 的「更新驅動程式 → 瀏覽 → 讓我從清單挑選」，之後在工具中用 `DiInstallDevice` 對單一 devnode 安裝（推論：該 API 的單一 devnode 語意實作時對照 Learn）。
- 不改寫 descriptor 的 VID／PID：改了就比對不到 `oem117.inf`，F-1 就不成立。`REV_0000` 與 `REV_0001` 都在 Intel 的清單裡，所以改 bcdDevice 也無法區分。
- Windows Update 可能對實體 instance 套用更新的 Intel 套件，把接管蓋掉（推論，依 8.1 節的 21 個套件）。bridge service 啟動時檢查實體 devnode 的 `DEVPKEY_Device_DriverInfPath`，不是接管 INF 時不做任何自動修復，只回報狀態；是否用群組原則限制 driver 更新留給專案擁有者決定（Q23）。

**D3：電源與生命週期**

- 接管 INF 關閉 WinUSB 的 selective suspend（推論：WinUSB 的 power policy 登錄值名稱實作時對照 Learn [S14]）。原生 stack 下這顆 radio 本來就會進 selective suspend（I0 查到 `DeviceSelectiveSuspended = 1`），所以 USB suspend 本身應不會丟失韌體（推論）；關閉的理由是 USB/IP 沒有 suspend／resume 的訊息 [U8]，虛擬裝置那一側的 suspend 不會傳到實體裝置，讓實體裝置一直醒著最單純。
- **實體裝置任何一次 surprise removal 或重新列舉，bridge 都要拆掉整條 USB/IP session**（關閉 socket，讓 usbip-win2 移除虛擬裝置），等實體裝置重新出現後再匯出。虛擬裝置重新列舉時 ibtusb 會重新檢查並下載韌體，host 也會重新送 `HCI_Reset` 與 `HCI_Read_Buffer_Size`，所以 proxy 的狀態可以全部丟棄（推論，依 3.4 節 C 欄）。
- 韌體下載途中若 Intel Reset 造成實體重新列舉（Q21），上面這條規則會讓虛擬裝置跟著消失再出現，ibtusb 在新的虛擬裝置上會看到 operational firmware 而跳過下載（推論，依 [U20] 的 Linux 行為；Windows 版 ibtusb 的行為未知）。I5 步驟要量出實際行為。
- 睡眠（S3／Modern Standby）、休眠（S4）、關機重開機都當作「可能斷電」處理，套用同一條拆除規則。

**D4：SCO／HFP**

`Sco Support Type = 0` 的語意沒有文件 [L1]，無法判定這台機器的 HFP 是走 USB isochronous 還是 audio offload。若是 offload，SCO 不經過 USB，虛擬裝置上卻沒有 offload 的 ACPI／音訊 DSP 連結，通話音訊可能直接失效；若走 isochronous，就是 2 節所說的時序風險（推論）。兩種情況都只能在 I5 實測。

**D5：唯一的 radio 與救援**

- 這是開發機唯一的藍牙 radio。bridge service 沒在跑時沒有藍牙，所有藍牙鍵盤、滑鼠、耳機都會失效，測試期間要接有線或 2.4 GHz 的輸入裝置。
- 方案 C 不改開機設定：不關 Secure Boot、不開 test signing，所以 A2 的 BitLocker 步驟不適用（推論）。接管 INF 的 catalog 在開發期以自建憑證簽章並加入本機 Root 與 TrustedPublisher [S13]；usbip-win2 用它自己的 Microsoft 簽章 [U1]。
- 5.2 節原本寫「絕不在日常使用的機器上做」是 A2 對 test signing 的規則。C 的所有變更都在 driver 層級、可用 5.3 節還原；專案擁有者已決定在這台機器上做，所以 I1 的備份與 I9 的救援演練是必要步驟，不是選用。

### 8.4 元件與資料流

```
Intel radio (USB, 實體) ── winusb.sys (接管 INF，只綁這個 instance)
        │ WinUSB API
ApdHciBridge service (LocalSystem)
  ├─ USB/IP server，只聽 127.0.0.1，協定 1.1.1 [U1]
  ├─ URB 轉送：EP0 control、interrupt IN、bulk IN/OUT、interface 1 isochronous
  └─ HCI tap（第 2 階段後才啟用）：解析 command／event／ACL，保留 credit，注入 PSM 0x1001
        │ TCP loopback
usbip-win2 client (usbip2_ude) ── 虛擬 Intel radio ── ibtusb + BTHUSB (oem117.inf) ── Windows 藍牙 stack
        │
AirPodsDesktop app ── named pipe（3.6 節的 allow-list 協定）── ApdHciBridge
```

- USB 端點對應 HCI 的方式依 Bluetooth USB transport：HCI command 走 EP0 class request，event 走 interrupt IN，ACL 走 bulk，SCO 走 interface 1 的 isochronous alternate setting [U21]。實際的端點位址與 alternate setting 數量在 I0 從 descriptor 讀出，不預先寫死。
- `SET_INTERFACE` 轉成 `WinUsb_SetCurrentAlternateSetting`（interface 1 用 `WinUsb_GetAssociatedInterface` 取得）；USB/IP 的 `CMD_UNLINK` 以 `CancelIoEx` 取消對應的 overlapped 傳輸（推論）。
- Bridge 分三種模式，依序開放：**透明**（只轉送，不解析）、**觀察**（解析並記錄 HCI metadata，不改任何位元組）、**注入**（3.4 節的 credit 保留、CID／identifier 規則）。注入只在虛擬 radio 完成啟動之後才允許：條件是 host 已送過 `HCI_Read_Buffer_Size` 並收到成功的 Command Complete（推論）。
- Intel 的 vendor command（OGF 0x3F）與 vendor event（0xFF）在所有模式都原樣轉送，因為韌體下載與 boot complete 都走這些封包 [U20]。
- 記錄規則沿用 3.4 節的遮蔽表；觀察模式另外不記任何 vendor command 的 payload，因為韌體下載的內容是 Intel 的專有資料。
- 對應到 repo：`apd_hci`（純 HCI／L2CAP codec 與 proxy 狀態機）、`apd_usbip`（純 USB/IP codec），兩者都是無平台依賴的 static library，可用 `QCoreApplication` 測試；`Tools/ApdHciBridge/` 放 service 執行檔與 WinUSB 程式碼，原型期不進任何產品 target。

### 8.5 第 0 階段步驟（內建 Intel 版）

順序原則：先把 server 與 loopback 在**無關的 USB 裝置**上驗證完，才碰藍牙；接管後先透明、再觀察、最後注入。每一步不通過就停在那一步，先執行還原。

| 步驟 | 指令／動作 | 會改變的系統狀態 | 還原 | 通過／不通過 |
|---|---|---|---|---|
| I0 唯讀補查 | (1) 以 WDK 的 USBView 或自寫的唯讀工具傾印 device／configuration descriptor，記下 interface 數、端點位址、interface 1 的 alternate setting。(2) 讀 `Microsoft-Windows-Kernel-PnP/Configuration` 事件記錄，看這個 instance 每次開機列舉幾次（判斷韌體載入是否造成重新列舉，Q21）。(3) 讀 `System` 記錄中來源為 `ibtusb` 的事件。(4) 列出 AirPods 的音訊端點，確認 HFP 端點存在 | 無 | 不需要 | descriptor 與事件已記錄。descriptor 若與 issue #93 一樣無法通過驗證的跡象（例如 Windows 以外的工具報錯），先記下，I5 會直接驗證 [U4] |
| I1 備份 | 建立還原點；`pnputil /enum-drivers` 存檔；`reg export` 匯出該 instance 的 device 與 driver 登錄機碼；備妥非藍牙的鍵盤滑鼠；把 5.3 節與本表的還原指令印出或存在不需藍牙也能讀的地方 | 新增還原點與幾個檔案 | 不需要 | 資料齊全 |
| I2 安裝 usbip-win2 | 安裝釘選版本，安裝前確認該版的簽章說明 [U2]。**安裝會重啟所有 USB hub 並要求重開機** [U1]，藍牙也會短暫中斷 | 新增 `usbip2_ude`、`usbip2_filter` 與虛擬 HCD | 以其解除安裝程式移除後重開機 | 重開機後所有 USB 裝置與藍牙正常 |
| I3 用無關裝置驗證 server | 把一支不重要的 USB 隨身碟或滑鼠綁 WinUSB（同一份接管 INF 機制、不同的比對 ID），啟動原型 server，`usbip.exe attach -r 127.0.0.1 -b <busid>` [U1] | 該測試裝置改由 WinUSB 驅動，之後以虛擬裝置出現 | `usbip.exe detach -all` [U1]；`pnputil /delete-driver oemNN.inf /uninstall /force`；`pnputil /scan-devices` [U15] | loopback attach 成功（回答 Q12 的一半），測試裝置在虛擬 HCD 上可正常使用 |
| I4 接管 Intel radio | `pnputil /add-driver ApdHciBridge.inf`（**不加 `/install`**）[U15]，再以 Device Manager「讓我從清單挑選」只對 `USB\VID_8087&PID_0033\5&2AF8BBA2&0&14` 選用 | 實體 radio 改由 `winusb.sys` 驅動，**此時系統沒有藍牙** | Device Manager 對該裝置「回復驅動程式」或改選 Intel 的驅動；不行就 5.3 節 | 實體 radio 出現在「Universal Serial Bus devices」，driver 是 winusb |
| I5 透明轉送 | 啟動 bridge（透明模式），loopback attach | 虛擬 radio 出現 | `usbip.exe detach -all`，再依 I4 還原 | 全部成立才通過：(1) 虛擬 devnode 綁到 `oem117.inf`，`ibtusb` 載入；(2) 韌體載入、藍牙 radio 出現（記錄 ibtusb 事件與實體裝置是否重新列舉）；(3) 配對清單還在（Q16）；(4) AirPods 重新連上，A2DP 播放正常；(5) HFP 通話音訊正常（D4）；(6) 其他已配對裝置正常。issue #93 的「Invalid Configuration Descriptor」若出現，就在這一步停下 [U4] |
| I6 生命週期 | 依序做：停用再啟用實體裝置、睡眠喚醒、休眠喚醒、重開機（bridge 設為自動啟動）、停止 bridge service | 無新增 | 同 I5 | 每一項之後藍牙都在 60 s 內自行恢復，且沒有殘留的虛擬裝置 |
| I7 觀察模式 | 啟用 HCI 解析與 metadata 記錄（遮蔽表照 3.4 節） | 只多一份本機記錄檔 | 關閉觀察模式並刪除記錄 | 能從記錄回答：`HCI_Read_Buffer_Size` 的值、Windows 是否啟用 controller-to-host flow control、它的 local CID 配置模式、是否使用 `HCI_Flush`（Q13）；全程音訊不受影響 |
| I8 注入 | 啟用 credit 保留與 CID／identifier 規則，對 AirPods 現有的 ACL handle 發 L2CAP Connection Request（PSM 0x1001），送 handshake 與 0x0F | 與 AirPods 多一條 L2CAP 通道，不送任何設定命令 | 關閉注入 | 與 A4 相同的五項判準，且 Windows 的音訊與其他藍牙裝置不受影響 |
| I9 救援演練 | 不經由 bridge，完整執行 5.3 節的還原順序 | 回到 Intel 原生 driver | — | 藍牙完全恢復、配對仍在、`pnputil /enum-drivers` 中沒有殘留的接管 INF |

### 8.6 新增風險

| # | 風險 | 可能性 | 影響 | 緩解 | 決策者 |
|---|---|---|---|---|---|
| R13 | ibtusb 在沒有 ACPI companion 的虛擬裝置上啟動失敗，或在需要 `_PRR` 重設時卡住 | 中 | 致命（F-1 不成立） | I5 實測；不成立則試 F-2，再不成立就回到通用 dongle 或方案 A | 開發者 |
| R14 | usbip-win2 對 Intel radio 的 configuration descriptor 驗證失敗（AX201 8087:0026 在 Linux server 上匯出時出現「Invalid Configuration Descriptor」，維護者在 AX200 重現，2024-10 起未結）[U4] | 中 | 致命 | I0 先讀 descriptor；I5 實測；必要時把現象回報上游 issue（需專案擁有者核准後自行發出） | 開發者 |
| R15 | Windows Update 對實體 instance 套用新的 Intel 套件，蓋掉接管 | 高 | 高（bridge 失效，藍牙回到原生，AAP 消失） | D2 的狀態檢查與回報；是否限制 driver 更新由專案擁有者決定 | 專案擁有者 |
| R16 | HFP 走 audio offload，虛擬裝置上通話音訊失效 | 未知 | 高 | I0 確認端點、I5 實測 | 開發者 |
| R17 | 在日常使用的開發機上失去唯一的藍牙 radio | 中 | 中 | I1 備份、非藍牙輸入裝置、I9 演練、bridge 停止時自動 detach | 專案擁有者 |
| R18 | 實體 radio 在韌體載入或睡眠後重新列舉，導致虛擬裝置反覆出現、消失 | 中 | 中 | D3 的拆除規則；I6 量測恢復時間 | 開發者 |

### 8.7 新增未解問題

| # | 問題 | 怎麼回答 |
|---|---|---|
| Q20 | Windows 版 ibtusb 在沒有 ACPI companion 的裝置上能否啟動？它何時呼叫 `_PRR`？ | I5 實測並讀 `ibtusb` 事件 |
| Q21 | 正常開機時 Intel 控制器下載完韌體後，USB 端會不會重新列舉？[U20] | I0 的 Kernel-PnP 事件；I5 觀察實體裝置 |
| Q22 | 換綁 WinUSB 的過程中韌體是否保留（F-2 的前提）？ | 只在 F-1 失敗時才測 |
| Q23 | 要不要、以及用什麼方式阻止 Windows Update 對實體 instance 換 driver？各方式的副作用？ | **已決定（8.24）：不阻止；偵測後通知、一鍵修復** |
| Q24 | `Sco Support Type = 0` 的意義；這台機器的 HFP 是否 offload？ | I0、I5 |
| Q25 | usbip-win2 0.9.8.1 是否為 Microsoft 簽章？ | I2 之前讀 release 檔案本身的簽章 |

### 8.8 I0 結果（2026-11-30）

全部是唯讀查詢：descriptor 透過 root hub 的 `IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION` 讀取（與 USBView 相同的做法，這台機器沒有裝 USBView），其餘是事件記錄、PnP 屬性與登錄讀取。沒有改變系統狀態。下文的藍牙位址一律省略。

**(1) USB descriptor**

| 項目 | 值 |
|---|---|
| Device | `12 01 01 02 E0 01 01 40 87 80 33 00 00 00 00 00 00 01`：bcdUSB 2.01，class E0/01/01，bMaxPacketSize0 64，bcdDevice 0x0000，**iManufacturer／iProduct／iSerialNumber 全為 0**（沒有任何字串，也沒有序號），1 個 configuration |
| Configuration | wTotalLength 200，2 個 interface，bmAttributes 0xE0（self-powered、remote wakeup），100 mA。沒有 IAD |
| Interface 0 | E0/01/01，3 個端點：`0x81` interrupt IN 64、`0x02` bulk OUT 64、`0x82` bulk IN 64（bInterval 皆 1） |
| Interface 1 | E0/01/01，alternate setting 0–6，每個都是 `0x03` isoch OUT＋`0x83` isoch IN，間隔 1，wMaxPacketSize 依序 0、9、17、25、33、49、63，與 USB transport 規格的表一致 [U21] |
| BOS | `05 0F 0C 00 01 07 10 02 0E 04 00 00`：只有一個 USB 2.0 Extension capability，bmAttributes 0x0000040E（支援 LPM 與 BESL） |
| String 0 | `04 03 09 04`（只有 LANGID 0x0409） |

判讀：bulk 與 EP0 都是 64 bytes，所以是 full-speed 裝置（推論）。這是標準的 Bluetooth USB 配置，沒有看出明顯不合規格之處；issue #93 的「Invalid Configuration Descriptor」是否會在這顆上出現，只能在 I5 驗證 [U4]。Server 的 `OP_REP_DEVLIST`／`OP_REP_IMPORT` 與 descriptor 回應可以直接用這份資料。因為沒有序號，虛擬裝置的 instance ID 也會是位置衍生的，每次 attach 到不同的虛擬 port 就可能是新的 devnode（推論；對應 Q16）。

**(2) Kernel-PnP 事件：無法回答 Q21。** `Microsoft-Windows-Kernel-PnP/Configuration` 對這個 instance 只有 6 筆，全是 driver 安裝事件（400／403／410，2026-07-16、2026-08-21，套件在 `oem118`／`oem121`／`oem117` 之間切換），沒有每次開機的列舉紀錄。韌體載入後是否重新列舉仍要在 I5 觀察。這些事件另外證實 8.1 節的判斷：Windows 會在 Intel 的幾個套件之間換來換去，而且每次都要求重開機（403）。

**(3) `ibtusb` 事件：** System 記錄中沒有任何來源為 `ibtusb` 的事件。BTHUSB 有：一次「命令逾時，介面卡沒有回應」（2026-09-22，警告）、多次「無法在本機介面卡上儲存連結金鑰」（資訊）、對 iPhone 的相互驗證失敗（錯誤，7 次）。這些可以當作接管前的基準：I5 之後出現的新事件才算回歸。

**(4) 音訊端點與 radio 參數**

- AirPods 有 A2DP（`{0000110B-…}`）、AVRCP、HFP（`{0000111E-…}` Hands-Free AG，與 `BTHHFENUM\BTHHFPAUDIO` 的耳機端點）。HFP 走 inbox 的 BTHHFENUM。從這些資料仍看不出 SCO 是走 USB isochronous 還是 offload（Q24 未解）。
- radio 的 `Device Parameters` 另有 `SCO Max Channels = 2`、`DeviceSelectiveSuspended = 1`、`FWVersion`（ibtusb 記錄的韌體版本）、`RadioState = 2`、`EnumerationRetryCount = 0`。`DeviceSelectiveSuspended = 1` 已用來修正 D3。

**(5) 額外發現：AirPods 的 SDP 有發布 AAP service（回答 Q3，也回答方案 A 的 P-1）**

已配對的 AirPods（model id `PID&2030`）底下有一個名為「AAP Server」的節點：`BTHENUM\{74ec2172-0bad-4d01-8f77-997b2be0722a}_VID&0001004c_PID&2030`，compatible ID 是 `BTHENUM\{74ec2172-0bad-4d01-8f77-997b2be0722a}`，parent 是 `BTH\MS_BTHBRB`，狀態 OK、沒有綁任何 driver（raw PDO）。iPhone 底下則有「AAP Client」（`{1FF31936-572E-4B36-A2BF-B2409B1AA6F4}`）。

- 對方案 C：沒有影響，C 不經過 BthEnum。
- 對方案 A：3.3 節的頭號技術未知（R3、Q1、Q3）以最好的結果解開。A0 的通過條件「看到 `BTHENUM\{74ec2172-…}` 節點」已成立，profile driver 的 INF 可以直接比對這個 compatible ID，不需要 P-2 或 P-3。A 剩下的關卡只有簽章（R1、R2）。這是事實紀錄，不改變方案 C 的決定。
- 節點掛在 `BTH\MS_BTHBRB` 下，所以它在 C 的虛擬 radio 上也會重新出現（推論），之後若要回到 A 不受 C 的實驗影響。

### 8.9 I1 結果（2026-11-30）

備份放在 repo 之外的 `C:\Users\User\Desktop\Project\ApdBluetoothBackup\2026-11-30\`，不進版本控制。

| 項目 | 狀態 |
|---|---|
| Driver 與裝置清單 | 已存：`pnputil /enum-drivers`、`/enum-devices /class Bluetooth /drivers`、radio 的 `/drivers /stack /properties`、`Get-PnpDevice -Class Bluetooth` 的 CSV |
| 登錄機碼 | 已匯出（只供比對，不可直接匯入）：radio 的 Enum 機碼、driver 機碼 `{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\0000`、`ibtusb` 與 `BTHUSB` 服務機碼 |
| 非藍牙輸入裝置 | 已確認：3 個鍵盤、3 個滑鼠 HID 介面全部在 USB 上（兩個 USB 裝置，其中一個經 USB hub），沒有藍牙輸入裝置。它們與 radio 同在 `USB\ROOT_HUB30` 下，所以 I2 安裝 usbip-win2 重啟 hub 時會短暫斷線 [U1] |
| 救援說明 | 已寫成 `RESCUE.txt`，內容是 5.3 節套上這台機器的實際 instance ID 與 INF 名稱 |
| 還原點 | 已建立：#236「pre-ApdHciBridge I1」，2026-11-30 10:00（專案擁有者以提升權限執行 `New-RestorePoint.ps1`，結果在 `restore-point.log`）。C: 的系統保護開啟，陰影複製上限 19.1 GB；前兩個還原點是 Windows Update 建立的 #234、#235 |

### 8.10 I2 前置：usbip-win2 的版本與簽章（Q25，2026-11-30）

資料來自 GitHub releases API 的 release body 與 asset digest [U3]、0.9.8.1 的 wiki release notes [U25]、OSSign 的 mirror repo [U26]。沒有下載任何 binary。

| 版本 | 發布日 | 簽章（依 release notes） | 與本案相關的內容 |
|---|---|---|---|
| 0.9.7.5 | 2026-01-31 | **x64 WHLK 認證**，附 Certification Report；installer 與所有 binary 由 Microsoft 簽章（OSSign 建置） | 沒有下一列的 Full-speed 修正 |
| 0.9.7.7 | 2026-04-21 | Attestation 簽章 | **修正 Low／Full-speed 裝置的「Invalid Configuration Descriptor」**，這正是 issue #93 的症狀 [U4]；這顆 Intel radio 是 full-speed（8.8 節）。另修正 high IRQL 存取 paged memory 的 BSOD |
| 0.9.7.8 | 2026-07-04 | 未註明 | 作者自己標註有記憶體毀損與 BSOD 的 bug，建議改用前一版 |
| 0.9.8.0 | 2026-09-07 | 未註明 | 修正 0.9.7.8 的 BSOD；新增 WSK event callback 接收模式（`--receive-mode=low-latency`，適合小量高頻的資料） |
| 0.9.8.1（最新） | 2026-09-27 | **不明**：release body 附 Microsoft Hardware Certification Report 連結（只有 HLK 送審才有報告，推論為 WHLK）；但 wiki 的 installer 段落寫它會檢查 kernel test signing、未開啟時警告使用者，uninstaller 會移除測試憑證。這可能只是給 test 建置用的邏輯，也可能表示這版是 test 簽章 | 作者註明是 AI 輔助 code review 的結果、100 個 commit、可能有回歸；新增 configuration descriptor 邊界檢查；修正 loopback 上的 `FD_CONNECT` 處理。序號覆寫的修正（a2a1159）不在這版 |

- OSSign 的 mirror repo 沒有任何 release；README 說簽好的 driver 由作者發布在上游 [U26]。
- x64 installer 的 SHA-256（GitHub `digest` 欄位）：0.9.8.1 `38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a`（26,083,632 bytes）；0.9.7.7 `51620fa5f9f8be5932bc9d786deee557ce06d5407a99cab490dcfac71f185fea`（33,226,344 bytes）[U3]。
- **結論：Q25 從文字無法定案。** 0.9.8.1 若是 test 簽章，就違反「不得要求 test mode」的規則，開發機也不能用（D5 的前提是不改開機設定）。要定案必須檢查 binary：installer 的 Authenticode，以及其中 `.cat` 的簽章者與 EKU。WHQL 與 attestation 的簽章者都是「Microsoft Windows Hardware Compatibility Publisher」，要靠 EKU 區分：`1.3.6.1.4.1.311.10.3.5`（Windows Hardware Driver Verification）對應 WHQL，`1.3.6.1.4.1.311.10.3.5.1`（Attested Verification）對應 attestation（未重新查證）。
- **Binary 檢查（經專案擁有者同意下載，未執行）：** `USBip-0.9.8.1-x64.exe` 存在 `C:\Users\User\Desktop\Project\ApdBluetoothBackup\downloads\usbip-win2-0.9.8.1\`，SHA-256 與 GitHub digest 相符。Installer 的 Authenticode 有效，簽章者是 `Cloudyne Systems (Scheibling Consulting AB)`（瑞典，EV，GlobalSign GCC R45 EV CodeSigning CA 2020），以 Microsoft 的 timestamp 服務加註時間。這不是測試憑證，也不是 Microsoft 簽章；它與 OSSign 的關係沒有一手來源（推論：OSSign 以這張 EV 憑證送 Partner Center）。Payload 以 Inno Setup 7.0.0.3 壓縮，raw bytes 中找不到任何 `.cat` 或簽章者字串，所以 driver 的簽章仍看不到。
- **原始碼檢查：** 在 `v.0.9.8.1` tag 的 `userspace/innosetup/setup.iss` 中，`#define TEST_SIGNED_DRIVERS` 是開著的；但 `v.0.9.7.5`（WHLK、Microsoft 簽章）、`v.0.9.7.7`、`v.0.9.8.0` 的 tag 也完全一樣，同檔第 64 行註明「since 0.9.7.5 不再為 GitHub release 安裝測試憑證」。所以這個 define 是開發預設值，release 建置時會改掉，原始碼不能代表發行版。wiki 提到的 test signing 檢查就是這段程式碼，不代表這一版是 test 簽章。
- **安全的偵測方式：** `InitializeSetup()` 只呼叫 `check_test_sign_mode()`。若發行版是 test 簽章建置，而本機沒開 test signing（本機確實沒開），installer 會在做任何變更**之前**跳出「Run Bcdedit.exe -set TESTSIGNING ON」並結束。所以 I2 開啟 installer 時，看到這個訊息就代表是 test 簽章，什麼都沒改，直接停下；看到安裝精靈則代表不是 test 簽章。WHLK 與 attestation 的區分要等安裝後讀 Driver Store 中 `usbip2_ude`、`usbip2_filter` 的 `.cat` EKU（重開機之前就能讀）。
- **Q25 的答案（I2 後確認）：** 0.9.8.1 x64 的 driver 是 WHQL（WHLK）簽章，見 8.11 節。
- 版本取捨（決策前的推論，已選 0.9.8.1）：0.9.7.7 是 Full-speed 修正之後、BSOD bug 之前的最後一版，風險最清楚，但只有 attestation 簽章（R1 的政策模糊）。0.9.8.1 若確認是 WHLK，簽章最好，但有作者自承的回歸風險。0.9.7.5 簽章最好，卻缺 Full-speed 修正，對這顆 radio 不適用。

### 8.11 I2 結果（2026-11-30）

專案擁有者以系統管理員身分執行 `USBip-0.9.8.1-x64.exe`，沒有出現 test signing 的警告，直接進入安裝精靈。系統在 10:18 重新開機（installer 要求重開機 [U1]）。之後以 `Check-UsbipSigning.ps1`（唯讀，存在備份資料夾）檢查。

| 項目 | 結果 |
|---|---|
| Driver 套件 | `usbip2_filter.inf_amd64_2af67c4689565fb6`、`usbip2_ude.inf_amd64_bcfb5e9b79f800fa` |
| 簽章 | 兩個套件的 `.cat` 與 `.sys` 都是 Valid，簽章者「Microsoft Windows Hardware Compatibility Publisher」，issuer「Microsoft Windows Third Party Component CA 2012」 |
| EKU | `1.3.6.1.4.1.311.10.3.5`（Windows Hardware Driver Verification）、`1.3.6.1.4.1.311.10.3.39`（Windows Hardware Driver Extended Verification）、Code Signing。沒有 attestation 的 EKU，所以這是 **WHQL（WHLK）簽章**，Q25 結案。這也符合 release body 附 Certification Report 的事實 [U3] |
| 測試憑證 | LocalMachine 的 Root 與 TrustedPublisher 中沒有 USBip 憑證 |
| 虛擬 host controller | `ROOT\USB\0000`「USBip 3.X Emulated Host Controller」，狀態 OK |
| 服務 | `usbip2_filter`、`usbip2_ude` 皆為 Start=3（demand），從 Driver Store 載入。重開機後 `usbip2_filter` 沒有掛在任何現存裝置或 class 上（推論：它只在 USB/IP 裝置出現時才會用到） |
| Intel radio | 仍是 `oem117.inf`＋`ibtusb`，狀態 OK，沒有被 usbip-win2 動到 |
| 其他 | 沒有任何有問題代碼的現存裝置；6 個鍵盤滑鼠 HID 介面正常；AirPods 與 iPhone 的藍牙節點 OK；開機後 System 記錄中沒有 usbip／BTH／USB／ibtusb／Kernel-PnP 的錯誤或警告 |

**I2 通過。** 對方案 C 的意義：使用者端依賴的兩個第三方 kernel driver 是 WHQL 簽章，不需要 test mode，符合專案擁有者的規則；R1 的 attestation 政策模糊對這一版不適用。剩下的 usbip-win2 風險是作者自承的回歸（0.9.8.1 的大量 AI 輔助修改）與 issue #93 是否在這顆 radio 上重現 [U4]，兩者都在 I3、I5 驗證。

### 8.12 I3 結果（2026-11-30）：原型 server 通過

**程式（分支 `proto/hci-bridge`，`Tools/ApdHciBridge/`，未 commit）**

| 檔案 | 內容 |
|---|---|
| `UsbIpProtocol.*` | 純 USB/IP codec：OP_REQ/REP_DEVLIST、OP_REQ/REP_IMPORT、CMD/RET_SUBMIT、CMD/RET_UNLINK、setup packet 解析、特殊控制請求分類。日後的 `apd_usbip` |
| `UsbDescriptors.*` | 純 descriptor 解析：interface → alternate setting → endpoint，畸形或截斷的 descriptor 回 `nullopt` |
| `WinUsbDevice.*` | 以 PnP instance ID 開啟裝置；**function driver 不是 WinUSB 就拒絕開啟**；每個 interface 一個 WinUSB handle；追蹤目前的 alternate setting |
| `UsbIpServer.*` | 只聽 127.0.0.1（`SO_EXCLUSIVEADDRUSE`），一次一個 session；所有傳輸都走 overlapped I/O，完成由 I/O completion port 回報；一把 mutex 同時保護待完成表與 socket 寫入，所以 RET_SUBMIT 不會跑到「決定 unlink」之前 |
| `Tests/UsbIpProtocolTests.cpp` | 以 kernel 文件的 CmdIntrIN／RetIntrIn 範例、本機量到的 Intel 與 MSI descriptor 驗證；全部通過 |

協定事實的來源：kernel 的 USB/IP protocol 文件 [U8]，以及經 GitHub API 讀取的 `include/uapi/linux/usbip.h`、`include/uapi/linux/usb/ch9.h`、`drivers/usb/usbip/stub_rx.c`、`stub_tx.c`、`usbip_common.c`（GPL-2.0，只取事實，沒有複製程式碼）。重點：

- 文件的欄位說明寫「非 ISO 時 `number_of_packets` 為 0xFFFFFFFF」，但同一頁的範例封包是 `start_frame = 0xFFFFFFFF`、`number_of_packets = 0`。Linux stub 把 CMD 的這兩個值原樣放進 URB，再原樣回在 RET 中，所以 server 照做：原樣回傳 client 送來的值，是否為 ISO 改由端點類型判斷。
- 特殊控制請求比照 Linux stub：CLEAR_FEATURE(ENDPOINT_HALT) → `WinUsb_ResetPipe`；SET_INTERFACE → `WinUsb_SetCurrentAlternateSetting`；SET_CONFIGURATION 只接受目前已選的 configuration（WinUSB 不能換）；hub-class 的 SET_FEATURE(PORT_RESET) 回報成功但**實際沒有重設**（WinUSB 沒有 port reset）。這一點在 I5 要特別看：ibtusb 若靠 port reset 重載韌體就會失效（Q20 相關）。
- WinUSB 對 interface 為對象的控制請求會把 wIndex 低位元組改成所用 handle 的 interface 號碼，所以 server 依 wIndex 選對應的 interface handle。
- Unlink：URB 還在進行時取消，完成時改回 RET_UNLINK（帶 URB 的 status，通常是 -ECONNRESET），不送 RET_SUBMIT；URB 已完成時直接回 RET_UNLINK status 0。
- 尚未實作：isochronous（回 -ENOSYS），I5 的 SCO 才需要；`URB_ZERO_PACKET` 旗標（WinUSB 只有整條 pipe 的 policy）。

**已在本機驗證（唯讀）：** `/W4` 無警告；測試通過；`--list` 回報目前沒有 WinUSB 裝置；對 MSI 裝置（HidUsb）與 Intel radio（BTHUSB）的開啟都被拒絕，所以這支程式碰不到還在原生 driver 上的藍牙。

**測試裝置：** 主機板的 MSI Mystic Light RGB 控制器 `USB\VID_1462&PID_7D99\7D9924101807`（root hub port 9）。USB 1.1 full-speed、單一 HID interface、interrupt IN `0x81` 與 OUT `0x02`（64 bytes）、有字串 descriptor；沒有任何 MSI 軟體在執行。它和 Intel radio 一樣是 full-speed，所以也能先驗證 0.9.7.7 的 Full-speed descriptor 修正。換綁的代價只是暫時無法調整主機板燈效。

**綁定方式（第一次嘗試失敗）：** 原本打算用 inbox `C:\Windows\INF\winusb.inf` 的通用「WinUsb Device」model（`USB\MS_COMP_WINUSB`），在 Device Manager 以「從磁片安裝」選用。實測清單裡找不到它，10:51:59 的 Kernel-PnP 事件顯示裝置只是重新裝回 `input.inf`。原因（推論）：「從磁片安裝」只列出與裝置目前 class 相同的 driver，這個裝置是 HIDClass，`winusb.inf` 是 USBDevice class；而 WinUSB 的通用 model 比對的 ID 這個裝置又沒有，所以也不在相容清單裡。

**綁定方式（改用）：** `Tools/ApdHciBridge/Driver/MsiTest/` 的自製 INF `ApdWinUsbTest.inf`，只比對 `USB\VID_1462&PID_7D99`，以 `Include=winusb.inf`／`Needs=WINUSB.NT` 使用 inbox 的 winusb.sys，套件裡沒有任何 binary。x64 上 PnP 仍要求套件的 catalog 有受信任的簽章 [S13]，所以 `Install-TestDriver.ps1`（需系統管理員）會：

1. 以 `makecat` 產生 catalog（已在本機以不需權限的方式試跑成功；INF 也以 SetupAPI 開啟驗證過）。
2. 建立自簽憑證：只有 Code Signing EKU、30 天到期、私鑰不可匯出。
3. 簽完這一個 catalog 後**立即刪除私鑰**，此後任何人都無法再用這張憑證簽任何東西。
4. 把公開憑證加入 LocalMachine 的 Root 與 TrustedPublisher。
5. `pnputil /add-driver`，再以 `UpdateDriverForPlugAndPlayDevices`（`INSTALLFLAG_FORCE`）只對這個 hardware ID 強制套用。`input.inf` 是 Microsoft 簽章，排名會贏過非 WHQL 的套件，所以必須強制（推論，依 [U16]）。本機只有一個裝置符合這個 hardware ID。

還原：同資料夾的 `Uninstall-TestDriver.ps1`（刪除套件讓裝置回到 `input.inf`，並從兩個存放區移除憑證）。紀錄與狀態檔寫在 `ApdBluetoothBackup\2026-11-30\`。這套作法與 I4 接管 Intel radio 時要用的相同，所以 I3 也順便驗證了 I4 的安裝路徑。

**I3 實測結果（10:59 起）**

| 項目 | 結果 |
|---|---|
| 安裝 | 專案擁有者以提升權限執行 `Install-TestDriver.ps1`：catalog 簽章、`signtool verify /pa` 通過、私鑰已刪除（CurrentUser\My 與 LocalMachine\My 都已沒有這張憑證；Root 與 TrustedPublisher 中只有公開憑證，thumbprint `21920C76…2B67`，2026-12-30 到期）；套件發布為 `oem154.inf`；MSI 裝置改為 WinUSB，不需重開機 |
| `--list` | 回報 `USB\VID_1462&PID_7D99\7D9924101807` |
| `usbip list -r 127.0.0.1` | 正確解出我們的 DEVLIST：1-1、1462:7d99、一個 HID interface（03/00/00） |
| `usbip attach -r 127.0.0.1 -b 1-1` | **成功，不需要系統管理員**；`usbip port` 顯示 Full Speed(12Mbps)、zero-copy 接收模式。**Q12 的 loopback 部分：可行** |
| 列舉 | usbip-win2 經 USB/IP 讀 device descriptor、configuration（255 → 41 bytes）、字串，約 5 s 後再讀一輪，接著 `SET_CONFIGURATION 1`；全部 status 0。虛擬裝置 `USB\VID_1462&PID_7D99\2&3B7C36A2&0&1` 狀態 OK。**Full-speed 裝置沒有出現 issue #93 的「Invalid Configuration Descriptor」**（R14 對 full-speed 的部分降低） |
| detach | `usbip detach -p 1` 後 bridge 記錄 session 結束、取消未完成的傳輸、沒有卡住；虛擬 devnode 消失，bridge 回到 listen；再次 attach 得到**同一個 instance ID**（位置衍生，port 1） |

**D2 的預測得到實證：** 虛擬裝置的 hardware ID 與實體相同，所以 Windows 把 `oem154.inf`（WinUSB）裝到虛擬裝置上，而不是 HID。更值得注意的是：在全新的 devnode 上，**自簽、以 hardware ID 比對的套件贏過 Microsoft 簽章、以 compatible ID 比對的 `input.inf`**，而在實體裝置上卻需要 `INSTALLFLAG_FORCE` 才換得過去（推論：既有 devnode 的換裝與全新 devnode 的排名走不同的路徑，或 identifier score 在這裡比簽章的差距更重要；[U16] 沒有讀到能解釋的段落）。對 I4 的含意：接管 INF **絕對不能**以 hardware ID 比對 Intel radio，否則虛擬 radio 也會被 WinUSB 綁走；只比對 compatible ID 的設計要在 I5 確認 Intel 的 `oem117.inf`（hardware ID、WHQL）仍會贏。

**事故：換錯裝置（11:03）。** 為了測 interrupt 傳輸，請專案擁有者在 Device Manager 把**虛擬**裝置改回 HID，結果 11:03:13 改到的是**實體**裝置（兩者同名「MYSTIC LIGHT」）。實體裝置的 WinUSB 被拿掉，bridge 在沒有任何記錄的情況下結束（背景工作回報 exit code 4，不是程式自己的退出碼，System／Application 記錄也沒有 crash 事件；確切原因未查明），虛擬裝置也跟著消失。系統其餘部分沒有受影響。教訓與修正：

- **要求使用者在同名裝置之間手動挑選是設計錯誤。** 改為 bridge 的測試專用選項 `--test-product-id`：在 DEVLIST／IMPORT 與 GET_DESCRIPTOR(DEVICE) 的回應中改報另一個 idProduct，虛擬裝置就不再符合 `oem154.inf`，Windows 會自動依 compatible ID 綁上 HID。這個選項對 wireless-controller class（0xE0）的裝置一律拒絕，因為 Intel radio 必須保留真實 ID 才會配到 ibtusb。
- **bridge 沒有處理 PnP 移除**，3.4 節本來就要求這件事。現在以 `CM_Register_Notification`（`CM_NOTIFY_FILTER_TYPE_DEVICEHANDLE`）監看裝置：收到 query-remove、remove-pending 或 remove-complete 時停止服務、等 session 取消並收完所有傳輸、關閉全部 WinUSB handle 與檔案 handle，以 exit code 3 結束，不會用開著的 handle 擋住 driver 變更。這也是 D3「實體裝置任何一次移除都要拆掉整條 session」在 I5 需要的行為。
- `Rebind-TestDriver.ps1`：沿用已簽章、已發布的 `oem154.inf`，只把實體裝置重新強制綁回 WinUSB；不建新憑證、不動憑證存放區；虛擬裝置還在線上時拒絕執行，避免強制安裝落到虛擬裝置上。

**I3 第二輪（11:25 起，`--test-product-id 7D9F`）：資料路徑通過**

| 項目 | 結果 |
|---|---|
| 重新綁定 | `Rebind-TestDriver.ps1`：HidUsb → WINUSB，不需重開機 |
| 自動綁 HID | 虛擬裝置 `USB\VID_1462&PID_7D9F\7D9924101807` 自動裝上 `input.inf`（「USB 輸入裝置」），子節點「HID-compliant device」也 OK；不需要任何手動挑選 |
| HID 啟動流量 | 描述元與 SET_CONFIGURATION 之後：class 請求 SET_IDLE（無資料階段）、HID report descriptor（254 bytes，與 HID class descriptor 的 `wDescriptorLength = 0x00FE` 一致）、兩個 interrupt IN（`0x81`）讀取掛著等待 |
| UNLINK（真實 client） | HID 閒置約 6 s 後 unlink 兩個掛著的讀取；兩者都以 -104（Win32 995）完成，回 RET_UNLINK、沒有 RET_SUBMIT |
| 唯讀探測 | 開啟虛擬 HID 裝置後 HID 恢復：再送 SET_IDLE、重新掛兩個 interrupt IN；8 個 GET_REPORT(feature)（report ID 82、83、128–130、160–162，interface 為對象的 class 請求）全部成功，資料階段短於上限（185／242 of 761），interrupt IN 在 3 s 內沒有資料（閒置的 RGB 控制器本來就不會主動送） |
| 未測 | interrupt OUT：刻意不對 RGB 控制器寫入任何資料 |
| detach | session 正常結束；虛擬裝置消失；bridge 繼續 listen |

**PnP 移除測試（11:28）：** attach 中由專案擁有者以提升權限執行 `pnputil /restart-device "USB\VID_1462&PID_7D99\7D9924101807"`。bridge 收到 `CM_NOTIFY_ACTION_DEVICEQUERYREMOVE`（action 2），1 ms 內停止服務、結束 session、關閉所有 handle，以 exit code 3 結束；`pnputil` 沒有被開著的 handle 擋下，實體裝置重新啟動後仍是 WINUSB、狀態 OK；虛擬裝置隨 session 消失。**通過。**

**I3 結論：通過。**（I4 的準備見 8.13 節。） 控制傳輸（標準、class、interface 對象、短資料階段）、interrupt IN、UNLINK、SET_CONFIGURATION 的處理、loopback attach/detach、PnP 移除時主動釋放裝置，全部在真實的 usbip-win2 client 下運作。I5 還缺的是 isochronous（SCO）與 bulk（ACL）；bulk 與 interrupt 在 WinUSB 上走同一組 ReadPipe／WritePipe，風險較低（推論）。

### 8.13 I4 準備（2026-11-30）：接管 Intel radio

**檔案（`Tools/ApdHciBridge/Driver/`）**

| 檔案 | 內容 |
|---|---|
| `IntelTakeover/ApdHciBridge.inf` | `Include=winusb.inf`／`Needs=WINUSB.NT`；**只比對 compatible ID** `USB\COMPAT_VID_8087&Class_E0&SubClass_01&Prot_01`（限 Intel 的 Bluetooth class 裝置，不會套到其他廠牌的 dongle）；`DeviceIdleEnabled = 0`（D3：USB/IP 沒有 suspend，實體 radio 必須一直醒著） |
| `DeviceDriver.psm1` | D2 的「單一 devnode 指定 driver」：以 `DI_ENUMSINGLEINF` 只從指定的 INF 建 driver 清單，再以 `DiInstallDevice` 只裝到指定的 instance ID，不受排名影響、不碰其他裝置。另有不安裝的 `Get-DeviceDriverCandidates` |
| `IntelTakeover/Install-Takeover.ps1` | 需系統管理員。前置檢查（radio 必須在 `oem117.inf` 上、bridge 與 usbip 都在、沒有藍牙鍵盤滑鼠、還原點存在）→ catalog → 新的自簽憑證（30 天、只有 Code Signing、簽完即刪私鑰）→ Root＋TrustedPublisher → `pnputil /add-driver`（**不加 `/install`**）→ `DiInstallDevice` 只裝到 `USB\VID_8087&PID_0033\5&2AF8BBA2&0&14` |
| `IntelTakeover/Restore-IntelDriver.ps1` | 需系統管理員。`usbip detach --all` → 以 `DiInstallDevice` 指定回 `oem117.inf` → 刪除接管套件（若指定失敗，刪除本身也會讓 Windows 重新排名而裝回 `oem117`）→ 移除憑證。RESCUE.txt 已加上這支腳本 |

需要新的憑證，因為 I3 那張的私鑰已刪除；這是刻意的取捨：每個套件一張、用完即毀，而不是保留一把能持續簽章的私鑰。

**已在本機驗證（不需權限、未改變系統）**

- `Get-DeviceDriverCandidates` 對真實的 Intel devnode：`ApdHciBridge.inf` → 提供「APD HCI bridge radio (Intel, WinUSB)」，所以 compatible ID 比對成立；`oem117.inf` → 提供「Intel(R) Wireless Bluetooth(R)」，所以還原路徑成立；`oem154.inf`、`input.inf` → 不提供任何 driver。radio 前後都仍是 `oem117.inf`。
- 三支腳本語法正確；`makecat` 試跑成功；INF 以 SetupAPI 開啟無誤；前置檢查中的藍牙輸入裝置數為 0。
- **第一次執行失敗，未改變任何東西：** 試跑是在 PowerShell 7（.NET）做的，專案擁有者以 Windows PowerShell 5.1（.NET Framework）執行，而後者同時有 `System.Runtime.InteropServices.FILETIME` 與 `...ComTypes.FILETIME`，`Add-Type` 因名稱模稜兩可而在載入模組時失敗；腳本在建立憑證之前就結束（已確認：沒有憑證、沒有套件、沒有狀態檔、radio 仍在 `oem117.inf`）。修正為以兩個 `uint` 表示 FILETIME，並改在 `powershell.exe` 5.1 下重做所有試跑：模組載入成功，`SP_DEVINFO_DATA`／`SP_DEVINSTALL_PARAMS`／`SP_DRVINFO_DATA` 的封送大小為 32／584／1568，與原生 x64 一致，兩個 INF 對 Intel devnode 的比對結果與先前相同。**教訓：會以 5.1 執行的腳本，試跑必須用 5.1。**

### 8.14 I4 結果（2026-11-30 11:48）

- `Install-Takeover.ps1` 第二次執行成功：新憑證 thumbprint `05593229…2537`（2026-12-30 到期），私鑰已刪除；套件發布為 `oem155.inf`；`add-driver` 之後 radio 仍是 `oem117.inf`（證實不加 `/install` 時 Windows 不會自行套用）；`DiInstallDevice` 只裝到實體 radio，回報 **reboot required**。
- 裝置屬性顯示 `oem155.inf`、service WINUSB、沒有 lower filter，但 **`DevNodeStatus` 帶 `DN_NEED_RESTART`，`pnputil /stack` 顯示實際執行中的仍是 BTHUSB＋ibtusb**，`BTH\MS_*` 子節點也都還在：新 driver 只是設定好、還沒載入，藍牙其實仍由 Intel 的 driver 運作。bridge 的 `WinUsb_Initialize` 因此回 `ERROR_NOT_SUPPORTED`（50）。推論：BTHUSB／ibtusb 的 stack 拒絕當場停止（藍牙服務或 profile driver 持有它），所以只能重新啟動裝置或重開機。
- **D2 的排名實證：** 同一份輸出列出 Windows 對這個裝置的排名：`oem117.inf`（Intel、hardware ID）`00FF0000`「Best Ranked」，`oem155.inf`（我們、compatible ID）`00FF2000`「Outranked」。所以全新的虛擬 radio 依排名應該會拿到 Intel 的套件，正是 F-1 所需（I5 實測確認）。
- **誰擋住了停止：** System 記錄的 Kernel-PnP 事件 225 指出 **`bthserv`**（Bluetooth Support Service，`svchost -k LocalService -s bthserv`）在 11:48:21 停止了這個裝置的移除。專案擁有者之後以 `pnputil /restart-device` 重啟，同樣沒有生效（stack 仍是 BTHUSB > ibtusb > ACPI > USBHUB3）。
- 修正：`Restart-Radio.ps1` 先停 `bthserv`（`-Force` 會一併停掉依賴它的 `BluetoothUserService_*`）、重啟裝置、再啟動 `bthserv` 與原本在跑的依賴服務；同樣的步驟也併入 `Install-Takeover.ps1`，日後的接管不會再停在 `DN_NEED_RESTART`。對 D3 的意義：在實體 radio 仍由原生 stack 驅動時，任何換 driver 的動作都要先讓 `bthserv` 放手；接管之後，實體 radio 上只有 WinUSB 與 bridge，`bthserv` 只會開虛擬 radio（推論）。
- `Restart-Radio.ps1`（11:53）照設計執行：停 `bthserv` → `pnputil /restart-device` 被拒，訊息為「裝置正在等待系統重新開機以完成先前的操作」→ 啟動 `bthserv` 與 1 個依賴服務 → 正確回報 NOT LOADED。**一旦 devnode 帶著待重開機旗標，`pnputil` 就不再允許重啟它**，停掉 `bthserv` 也無濟於事；必須重開機。併入 `Install-Takeover.ps1` 的 `bthserv` 處理是在 `DiInstallDevice` 之前就讓它放手，所以能避免進入這個狀態（推論，下次接管時驗證）。
- 又一個 5.1 的陷阱：5.1 以 ANSI code page 讀沒有 BOM 的 `.ps1`，腳本中的中文字串（用來比對 `pnputil` 的在地化標籤「堆疊」）會變成 `??` 而讓 regex 失效。改為以字碼組出標籤；`Driver/` 下所有腳本與 INF 現在都是純 ASCII（已逐檔檢查）。
- **重開機後（11:54:52）I4 通過：** 實際執行中的 stack 為 WINUSB > ACPI > USBHUB3，待重開機旗標已清除，`BTH\MS_*` 子節點全部消失（藍牙關閉），6 個鍵盤滑鼠介面正常，bridge `--list` 看得到 radio。

### 8.15 I5 第一輪結果（2026-11-30 12:01）：透明轉送

bridge 以 `--verbose` 開啟實體 radio（只記 metadata），`usbip list` 顯示「Intel Corp. : AX211 Bluetooth (8087:0033)」、兩個 E0/01/01 interface；`usbip attach` 成功、Full Speed。

| 判準（8.5 I5） | 結果 |
|---|---|
| (1) 虛擬 devnode 綁到 `oem117.inf`，ibtusb 載入 | **通過。** `USB\VID_8087&PID_0033\2&3B7C36A2&0&1`「Intel(R) Wireless Bluetooth(R)」，`oem117.inf`、BTHUSB＋lower filter `ibtusb`，狀態 OK。實體 radio 仍是 `oem155.inf`／WINUSB。8.14 的排名預測成立，D2 的設計（接管 INF 只比對 compatible ID）證實可行 |
| (2) 韌體載入、藍牙 radio 出現 | **通過。** 冷開機後實體控制器在 WinUSB 下沒有任何 driver 碰過，所以韌體一定是虛擬 radio 上的 ibtusb 經由 bridge 下載的：約 2.9 s 內 2,909 筆 bulk OUT（`0x02`）、77 筆 control OUT；之後出現第二次 SET_CONFIGURATION（推論：控制器切換到 operational firmware 後 host 重新設定）。ibtusb 在虛擬 instance 記錄的 `FWVersion` TLV 與接管前在實體 instance 記錄的**逐位元組相同**，其中 `1C 01 03` 為 image type 3（operational，依 [U20] 的定義）。`BTH\MS_BTHBRB`、`MS_BTHLE`、`MS_RFCOMM`、`MS_BTHPAN` 重新出現；BTHUSB 事件 18 與接管前的基準相同。**F-1 成立；R13（沒有 ACPI companion 時 ibtusb 無法啟動）在這顆 radio 上沒有發生；Q20 的前半回答為「可以啟動」，`_PRR` 是否會被呼叫仍未知** |
| (3) 配對清單還在（Q16） | **通過。** AirPods 與 iPhone 的配對節點都在、狀態 OK。推論：配對以本機 radio 的藍牙位址為鍵，虛擬 radio 的位址與實體相同 |
| (4) 連線與 A2DP | **通過。** 使用者確認播放聽起來正常、沒有察覺斷音。 13:40:11 在「設定 → 藍牙」按「連線」（省電仍開著，虛擬 radio 原本在 D2）：BTHUSB 立即把虛擬 radio 喚回 D0，先有一串 HCI command／event，13:40:14 起出現 ACL（bulk `0x02`）流量；AirPods 的 A2DP 與 Hands-Free 音訊端點都出現、狀態 OK。13:40:38 起 ACL OUT 穩定在每秒約 47 筆、約 32 KB/s（約 256 kbit/s；以位元率推論是 AAC，未驗證），每筆送出約 1 ms 內完成；7 byte 的 event 佔多數（推論：Number Of Completed Packets）。13:40:48–49 有一次約 0.7 s 的空檔，原因不明（使用者沒有聽到斷音，推論是暫停或切歌）。沒有任何錯誤 |
| (5) HFP | **實作 isochronous 轉送後通過**（14:48）：錄音有聲音、HFP 期間音樂不中斷（音質降為 HFP）、結束後自動回到 A2DP。之前兩輪的失敗見表後的說明 |
| (6) 其他裝置 | **通過（只測了已配對的 iPhone；配對新裝置未測）。** 見表後的說明 |
| 錯誤 | 所有傳輸都成功；唯一的非零狀態是 host 主動取消的讀取（-104）。沒有收到 isochronous 請求、沒有 port reset 請求 |

**新發現：虛擬 radio 會進 selective suspend。** 12:01:50 之後 BTHUSB 取消所有掛著的讀取、不再重新掛上，虛擬 radio 的最近電源狀態為 **D2**（實體 radio 依接管 INF 保持 D0）。USB/IP 沒有 remote wakeup，所以虛擬 radio 睡著時沒有人讀 HCI event；AirPods 主動發起的連線很可能不會被看到（推論，待測）。虛擬 radio 有 `MSPower_DeviceEnable`（`Enable = True`），也就是 Device Manager「允許電腦關閉這個裝置以節省電源」，可以逐 devnode 關掉：`Set-VirtualRadioAwake.ps1`（需系統管理員；`-Allow` 復原）。D3 據此補充：**實體與虛擬 radio 都必須保持清醒。**

省電開著時的觀察（12:01–13:40）：虛擬 radio 每 10 分鐘被 BTHUSB 喚醒約 3 s 做例行工作，打開「設定 → 藍牙」頁面也會喚醒它（以命令長度推論為寫入本機名稱與 scan enable），之後再睡回去。**由主機發起的連線不受影響**：按「連線」時主機自己喚醒 radio（判準 4）。仍待測的是**由 AirPods 發起**的連線（打開充電盒、戴上），這一項才需要遠端喚醒，也才是 `Set-VirtualRadioAwake.ps1` 要比較的對象。

**AirPods 發起的重連，第一次成功（省電仍開著）。** 13:42:12 AirPods 收進盒子：ACL 停止，Windows 移除三個音訊端點（Kernel-PnP 1010），13:42:14 BTHUSB 取消所有讀取、虛擬 radio 睡著。之後 88 s 完全沒有 USB/IP 流量。13:43:42.891 主機自己恢復讀取，第一個讀到的 event 為 12 byte，約 0.57 s 後出現 13 byte 的 event，13:43:50 起 A2DP 恢復到約 47 筆／s；使用者確認自動連回。以長度推論（log 不記內容）：12 byte 符合 Connection Request、13 byte 符合 Connection Complete、喚醒後的 10 byte command 符合 Accept Connection Request，而且整段沒有 16 byte 的 Create Connection，所以看起來是**遠端發起、主機接受**。

**未解：是誰把主機叫醒的。** USB/IP 沒有喚醒訊息，bridge 在睡眠期間也沒有任何掛著的 URB，所以喚醒不是從 bridge 那一側來的。13:43:42 前後 Bluetooth、Kernel-PnP、Kernel-Power、USB 與 System 的事件記錄都沒有對應的項目。時間點也不是 10 分鐘的例行喚醒。可能的解釋（都未驗證）：usbip-win2 的 vhci 對 wait-wake 有自己的處理；或 Windows 有別的理由剛好在這時喚醒。在弄清楚之前，這一次成功不能當成「省電開著也可靠」的證據；需要多重複幾次，包括睡超過 10 分鐘之後。

**接著兩次沒有自動連回（13:47–13:50，省電仍開著）。** 使用者回報兩次都沒有自動連線；兩次之後都在主機端發起了連線並成功（推論為手動按「連線」）。以長度比對三次（log 不記內容）：

| 時間 | 主機喚醒後的情形 | 連線 |
|---|---|---|
| 13:43:42（成功） | 喚醒後第一個 event 就是 12 byte（符合 Connection Request），接著 10 byte command（符合 Accept Connection Request） | 遠端發起 |
| 13:47:21 睡著 → 13:48:20 喚醒 | 一般的喚醒命令序列（長度 4 8 9 5 11 9），之後 16 s 都是 28–59 byte 的 event（推論：LE 廣播報告），**沒有 12 byte 的 event**；13:48:38 再睡 | 無；13:48:45 出現 16 byte command（符合 Create Connection），13 byte event 後 A2DP 恢復 → 主機發起 |
| 13:49:03 斷線 → 13:49:56 睡著 | 斷線後主機醒著約 50 s，同樣只有 LE 廣播報告，**沒有 12 byte 的 event** | 無；13:50:07 出現 16 byte command → 主機發起 |

所以第二次失敗時主機是醒著的，Connection Request 仍沒有出現。**光是「虛擬 radio 睡著」解釋不了這次失敗。** 其他候選（都未驗證）：AirPods 選擇連到同一個 iCloud 帳號下附近的 iPhone；或喚醒後 page scan 沒有開。還缺兩個基準：接管前原生驅動下 AirPods 自動連回 Windows 的可靠度；以及關掉虛擬 radio 省電（`Set-VirtualRadioAwake.ps1`）之後的結果。

**關掉虛擬 radio 省電、iPhone 藍牙關閉之後（13:54 起）。** `Set-VirtualRadioAwake.ps1` 於 13:54:01 執行（`Enable` True → False）。之後 BTHUSB 不再取消讀取，也就是虛擬 radio 不再睡著。前兩次重連都是**遠端發起**、自動成功：13:54:21 斷線 → 13:54:46 出現 12 byte event，同一 ms 送出 10 byte command，13:54:47 出現 13 byte event，13:54:5x 起 A2DP 恢復（約 25 s）；13:55:14 斷線 → 13:57:07 同樣的 12 → 10 → 13 序列，A2DP 恢復。兩次都沒有 16 byte 的 Create Connection。這兩次同時改了兩個變因（省電與 iPhone），所以還分不出是哪一個造成差異。

第三次**失敗**，條件相同：13:58:34.95 斷線之後，虛擬 radio 一直醒著，event 與 ACL 的讀取都掛在 bridge 上，但 **59 s 內控制器完全沒有送出任何 event**。13:59:34 與 13:59:41 各有一段約 2 s 的 LE 掃描（一般的命令序列＋LE 廣播報告），也沒有 12 byte 的 event。所以這次失敗時，主機醒著、讀取掛著、bridge 也在轉送，**Connection Request 根本沒有從控制器出來**。

**結論（到這一輪為止）：** 自動重連 5 次成功 2 次（省電開 1/3，省電關 2/3 中的前 2 次成功、第 3 次失敗；後 3 次 iPhone 藍牙關閉）。**失敗與虛擬 radio 是否睡著無關**：省電關閉後仍然失敗，而且失敗時 bridge 一側沒有任何被吃掉的流量。剩下兩種解釋，現有的 log 分不出來：(a) AirPods 沒有呼叫這台電腦（連去同帳號的其他裝置，或 AirPods 自己的來源選擇）；(b) 控制器的 page scan 在那段時間沒有開。要分辨，需要原生驅動下的基準，或是讓 bridge 記錄 HCI opcode／event code 這類不含秘密的 metadata。

**接著做的：bridge 的 `--hci-trace`（2026-11-30）。** 新增純函式的 `Source/HciTrace.*`：HCI command 取自 class control request（bmRequestType 0x20、bRequest 0x00）的 data stage，event 取自 interrupt IN endpoint。採**白名單**：一律記名稱；只解出程式碼裡明列、而且屬於狀態、模式、原因或 connection handle 的欄位，例如 `Write_Scan_Enable`／`Read_Scan_Enable` 的 scan 模式（回答上面的 (b)）、`Connection_Request` 的 link type、`Connection_Complete` 的 status 與 handle、`Disconnection_Complete` 的 reason。位址、金鑰（`Link_Key_*`、LTK、IRK）、名稱、class of device、廣播資料一律不解。Number_Of_Completed_Packets 與廣播報告每 5 s 彙總成一行。`Tests/HciTraceTests.cpp` 驗證這些規則，包括金鑰與位址不會出現在輸出。opcode 與 event code 的值取自 Bluetooth Core Specification Vol 4 Part E §7。

14:09 以 `--hci-trace` 重啟 bridge 並重新 attach：虛擬 radio 仍是同一個 instance、`oem117.inf`、D0，`MSPower_DeviceEnable` 維持 False（關閉省電的設定跨 detach／attach 保留）。這次沒有韌體下載（控制器已是 operational，只有 Intel vendor 命令與 Reset），這是暖啟動與 8.15 冷開機的差異。初始化時 Windows 設 `Write_Scan_Enable scan=page`（只開 page scan，不開 inquiry scan）、`Write_Page_Scan_Activity interval=1024 window=18`，隨即以 `Create_Connection` 主動連上 AirPods（`Connection_Complete status=ok`），A2DP 恢復。

**HCI trace 下的盒子測試（14:10–14:17，省電關、iPhone 藍牙關）：**

| 斷線 | 重連 | 經過 |
|---|---|---|
| 14:11:56 `Disconnection_Complete reason=0x13` | 14:13:19（83 s 後） | `Connection_Request link=ACL` → `Accept_Connection_Request role=central` → `Role_Change` → `Connection_Complete status=ok`；14:13:31 主機 `Authentication_Requested`、`Link_Key_Request`／`Reply`、`Encryption_Change enabled=2` |
| 14:13:45 reason=0x13 | 14:14:38（53 s 後） | 同上；這次是 AirPods 先要求認證（`Link_Key_Request` 在連線後 0.3 s，主機沒有送 `Authentication_Requested`） |
| 14:15:01 reason=0x13 | 14:16:24（83 s 後） | 同 14:13:19 |

三次都是**遠端發起**、主機立即接受，沒有任何 `Create_Connection`、沒有失敗的 status。三次斷線的 reason 都是 0x13（Remote User Terminated Connection，也就是 AirPods 收進盒子時自己斷線）。每次斷線時 Kernel-PnP 1010 都移除了三個音訊端點，代表每次重連都有建立音訊端點。**初始化之後再也沒有 `Write_Scan_Enable`，也沒有 `Reset`**，所以整段時間 page scan 一直開著：在這一輪，(b)「page scan 沒開」可以排除。使用者確認三次都自動連上。

**重新判讀先前的「失敗」。** 這一輪從斷線到 AirPods 呼叫，間隔是 53–83 s（含收在盒子裡的約 30 s）。先前判為失敗的三次，使用者放棄等待、改按「連線」的時間點，分別在斷線後約 84 s（13:47:21 → 13:48:45）、64 s（13:49:03 → 13:50:07），以及約 81 s 時回報（13:58:34 → 13:59:55）。這些都落在這一輪成功所需的間隔裡，所以它們很可能**不是失敗，而是還沒等到 AirPods 呼叫**（推論）。成功的那幾次，間隔從 25 s 到 113 s 不等。

**判準（5）HFP（14:22，`--hci-trace`）。** 使用者在 Windows 選 AirPods 的 Hands-Free 麥克風並測試。trace：14:22:39.191 `Setup_Synchronous_Connection` → `Synchronous_Connection_Complete status=ok handle=257 link=eSCO`，所以**語音連線在 HCI 層建立成功**；接著 `SET_INTERFACE if 1 alt 6`（WinUSB 切換成功），然後 isochronous URB（`0x83` IN 四筆、`0x03` OUT 一筆）被 bridge 以 `-ENOSYS` 拒絕。約 0.5 s 後（14:22:40.202）**usbip-win2 的 client 關掉了 TCP session**，bridge 沒有記錄任何協定錯誤。虛擬 radio 因此消失；14:23:10 usbip-win2 **自己重新 import**（30 s 後；推論是 0.9.8.1 client 的自動重連，沒有人手動 attach），控制器收到 `Reset`，整個 stack 重新初始化，AirPods 重新連上、A2DP 恢復。使用者感受到的「音樂中斷、過一段時間自動切回去」，其實就是這整段掉線與重新初始化，不是 HFP 正常結束後切回 A2DP。

**推論的根因：bridge 對 isochronous URB 的失敗回覆格式不完整。** USB/IP 規定 isochronous 的 `RET_SUBMIT` 後面要跟 `number_of_packets` 個 iso packet descriptor（每個 16 byte）[U8]。bridge 的 `CompleteImmediately` 回 `-ENOSYS` 時照抄 CMD 的 `number_of_packets`，卻沒有附上 descriptor；client 會把下一個 header 當成 descriptor 讀，資料流從此錯位，於是斷線。這也和「沒有任何協定錯誤記錄、斷線發生在第一個 OUT iso 回覆之後」相符。未驗證；修正方式是失敗時也附上 descriptor（`actual_length = 0`，status 為錯誤碼），或者直接實作 isochronous 轉送（WinUSB 的 isoch API），後者才會讓 HFP 真的有聲音。

**修正後重測（14:29 起，bridge 對 isochronous 回覆附上逐封包的失敗 descriptor）。** **TCP session 不再斷線**，推論的根因因此得到支持：缺少 descriptor 的確會讓 client 斷線。但出現新的行為：

| eSCO 建立 | AirPods 斷開 eSCO | 這段期間被拒絕的 iso URB |
|---|---|---|
| 14:31:02 | 14:31:05 | 107,244 筆 |
| 14:31:18 | 14:31:21 | 109,883 筆 |
| 14:32:05 | 14:32:08 | 103,259 筆 |
| 14:32:50 | 14:32:53 | 103,914 筆 |

- 每次都是 `Setup_Synchronous_Connection` → `eSCO status=ok` → `SET_INTERFACE if 1 alt 6`，接著 client 以**每秒約 35,000 筆**的速度重送 isochronous URB（IN `0x83` 每筆 8 個封包、OUT `0x03` 每筆 1 個），因為 bridge 立即回失敗，client 立即重送。約 3 s 後 AirPods 以 reason 0x13 斷開 eSCO（推論：收不到語音資料），Windows 切回 alt 0，隔 13–45 s 再試一次，總共四次。
- ACL 一直連著（handle 256，沒有 `Disconnection_Complete`），之後進入 sniff 模式，代表**沒有 A2DP 串流**。使用者回報音樂中斷之後**沒有自動恢復**；在 Windows 音效設定**手動把輸出切回 AirPods（立體聲）後就恢復**，所以 ACL 與 A2DP 本身沒有壞，只是 Windows 停在 Hands-Free 端點、沒有自己切回來。
- 副作用：verbose 的 iso 拒絕記錄讓 log 在 2 分鐘內長到 35 MB。

**結論：** 不完整的回覆是「整個虛擬 radio 掉線」的原因，修正後掉線消失；但只要 isochronous 不能轉送，HFP 就會卡在「eSCO 反覆建立又被 AirPods 斷開」，A2DP 也不會自己回來。HFP 要能用，唯一的路是實作 isochronous 轉送（WinUSB `WinUsb_RegisterIsochBuffer`／`ReadIsochPipeAsap`／`WriteIsochPipeAsap`）。在那之前，至少應該讓失敗回覆依封包時長延遲送出，並對 iso 失敗的 log 限流，避免 CPU 與 log 被灌爆。

**isochronous 轉送（14:46 起）。** bridge 對每個 isochronous URB 以 `WinUsb_RegisterIsochBuffer` 註冊該筆緩衝區，IN 用 `WinUsb_ReadIsochPipeAsap`、OUT 用 `WinUsb_WriteIsochPipeAsap`（`ContinueStream = FALSE`），完成時解除註冊 [M24]。IN 的 overlapped byte 數一律是 0，所以每個封包的實際長度取自 WinUSB 回填的 `USBD_ISO_PACKET_DESCRIPTOR`；回給 client 時照 Linux 的做法把各封包資料前後相接，descriptor 帶原本的 offset 與實收長度，封包錯誤回 `-EXDEV`。失敗的回覆延遲到封包應有的時長之後才送（每封包 1 ms，最多 16 ms），iso 的 log 改為每 5 s 一行摘要。

| 時間 | 經過 |
|---|---|
| 14:48:37 | eSCO 建立、alt 6。這段只有 IN（226 筆 URB、1,808 個封包、24.5 KB），**沒有 OUT**；14:48:40 AirPods 以 0x13 斷開 eSCO（推論：AirPods 收不到下行語音就掛斷；為何 Windows 這次沒送下行未知） |
| 14:49:17 | eSCO 再次建立。每 5 s：IN 約 385 筆 URB、3,080 個封包、42 KB（約 8.4 KB/s），OUT 約 830 筆、52 KB（約 10.5 KB/s），**0 個封包錯誤、0 筆失敗**。速率與 64 kbit/s 的語音通道相符（推論） |
| 14:49:28 | 主機 `Disconnect handle=257 reason=0x13`，`Disconnection_Complete reason=0x16`（使用者結束錄音），之後自動回到 A2DP |

使用者回報：錄音有聲音；HFP 期間音樂音質變差但沒有中斷；之後自動恢復正常音質。**HFP 通過。**

**剩下的問題：** 兩次 SCO 結束時，`SET_INTERFACE if 1 alt 0` 都回 **170（ERROR_BUSY）**，因為 isochronous 讀取還掛在 WinUSB 上，所以 interface 1 一直停在 alt 6。Linux 的 SET_INTERFACE 會先清掉舊 setting 的 endpoint；已改成先 `WinUsb_AbortPipe` 該 interface 目前 setting 的 pipe，等 isochronous 完成（最多 1 s），再切換，遇到 ERROR_BUSY 重試 5 次。

**重測（14:56，修正後）：** 連續兩次 HFP（14:56:19–14:56:29、14:56:35–14:56:44），兩次都是 eSCO 建立 → `alt 6 -> 0` → 雙向語音（每 5 s IN 約 3,000 個封包、40–42 KB，OUT 約 750 筆、47 KB，**0 個封包錯誤、0 筆失敗**）→ 主機結束（reason 0x16）→ **`SET_INTERFACE if 1 alt 0 -> 0`**。ERROR_BUSY 消失，第二次 HFP 和第一次一樣正常。第一輪 14:48:37 那種「只有 IN、沒有 OUT、3 s 後被 AirPods 斷開」的情形這兩次沒有再出現。

**判準（6）其他裝置（15:04，`--hci-trace`）。** 這台電腦除了 AirPods 只配對過一支 iPhone（傳統藍牙的 A2DP SNK、Hands-Free HF、AVRCP、PAN、PSE、MAP，加上一組 BLE GATT 服務）。AirPods 在整段期間持續播放 A2DP（Number_Of_Completed_Packets 維持約 47／s，沒有中斷），所以下面都是在**多條連線並存**的情況下：

| 時間 | 測試 | trace |
|---|---|---|
| 15:04:09 | 在設定裡連 iPhone | 由 iPhone 發起：`Connection_Request` → `Accept` → `Role_Change` → `Connection_Complete status=ok handle=512`，`Link_Key_Request`／`Reply`，`Encryption_Change enabled=2` |
| 15:04:24 | 手機連結（BLE） | `LE_Extended_Create_Connection` → `LE_Enhanced_Connection_Complete status=ok handle=2048 role=central` → `LE_Enable_Encryption` → `Encryption_Change enabled=1`，接著 PHY 更新與兩次 `LE_Connection_Update_Complete status=ok` |
| 15:04:36、15:04:44 | 「新增裝置」掃描 | 兩次 `Inquiry` → `Inquiry_Cancel`，期間 `scan=inquiry+page`、LE 廣播報告照常 |
| 15:05:09 | （iPhone 端） | iPhone 以 0x13 同時斷開 ACL 與 LE，Windows 隨即 `Create_Connection`，15:05:13 `Connection_Complete status=ok`，自動重連 |

使用者確認三項都正常。整段 trace **沒有任何非 ok 的 status**。同時存在三條連線（AirPods ACL、iPhone ACL、iPhone LE）時 A2DP 不受影響。沒有測到的是**配對新裝置**（SSP 的 IO capability／數字確認，或 LE 的 SMP 配對），因為手邊沒有可配對的裝置；已配對裝置的 link key 認證與 LE 加密則都走過了。

另外，在 AirPods 的 BTHENUM 服務節點裡看到 **AAP Client** 與 **AAP Server** 兩個 SDP 服務項目，與第 3.1 節的 AAP 協定相關，之後做 AAP 注入（I8）時可以拿來對照。

**判準（4）的結論：** 透過 bridge，AirPods 發起的自動重連可以運作；這一輪的 trace 裡沒有任何由 bridge、虛擬 radio 或 page scan 造成的漏接。重連前的等待由 AirPods 決定，原生驅動下是否一樣慢還沒量。省電要不要關仍沒有定論：省電開著時唯一的一次 AirPods 發起重連也成功了（13:43:42，喚醒來源不明），但虛擬 radio 睡著時 USB/IP 沒有遠端喚醒的路徑，所以維持 D3 的建議，讓虛擬 radio 保持清醒。

**接管後到 I5 之間沒有藍牙。** 所以 I4 完成後立刻進行 I5：bridge（不需權限）開啟實體 radio → `usbip attach` → 觀察虛擬 radio 是否綁到 `oem117.inf`＋ibtusb、韌體是否載入。已知的限制：isochronous 還沒實作，所以 I5 第一輪預期 A2DP 可測、HFP 通話音訊會失敗；port reset 只回報成功而沒有真的重設（R13、Q20 相關）。

### 8.16 I6 準備（2026-11-30）：生命週期

I6 的判準是每一項操作後藍牙在 60 s 內**自行**恢復，不留下殘留的虛擬裝置。到 I5 為止 bridge 在裝置移除時就結束，也要有人手動 `usbip attach`，所以先補兩件事：

| 項目 | 內容 |
|---|---|
| bridge `--persist` | 實作 D3 的拆除規則：裝置被 PnP 移除（停用、睡眠、重新列舉）時結束 session、關閉所有 handle，之後每秒嘗試重新開啟，開到了就重新匯出；等待的原因只在改變時記一次。結束 session 時對 client socket 做 abortive close（`SO_LINGER` 0），因為 `SO_EXCLUSIVEADDRUSE` 在 TIME_WAIT 還在時會拒絕重新 bind，否則重新匯出可能要等數分鐘（推論，依 Winsock 的行為） |
| bridge `--log FILE` | 把 log 附加到檔案，給沒有主控台的排程工作用 |
| client 端 | usbip-win2 0.9.8.1 的 `attach` 在沒加 `--once` 時會**自動重試**（I5 的 HFP 掉線後 30 s 自行 re-import 就是這個）；`port --stash` 讓目前掛上的裝置成為 persistent device，每次 driver 載入（開機）都自動 attach |
| `Install-BridgeTask.ps1` | 把 Release 版 bridge 複製到 `%ProgramFiles%\ApdHciBridge`（只有系統管理員可寫，因為工作以 SYSTEM 執行），log 原本放 `%ProgramData%\ApdHciBridge`（移除繼承，只給 SYSTEM／Administrators 寫、Users 讀）；**8.23 起改放 `%ProgramFiles%\ApdHciBridge\logs`**，因為一般使用者可以先在 `%ProgramData%` 建好同名資料夾，以擁有者身分保有改權限的能力；註冊開機觸發、SYSTEM、失敗時每分鐘重啟的排程工作 `ApdHciBridge`（參數 `--persist --hci-trace --log`），等 radio 掛上後執行 `usbip port --stash`。`Uninstall-BridgeTask.ps1` 復原；`Restore-IntelDriver.ps1` 也會先停用這個工作 |

這台機器支援 S3 待命與休眠（`powercfg /a`），不支援 Modern Standby，所以 I6 的「睡眠」就是 S3。

### 8.17 I6 結果（2026-11-30）

`--log` 第一版用 `freopen` 開檔，不允許其他程式讀取，排程工作執行中讀不到 log；改成 `_wfsopen(..., _SH_DENYWR)` 後重新安裝。

| 項目 | 經過 | 恢復時間 | 結果 |
|---|---|---|---|
| bridge 交接（手動執行的 bridge → 排程工作） | 15:19:46.8 停掉手動的 bridge；15:19:47.2 工作的 bridge 開到裝置並開始 listen（0.4 s）；15:20:16.8 usbip-win2 自己重新 import；15:20:19.2 AirPods `Connection_Complete`、15:20:21 iPhone ACL、15:20:22 iPhone LE | **32 s** 到 AirPods 連上 | 通過。虛擬 radio 仍是同一個 instance（沒有殘留的第二個），`MSPower_DeviceEnable` 維持 False。時間幾乎都花在 client 約 30 s 的重試間隔 |
| 停用再啟用實體 radio（`Disable-PnpDevice`／`Enable-PnpDevice`，約 20 s 間隔） | 15:21:53.309 bridge 收到 PnP 移除通知（action 2，REMOVEPENDING），結束 session、關閉 handle，停用沒有被擋；停用期間記一次「no GUID_DEVINTERFACE_USB_DEVICE interface」後安靜等待；啟用後 15:22:14.4 重新 listen；15:22:23.3 client 重新 import，虛擬 radio 約 1 s 完成初始化（18 個 Intel vendor command、一次 `Reset`）；15:22:26.4 AirPods、15:22:28.6 iPhone ACL、15:22:29.5 iPhone LE 連上 | 啟用後 **約 12 s** 到 AirPods 連上 | 通過。沒有殘留的虛擬裝置 |
| 睡眠（S3，約 95 s） | 進入睡眠前，Windows 自己整理 stack：15:27:22.587 起依序 `Disconnect reason=0x15`（Power Off）三條連線（AirPods、iPhone ACL、iPhone LE），然後 `Reset`。Kernel-Power 42／107 在 15:27:22–23。**實體 radio 沒有被 PnP 移除，USB/IP session 也沒有中斷**（log 裡沒有移除通知或重新 import）。15:28:58 喚醒（Kernel-Power 131／130），15:29:00.6 host 送 `Reset` 並重新初始化（18 個 Intel vendor command，與暖啟動相同，沒有重新下載韌體的跡象），15:29:02.3 iPhone LE、15:29:03.4 AirPods、15:29:17.4 iPhone ACL 連上 | 喚醒後 **約 4.4 s** 到 AirPods 連上 | 通過。D3 預期的「睡眠當作可能斷電」沒有發生：接管 INF 關掉了實體 radio 的 selective suspend，S3 期間 USB 只是 suspend，控制器狀態保留（推論）。比原生還快的原因是 session 不必重建 |
| 休眠（S4），第一次 | 15:30:57 進入休眠前與 S3 相同：`Disconnect reason=0x15` 三條連線、`Reset`，另有 Intel vendor 0x0DA、0x09F。15:32:58 恢復後，**實體 radio 同樣沒有被重新列舉、session 也沒斷**，但控制器在 S4 斷電後回到 bootloader：ibtusb 的第一個 vendor 命令（0x00B）4 s 沒有回應，接著兩次 `Reset` 都回 **status 0x01**（Unknown HCI Command）。虛擬 radio 變成 `CM_PROB_FAILED_POST_START`，藍牙消失 | — | **未通過。** 恢復路徑只在全新的裝置上下載韌體，而 session 存活使虛擬 radio 沒有重新列舉。D3 的「睡眠、休眠當作可能斷電」需要一個觸發點，這裡沒有 PnP 事件可用 |

**休眠的修正：** bridge 在 interrupt IN 上辨識 `HCI_Reset` 的 Command_Complete。這個 session 裡 Reset 曾經成功過、之後又失敗，就代表控制器失去了狀態，bridge 主動結束 session（不送出那個回覆），讓 usbip-win2 移除虛擬 radio、重新 import 一個全新的，ibtusb 就會走冷開機那條已驗證的韌體下載路徑。只看「成功過之後失敗」，是為了避免冷開機時 ibtusb 若在 bootloader 階段試送 Reset 而陷入迴圈（推論：冷開機的 I5 沒有 trace，不知道它會不會送）。這只讀 event 的前 6 byte（code、opcode、status），不需要 `--hci-trace`，也不改任何封包。

重新安裝（15:46:51 工作的 bridge 重啟）同時驗證了**控制器在 bootloader 時、全新虛擬 radio 的恢復路徑**：15:47:19.9 client re-import，ibtusb 的 vendor 0x00B 回 **0x01**（bootloader 狀態），接著它自己走下載流程（vendor 0x001 之後是 operational 的 vendor 命令序列），15:47:21.5 `Reset status=ok`，15:47:24.8 AirPods、15:47:26.1 iPhone 連上，從 import 起約 5 s。這次的 bootloader 階段沒有送 Reset，所以「成功過之後才失敗」的條件沒有誤觸。

| 項目 | 經過 | 恢復時間 | 結果 |
|---|---|---|---|
| 休眠（S4），第二次（含修正） | 15:48:41–42 進入休眠（Kernel-Power 42／107），之前同樣斷開連線、`Reset status=ok`。15:50:05 恢復（Power-Troubleshooter 1 在 15:50:06）。這次 ibtusb 的 vendor 0x00B **0.3 s 內**就回 0x01，ibtusb 認出 bootloader，**在同一個 session 裡自己重新下載韌體**（vendor 0x001 之後是 operational 的初始化），15:50:07.7 `Reset status=ok`，15:50:08.2 AirPods 連上；iPhone ACL 15:51:33、LE 15:51:36 | 恢復後 **約 2.4 s** 到 AirPods 連上 | **通過**，但修正沒有被觸發 |

**兩次休眠的差別：** 第一次 ibtusb 的 vendor 0x00B 等了 4 s 沒有回應，ibtusb 才改送 `Reset`，得到 0x01 後放棄；第二次 0.3 s 就有回應，ibtusb 的恢復流程自己完成。所以 ibtusb 本身就有「恢復後偵測 bootloader 並重新下載」的路徑，第一次失敗的關鍵是那個沒有回應的 vendor 命令（推論：恢復初期控制器還沒開機完成，或那個 event 在恢復過程中遺失）。bridge 的修正（Reset 成功過之後失敗就結束 session）正好涵蓋第一次的失敗型態，但這一輪沒有重現，**還沒驗證過**。要驗證需要多做幾次休眠，或能穩定重現「vendor 0x00B 沒有回應」的情形。

| 項目 | 經過 | 恢復時間 | 結果 |
|---|---|---|---|
| 重新開機 | 15:54:41 開始關機（bridge 記到 session 結束），15:55:09.2 kernel 啟動（Kernel-General 12），15:55:19.0 使用者登入（Winlogon 7001）。**15:55:23.0 排程工作的 bridge 已經在 listen**（kernel 啟動後 14 s）。但 usbip-win2 直到 **15:56:16.8** 才 import（bridge 就緒後 54 s；stash 的自動 attach 何時第一次嘗試、重試間隔多長都沒有記錄可查）。之後與冷開機相同：vendor 0x00B 回 0x01（bootloader），ibtusb 經由 bridge 下載韌體，15:56:23.2 `Reset status=ok`，15:56:25.7 AirPods、15:56:28.8 iPhone 連上。BTHUSB 事件 18 照常出現（與接管前的基準相同） | 登入後 **67 s**、kernel 啟動後 76 s 到 AirPods 連上 | **差一點未通過 60 s 的判準。** 自動恢復本身完全成立（沒有人介入，沒有殘留裝置），時間幾乎都花在 client 的 attach 等待；bridge 與 ibtusb 合計不到 10 s |

| 停止 bridge（`Stop-ScheduledTask`，4 s 後 `Start-ScheduledTask`） | 16:03:53 停止：工作直接終止 bridge 行程（不是正常關閉），作業系統關閉它的 WinUSB handle 與 socket；隨即查詢只剩實體 radio（WINUSB），**虛擬 radio 已被 usbip-win2 移除，沒有殘留**。16:03:57.7 重新啟動的 bridge 開始 listen；16:04:29.4 client re-import（約 32 s，client 的重試間隔）；控制器仍是 operational（vendor 0x00B 回 ok，沒有重新下載韌體），16:04:33.3 `Reset status=ok`，16:04:34.7 AirPods、16:04:36.2 iPhone 連上 | 重新啟動後 **37 s** | 通過。停止時沒有殘留裝置，藍牙如預期消失；啟動後自行恢復 |

**I6 結論：** 六項中五項在 60 s 內自行恢復且沒有殘留裝置；重新開機也完全自動恢復，但從登入算 67 s，超過判準 7 s，時間幾乎都在 usbip-win2 的 attach 等待。休眠第一次失敗，修正後第二次通過，但修正本身（Reset 成功過後又失敗就結束 session）還沒有被觸發驗證過。每次恢復都不需要人為操作、沒有出現第二個虛擬 radio，`MSPower_DeviceEnable` 也跨重開機保留（False）。R18（實體 radio 反覆重新列舉）在任何一項都沒有發生：S3、S4、重開機時實體 radio 都沒有被移除。

**縮短重開機恢復時間的方向（未實作）：** bridge 就緒時由它自己觸發一次 `usbip attach`（不加 `--once`），不必等 client 的重試。要先確認 client 在已經有重試排程時，再收到一次 attach 會不會重複掛上，或在 session 存在時排隊等待（bridge 一次只服務一條連線）。

### 8.18 I7 準備（2026-11-30）：觀察模式

`--hci-trace` 擴充成 I7 的觀察模式，仍只記 metadata，規則照 3.4 節（方向、opcode／event code、長度、狀態，加上明列的非機密欄位）：

| 要回答的問題 | 記錄的欄位 |
|---|---|
| `HCI_Read_Buffer_Size` 的值 | `Read_Buffer_Size` 回傳的 ACL／SCO 封包長度與數量；`LE_Read_Buffer_Size`（v1、v2）的 LE ACL 長度與數量；host 的 `Host_Buffer_Size` 參數 |
| controller-to-host flow control | `Set_Controller_To_Host_Flow_Control` 的 enable 值；`Host_Number_Of_Completed_Packets` 的次數（每 5 s 彙總） |
| `HCI_Flush` | `Flush`、`Enhanced_Flush` 的 handle，`Flush_Occurred` event，`Write_Automatic_Flush_Timeout` 與 `Read_Automatic_Flush_Timeout` 的 handle 與 timeout |
| local CID 配置模式 | ACL 裡 L2CAP signaling channel（CID 0x0001、0x0005）的每個 command：方向（tx = host 送出、rx = 對端送來）、handle、command 名稱、identifier，以及 PSM、CID、result、flags、credits。**不解** configuration options、echo、information 的資料，也不解任何其他 channel 的內容；SMP（0x0006／0x0007）、ATT、動態 channel 與 continuation fragment 只計數（每 5 s 彙總） |

ACL 只在**這個 session 看到開啟的 connection handle** 上解析（`Connection_Complete`、`LE_(Enhanced_)Connection_Complete` 成功時加入，`Disconnection_Complete` 移除，host 送 `HCI_Reset` 或新 session 時清空）。原因是 Intel 韌體下載也走 bulk OUT，而休眠後會在**同一個 session 裡**重新下載（8.17），那些位元組不是 ACL，也是 Intel 的專有資料，不能被當成 L2CAP 讀出任何欄位。另外補上幾個 I5／I6 log 裡沒有名字的 opcode（例如 0x0C28 `Write_Automatic_Flush_Timeout`、0x0807 `QoS_Setup`、0x041F `Read_Clock_Offset`）。解碼器的規則由 `Tests/HciTraceTests.cpp` 驗證，包括 configuration option 不會被解出。

### 8.19 I7 結果（2026-11-30 16:13–16:16）

以 `Install-BridgeTask.ps1` 換上觀察模式的 bridge（16:13:03 開始 listen，所以整個初始化都在 trace 裡），之後播 A2DP 約 2 分鐘、HFP 錄音約 10 s。

| 問題 | 答案 |
|---|---|
| `HCI_Read_Buffer_Size` | BR/EDR：**ACL 1021 bytes × 4 個 buffer**，SCO 96 bytes × 6。LE（`LE_Read_Buffer_Size_v2`）：251 bytes × 6。host 的 `Host_Buffer_Size`：ACL 4092 bytes × 65535、SCO 255 × 65535。對 3.4 節 credit 保留的含意：controller 全域只有 4 個 ACL buffer，保留 1 個就是 25%（推論：保留量要在 I8 實測對 A2DP 的影響） |
| controller-to-host flow control | **沒有啟用。** 整段沒有 `Set_Controller_To_Host_Flow_Control`，也沒有任何 `Host_Number_Of_Completed_Packets`。`Host_Buffer_Size` 雖然送了，但 flow control 維持預設關閉，所以 proxy 吞下 controller 送來的封包時不需要替 host 回報 completed packets |
| local CID 配置 | **每條 ACL 連線各自從 0x0040 起遞增**：第一條連線用了 0x0040→0x0043，第二條 0x0040→0x0044。對端關閉的 CID（0x0041、0x0042）不會立刻重用，下一個仍往上配。**signaling identifier 是所有連線共用的一個計數器**，從 1 起遞增（1、2、3 → 4…13 → 14…16）。對端各自用自己的 identifier（例如 136 起、9 起）與 CID（例如 0x8911 起）。Windows 回應對端的 Connection_Request 時先送 pending（result 1）再送 success；拒絕過一次對端的第二條 AVDTP（result 4，No resources）。**沒有出現 PSM 0x1001**：Windows 不會自己開 AAP。結論：3.4 節「CID 從 0xFFFF 往下配、identifier 選在離 host 計數器遠的位置」與 Windows 的配置不會碰撞 |
| `HCI_Flush` | **沒有使用。** A2DP 約 2 分鐘加一次 HFP，沒有 `Flush`、`Enhanced_Flush` 或 `Flush_Occurred`。Windows 改用 automatic flush timeout：連線建立時 `Write_Automatic_Flush_Timeout`，一條連線設 0（不自動丟棄），另一條先設 0、再設 153（約 96 ms） |
| 音訊是否受影響 | A2DP 播放期間 trace 只有每 5 s 的彙總，沒有錯誤；HFP 雙向語音照常（每 5 s IN 42 KB、OUT 47–52 KB，0 封包錯誤） |

**新發現：HFP 期間有大量 `Data_Buffer_Overflow`（event 0x1A）。** 16:15:31–16:15:40 約 10 s 內 329 次，約每 30 ms 一次；回頭查 I5 的 HFP log（當時這個 event 還沒有名字，記成 `Event_0x1A`），14:56 的兩次 HFP 有 592 次、14:48 有 331 次，所以**不是觀察模式造成的，而是 isochronous 轉送本身就有**。推論：host 送出的 SCO OUT（每 5 s 約 830 筆、52 KB，約 10.5 KB/s）比 mic 方向（約 8.4 KB/s）多約 25%，controller 的 SCO buffer 溢位而丟掉部分下行語音；可能原因是 bridge 每筆 OUT 都用 `ContinueStream = FALSE` 盡快送出，失去了原生 stack 的時序。這會影響通話時**對方聲音**的品質，錄音（上行）不受影響。之後的 bridge 會解出 link type（SCO 或 ACL）以確認；需要對照原生驅動下是否也有這個 event。使用者回報：錄音期間音樂音質變差、錄完恢復，這是 Windows 在麥克風使用中改走 HFP 的正常行為（單聲道、語音頻寬），本身不能說明是否有斷音；要判斷溢位的影響，需要在 HFP 期間聽是否有斷續或爆音，並對照原生驅動。使用者再確認：HFP 期間只是音質降低，**沒有斷續或爆音**。所以溢位目前沒有可聽見的影響（推論：被丟掉的是多送的那約 25%，或丟在靜音段）；仍列為待查，I8 之後再對照原生驅動，必要時改善 OUT 的排程。

### 8.20 I8 準備（2026-11-30）：注入

純邏輯的 proxy 在 `Source/AapInjector.*`（`Tests/AapInjectorTests.cpp` 驗證），bridge 以 `--inject-aap <位址> [--aap-hold 秒]` 啟用。位址只在記憶體裡比對 `Connection_Complete` 的 BD_ADDR，不寫進 log；`Install-BridgeTask.ps1 -InjectAap` 從已配對的 AirPods 節點（`BTHENUM\DEV_…`）取得位址、只傳給排程工作，不顯示。

| 項目 | 作法（依 3.4 與 I7 的實測） |
|---|---|
| credit 保留 | 改寫 `Read_Buffer_Size` 的 Command_Complete：controller 的 4 個 ACL buffer 對 host 回報 3 個，proxy 保留 1 個。每個 handle 依送出順序記錄 owner（host／proxy），`Number_Of_Completed_Packets` 中屬於 proxy 的數量扣掉後才給 host（扣到 0 時保留該項、數量 0，不刪 event）。`Disconnection_Complete` 時歸還該 handle 上 proxy 佔用的 buffer；`HCI_Reset` 或新 session 時全部清除。proxy 的寫入若沒送到 controller，歸還 credit 並移除它在完成順序裡的位置 |
| 只在全新初始化後注入 | 這個 session 沒看到 `Read_Buffer_Size`（例如 bridge 在藍牙已啟動後才換上）就不注入，因為無法保留 buffer |
| 時機 | AirPods 的 ACL 加密完成（`Encryption_Change` enabled）後等 5 s，讓 Windows 先開完自己的通道 |
| CID／identifier | 本地 CID 固定 0xFFFF（Windows 每條連線從 0x0040 往上配）；identifier 取「host 最近一次的 identifier + 128」起算、跳過 0（host 的計數器全連線共用） |
| 流程 | Connection_Request（PSM 0x1001）→ 等 pending／success → 送 Configuration_Request（無 option：MTU 672、basic mode），回應對方的 Configuration_Request（記下 MTU option，全部接受）→ 雙向設定完成後送 16-byte handshake → 等開頭 `01 00 04 00` 的回應 → 送 `0F`（`FF FF FE FF`）→ 保持（預設 20 s）→ Disconnection_Request。每一步 10 s 逾時，逾時或被拒就正常關閉。不送任何 0x09 設定、不送 0x30 取 key |
| 不讓 Windows 看到 | controller 送來的 signaling 中，回應 proxy identifier 的、以及對端針對 0xFFFF 的 Configuration／Disconnection Request 都由 proxy 處理並移除；0xFFFF 上的資料（含跨 fragment 重組）也移除。一個 frame 裡同時有 host 的 command 時只移除 proxy 的並修正長度；整個 transfer 都是 proxy 的就不回給 client，而是對 controller 重新發一次同樣的讀取 |
| 不插在分段中間 | 記錄 host 每個 PDU 的分段進度，host 的 start fragment 之後、最後一段之前 proxy 不送 |
| 排序 | host 的 ACL 寫入、owner 記錄與 proxy 的送出都在同一把鎖內，controller 看到的順序就是記錄的順序 |
| 放棄的 connect | 逾時後才到的成功 Connection_Response 會立刻被關閉，不留孤兒通道（3.1 [P10]） |
| log | 只記狀態轉換、CID、結果碼、對端的 MTU option、handshake 回應的延遲與長度、收到的 AAP opcode 與長度；不記任何 AAP payload |

### 8.21 I8 結果（2026-11-30 16:36）：第一次注入

以 `Install-BridgeTask.ps1 -InjectAap` 換上注入版 bridge，AirPods 配戴中、播放音樂。

| 時間 | 經過 |
|---|---|
| 16:36:38.8 | `Read_Buffer_Size` 改寫：controller 4 個 ACL buffer，host 得到 3 個，proxy 保留 1 個 |
| 16:36:43.4 | AirPods 的 ACL（這次是 handle 512，iPhone 先連上拿到 256）；43.8 加密完成，進入 settling |
| 16:36:48.758 | proxy 送 `Connection_Request psm=0x1001 scid=0xFFFF`，identifier 35（host 最近一次是 163 → +128 環繞） |
| 16:36:48.784–.785 | `Connection_Response` pending（status 1）→ success，對端 CID 0x2B09 |
| 16:36:48.788 | 對端的 `Configuration_Request`：**MTU 2582**，另有 option 0x02（Flush Timeout）；proxy 全部接受 |
| 16:36:48.795 | proxy 的 `Configuration_Request` 得到 success，雙向設定完成，送出 handshake |
| 16:36:48.818 | **handshake 回應：24 ms，18 bytes**（長度與 3.1 節 Pro 3 的紀錄相同），送出 0x0F |
| 16:36:48.825–49.063 | 收到 28 個 AAP 封包：0x002B（289 B）、0x0002（76 B）、0x001D（253 B，device info）、13 筆 0x0009（各 11 B，設定）、0x0063、0x004E、0x0055、0x0008、兩筆 0x000C、0x000E、0x002E、0x0006（ear）、兩筆 0x0017（525 B 與 21 B） |
| 16:37:08.823–.830 | 保持 20 s 後 `Disconnection_Request`，7 ms 後 `Disconnection_Response`，通道關閉 |

A4 判準：

| 判準 | 結果 |
|---|---|
| (1) 開通道成功並記下 MTU | **通過。** 對端 MTU 2582（proxy 這端預設 672）；basic mode（沒有 RFC option） |
| (2) 約 2 s 內收到 `01 00 04 00` 開頭的回應 | **通過。** 24 ms（3.1 節的 Pro 3 是 1.04–1.23 s；這裡 ACL 早已建立並加密了 8 s） |
| (3) 0x0F 後 1 s 內收到 battery（`04 00 04 00 04 00`） | **未觀察到 0x0004。** 0x0F 後約 160–180 ms 內收到 0x0008、0x000C、0x000E、0x002E、0x0006，與 3.1 節「0x0F 之後送 battery 0x04、0x08、0x0C、0x0E、0x2E、ear 0x06」的順序一致，只少了 0x04；所以 0x0F 確實送達並生效（推論）。battery 為什麼沒來未知：這副 AirPods 的型號不同、電量沒變化時不送，或要在別的條件下才送，都未驗證。**後續查明：AirPods 5 要用 `FF FF FF FF` 訂閱才送 0x0004，改用後 109 ms 收到，通過（見下方追查）** |
| (4) 全程音訊不中斷 | trace 上 A2DP 的 Number_Of_Completed_Packets 從注入前到關閉後一直維持每 5 s 234–235（約 47／s），沒有空檔；**使用者確認全程沒有中斷。通過** |
| (5) 關閉後 AirPods 仍保持連線 | **通過。** 關閉後 AirPods 的 ACL 沒有斷，三個音訊端點都在，A2DP 繼續 |
| Windows 與其他裝置不受影響 | trace 中 host 沒有送出任何 `Command_Reject`，也沒有非 ok 的 status（每個 session 都有的兩次 `Switch_Role status=0x21` 除外，與注入無關）；iPhone 的 ACL 與 LE 連線照常 |

**意義：** 方案 C 的核心假設成立：在不改 Windows 藍牙 stack、不需要 test signing 的情況下，從 USB/IP bridge 注入一條 L2CAP 通道到 AirPods，AAP handshake 與通知訂閱都成功，Windows 的音訊與其他連線不受影響。0x0004 battery 的缺席要在下一輪查清楚。

**追查 0x0004（16:41–16:44）。** 這副耳機的 model id 是 0x2030（`BTHENUM` 節點的 PID），在 `AppleCP::AirPods::GetModel` 中對應 **AirPods 5**，不在 3.1 節驗證過的機型裡。bridge 改為解出 0x0004 的元件、電量與狀態（電量不是機密），保持時間延長為 180 s，期間使用者拿下一耳放進盒子、戴回、兩耳放回盒子蓋上、再打開戴上：

| 時間 | 經過 |
|---|---|
| 16:42:22.062–.120 | 第一次注入：連線、設定、**handshake 回應 12 ms**、0x0F；收到與第一輪相同的開場序列（0x2B、0x02、0x1D、0x09…、0x63、0x4E、0x55、0x08、兩筆 0x0C、0x0E、0x2E、0x06、兩筆 0x17） |
| 16:42:37–16:43:37 | 拿下、戴回、放進盒子：**0x0006（ear）每次狀態變化都有**，共 13 筆；16:43:37 另有 0x0008（主耳）、0x0055、0x0017 |
| 16:43:41.692 | 蓋上盒子，AirPods 斷開 ACL（reason 0x13），proxy 隨之結束 |
| 16:43:56–16:44:01.774 | 重新連線，**第二次注入同樣成功**（handshake 18 ms），開場序列相同 |

整段約 3.5 分鐘、兩次連線，**完全沒有 0x0004**，也沒有任何失敗或 `Command_Reject`。ear 狀態（0x0006）在每次變化時都會送，所以訂閱有效，只是這個機型在這些條件下不送 battery 封包。尚未試過的可能：訂閱遮罩改用 `FF FF FF FF`（3.1 節說兩者都可用，但只在 Pro 機型上驗證過）、送 0x4D host capabilities，或 AirPods 5 只透過 BLE 廣播提供電量（本 app 原本就從廣播讀電量）。另一個結果：**同一次 bridge session 中，ACL 斷線再連線後會自動再注入一次**，第二次也成功。

**改用 `FF FF FF FF` 訂閱（16:46–16:49）：找到原因。** bridge 加上 `--aap-mask`（`Install-BridgeTask.ps1 -AapMask`），以 `FF FF FF FF` 重做同樣的操作：

| 時間 | 經過 |
|---|---|
| 16:47:42.171–.237 | 注入，handshake 回應 25 ms，以 `FF FF FF FF` 訂閱 |
| 16:47:42.347 | **0x0004 battery，0x0F 後 109 ms**，22 bytes：右 53% 放電中、左 53% 放電中、盒 status 04（未連線，level 為佔位值 0） |
| 16:47:44–16:48:16 | 每次拿下、戴回、放進盒子都有 0x0004，共 11 筆；pod 進盒時 status 變 01（充電中），盒子出現時為 76%／放電中，盒子離線時 level 為佔位值 255（`FF`）／status 04 |
| 16:48:19.633 | 蓋上盒子，ACL 斷開；16:48:47 重新連上後第三次注入同樣成功（handshake 38 ms） |

**結論：** 這副 AirPods 5 只有在訂閱遮罩第 3 個 byte 的最低位元也是 1（`FF FF FF FF`）時才送 0x0004；`FF FF FE FF` 下其他通知都有、唯獨沒有 battery。封包格式、元件代碼（02 右、04 左、08 盒）、status 值，以及 status 04 時 level 為 `00` 或 `FF` 佔位值，都與 3.1 節一致。**A4 判準 (3) 以 `FF FF FF FF` 通過**（109 ms）。之後一律使用 `FF FF FF FF`（推論：Pro 機型兩者皆可，所以 `FF FF FF FF` 是較安全的預設）。

同一段時間還有一次與注入無關的斷線：16:46:40.2 AirPods 的 ACL 建立並加密後 200 ms，對端以 **reason 0x14**（Remote Device Terminated Connection due to Low Resources）斷開，當時 proxy 還在 settling、沒有送出任何封包；同一秒另一條 ACL 也以 0x13 斷開。約 57 s 後 AirPods 自行重連，之後一切正常。推論是 bridge 重啟時 AirPods 正在切換連線對象，原因未查明。

### 8.22 I9 結果（2026-11-30 16:54–16:57）：救援演練

不經由 bridge，以系統管理員依序執行三個腳本，再重開機一次：

| 步驟 | 結果 |
|---|---|
| 還原前快照 | driver store 有 `oem155.inf`（`apdhcibridge.inf`）與 I3 的 `oem154.inf`（`apdwinusbtest.inf`）；兩張原型憑證在 LocalMachine Root 與 TrustedPublisher；排程工作 `ApdHciBridge` 執行中；usbip 有一筆 persistent attach；實體 radio 在 WINUSB、虛擬 radio 在 BTHUSB；AirPods 與 iPhone（傳統＋LE）配對都在 |
| `Uninstall-BridgeTask.ps1`（16:54:25） | 移除工作與 `%ProgramFiles%\ApdHciBridge`，停止 client 的自動 attach，detach，清空 stash |
| `Restore-IntelDriver.ps1`（16:54:30） | 以 `DiInstallDevice` 把實體 radio 指定回 `oem117.inf`，刪除 `oem155.inf`，移除憑證，刪除 state 檔；回報 `BTHUSB`／`oem117.inf`／OK。但 Kernel-PnP 事件 **403「要求系統重新開機以完成設定」**（Intel 的 `ibtusb.inf` 套件要求），實際執行中的 stack 仍是 WINUSB、`DN_NEED_RESTART` 為真，所以此時沒有藍牙。這與 I4 換成 WinUSB 時相同：換掉這顆 radio 的 driver 一律需要重開機 |
| `Uninstall-TestDriver.ps1`（16:54:41，選做） | MSI 測試裝置回到 `HidUsb`，`oem154.inf` 與它的憑證刪除 |
| 重開機（16:56:20 開機） | 實體 radio 的執行中 stack 為 **BTHUSB ＞ ibtusb ＞ ACPI ＞ USBHUB3**、`oem117.inf`、`DN_NEED_RESTART` 清除；`BTH\MS_BTHBRB`、`MS_RFCOMM`、`MS_BTHPAN`、`MS_BTHLE` 都在，bthserv 執行中 |

I9 判準：

| 判準 | 結果 |
|---|---|
| 藍牙完全恢復 | **通過。** 原生 Intel stack 載入，四個 Bluetooth enumerator 都在 |
| 配對仍在 | **通過。** AirPods 與 iPhone（BTHENUM 與 BTHLE）的節點都在、OK；AirPods 已自動連上，三個音訊端點都在 |
| `pnputil /enum-drivers` 中沒有殘留的接管 INF | **通過。** `apdhcibridge.inf` 與 `apdwinusbtest.inf` 都不在；原型憑證 0 張；沒有排程工作、bridge 行程、usbip 的 imported 或 stashed 裝置；state 檔已刪除 |

唯一留下的是虛擬 radio 的 devnode（`USB\VID_8087&PID_0033\2&…`），目前 present=False，不影響任何東西；若要清除可用 `pnputil /remove-device`。usbip-win2 本身（I2 安裝）仍在，不屬於 I9 的範圍。還原流程中唯一需要注意的是重開機：`Restore-IntelDriver.ps1` 的「DONE」只代表 driver 已指定，實際載入要等重開機（RESCUE.txt 應補上這一點）。

**第 0 階段（I0–I9）結論：** 在內建 Intel AX211 上，方案 C 的每一步都已實測通過：WinUSB 接管、Intel 原生驅動在虛擬 radio 上載入並經由 bridge 下載韌體、A2DP 與 HFP（isochronous 轉送）、其他裝置、停用／睡眠／休眠／重開機／停止 bridge 的自行恢復、HCI 觀察、AAP 注入（A4 五項判準全部通過），以及完整還原。已知的未解項目：重開機後恢復需 67 s（usbip-win2 的 attach 等待）、HFP 期間的 `Data_Buffer_Overflow`（無可聽見影響）、休眠修正（Reset 失敗即重建 session）尚未被觸發驗證，以及 16:46 那次與注入無關的 reason 0x14 斷線。

### 8.23 第 1 階段開工（2026-11-30）：AAP 進 app、穩定性

**bridge：**

| 項目 | 內容 |
|---|---|
| 常駐通道 | `--aap-hold 0`（`Install-BridgeTask.ps1 -InjectAap` 的預設）不再關閉通道；通道被對端關閉或開啟失敗時，ACL 還在就 15 s 後重開，每條 ACL 最多 3 次。connect 逾時不重試，以免與遲到的回應在同一個本地 CID 上重疊 |
| 給 app 的 pipe | `\\.\pipe\AirPodsDesktop.Aap.v1`（`AapPipeProtocol.h`、`AapPipeServer.*`）：SDDL 只允許 SYSTEM、Administrators 與互動式使用者，`PIPE_REJECT_REMOTE_CLIENTS`，一次一個 client。訊息為 8 byte header（版本、型別、長度）＋最多 1024 byte payload。bridge 送 Status 與 AAP 封包（不送 0x0031），app 只能送 0x0009 控制命令（injector 的 allow-list 再檢查一次）。app 連上時先補送每種封包最新的一筆（0x0009 依設定 id），不必等下一次變化。pipe 由單一 thread 處理讀寫，慢的 client 只會被斷線，不會卡住 bridge |
| R15 | radio 不在 WinUSB 上時，等待訊息直接說明可能是 Windows Update 換掉了接管 driver、要重跑 `Install-Takeover.ps1`；bridge 不自行修復 |
| 開機延遲的真正原因 | 第 1 階段的第一次重開機（17:34:00 開機）中，bridge 在 17:34:46.8 寫下第一行 log 後，下一行在 **82 s 後**才出現。兩行之間只有 log：第一次呼叫 `std::chrono::current_zone()` 要初始化時區資料庫，開機初期花了 82 s，這段時間 bridge 還沒開始 accept，usbip 的 attach 只能等。I6 的「bridge 就緒後還要 54 s」推論也是同一原因。Log 改用 `GetLocalTime`；新版尚未部署，下次重開機驗證 |
| 主動 attach（實驗） | `--attach-with <usbip.exe>`（`-KickAttach`）：bridge 就緒 3 s 後若沒有 client，就執行一次 `usbip attach --once`。這次它在 15 s 內沒有結束（被上面的 82 s 卡住），17:37:26 才 import；效果待新版重測 |

**app：**

| 項目 | 內容 |
|---|---|
| `Core::Aap`（apd_domain） | 解析 0x0004 battery 與 0x0009 設定（0x0D 為 listening mode）；編碼切換命令，切到 Off 時先送 0x34 01（3.1）。pipe 的 frame reader；版本不符、未知型別或過長即視為損壞 |
| `Core::Aap::Client`（apd_core，`_win`） | 每 3 s 嘗試連 pipe，沒有 bridge 時什麼都不做；以 `SECURITY_IDENTIFICATION` 開啟，並只接受 owner 為 LocalSystem 或 Administrators 的 pipe，避免一般使用者先佔用同名 pipe |
| Manager | 廣播（BLE）狀態仍是主體；AAP 在上面疊加：電量改用 AAP 的精確百分比與充電狀態（單電池機型除外），`State` 多一個 `listeningMode`。AAP 有更新時以最後一次廣播狀態重新送出；裝置遺失或斷線時清除 |
| 托盤 | 「Noise control」子選單（Off、Noise cancellation、Transparency、Adaptive），只在 AirPods 經由 AAP 回報 listening mode 時出現 |
| 測試 | `AirPodsDomainTests` 新增 4 項（battery、listening mode、編碼、pipe frame），全部 16 項 CTest 通過；bridge 新增 `AapPipeTests` |

**第一次端對端（17:45–17:46）：** app 在 17:45:54 連上 pipe；17:46:08 新的 ACL 上注入、handshake 10 ms、0x0F 後 55 ms 收到 battery（左 38%、右 35%）。17:46:27.8 與 17:46:30.4 app 從托盤送出兩次 0x0D，AirPods 各在約 0.9–1.0 s 後回報新的 0x0009（與 3.1 節「約 1 s echo」相符）。使用者確認（事後補記）：托盤與 popup 的電量顯示為精確百分比（不是廣播的 10 的倍數），從托盤切換降噪模式時耳朵聽得出模式改變。

**推送後的安全審查與修正（同日）：** 自動安全審查對推送內容提出三項，都成立並已修正：

| 問題 | 修正 |
|---|---|
| pipe 的 instance 在 client 斷線後被關閉再重建，中間有空窗，其他程式可以用同名、自己的安全描述元建立 pipe（squatting） | 整個 bridge 生命週期只建一個 instance（`FILE_FLAG_FIRST_PIPE_INSTANCE`），client 之間只 `DisconnectNamedPipe`，不關閉；連線失敗時也先 disconnect 再等下一個 |
| DACL 的 IU 讓任何互動式使用者（例如快速切換使用者的另一個帳號）都能連上，讀到全部 AAP 封包（含 0x002B 已知 host 與位址、0x001D 裝置資訊）並送任何 0x0009 設定 | 只接受 `GetNamedPipeClientSessionId` 等於 `WTSGetActiveConsoleSessionId` 的 client；只轉送與補送 app 用到的 0x0004、0x0009；app 能送的只剩 0x0D（值 1–4）與 0x34 01，其餘位元組必須為 0 |
| log 目錄在 `%ProgramData%`，一般使用者可預先建立並保有擁有者權限，再用連結把 SYSTEM 寫的 log 導到任意檔案（HIGH） | 改放 `%ProgramFiles%\ApdHciBridge\logs`（只有系統管理員能建立）；腳本拒絕 reparse point 與擁有者不是 SYSTEM／Administrators 的資料夾，並明確設定擁有者與 DACL |

這三項都只在 bridge 與安裝腳本；app 端 client 原本就只接受 owner 為 LocalSystem 或 Administrators 的 pipe。新版 bridge 尚未部署。

### 8.24 換到第二台開發機（2026-11-30）：腳本參數化、SCO 節流、RZ616 評估

開發移到第二台電腦（桌機）。前 23 節的實測機仍在接管狀態，排程工作跑的是 4d5bbce 之前的 bridge，安全修正尚未部署；還原照 8.22 依序執行 `Uninstall-BridgeTask.ps1`、`Restore-IntelDriver.ps1` 後重開機。

**腳本參數化。** `Driver/IntelTakeover` 與 `Driver/MsiTest` 原本寫死第一台的 radio instance、備份資料夾、Intel 套件名稱（`oem117.inf`）與 SDK 版本，換機就會作用在錯的地方。改成：

| 項目 | 作法 |
|---|---|
| 備份資料夾 | 每個腳本收 `-BackupDir`，或讀環境變數 `APD_BLUETOOTH_BACKUP`；資料夾必須已存在（備份步驟建立，裡面有 RESCUE.txt），找不到就在改任何東西之前停止 |
| 實體／虛擬裝置 | 依 hardware ID 找唯一一個 present 的裝置，以「祖先中有沒有 PCI host controller」區分實體與 usbip-win2 的虛擬複本（兩者 hardware ID 相同）；`-InstanceId` 可覆寫。找到的不是剛好一個就停止 |
| Intel 套件 | `Install-Takeover.ps1` 的預檢改為「radio 在 BTHUSB 上、套件是 Intel 提供的 `oemNN.inf`」，並把該名稱記進 state 檔；`Restore-IntelDriver.ps1` 依序用 `-IntelInf`、state 檔、Driver Store 中唯一一個能驅動這顆 radio 的 Intel Bluetooth 套件（以 `DI_ENUMSINGLEINF` 檢查）。舊 state 檔（第一台）走最後一條路，仍會找到 `oem117.inf` |
| SDK 工具 | `makecat.exe`、`signtool.exe` 取已安裝的最新 Windows SDK |
| 還原訊息 | `Restore-IntelDriver.ps1` 的 DONE 明說要重開機才會載入（8.22 的教訓） |

共用函式在 `Driver/DeviceDriver.psm1`。在第二台上以 PowerShell 7 與 Windows PowerShell 5.1 驗證：所有腳本可解析、維持 ASCII，偵測函式對這台的 RZ616 回報一個實體裝置、零個虛擬裝置，沒有 Intel radio 時明確停止。腳本本身需要系統管理員權限、會改動系統，沒有在第二台執行。

**SCO 節流（`--pace-sco`，實驗）。** 重看 8.15 與 8.19 的數字可以算出溢位的來源：eSCO 用 alt 6（63 byte），IN 每 5 s 42 KB，正好是每 7.5 ms 一個 63-byte 封包的空中速率；OUT 每 5 s 約 830 筆、每筆一個 63-byte 封包，也就是每 6 ms 一筆，**每秒多出約 33 筆**，與「約每 30 ms 一次 `Data_Buffer_Overflow`」吻合：controller 丟掉的正是多送的封包。兩輪 HFP 的 OUT 筆數不同（830 與 750），代表 host 的送出節奏跟著 OUT 完成回覆走，而不是自己的固定時鐘（推論）。bridge 太快完成 OUT，host 就送得太快。

`Source/ScoPacer.*`（純邏輯，`Tests/ScoPacerTests.cpp`）以 SCO IN 實際收到的位元組數當時脈：每收到 IN 位元組就增加 credit（上限約 4 個封包，小於 controller 的 6 個 SCO buffer），OUT 用掉 credit 才發出，不夠就依序暫存，等 IN 帶來 credit 再發。連續 50 ms 沒有 IN 資料時不節流（新串流、或 IN 停了），所以節流只會延後 OUT，不會因為缺 IN 而卡住。暫存超過 8 筆（約 50 ms）時丟掉最舊的一筆、回報 host 已完成：只有 host 不會減速時才會發生，失去的就是 controller 原本會丟的那部分，但不觸發 overflow、延遲有上限。暫存中的 URB 被 UNLINK 時直接回 RET_UNLINK；`SET_INTERFACE` 與 session 結束時全部取消。預設關閉，以 `--pace-sco`（`Install-BridgeTask.ps1 -PaceSco`）開啟，5 s 摘要多一行 `sco pacing`（暫存、丟棄、未節流的筆數）。

**待實機驗證：** 在 Intel 機器上開與不開 `-PaceSco` 各錄一段 HFP，比較 `Data_Buffer_Overflow` 的次數、`sco pacing` 的丟棄數（host 若真的跟著完成回覆走，應接近 0），以及耳機端是否聽得出差異。

**RZ616（MediaTek MT7922）能不能走方案 C：文件評估，未動驅動。** 第二台的藍牙是 AMD RZ616：Wi-Fi 走 PCIe，藍牙是 USB composite 裝置 `0E8D:0616` 底下唯一的 function `MI_00`（bus 回報名稱 BT_FUNCTION），執行中的 stack 為 **BTHUSB ＞ MTKBTFilterx64 ＞ usbccgp**，套件是 Mediatek 的 `mtkbtfilter.inf`（WHQL，以 hardware ID `USB\VID_0E8D&PID_0616&MI_00` 比對），inbox 的 `bth.inf` 以 compatible ID 比對、排名較低。

| 面向 | Intel AX211（已驗證） | RZ616 | 對方案 C 的含意 |
|---|---|---|---|
| 驅動結構 | ibtusb 是 BTHUSB 的 lower filter，負責韌體 | MTKBTFilterx64 是 BTHUSB 的 lower filter | 同一型態：讓 vendor filter 在虛擬 radio 上照常載入（推論） |
| 韌體 | 每次冷開機下載（8.15） | Linux 的 MT7922 路徑每次 setup 都經 HCI vendor opcode 0xFC6F（WMT）下載 `BT_RAM_CODE_MT7922_1_1_hdr.bin`，每段最多 250 byte，沒有「已載入就略過」的檢查（只有逐段的 done 狀態）[U27] | 和 Intel 一樣必須由虛擬 radio 上的 vendor driver 經 bridge 下載；Windows driver 的實際流程未知 |
| WMT 回覆 | 走 interrupt IN | Linux 以 EP0 的 vendor control IN（`bmRequestType` 0xC0、`bRequest` 1、`wValue` 0x30、長度 64）每 0.5 ms 輪詢 [U27] | bridge 已轉送一般 control 傳輸；下載期間 EP0 往返很密，loopback 的延遲要實測 |
| 暫存器存取 | — | Linux 以 vendor control 讀寫晶片暫存器，`bmRequestType` 0x5E／0xDE 的 recipient 欄位是 USB 保留值 0x1E [U27] | **WinUSB 會不會拒絕保留的 recipient 是最大未知**；bridge 對這種請求用 default handle |
| 復原 | port reset 只回報成功（8.12） | Linux 的 MT7922 subsystem reset 只寫暫存器，不做 USB port reset、不重新列舉 [U27] [U28] | 這點對 USB/IP 比 Intel 友善（推論，Windows driver 的作法未驗證） |
| USB 拓樸 | 單一裝置，class E0 | composite：usbccgp 底下的 `MI_00`；Linux 另在 interface 2 以 interrupt 端點傳 LE ISO [U27] | 接管要綁 `MI_00` 而不是 parent [U13]；WinUSB 要能取得 function 內的 interface 1（SCO）與 2。虛擬 radio 也會是 composite，usbccgp 再列舉出 `MI_00` 給 Mediatek 套件（推論） |
| 接管 INF 比對 | 只比對 compatible ID，讓 Intel 的 hardware ID 套件在虛擬 radio 上勝出（8.12） | 同樣只能比對 compatible ID（`USB\COMPAT_VID_0e8d&Class_e0&SubClass_01&Prot_01` 一類），實體 radio 用 `DiInstallDevice` 指定 | 設計 D2 可沿用 |
| Wi-Fi | 獨立 | 同一顆晶片，Wi-Fi 在 PCIe（mtkwl6ex） | 接管 USB 藍牙不影響 Wi-Fi 的 bus；但 MediaTek 的藍牙與 Wi-Fi 共存協調是否經由 driver 之間的介面，未知 |
| 已知案例 | usbip-win2 上 Intel AX201 列舉失敗的 issue [U4]，AX211 實測可用 | 沒有找到 MediaTek 藍牙經 usbip-win2 的成功或失敗報告 | 無前例 |

**結論：** RZ616 與 Intel 在「vendor filter 掛在 BTHUSB 下、韌體由主機每次下載」這個核心結構上相同，所以方案 C 在原理上可行；不同之處是 composite function、EP0 上的 WMT 輪詢、以及帶保留 recipient 的 vendor 請求。後者若被 WinUSB 拒絕，韌體下載會在第一步失敗，方案 C 在這顆晶片上就不成立。要確認只能做一輪對應 I0–I5 的實測（唯讀補查 → 備份與還原點 → WinUSB 接管 `MI_00` → bridge → 虛擬 radio 上 MTKBTFilter 是否載入、韌體是否下載成功），每一步都要擁有者同意。不改機器的 I0 唯讀補查已完成，見下。

**RZ616 唯讀補查（對應 I0，2026-11-30）。** 以 hub 的 `IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION` 讀 configuration descriptor（標準 GET_DESCRIPTOR，不經過藍牙驅動、不改任何設定），並讀事件記錄與 `Device Parameters`：

| 項目 | 結果 |
|---|---|
| 速度 | **high-speed**（bulk 512 byte）。Intel AX211 是 full-speed（8.8），usbip-win2 0.9.7.7 修的「Invalid Configuration Descriptor」只影響 low／full-speed [U4]，與這顆無關 |
| 配置 | 254 byte、3 個 interface、self-powered（0xE0）、100 mA；**一個 IAD 涵蓋 interface 0–2**（class E0/01/01），所以 usbccgp 只產生一個 `MI_00`，WinUSB 綁在它上面就能用到三個 interface |
| Interface 0 | `0x81` interrupt IN 16、`0x82` bulk IN 512、`0x02` bulk OUT 512 |
| Interface 1（SCO） | alt 0–6，`0x83`／`0x03` isochronous，wMaxPacketSize 0、9、17、25、33、49、63，**bInterval 4**。high-speed 的 bInterval 4 是每 8 個 microframe 一個封包，也就是每 1 ms 一個，與 Intel 的 full-speed 速率相同；WinUSB 對這個 interval 的封包數沒有倍數限制 [U12] |
| Interface 2 | alt 0：`0x8A`／`0x0A` interrupt 64；alt 1：同端點 512（Linux 用來傳 LE ISO [U27]）。bridge 的 interrupt OUT 走 `WinUsb_WritePipe`，不需新程式（推論） |
| `Device Parameters` | 與 Intel 相同的 `Sco Support Type = 0`、`SCO Max Channels = 2`、`DeviceSelectiveSuspended = 1`；`VsMsftOpCode = 0xFD30`（Intel 是 0xFC1E）；MTKBTFilterx64 服務為 Manual、執行中 |
| 事件記錄 | Kernel-PnP Configuration 的保留期間內沒有這顆 radio 的事件（期間沒有重新安裝）；System 中原生 stack 的基準：BTHUSB 18（無法把 link key 存到介面卡）兩次、3（命令逾時）一次、16（相互驗證失敗）一次。是否每次開機重新列舉，要等實測時看 bridge 的 PnP 通知 |

對 8.5 步驟的影響：接管目標是 `MI_00` 而不是 parent；`DiInstallDevice` 指定 WinUSB 時，Mediatek 的 lower filter 會一起被換掉（推論，filter 寫在 `mtkbtfilter.inf` 的 install section）。還原要回到 `mtkbtfilter.inf` 的 `oemNN.inf`；這台的 Driver Store 有兩個版本（1.1038.0.440 使用中，1.1037.0.395 較舊），還原腳本必須記錄並指定使用中的那一個，不能靠「唯一一個廠商套件」的後備規則。

**專案擁有者的決定（2026-12-01，方案 C）。** 3.8 節是為方案 A（自寫、Microsoft 簽章的 kernel driver）寫的；方案 C 的對應決定如下，3.8 的安裝程式設計在方案 C 進入發佈階段前不實作：

| 問題 | 決定 | 理由與後續 |
|---|---|---|
| Q23／R15：Windows Update 換掉接管 driver | **偵測後通知，一鍵修復** | 不改群組原則（會擋掉整台電腦的 driver 更新），bridge 也不自行改 driver。bridge 偵測到 radio 不在 WinUSB 上時讓 app 顯示通知，使用者按「修復」後以 UAC 重新接管。實作見 8.25 |
| 接管 INF 的簽章 | **每台機器自簽**（現行原型作法） | 安裝時產生只有 code signing EKU 的憑證，簽完 catalog 即刪除私鑰，公開憑證放進 LocalMachine Root 與 TrustedPublisher；driver 本身是 Microsoft 簽章的 `winusb.sys`，不需要 Test Mode。Attestation 簽章等要給一般使用者時再評估 |
| 發佈方式 | **先只給開發者** | 維持腳本與文件，主安裝程式不變；累積更多機型（例如 RZ616）的實測後再決定是否做獨立的 AAP 外掛安裝程式 |


### 8.25 一鍵修復（2026-12-01）：R15 的實作

依 8.24 的決定實作「偵測後通知、一鍵修復」：

| 元件 | 內容 |
|---|---|
| pipe 的生命週期 | `--inject-aap` 時 pipe 改由 `Main` 建立，整個行程期間存在；以前跟著 `UsbIpServer` 建立，radio 不在時 app 連不上，也就無從知道原因。`PipeRouter` 在 server 執行時把 pipe 的呼叫轉給它，其餘時間只回 Status |
| Status 的 radio byte | Status 在原本兩個 byte 後面加一個 `RadioState`：0 服務中、1 不在、2 被別的 driver 綁走（`WinUsbDevice::BoundToOtherDriver`：裝置存在但 function driver 不是 WinUSB）。舊版 app 只讀第一個 byte；新版 app 讀到兩個 byte 時視為服務中（`Core::Aap::Pipe::ParseStatus`，`AirPodsDomainTests::ParsesAapPipeStatus`） |
| app | `Manager` 在 radio 狀態變成「被接走」時發出 `AapRadioTakenChanged`；托盤顯示通知與「Repair noise control and exact battery...」項目。按下後 `Core::Aap::RunRepair` 以 `runas`（UAC）執行 `%ProgramFiles%\ApdHciBridge\Repair-Takeover.ps1` 並等它結束，依結束碼回報：完成、需要重開機、沒有需要修的、使用者取消、沒有安裝、失敗 |
| 修復腳本 | `Repair-Takeover.ps1` 讀同目錄的 `takeover.json`（radio instance 與接管套件的 `oemNN.inf`，由 `Install-BridgeTask.ps1` 從 `Install-Takeover.ps1` 的 state 檔寫入），停止 bthserv、以 `DiInstallDevice` 把接管套件指定回 radio、再啟動 bthserv。不建立憑證、不新增套件；log 在 `logs\repair.log`。腳本、模組與設定都在只有系統管理員能寫的資料夾，所以提升權限執行的內容就是安裝時放進去的內容 |
| 憑證效期 | 原型的自簽憑證只有 30 天，而 catalog 沒有 timestamp，過期後同一個套件可能無法再被選用（推論，未驗證），修復就會失效。改為 20 年；私鑰在簽完 catalog 後立即刪除，效期長短不增加任何可再簽署的能力。**第一台的憑證在 2026-12-30 到期**，之後若要修復，需要重跑 `Install-Takeover.ps1`（新的套件與憑證） |

**驗證（第二台，不改機器）：** 以 bridge 指向這台綁在 BTHUSB 上的 RZ616 `MI_00`、加假的注入位址，bridge 回報「綁在 BTHUSB、不是 WinUSB」並持續等待，不開啟裝置；以 pipe client 連上後收到的 Status 為 `00 00 02`（radio 被別的 driver 綁走）。app 端的通知與 UAC 修復需要以 SYSTEM 或系統管理員擁有的 pipe 才會被 app 信任，尚未端對端執行；在有接管的機器上驗證：讓 Windows Update（或手動在裝置管理員）換回廠商 driver，確認通知出現、修復後 bridge 自行恢復。

### 8.26 RZ616 走方案 C：準備與步驟（2026-12-01）

專案擁有者決定在第二台的 RZ616（MediaTek MT7922）上也做方案 C。以下是不改機器就能完成的準備，以及之後每一步要做的事；每一步都要擁有者同意，需要系統管理員權限的腳本由擁有者執行。

**準備（已完成，未改變系統）：**

| 項目 | 內容 |
|---|---|
| radio profile | 腳本資料夾由 `Driver/IntelTakeover` 改名為 `Driver/Takeover`，`Restore-IntelDriver.ps1` 改名為 `Restore-VendorDriver.ps1`（`-IntelInf` 保留為 `-VendorInf` 的別名）。`DeviceDriver.psm1` 的 profile 列出各 radio 的差異：devnode 的 hardware ID、廠商套件的 provider、接管 INF、state 檔名與 usbip 顯示的 VID:PID。不給 `-Radio` 時用這台唯一存在的已知 radio；第二台自動選到 MediaTek。Intel 沿用 `intel-takeover.state.json`，第一台的 state 檔仍可讀；state 新增 `vendorInf` 與 `instance`，舊的 `intelInf` 仍會讀 |
| 接管 INF | `ApdHciBridgeMediaTek.inf`：只比對 compatible ID `USB\COMPAT_VID_0e8d&Class_e0&SubClass_01&Prot_01`，`DeviceIdleEnabled = 0`。以 `DI_ENUMSINGLEINF` 唯讀驗證：它對 `MI_00` 提供 driver，對 parent 不提供；Intel 的接管 INF 對 `MI_00` 不提供；使用中的 `oem26.inf` 仍對 `MI_00` 提供（還原路徑成立）。`makecat` 試產 catalog 成功 |
| composite 的 device interface | 唯讀確認：`GUID_DEVINTERFACE_USB_DEVICE` 只註冊在 parent（usbhub 為整顆裝置註冊），`MI_00` 沒有，bridge 原本會找不到它。INF 以 `DeviceInterfaceGUIDs` 讓 WinUSB 註冊 bridge 自己的 GUID `{5A782440-F118-4820-96D4-3C257DF185F8}`，bridge 開啟與 `--list` 都改為兩種 GUID 擇一 |
| 備份腳本 | `Backup-Radio.ps1`（I1 的通用版）：建立備份資料夾，存 driver 與裝置清單、以 `pnputil /export-driver` 匯出廠商套件、匯出 radio 的 Enum／driver 機碼與 BTHUSB、MTKBTFilterx64 服務機碼、建立還原點「pre-ApdHciBridge MediaTek」（24 小時內已有還原點時 Windows 會略過，腳本會檢查並警告）、寫 `RESCUE.txt`。資料夾內含這台的藍牙位址，不進 repo |
| 測試裝置 | 這台主機板的 MSI Mystic Light 控制器是 `1462:7D76`（第一台是 `7D99`）。`ApdWinUsbTest.inf` 加上 `7D76`，`MsiTest` 腳本以 `-HardwareId` 或自動偵測選擇；唯讀驗證 INF 對它提供 driver |
| 環境 | 沒有藍牙鍵盤或滑鼠；配對的藍牙裝置 4 個；usbip-win2 尚未安裝；還原點需要系統管理員權限才能查 |

**步驟（對應第一台的 I1–I9）：**

| 步驟 | 動作 | 改動 | 通過條件 |
|---|---|---|---|
| M1 | `Backup-Radio.ps1 -BackupDir <資料夾>` | 備份檔案與一個還原點 | RESCUE.txt、匯出的 `mtkbtfilter.inf` 套件、還原點都在 |
| M2 | 安裝 usbip-win2 0.9.8.1（先比對 SHA-256 `38cad6d4…8518a`，8.10） | 兩個 WHQL kernel driver、USB hub 重新列舉 | `usbip.exe` 可執行，Driver Store 的 `.cat` 為 WHQL |
| M3 | `MsiTest/Install-TestDriver.ps1` 把 `7D76` 綁到 WinUSB，bridge 以 `--test-product-id` 匯出，`usbip attach` | 暫時無法調燈效 | 虛擬裝置列舉成功；驗證這台的 usbip-win2 與 bridge，不碰藍牙。之後 `Uninstall-TestDriver.ps1` |
| M4 | `Install-Takeover.ps1`（MediaTek） | **藍牙中斷**，直到 M5 或還原 | `MI_00` 在 WinUSB 上，`ApdHciBridge.exe --list` 看得到它 |
| M5 | bridge 開 `MI_00`、`usbip attach` | 無 | 虛擬 composite 裝置 → usbccgp → `MI_00` 載入 `mtkbtfilter.inf`；**韌體下載成功**（最大未知：WMT 輪詢與 recipient 0x1E 的 vendor request 經 WinUSB 是否被接受）；AirPods 連上、A2DP 與 HFP 正常 |
| M6 | `Install-BridgeTask.ps1`，停用／睡眠／休眠／重開機／停止 bridge | 排程工作 | 每項 60 s 內自行恢復，沒有殘留裝置 |
| M7 | `--hci-trace` 觀察 | 無 | 取得 buffer 數、CID 配置等，與 Intel 比較 |
| M8 | `-InjectAap` | 無 | A4 判準，app 顯示精確電量與降噪控制 |
| M9 | `Uninstall-BridgeTask.ps1`、`Restore-VendorDriver.ps1`、重開機 | 還原 | 原生 stack 回來、配對仍在、沒有殘留 |

**中止條件：** M5 的韌體下載失敗或 MTKBTFilter 無法在虛擬裝置上啟動時，記錄 log 後立刻執行 M9 還原；這代表方案 C 在 MT7922 上需要 bridge 端額外處理（例如 vendor request 的轉換），要再評估。

**M1 結果（2026-12-01 00:43）：** 專案擁有者以系統管理員執行 `Backup-Radio.ps1`。備份在 repo 之外的 `ApdBluetoothBackup\2026-12-01\`：driver 與裝置清單、`oem26.inf`（`mtkbtfilter.inf`）匯出成功、radio 的 Enum／driver 機碼與 BTHUSB、MTKBTFilterX64 服務機碼、還原點 #372「pre-ApdHciBridge MediaTek」、`RESCUE.txt`。匯出的套件裡附帶 `BT_RAM_CODE_MT7922_1_1_hdr.bin` 等韌體檔，證實 Windows 版 driver 也由主機下載韌體，與 Linux 的 btmtk 相同 [U27]。

**M2 結果（2026-12-01 00:45）：** 下載 `USBip-0.9.8.1-x64.exe` 到備份資料夾旁的 `downloads\`，SHA-256 與 GitHub digest 相符，Authenticode 有效（與 8.10 相同的簽章者，Microsoft timestamp）。經專案擁有者同意，以 UAC 靜默安裝（`/VERYSILENT /NORESTART`，log 在備份資料夾）：結束碼 0，`ROOT\USB\0000`「USBip 3.X Emulated Host Controller」OK，`usbip2_filter`、`usbip2_ude` 已載入，Driver Store 資料夾名稱與第一台相同；兩個套件的 `.cat`、`.sys` 都是「Microsoft Windows Hardware Compatibility Publisher」，EKU `1.3.6.1.4.1.311.10.3.5`、`…10.3.39`，即 WHQL；沒有測試憑證。RZ616 仍是 BTHUSB／`oem26.inf`、OK。installer 另外註冊排程工作「USBip Detach All On Reboot Or Shutdown」，並要求重開機。

**M2 之後的藍屏（2026-12-01 00:47:48）：** 安裝約 3 分鐘後、閒置中（專案擁有者確認沒有任何操作）發生 `0xA5` ACPI_BIOS_ERROR，參數 `(0x3, 0, 0xC000009A, 0)`：ACPI_FAILED_MUST_SUCCEED_METHOD，interpreter 回傳 `STATUS_INSUFFICIENT_RESOURCES`。經擁有者同意安裝 WinDbg 並以 UAC 複製 minidump（存在備份資料夾的 `crash\`）分析：

| 項目 | 結果 |
|---|---|
| 當機堆疊 | `storport!RaDriverPowerIrp` → `RaidAdapterPowerDownDevice` → `RaidAdapterStopOnPowerdown` → `ACPI!ACPIFilterIrpSetPower` → `ACPIBuildRegRequest`（`_REG`）→ `ACPIBuildCompleteMustSucceed` → bugcheck。也就是儲存控制器閒置進入低電源狀態時，ACPI 執行它的 `_REG` 失敗 |
| usbip-win2 | `usbip2_ude`、`usbip2_filter` 已載入，**不在堆疊上**；卸載清單中 `usbip2_filter` 出現多次（安裝時重啟各 root hub 的正常結果） |
| 既有紀錄 | 2026-11-18 已有一次與 usbip 無關的 `0xD1`；自 10-01 起共 3 次 Kernel-Power 41。BIOS 為 A.80（2023-11-07） |
| 判斷 | 證據指向平台（儲存控制器的電源轉換與 ACPI），不是 usbip-win2；但 0.9.8.1 有作者自承的回歸風險，記憶體毀損可能讓別處的配置失敗，無法完全排除（推論） |

處置：重開後 usbip-win2、radio 與藍牙都正常。繼續 M3，但若再出現藍屏、或藍屏發生在 attach 之後且堆疊含 usbip，就停下並改用 0.9.7.7 或移除 usbip-win2。

**M3 結果（2026-12-01 01:08–01:10）：通過。** 經專案擁有者同意以 UAC 執行 `MsiTest/Install-TestDriver.ps1`：`1462:7D76` 由 HidUsb 換成 WINUSB，不需重開機，套件發布為 `oem106.inf`，私鑰已刪除。bridge（不需權限）以 `--test-product-id 7D7F` 匯出；`usbip list` 正確解出 1-1、`1462:7d7f`、一個 HID interface；`usbip attach --once` 成功（Full Speed、zero-copy），虛擬裝置 `USB\VID_1462&PID_7D7F\…` 自動綁上 HID、狀態 OK，實體裝置仍在 WINUSB。detach 後虛擬裝置消失、bridge 回到 listen；重新 attach 一樣成功；最後 detach 時 bridge 取消未完成的 interrupt IN（-104）並結束 session，沒有殘留。之後以 `Uninstall-TestDriver.ps1` 還原：裝置回到 HidUsb、套件與憑證刪除、state 檔刪除。整段期間沒有藍屏。這台的 usbip-win2 與 bridge 都能用；RZ616 本身是 high-speed，M5 才會驗到 high-speed 的路徑。

**M4 結果（2026-12-01 01:26–01:31）：通過。** 專案擁有者決定不更新 BIOS、直接進行。`Install-Takeover.ps1`（自動選 MediaTek profile）：catalog 簽章、私鑰刪除、憑證 20 年，套件發布為 `oem106.inf`，`DiInstallDevice` 指定到 `MI_00`，回報 `[reboot required]`。實際執行中的仍是 BTHUSB ＞ MTKBTFilterx64 ＞ usbccgp；`Restart-Radio.ps1` 的 `pnputil /restart-device` 被拒（裝置在等待重開機），與第一台 I4 相同。重開機後 `MI_00` 執行 WINUSB ＞ usbccgp，`ApdHciBridge --list` 以 bridge 自己的 interface GUID 找到它，證實 composite function 的修正有效。

**M5 結果（2026-12-01 01:35–01:38）：未通過，依中止條件還原。**

| 時間 | 經過 |
|---|---|
| 01:35:54 | bridge 匯出 `MI_00`（`0e8d:0616`、high-speed、3 個 interface）；`usbip list` 正確顯示 IAD 與三個 E0/01/01 interface |
| 01:36:01 | `usbip attach` 成功；虛擬 composite `USB\VID_0E8D&PID_0616\2&…&0&1`（位置衍生的 ID，因為 usbip 沒有轉送序號）由 usbccgp 列舉出 `MI_00`，**載入 Mediatek 的 `oem26.inf`＋BTHUSB**，狀態 OK。`usbip port` 顯示 Full Speed（bridge 報的是 high-speed，原因未查） |
| 01:36:03 | MTKBTFilter 的 6 個 EP0 vendor OUT 請求被 WinUSB 以 `ERROR_INVALID_PARAMETER`（87）拒絕：就是 recipient 為保留值 0x1E 的暫存器寫入（`bmRequestType` 0x5E）[U27]。之後的 HCI 初始化仍然成功（vendor 0x07A、0x038、`Reset`、`Read_BD_ADDR`、`Read_Buffer_Size`：ACL 1021 × 6、SCO 240 × 8），bulk OUT 送出 1856 byte（`mtkbt_7922.dat` 的大小）與 2048 byte 的區塊（推論：韌體或設定的下載） |
| 01:36:05 | 實體 RZ616 的藍牙 USB 裝置從匯流排消失（PnP remove），BTHUSB 事件 17（radio 無法使用）；MTKBTFilterx64 事件 16384／16386 |
| 01:36:35–45 | 裝置回來（bridge 讀到的速度變成 full-speed），再次匯出與 attach；這次約 40 個 vendor OUT 被拒，MTKBTFilterx64 事件 16640／16642／16643，實體裝置再度消失，**之後不再出現** |

**還原：** 停 bridge、`usbip detach --all`；以系統管理員執行 `Restore-VendorDriver.ps1 -Radio MediaTek -InstanceId <MI_00>`（裝置不在，所以指定 instance）：`oem26.inf` 指定成功、`oem106.inf` 刪除、憑證移除。重新開機後 root hub port 12 只剩「未知的 USB 裝置（要求裝置描述元失敗）」`VID_0000&PID_0002`，對它 `pnputil /restart-device` 後連未知裝置都消失。**關機並切斷電源後**才恢復：`MI_00` 回到 BTHUSB ＞ MTKBTFilterx64 ＞ usbccgp、`oem26.inf`，四個 Bluetooth enumerator 與三個配對節點都在，Wi-Fi（PCIe）全程正常，沒有藍屏。沒有殘留的接管或測試套件、原型憑證；state 檔改名封存。

**結論：** 在 MT7922 上，方案 C 的拓樸（WinUSB 接管 composite function、usbip 掛回、廠商 driver 在虛擬 radio 上載入）本身可行，失敗點正是事前列出的最大未知：Mediatek driver 以保留 recipient 的 vendor request 寫晶片暫存器，WinUSB 一律拒絕；driver 的錯誤處理接著重置晶片，讓藍牙 USB function 卡住，必須斷電才能恢復。要再試，bridge 必須把這類請求改寫成 WinUSB 接受的形式（例如 recipient 改為 device 的 0x40／0xC0）再送出，但晶片是否接受改寫後的請求未知，失敗的代價是再一次斷電恢復。這需要專案擁有者決定。

**第一台注意：** 它的工作目錄停在 4d5bbce，腳本仍是舊名，RESCUE.txt 也寫 `Restore-IntelDriver.ps1`。若更新到新版，改用 `Driver/Takeover/Restore-VendorDriver.ps1`（state 檔名不變）。

### 8.27 RZ616 重試（2026-12-01 02:00–03:25）：暫存器存取的改寫、短暫成功與第二次藍屏

專案擁有者要求重試，並在之後要求試其他方法。每一輪都經擁有者同意、以 UAC 執行需要權限的步驟。

| 輪次 | bridge 的處理 | 結果 |
|---|---|---|
| 1 | 保留 recipient（`0x5E`／`0xDE`）的 vendor request 改送 device | 改寫從未觸發：Windows 版 driver 不用 Linux 的編碼 |
| 2 | 新增 `--trace-control`（只記 setup 欄位與結果，不記資料） | 查明 Windows 版 driver 以 **`0x42`／bRequest 2** 寫暫存器、**`0xC2`／bRequest 1** 讀暫存器（recipient 為 endpoint，`wIndex` 是暫存器位址）。WinUSB 以 `ERROR_INVALID_PARAMETER` 拒絕全部 294 個寫入，讀取則永不完成；晶片隨後掉線 |
| 3 | endpoint 不存在的 vendor request 也改送 device | 寫入 `0x40` 完成，但讀取改成 `0xC0`／bRequest 1 後，晶片視為 WMT 事件讀取而不回應：**晶片會看 recipient**。driver 每輪讀不到 `MTK_BT_SUBSYS_RST`（`0x70002610`）就重置晶片，晶片以 full-speed 重新列舉，形成循環 |
| 4 | `--mediatek`：uhw 讀取改用晶片的另一種讀法 `0xC0`／bRequest `0x63`（Linux 的 reg_read，btmtk.h 把 `0x70010200` 列在同一個 UHW 對應下 [U27]）；通用改寫只限 OUT | 讀取成功；改送 device 的寫入每筆約 300 ms 才完成，driver 視為逾時並重置晶片，仍然循環 |
| 5 | 加上 `--mediatek-skip-writes`：子系統重置的寫入（`0x70002610`、`0x74011890`、`0x74000024`、`0x740003BC`、`0x74000018`、`0x74000A0C`）不送給晶片，直接回報完成 | **虛擬 radio 啟動成功**：BTHUSB ＞ MTKBTFilterx64 ＞ usbccgp、四個 enumerator、零傳輸錯誤；buffer：ACL 1021 × 6、SCO 240 × 8、LE 251 × 32。配對的喇叭經 bridge 連線、加密，音訊端點 OK |

**第二次藍屏（03:18:08）：** 03:16:56 建立 eSCO（HFP）約 70 s 後，`0x133` DPC_WATCHDOG_VIOLATION（累計逾時）。minidump 的堆疊：`mtkbtfilterx.sys`（在虛擬 radio 上）→ `usbccgp!DispatchPdoUrb` → 在 DISPATCH_LEVEL 打轉。bridge 的 log 沒有任何 isochronous 傳輸。推論：前幾輪的重置讓晶片以 full-speed 重新列舉，usbip 匯出的虛擬裝置也是 full-speed，而 RZ616 的 isochronous 描述是 high-speed 的（bInterval 4、64-byte interrupt 等），SCO 的 URB 在虛擬端立即失敗，MTKBTFilter 在完成常式中重送，形成高 IRQL 迴圈。這符合事先約定的停止條件（attach 之後的藍屏）。

**還原：** `Restore-VendorDriver.ps1`（UAC）：`oem26.inf` 指定成功並且不需重開機就載入，接管套件、憑證、state 檔都移除，四個 enumerator 回來。

**評估：**

- libusb-win32 1.4.0.2（`libusb0.sys`，dontech／GlobalSign EV）與 libusbK 3.1.0.0（`libusbK.sys`，Travis Lee Robinson／DigiCert）都只有廠商簽章，沒有 Microsoft 簽章；開著 Secure Boot 的 Windows 11 不載入這類新簽的 kernel driver，2026-04 起 cross-signed 驅動也不再受信任 [S6]，違反「不得要求 Test Mode」，排除。UMDF 的 USB I/O 底層也是 WinUSB，限制相同（推論）。
- 在 RZ616 上，路線 C 可以靠「讀取改用 `0x63`、略過子系統重置」啟動並連上裝置，但只在晶片韌體已在執行時驗證過；冷開機的韌體下載、high-speed 下的 SCO 都沒有走通，而且 Mediatek 自己的 driver 在非原生條件下會讓整台電腦藍屏。**結論：RZ616 不適合交給使用者，停止；路線 C 維持 Intel radio。** `--mediatek` 與 `--mediatek-skip-writes` 保留為實驗選項，預設關閉。

### 8.28 第 1 階段：使用者確認、穩定性與更多 AAP 功能（2026-12-01）

**使用者確認（8.23 的端對端）：** 托盤與彈出視窗的電量顯示成精確百分比（不再是 10 的倍數）；從托盤切換降噪模式時，耳朵聽得出模式的變化。第 1 階段的兩個基本功能（精確電量、降噪模式）在 AirPods 5 上成立。

**穩定性：HFP 期間的 `Data_Buffer_Overflow`。** 原因的推論（待實測確認）：WinUSB 的 isochronous 寫入不能指定每個 packet 的長度，它把 buffer 依端點每個 interval 的最大值填滿（`WinUsb_WriteIsochPipeAsap` 文件的 Remarks：每個 1 ms interval 都送出端點允許的最大位元組數；呼叫端只能給總長度，沒有每個 packet 的長度）。host 的 packet 比最大值短時，同樣的位元組用較少的 interval 送完，URB 提早完成；host 以 URB 完成作為節拍，於是送得比空中速率快。這與 8.19 量到的「OUT 比 IN 多約 25%、約每 30 ms 一次溢位」相符。修正（`IsoPacing.*`，`IsoPacingTests` 驗證）：

| 項目 | 作法 |
|---|---|
| 完成時間 | 每個 OUT URB 的 RET_SUBMIT 不早於「每個 packet 佔一個 interval」時應完成的時間；連續的 URB 接續前一個的結束時間（回覆晚送出也不拖慢串流），停頓超過 100 ms 才從現在重新起算。WinUSB 實際完成得更晚時照實際時間回覆 |
| 計時 | 專用執行緒以高解析度 waitable timer 送出到期的回覆；回覆依序送出 |
| UNLINK | 還在等待的回覆被 unlink 時，回 RET_UNLINK（-ECONNRESET），不再送 RET_SUBMIT |
| SET_INTERFACE、session | 換 alternate setting 前送出所有等待中的回覆並重設節拍；session 開始與結束時清空 |
| 診斷 | 5 s 彙總多一行：host OUT packet 的長度範圍、該端點每個 interval 的最大值、被 WinUSB 壓縮的 URB 數、被延後的回覆數與總延後時間（只有長度與計數，不含資料）。`Data_Buffer_Overflow` 已解出 link type（SCO／ACL） |

待實測：重裝 bridge 後錄音（HFP）約 10 s，看 OUT 與 IN 的量是否接近、`Data_Buffer_Overflow` 是否消失或明顯減少、通話雙向聲音是否正常。若 packet 長度其實等於最大值（沒有被壓縮），延後回覆不會發生，原因就在別處，需要再查。

休眠的安全網（8.17）與 reason 0x14 斷線（8.21）這一輪沒有新資料：前者要多做幾次休眠才可能觸發，後者發生在 bridge 重啟時，之後沒有再出現。

**更多 AAP 功能（往 iOS 的 AirPods 設定頁靠近）：**

| 項目 | 內容 |
|---|---|
| Host capabilities | 訂閱後送 `04 00 04 00 4D 00 FF 00 00 00 00 00 00 00`（3.1），開啟 Adaptive 模式與播放中的對話感知 |
| 入耳狀態 | bridge 轉送 0x0006（入耳）與 0x0008（主耳），app 以兩者對應左右，覆蓋廣播的 in-ear／in-case。自動暫停／播放（app 的 automatic ear detection 設定）改用覆蓋後的狀態，所以拿下耳機時由 AAP 觸發，比廣播快。單耳機型（AirPods Max）不覆蓋 |
| 托盤選單 | 依 iOS 的分區：「Noise control」（既有）、「Press and hold」（長按循環的模式，0x1A，至少要留兩個）、「Audio」（Personalized volume 0x26、Conversation awareness 0x28）。每一項都只在 AirPods 回報過該設定後才出現，所以機型沒有的功能不會顯示 |
| bridge 白名單 | app 能送的 0x0009 設定：0x0D（1–4）、0x34（01）、0x28 與 0x26（01／02）、0x1A（只含 01–08 的位元、至少兩個）；其餘位元組必須為 0 |
| bridge log | 0x0009 記下設定 id 與值、0x0006 與 0x0008 記下解出的位置（都不是機密），用來確認 AirPods 5 實際支援哪些設定 |
| 測試 | `AirPodsDomainTests` 新增 3 項（入耳對應左右、套用設定、編碼），共 70 項通過；bridge 5 組測試全過 |

0x1A「可能在每次連到新的 Apple 裝置時被覆寫」（3.1），目前不另外保存；Adaptive 強度（0x2E）的數值方向沒有可靠來源，暫不提供。

待實測：
1. 重裝 bridge 後，log 的 0x0009 行列出 AirPods 5 回報的設定 id，對照托盤選單出現了哪些項目。
2. 托盤的長按循環、個人化音量、對話感知各切換一次，看 AirPods 的回報（echo）與實際行為（例如長按耳機柄時循環的模式）。
3. 拿下一耳、戴回：音樂是否比以前更快暫停／恢復。

**實測（09:25–09:26，重裝後）：**

AirPods 5（0x2030）連上時回報的 0x0009 設定共 13 個：0x0D（03，transparency）、0x18、0x17、0x25、0x23、0x1F（`50 50`）、0x24（`00 03`）、0x28（02）、0x26（02）、0x2E（0x64 = 100）、0x1B（02）、0x35、0x3E。**沒有 0x1A**（長按循環），所以托盤只出現「Noise control」與「Audio」，沒有「Press and hold」，這符合「只顯示回報過的設定」的設計。也沒有 0x0A、0x34、0x01。0x2E（Adaptive 強度）與 0x1F（提示音量，兩個位元組，與 3.1 對 Pro 3 的推論一致）有回報，但沒有接到 UI。

app 送出 0x26 與 0x28 後，AirPods **沒有回報新的 0x0009**，而是分別在 63 ms 與 7 ms 內回 0x004C（11 bytes）與 0x004B（10 bytes）。0x4B 在 3.1 是 Conversational Awareness 等級；0x4C 未列。所以除了 listening mode，不能等 0x0009 echo 來確認設定：app 改成送出後就把值記進自己的狀態（listening mode 仍等 echo，因為被拒絕的 Off 不能顯示成已設定），bridge 也把 app 送出且被接受的設定放進 replay，app 重新連上時拿到的是送出的值。設定是否真的生效要靠使用者的感受或下次連線時的回報確認。

0x1A 沒有出現的可能原因：AirPods 5 沒有這個設定、只在值不是預設時才回報，或改用別的 id。要確認可以試送一次 0x1A（例如 ANC＋Transparency = 0x06）看 AirPods 是否回報，但這會改到耳機上的設定，需要使用者同意。

**0x1A 探測（09:35–09:36，使用者同意）：** app 關閉後，以腳本經由 pipe 送出 `04 00 04 00 09 00 1A 06 00 00 00`（長按循環：noise cancellation＋transparency）。bridge 接受並送出（09:36:09.563），之後至少 7 s **AirPods 沒有任何回應**：沒有 0x0009 回報，也沒有 0x26／0x28 那種 0x004B／0x004C。對照組是同一條通道上 0x26 與 0x28 都在 100 ms 內有回應。推論：AirPods 5 不使用 0x1A，或接受了但不回報；長按循環在這個機型上可能用 0x35、0x3E、0x18、0x23、0x25 其中之一（未知 id，不盲送）。是否真的改到設定，要看耳機的實際行為（長按耳機柄循環哪些模式），或在 iPhone 的 AirPods 設定裡查看「按住」的降噪循環選項。托盤維持不顯示「Press and hold」。

**結果：0x1A 有效，只是不回報。** 使用者確認探測之後，長按耳機柄只在 noise cancellation 與 transparency 之間循環，與送出的 0x06 一致。所以 AirPods 5 接受 0x1A，但不在連線時或設定後回報它。app 的處理：只要 AirPods 回報 listening mode（有降噪功能），托盤就顯示「Press and hold」；值以 AirPods 的回報為準，沒有回報時用 app 最後一次設定的值（存在設定 `aap_press_and_hold_modes`，重開 app 與重新連線後仍在）。兩者都沒有時選項全部不勾，使用者勾滿兩個才送出。限制：iPhone 等其他裝置改過這個設定時，app 不會知道。

**勾選消失（09:43–09:48）：** 使用者回報 Press and hold 與 Personalized volume 的勾選會消失，Conversation awareness 保留。log 顯示兩個不同原因：

- Personalized volume：app 重開時，已部署的 bridge（還沒有「app 送出的設定寫進 replay」）補送了快取裡的舊值 0x26 = 02。Conversation awareness 沒有受影響，因為 AirPods 在 09:39 重新連線時自己回報了 0x28 = 01，快取剛好是新的。也就是說，AirPods 5 會在重新連線時回報 0x26／0x28 的目前值，只是設定當下不回報。修正已在 bridge（待部署）。
- Press and hold：09:45–09:46 送出的 0x03 → 0x07 → 0x06 在同一個 app 執行期間有累積（勾選有保留），但 09:47:54 啟動的 app 讀不到 `aap_press_and_hold_modes`（log：key not found），之後 registry 裡卻有 6。推論是前一個 app 在 QSettings 寫回 registry 之前就被結束。修正：設定存檔後立即 `Sync()`。

**重裝後的 reason 0x14（09:52:46–47，與 09:22:16 相同）：** bridge 重啟、虛擬 radio 初始化完成後，Windows 先 `Create_Connection` 連 AirPods（handle 256，46.740 完成）。AirPods 的 `Authentication_Requested` 還在進行時，它又對另一台裝置送出第二個 `Create_Connection`（47.004）。AirPods 認證成功、`Set_Connection_Encryption` 送出 200 ms 後，對端以 **0x14**（Remote Device Terminated Connection due to Low Resources）斷線；另一台裝置在 48.473 連上（handle 512，role change 成 peripheral）。proxy 當時是 idle，沒有送出任何封包，所以與注入無關。三次 0x14（8.21 的 16:46、09:22、09:52）都發生在 bridge 剛重啟、Windows 同時重連多台裝置的時候；之後 AirPods 不會馬上自己重連（09:22 那次約 3 分鐘後才連上），需要使用者手動連線或等待。推論：控制器同時在 page 第二台裝置，加密協商的時序對 AirPods 來說太慢。尚未與原生驅動對照；若原生也會發生，就是 Windows 重連策略的問題，不是 bridge 的。

**修正後確認（09:58）：** 使用者手動重連後，AAP 通道在加密完成 5 s 後建立，AirPods 的開場回報 0x26 = 01、0x28 = 01（之前從 app 設的值，AirPods 有保存）。使用者確認托盤的 Press and hold 顯示存下的「Noise cancellation＋Transparency」，Audio 的兩個勾選在重開 app 後都保留。

**HFP 實測（10:05:11–10:05:22，部署 pacer 後）：推論不成立。** 使用者回報：錄音期間音樂很卡、有爆音，錄完立刻恢復（比 8.19 的「只是音質變差」更明顯；這次有開對話感知，錄音期間 AAP 通道上只有 0x000E／0x004C／0x0055 幾筆，proxy 沒有送出任何封包）。bridge 的統計：

| 項目 | 值 |
|---|---|
| 連線 | eSCO（handle 257），`SET_INTERFACE` alt 6 |
| OUT（host → controller） | 每 5 s 751–834 個 URB，**每個 URB 只有 1 個 packet，長度都是 63 bytes（= alt 6 的上限）**，47–52 KB；約每 6 ms 一個，167 個／s |
| IN（controller → host） | 每 5 s 385 個 URB × 8 packets，42 KB；資料量 8.4 KB/s，相當於 63 bytes × 133 個／s，也就是每 7.5 ms 一個 mSBC 封包 |
| pacer | packed URBs 0、held 0：WinUSB 沒有壓縮任何傳輸，也沒有延後任何回覆 |
| `Data_Buffer_Overflow` | link=SCO，10 s 約 330 次，**每 30 ms 一次**，與 8.19 相同 |

所以 WinUSB 的封裝不是原因，pacer 在這個設定下完全沒有作用。數字本身指向另一個規律：host 每 6 ms 送一個 63-byte packet，空中每 7.5 ms 才消化一個；每 30 ms host 送 5 個、controller 收 4 個，多出的那 1 個造成每 30 ms 一次的溢位，也就是下行聲音約 20% 被丟掉，聽起來就是卡頓與爆音。原生驅動下 ibtusb 應該不會以這個速率送，推測它的節拍依賴 USB frame 編號或傳輸完成的時間，而 usbip-win2 的虛擬 host controller 提供的值與真實硬體不同（未驗證）。下一步：

1. 在 bridge 裡只計數（不記內容）mSBC 封包的 H2 同步序號（HCI SCO header 之後的 `01 08／38／C8／F8`），看多出來的是重複的幀、填充，還是真的超前的音訊。
2. 記錄 OUT CMD_SUBMIT 的 start_frame 與 transfer flags（是否 ASAP），以及 RET_SUBMIT 回給 host 的 start_frame。
3. 與原生驅動對照（要還原 Intel 驅動並重開機）：原生下是否也有 `Data_Buffer_Overflow`。

**SCO 診斷（10:42:17–10:42:36，Windows 麥克風測試，使用者看到音量條有動）：** 先前「錄音沒有經過 AirPods」是 Windows 端的問題：10:05 之後 Windows 一直沒有要求 SCO（AirPods 的 Hands-Free 麥克風端點是啟用狀態）；使用者中斷再重連 AirPods 後就恢復。這次的 eSCO（mSBC）統計：

| 項目 | 每 5 s |
|---|---|
| OUT（host → controller） | 834 個 mSBC 音框，60 bytes，**序號全部連續**（沒有重複、沒有跳號），內容與前一個不同；平均每 6000 µs 一個（範圍約 3.3–8.8 ms）；CMD_SUBMIT 的 start_frame 每次前進 **7 或 8**；834 個全部帶 ASAP 旗標；WinUSB 平均 11.8 ms 完成 |
| IN（controller → host） | 667 個 mSBC 音框，序號連續（首段跳號 1 次）；每 7.5 ms 一個 |
| `Data_Buffer_Overflow` | link=SCO，約 18 s 內 596 次 |

解讀：host 安排的 start_frame 平均每個音框前進 7.5 個 frame，正好是 mSBC 的 7.5 ms 週期；但它實際每 6.0 ms 送出一個。7.5 ÷ 6.0 = 1.25，正好是 OUT 比 IN 多出的比例。推論：host（ibtusb）依 frame 編號排程 SCO，而它讀到的 frame 時鐘每真實毫秒前進約 1.25 個 frame；這個時鐘來自 usbip-win2 的虛擬 host controller（待以原始碼確認）。另外 OUT 的序號連續、內容不重複，可見多出來的不是同一音框重送。音框內容的比對原本包含 H2 header（每框序號不同），這一輪改成不含 header 再比，並加上「與最近 8 框之一相同」的計數，以判斷多出來的是否為靜音填充。

**usbip-win2 的原始碼（v.0.9.8.1，與本機安裝的驅動相同；只取事實）：** 沒有任何把 frame 時鐘乘上 1.25 的地方，所以「虛擬時鐘快 25%」不成立。相關事實如下：

- `QueryBusTime` 是 interrupt time 的毫秒數；`QueryBusTimeEx` 以 125 µs 為單位。master 之後改成每次呼叫加 1 的計數器，但還沒發佈。
- 每個 isochronous URB 都被**強制加上 ASAP**（`USBD_START_ISO_TRANSFER_ASAP`，USB/IP 的 `URB_ISO_ASAP`）。CMD_SUBMIT 的 start_frame 則照抄 Windows URB 的 StartFrame。
- RET_SUBMIT 的 start_frame 會被寫回 URB.StartFrame，而 bridge 回的是原值。

**新推論：** ibtusb 依 frame 編號安排 mSBC，每 7.5 個 frame 一個，並在一個傳輸完成後才送下一個（同時約有 2 個在途）。原生情況下，傳輸要等到指定的 frame 才送出並完成，所以速率是每 7.5 ms 一個。經過 usbip-win2 後變成 ASAP，bridge 收到就立刻寫，約 11.8 ms 就完成，ibtusb 因此每約 6 ms 補一個。

**修正（`Iso::FrameDelayUs`，有測試）：** OUT 回覆延到「start_frame 加上 packet 數」那個 frame 結束時。時間基準是系統 interrupt time（`QueryInterruptTimePrecise`），與 usbip-win2 的 frame 時鐘同源。start_frame 若落後超過 100 ms 或超前超過 500 ms，就不是這個時鐘，不採用。5 s 彙總會記下以 start_frame 計時的 URB 數，以及 start_frame 超前 bus clock 的範圍。待實測。

**實測（10:51:57 起，修正後）：溢位消失。**

| 項目 | 修正前（10:42） | 修正後（10:52） |
|---|---|---|
| OUT 每 5 s | 834 個音框，每 6.0 ms 一個 | **667 個，每 7.5 ms 一個**（與 IN 相同） |
| IN 每 5 s | 667 個 | 667 個 |
| `Data_Buffer_Overflow` | 每 30 ms 一次 | **0 次** |
| start_frame | 被忽略（ASAP） | 全部依 start_frame 回覆，超前 bus clock 4–14 ms |
| WinUSB 完成時間 | 平均 11.8 ms | 平均 5.9 ms |

兩個方向的 mSBC 序號都連續，內容沒有重複。根本原因確定：usbip-win2 把所有 isochronous URB 標成 ASAP，ibtusb 原本靠「指定 frame 才完成」來控制節拍，這個節拍因此失效。bridge 依 start_frame 回覆完成後，就恢復了原生的速率。依封包數計時的 OutPacer 在這個設定下從未作用；保留它，是為了涵蓋 packet 比端點上限短的設定。

使用者確認：修正後錄音期間的音樂沒有卡頓或爆音（仍是 HFP 的通話音質，屬正常）。

**與第二台的合併（2026-12-01）：** 8.24 的 `--pace-sco`（以 SCO IN 速率為時脈）與本節的 start frame 節流是兩台機器各自做的修正。合併後兩者都保留：加 `--pace-sco` 時走 8.24 的 `Sco::OutPacer`；不加時走本節的 `Iso::OutPacer` 與 `Iso::FrameDelayUs`。本節的做法已在第一台實測（OUT 與 IN 都是每 5 s 667 frame、沒有溢位），`--pace-sco` 仍待實機驗證。

### 8.29 AirPods 5 設定 id 的比對（2026-12-01 11:02–11:10）

AirPods 連到 iPhone 時會先斷開 Windows 的 ACL（每次都是 reason 0x14），所以拿不到即時通知。方法改成：在 iPhone 改設定，連回 Windows，再比對 AAP 開場時回報的 0x0009 設定。

| 輪次 | iPhone 上的變更 | 0x0009 的變化 |
|---|---|---|
| 1 | 多項，沒有記錄 | 0x0D 03→02、0x28 01→02、0x26 01→02、**0x35 02→01** |
| 2 | 打開充電盒提示音 | 無 |
| 3 | 關閉頭部手勢 | 無 |
| 4 | 打開自動入耳偵測 | 無 |

其餘 9 個 id（0x17、0x18、0x1B、0x1F、0x23、0x24、0x25、0x2E、0x3E）四輪都沒有變。結論：頭部手勢、自動入耳偵測、充電盒提示音都不是 AirPods 回報的 0x0009 設定。推論：它們由 host 端處理（例如是否因入耳狀態暫停），或用其他封包控制，不會出現在這份回報裡。0x35 在第 1 輪被某一項打開，是哪一項不明。0x23、0x25、0x3E 沒有被觸發過。逐項比對的成本高、收穫低，所以先停下，改做語意已知且 AirPods 5 有回報的設定：0x2E（Adaptive 強度）、0x1B（單耳降噪）。

**加入的功能（11:17 建置）：**

| 項目 | 內容 |
|---|---|
| Adaptive 強度（0x2E） | 托盤「Noise control」裡的「Adaptive strength」子選單，選項 0／25／50／75／100；AirPods 回報過 0x2E 才顯示。順序依 iOS 滑桿：Less noise (100)、75、50、25、More noise (0)；使用者實測 100 最安靜 |
| 單耳降噪（0x1B） | 「Audio」裡的「Noise cancellation with one AirPod」開關 |
| bridge 白名單 | 加入 0x1B（01／02）與 0x2E（0–100） |
| 低電量通知 | `Gui::LowBatteryAlert`（apd_presentation）：取盒外、放電中電量最低的那一耳，降到 20% 與 10% 時各通知一次（像 iOS）；充電或回到 20% 以上時重新計算；中斷連線或解除綁定時重設 |
| 測試 | `AirPodsDomainTests` 新增 `AlertsOnLowBattery`，並擴充設定的套用與編碼測試，共 71 項；bridge 6 組全過 |

使用者實測（11:19–11:21）：單耳降噪（0x1B）可以正常切換；Adaptive 強度 100 最安靜、0 讓最多環境音進來。0x2E 的方向因此確定：數字越大，降噪越強。

### 8.30 未知設定與 host 端功能的來源查證（2026-12-01）

以下事實取自 GPL 來源，只用事實、不抄程式碼，未參考 FPNDev／wpods：

- LibrePods（GPL-3.0-or-later）：`docs/control_commands.md`、`docs/AAP Definitions.md`，以及 Android app 原始碼。
- pabloaul/apple-wireshark（GPL-3.0）：AACP Wireshark dissector，包含 `plugins/aacp/aacp_enums.lua` 與 `aacp_parse_control.lua`。LibrePods 的 README 指向它。
- LinuxPods（GPL-3.0）：`docs/protocol/aap/settings.md`，有列出這些 id，但都標為 Unknown。

| 項目 | 意義與編碼 | 來源 | AirPods 5 實測 |
|---|---|---|---|
| 0x35 | Sleep Detection，即「睡著時暫停媒體」，01 開／02 關 | control_commands、dissector、LibrePods UI | 02 → 01：8.29 第 1 輪使用者在 iPhone 打開了它 |
| 0x23 | Volume Swipe Interval（滑動調音量的間隔），00 預設／01 較長／02 最長 | 同上 | 00 |
| 0x25 | Volume Swipe Mode（滑動調音量），01 開／02 關 | 同上 | 01（AirPods 5 是否真的有滑動調音量未驗證） |
| 0x18 | 按住的持續時間，00 預設／01 較慢／02 最慢 | 同上 | 00 |
| 0x3E | Uplink EQ Bud，只有名稱，值的意義未記載 | 同上 | 02 |
| 0x1F | 提示音量（Tone Volume）：第 1 byte 是 0–100；LibrePods 送出時第 2 byte 固定 0x50，意義不明 | dissector 解兩個 byte；LibrePods 原始碼 | `50 50` = 80 |
| 頭部手勢 | **不是 AirPods 端的設定。** LibrePods 在來電時以 opcode 0x0017 啟動頭部追蹤資料流，在 host 端從資料流判斷點頭或搖頭；開關只是 app 自己的偏好。dissector 把 0x0017 歸為 BuddyCommand（RTBuddy，protobuf） | AAP Definitions「Head Tracking」、LibrePods 原始碼、dissector | iPhone 切換時 0x0009 沒有變化，符合 |
| 自動入耳偵測 | 0x0A 是 AirPods 端可設定的值（01／02），但自動暫停與播放由 host 依 0x0006 自己判斷。LibrePods 兩者一起切換 | control_commands、dissector、LibrePods 原始碼 | AirPods 5 開場不回報 0x0A，所以 iPhone 切換看不出來；設定後 AirPods 的行為未驗證 |
| 充電盒提示音 | `12 3A 00 01 00 08 [xx]`（00 開／01 關，只在 Pro 2 測過）**不是 AAP**：形式上是 ATT Write Request（opcode 0x12、handle 0x003A），LibrePods 經 L2CAP PSM 0x001F（BR/EDR 上的 ATT）送出。handle 可能隨韌體不同（推論）。AAP 另有 0x31 In-Case Tone（01／02）、0x40 In Case Tone Volume（0–100），但來源沒有把它們和充電音連在一起 | AAP Definitions「Toggle case charging sounds」、LibrePods `ATTManager.kt`、dissector | iPhone 切換時 0x0009 沒有變化，符合 |

結論：8.29 的觀察全部有了解釋。可以直接做成 app 功能的，是 AirPods 5 有回報、語意也已記載的設定：0x35（睡著時暫停媒體）、0x1F（提示音量的第 1 byte）、0x18（按住持續時間）。頭部手勢要在 host 端解析頭部追蹤資料流；充電盒提示音要再注入一條 ATT 通道。兩者都是較大的獨立工作，暫不做。

**加入的功能（依上表）：** bridge 白名單加入 0x35（01／02）、0x18（0–2）、0x1F（第 1 byte 0–100、第 2 byte 必須是 0x50；其他設定的第 2 byte 仍須為 0）。app 端：

- 「Audio」加入「Pause media when falling asleep」（0x35）。
- 新增「Accessibility」選單，比照 iOS 把相關項目放在一起：「Noise cancellation with one AirPod」（0x1B，從 Audio 移過來）、「Tone volume」（0x1F，20／40／60／80／100）、「Press and hold duration」（0x18，Default／Slower／Slowest）。
- 每一項都只在 AirPods 回報過該設定後才出現。
- 測試：domain 71 項、bridge 6 組全部通過。

待實測：bridge 重裝後在托盤逐項切換，確認 AirPods 的行為與重新連線時的回報。

**實測（11:45–11:49）：** app 送出 0x1F（20、100）與 0x18（02、01、00、02）時，AirPods 都**沒有任何回應**：沒有 0x0009，也沒有 0x4B／0x4C。重新連線後的開場回報是 0x1F = `64 50`、0x18 = `02`，正好是最後送出的值，所以 **AirPods 5 接受並保存了這兩個設定，只是設定當下不回報**。同一份回報也確認了之前設定的 0x2E = 50、0x1B = 01 都有保存。

使用者用戴上耳機時的聲音，聽不出提示音量的差別。提示音量影響的是 AirPods 自己播放的提示音，例如長按切換降噪模式的提示音，入耳時不一定有聲音。按住持續時間的差別也不明顯。iOS 把這三個選項叫做「預設／較短／最短」，LibrePods 對同樣的值寫「較慢／最慢」，app 的標籤改用 iOS 的名稱。哪個值對應哪個長度，沒有用量測驗證。

使用者用長按切換降噪模式的提示音比較 Tone volume 20 與 100，音量確實不同：0x1F 的第 1 byte 就是提示音量。

### 8.31 彈出視窗的降噪切換列與翻譯（2026-12-01）

**降噪切換列：** 電量視窗的電池列下方，新增 iOS 風格的分段控制（`Gui::Widget::SegmentedControl`）。順序比照 iOS 控制中心：關閉、通透、自適應、降噪。只在 AirPods 經 AAP 回報降噪模式時出現（`MainWindowPresentation::listeningMode`）。點一下立即選取並送出命令，選取狀態以 AirPods 回報的模式為準。各格寬度依標籤長度分配，所有標籤共用同一個字級，長單字可在軟連字號處斷行。

**翻譯：** 以 `APD_CREATE_UPDATE_TS` 更新 17 個語系的 `.ts`，新增 26 個字串（托盤、彈出視窗、低電量通知），全部翻譯完成，用詞盡量依各語言 iOS 的說法。兩條程式碼裡已不存在的舊字串，依專案設定（`-no-obsolete`）移除。

**測試：**

- `MainWindowShowsNoiseControlStrip`：淺色與深色主題下，切換列只在有降噪模式時出現，不與電池列重疊，點擊會送出對應模式。
- `NoiseControlStripFitsEveryLanguage`：17 個語系的標籤都放得下。第一版有 9 個語系放不下，改成依標籤長度分配格寬並加軟連字號後全部通過。
- domain 71 項、UI 42 項全部通過。
- 使用者實機確認：切換列顯示正常，點選後模式會跟著切換。


### 8.32 改名與裝置資訊（2026-12-02）

**來源（只用事實）：** 改名依 LinuxPods 的 `aap/rename.md`（GPL-3.0）[P18]：`04 00 04 00 1A 00 01 [長度] 00 [UTF-8 名稱]`，長度是位元組數、不含結尾；AirPods 最多保存 127 byte，更長會在位元組處截斷；改名後 AirPods 不回任何封包，下一次 AAP session 的 0x001D 會帶新名稱。只在 AirPods Pro 3 實測過。裝置資訊依 LibrePods 的 `device-info.md` 與 AAP Definitions [P4] [P1]：以 null 結尾的 UTF-8 字串，依序為名稱、型號、製造商（固定 "Apple Inc."）、序號、版本 1、版本 2，之後是左右耳序號與加密資料；名稱之前的位元組沒有文件。

| 元件 | 內容 |
|---|---|
| bridge | 0x001D 只轉送名稱、型號、兩個版本，以「Apple Inc.」為錨點找出字串、丟掉未知的開頭、序號與加密資料後重組 |
| app | `Core::Aap::DeviceInfo`。名稱以 AirPods 自己保存的為優先顯示；設定視窗新增「AirPods 資訊」頁（名稱、型號、版本） |
| 測試 | bridge 7 組、domain 74 項全過；UI 16 組 CTest 全過 |

**實機（AirPods 5，17:08）：** 重新部署 bridge 後，app 在 AirPods 連上的同時收到裝置資訊：型號 `A3440`，兩個版本字串都是 `91.3431046004000000.29`，看起來不是 iOS 顯示的韌體版本格式（例如 `8A356`），待與 iPhone 上顯示的版本對照。

**改名實測（AirPods 5，12-02 17:39 ～ 12-03 09:12）：** app 把名稱從「湊あくあ 的 AirPods」（24 byte）改成「結城昨日奈 的 AirPods」（27 byte），bridge 記錄 `app renamed the AirPods (27 bytes)`。隔天重新連線時 0x001D 從 253 byte 變成 256 byte，正好多 3 byte，表示 AirPods 已保存新名稱；之後 AirPods 切到 iPhone 再連回 Windows，0x001D 仍是 256 byte，iPhone 沒有把名稱寫回去。但各端顯示不跟著變：

- Windows 重新連線時會送 Remote_Name_Request，只有作用中的 `BTHENUM\DEV_<位址>` 裝置節點名稱更新成新名稱；`BTHPORT\Parameters\Devices\<位址>\Name`、音訊端點（「耳機 (…)」）、Hands-Free、AVRCP 等配對時建立的項目都維持舊名。09:54 虛擬 radio 重新 attach（整個藍牙 stack 重新啟動）之後，`BTHPORT` 的 `Name`、MEDIA、音訊端點、Hands-Free、AVRCP 都換成新名稱，只剩一個舊的 Find My Hands-Free 端點維持舊名。所以 Windows 會跟上，但要等藍牙 stack 重新啟動（例如重新開機），只重新連線不夠（推論，未單獨以重開機驗證）。
- iOS 仍顯示舊名稱。推測 Apple 裝置顯示的是跟 Apple 帳號同步的名稱，不讀 AirPods 保存的名稱（未證實）。要在 Apple 裝置上也改掉，得在 iPhone 改名。

**結論：拿掉改名（12-03）。** 改名只改到 AirPods 自己：iPhone 繼續顯示舊名稱，Windows 要等藍牙 stack 重新啟動才換，使用者看到的效果是只做了一半。app 移除了改名的介面與 `EncodeRename`，「AirPods 資訊」頁的名稱只顯示、不能改；bridge 不再接受 app 送的 0x001A（測試確認會被拒絕），replay 快取也不再處理改名。上面的封包格式與實測結果留作紀錄。

**重新部署後藍牙消失（12-03 09:37–09:55）：** 以 `Install-BridgeTask.ps1 -InjectAap` 換上新 bridge 後，Windows 沒有藍牙。經過：

1. 部署前作用中的虛擬 radio 在 usbip Port 2。腳本直接結束舊 bridge，Port 2 卻又留了約 25 秒（Kernel-PnP 1010 在 09:37:58 才移除它與 42 個子裝置）。
2. 新 bridge 09:37:33 開始 listen，usbip-win2 的 persistent attach 0.3 秒後就接上，落在 Port 1。BTHUSB 記下 System 事件 6「一次只支援一個使用中的藍牙介面卡」，Port 1 的虛擬 radio 停在錯誤代碼 31，bridge 一個 URB 都沒收到。
3. 舊 Port 2 移除後 usbip 立刻重接 Port 2。bridge 一次只服務一條連線，這條的 OP_REQ_IMPORT 留在 backlog 沒人回，Port 2 變成 `USB\VID_0000&PID_0005`（裝置描述元驗證失敗）；`usbip detach --all` 也卡在它上面。
4. 腳本最後的 `usbip port --stash` 正好在兩個 Port 都在時執行，stash 裡因此有兩筆 `127.0.0.1:3240/1-1`，下次開機會 attach 兩次。

復原：停 bridge 後 `detach --all` 才跑完，再啟動工作，只剩一個 Port，09:54:52 收到 HCI Reset，AirPods 與 AAP 恢復。stash 仍有兩筆，要在只剩一個 Port 時以系統管理員再跑一次 `usbip port --stash`。修正 `Install-BridgeTask.ps1`：換掉已安裝的 bridge 前，先趁它還在時 `detach --all`（最多等 15 秒），結束它之後等到 `usbip port` 不再列出 radio（最多 60 秒，否則要求重開機、不換 bridge）；stash 前要求 radio 恰好在一個 Port 上，stash 後要求恰好一筆。bridge 對第二條連線不回應這點尚未修改。

### 8.33 指令重疊讓控制器的控制端點卡死（2026-12-03）

**症狀。** 藍牙每隔一段時間消失：System log 出現 BTHUSB 事件 3（「傳送給介面卡的命令已等候逾時」）兩次，接著事件 17（驅動程式被卸載），虛擬 radio 變成 `CM_PROB_FAILED_POST_START`。當天 12:14、15:04、16:25 各一次（bridge 為 09:31 的建置）。

**三次的開頭完全相同**（`bridge.log`）：

| 時間 | `0x2039` 的回應 | 之後 |
|---|---|---|
| 12:14:21.347 | 1934 ms 後 | 12:14:22.685 同一毫秒收到 `0x203C` 與 `0x2036`，兩者都沒有回應 |
| 15:04:22.671 | 1252 ms 後 | 15:04:23.840 同一毫秒收到 `0x203C` 與 `0x2036`，兩者都沒有回應 |
| 16:25:36.521 | 沒有回應 | 16:25:41.571 同一毫秒收到 `0x203C` 與 `0x2036`，兩者都沒有回應 |

- `0x2039`（LE Set Extended Advertising Enable）是 Windows 每 10 分鐘輪替 LE 廣播的第一個指令；正常時整組 `2039 → 203C → 2036 → 2037 → 2035 → 2039` 每個指令 1–3 ms 內回應（例如 16:15:30）。
- 回應慢到 1.2 s 以上時，Windows 不再等，直接送出後面的指令。整份 log 的 5878 個指令裡，「前一個還沒回應就送下一個」只有這三次，三次之後指令通道都不再回應。
- 之後每個指令隔 5 s 逾時一次，control OUT 以 `status -110 (win32 121)` 結束；事件與 ACL 照常流動，所以使用者要等到 Windows 送 `Reset` 也逾時（約 20–60 分鐘後）才看到裝置消失。

**卡住的是實體 radio 的控制端點，不是 bridge。** 15:31 以 `Restart-BridgeTask.ps1` 重啟 bridge（全新行程、重新開啟裝置）後，15:38 連 `GET_DESCRIPTOR(DEVICE)` 都以 win32 121 逾時，Windows 顯示「無法識別的 USB 裝置」。15:43:59 `pnputil /restart-device` 重新列舉實體 radio，15:44:45 bridge 重新 listen，15:45:01 client 自己重連，立刻恢復。推論：AX211 的韌體在一個指令未回應時收到下一個指令，控制端點就停止回應，只有重新列舉能恢復。原生驅動下回應永遠是毫秒級，所以不會重疊。

**回應為什麼會慢：還沒查明。** 三次都發生在 radio 閒置一段時間之後的第一個指令（15:04 那次，LE 廣播回報在 15:03:58 左右無預警停止，24 s 後才有這個指令；16:25 那次之前 6 分半鐘完全沒有任何事件），跡象指向虛擬 radio 閒置後被喚醒的那一刻，但當時的 log 沒有記錄主機何時取消、何時重新掛上事件讀取，無法證實。`MSPower_DeviceEnable` 當時是 `False`（8.15 的 `Set-VirtualRadioAwake.ps1` 已套用），`Device Parameters\DeviceSelectiveSuspended` 是 1。

**修正（bridge）。**

1. **指令閘門**（`HciCommandGate.*`）：控制器還沒以 `Command_Complete`／`Command_Status` 回應前一個指令時，後面的指令留在 bridge，回應讀到後才送出；不丟、不改順序。standard 指令最多等 10 s，vendor 指令 250 ms（Intel 的 `0xFC01` 不回 `Command_Complete`），`Host_Number_Of_Completed_Packets` 不經過閘門。主機沒有掛著事件讀取時回應不可能到，所以那段時間不計入等待。測試重播了 15:04 的時序。
2. **不丟棄已讀到的資料**：主機取消一個讀取、但該讀取其實已經帶著資料完成時，bridge 原本只回 `RET_UNLINK` 並把資料丟掉（可能是一個 HCI event）。現在保留下來，交給主機對同一個 endpoint 的下一次讀取。
3. **診斷紀錄**（每個 session 最多 400 行）：主機取消事件讀取、隔多久重新讀取；`SET_FEATURE`／`CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP)`；HCI 指令的 control transfer 超過 200 ms；主機取消一個 HCI 指令；閘門扣留與放行。下次回應變慢時，這些能分辨是主機沒在讀事件、還是控制器收指令慢。

**還原方式的修正。** 這個故障要重啟的是實體 radio，重啟 bridge 沒有用。`Restart-BridgeTask.ps1` 預設做 `pnputil /restart-device`（bridge 自己處理移除與恢復，client 因為是斷線而不是被 detach，會自己重連）；`-RestartBridge` 才另外重啟工作。另外記錄到：明確 `usbip detach --all` 之後 client 不會自己重連（15:31–15:36 bridge listen 了五分鐘沒有任何連線），stash 的項目只在驅動載入時 attach，所以 detach 之後要 `usbip attach ... --once`。

**尚未驗證。** 上述修正只跑過單元測試，還沒有部署到實體 radio 上。閘門只處理「重疊」這個致命的後果；回應變慢的原因要靠新的診斷紀錄確認。

[M1]: https://learn.microsoft.com/en-us/windows/win32/bluetooth/bluetooth-and-socket
[M2]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-driver-stack
[M3]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-profile-drivers-overview
[M4]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/using-the-bluetooth-driver-stack
[M5]: https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/bluetooth
[M6]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/creating-a-l2cap-client-connection-to-a-remote-device
[M7]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthddi/ns-bthddi-_brb_l2ca_open_channel
[M8]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthddi/ns-bthddi-_brb_psm
[M9]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/installing-a-bluetooth-device
[M10]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-host-radio-support
[M11]: https://learn.microsoft.com/en-us/windows/win32/api/bluetoothapis/nf-bluetoothapis-bluetoothsetservicestate
[M12]: https://github.com/microsoft/Windows-driver-samples/tree/main/bluetooth/bthecho
[M13]: https://github.com/microsoft/Windows-driver-samples/blob/main/bluetooth/bthecho/bthcli/sys/client.c
[M14]: https://raw.githubusercontent.com/microsoft/Windows-driver-samples/main/LICENSE
[M15]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/transport-bus-driver-for-bluetooth-power-control-handling-guidelines
[M16]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfiotarget/nf-wdfiotarget-wdfiotargetsendinternalioctlsynchronously
[M17]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/bthioctl/ni-bthioctl-ioctl_bth_hci_vendor_command
[M19]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bluetooth/bluetooth-faq
[M22]: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/driver-compatibility-with-device-guard
[M23]: https://learn.microsoft.com/en-us/windows-hardware/drivers/driversecurity/implement-hvci-compatible-code
[M24]: https://learn.microsoft.com/en-us/windows/win32/api/winusb/nf-winusb-winusb_readisochpipeasap
[S1]: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/kernel-mode-code-signing-policy--windows-vista-and-later-
[S2]: https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/hardware-program-register
[S3]: https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-reqs
[S4]: https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-attestation
[S5]: https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/driver-signing-offerings
[S6]: https://techcommunity.microsoft.com/blog/windows-itpro-blog/advancing-windows-driver-security-removing-trust-for-the-cross-signed-driver-pro/4504818
[S7]: https://support.microsoft.com/en-us/windows/the-windows-driver-policy-ecd2a78c-750c-415d-93f2-e37302ce0443
[S8]: https://techcommunity.microsoft.com/blog/windowsdriverdev/hlk-testing-updates-for-software-and-filter-drivers/4495781
[S9]: https://learn.microsoft.com/en-us/azure/artifact-signing/faq
[S10]: https://learn.microsoft.com/en-us/azure/artifact-signing/quickstart
[S11]: https://www.ssl.com/products/software-integrity/code-signing/ev/
[S12]: https://www.ssl.com/products/software-integrity/code-signing/ev-sole-proprietor/
[S13]: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/pnp-device-installation-signing-requirements--windows-vista-and-later-
[S14]: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb-installation
[S15]: https://github.com/pbatard/libwdi/wiki/Certification-Practice-Statement
[S16]: https://learn.microsoft.com/en-us/windows/security/application-security/application-control/app-control-for-business/design/microsoft-recommended-driver-block-rules
[S17]: https://github.com/ossign
[U1]: https://github.com/vadimgrn/usbip-win2
[U2]: https://github.com/vadimgrn/usbip-win2/releases
[U3]: https://api.github.com/repos/vadimgrn/usbip-win2/releases?per_page=8
[U4]: https://github.com/vadimgrn/usbip-win2/issues/93
[U5]: https://github.com/vadimgrn/usbip-win2/issues?q=bluetooth
[U6]: https://github.com/vadimgrn/usbip-win2/wiki/How-automatic-reattachment-works
[U8]: https://docs.kernel.org/usb/usbip_protocol.html
[U9]: https://github.com/torvalds/linux/blob/master/drivers/usb/usbip/usbip_common.h
[U11]: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/getting-set-up-to-use-windows-devices-usb
[U12]: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints
[U13]: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/enumeration-of-the-composite-parent-device
[U14]: https://learn.microsoft.com/en-us/windows/win32/api/cfgmgr32/nf-cfgmgr32-cm_register_notification
[U15]: https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/pnputil-command-syntax
[U16]: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/how-windows-ranks-driver-packages
[U17]: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/identifier-score--windows-vista-and-later-
[U18]: https://github.com/pbatard/libwdi/wiki/FAQ
[U19]: https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btusb_main.c
[U20]: https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btintel.c
[U21]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host-controller-interface/usb-transport-layer.html
[U22]: https://github.com/bluez/bluez/blob/master/tools/btproxy.c
[U23]: https://github.com/torvalds/linux/tree/master/drivers/bluetooth
[U24]: https://learn.microsoft.com/en-us/windows/win32/api/newdev/nf-newdev-dirollbackdriver
[U25]: https://github.com/vadimgrn/usbip-win2/wiki/v.0.9.8.1
[U26]: https://github.com/OSSign/vadimgrn--usbip-win2
[U27]: https://github.com/torvalds/linux/blob/master/drivers/bluetooth/btmtk.c
[U28]: https://lists.infradead.org/pipermail/linux-mediatek/2024-May/079180.html
[B1]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host-controller-interface/host-controller-interface-functional-specification.html
[B2]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host/logical-link-control-and-adaptation-protocol-specification.html
[B3]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/low-energy-controller/link-layer-specification.html
[B4]: https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-54/out/en/host/security-manager-specification.html
[B5]: https://raw.githubusercontent.com/torvalds/linux/master/include/net/bluetooth/hci.h
[K1]: https://raw.githubusercontent.com/bluekitchen/btstack/master/LICENSE
[K2]: https://raw.githubusercontent.com/bluekitchen/btstack/master/README.md
[K3]: https://raw.githubusercontent.com/google/bumble/main/README.md
[K4]: https://google.github.io/bumble/platforms/windows.html
[P1]: https://github.com/librepods-org/librepods/blob/main/docs/AAP%20Definitions.md
[P2]: https://github.com/librepods-org/librepods/blob/main/docs/control_commands.md
[P3]: https://github.com/librepods-org/librepods/blob/main/docs/opcodes.md
[P4]: https://github.com/librepods-org/librepods/blob/main/docs/device-info.md
[P5]: https://github.com/librepods-org/librepods/blob/main/extras/proximity_keys.py
[P6]: https://github.com/librepods-org/librepods/blob/main/README.md
[P7]: https://github.com/librepods-org/librepods/blob/main/linux/README.md
[P8]: https://github.com/librepods-org/librepods/blob/main/android/README.md
[P9]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/session.md
[P10]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/linux/l2cap.md
[P11]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/noise-control.md
[P12]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/settings.md
[P13]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/battery.md
[P14]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/ear.md
[P15]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/keys.md
[P16]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/ble/addresses.md
[P17]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/ble/proximity-pairing.md
[P18]: https://github.com/mstroecker/LinuxPods/blob/main/docs/protocol/aap/rename.md
[P19]: https://github.com/d4rken-org/capod/issues/215
[P20]: https://www.petsymposium.org/popets/2020/popets-2020-0003.pdf
[P21]: https://github.com/furiousMAC/continuity/blob/master/messages/proximity_pairing.md
[P22]: https://github.com/librepods-org/librepods/blob/main/LICENSE
