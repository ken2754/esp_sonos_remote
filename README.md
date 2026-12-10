# esp_sonos_remote

ESP32-S3-WROOM-1-N16R8 + 1.3インチ SH1106 I2C OLED + EC11 ロータリーエンコーダ一体型モジュールで動作する、**ローカルLAN完結型 Sonos リモコン**（ESP-IDF v5.x）です。

同一Wi-Fiセグメント上の Sonos スピーカーを **UPnP / SSDP + SOAP（ポート 1400）** で直接検出・制御するため、Sonos クラウドアカウント認証（OAuth）や外部サーバーは不要です。

---

## 主な機能

- **再生コントロール**: 再生 / 一時停止、ミュート切替、曲送り / 曲戻し
- **レスポンス重視の音量操作**: EC11 エンコーダの回転を OLED へ即時反映（楽観的UI）し、120ms デバウンス後にバックグラウンドタスクから Sonos へ送信
- **部屋選択 & グループ対応**: SSDP + `ZoneGroupTopology` で全ルームを自動検出し、選択したルームを NVS に記憶。グループ全体音量（`Group`）と個別音量（`Solo`）を切替可能
- **Sonos お気に入り（Favorites `FV:2`）再生**: お気に入り一覧を名前昇順で取得・表示し、トラック・ラジオ・プレイリスト/コンテナ（キュー経由フォールバック対応）を本体から再生
- **4 方向画面回転（0° / 90° / 180° / 270°）**: 横画面（128×64）・縦画面（64×128）の両レイアウトに対応し、回転設定を NVS に保存
- **日本語 1:1 ドットバイドット表示**: スケーリングなしの X11 ビットマップ日本語フォント（12×13 / 14×14）をフラッシュ上の `fonts` パーティションに格納し、長い曲名は横スクロール（マーキー）表示
- **SoftAP Web 設定ポータル**: Wi-Fi 未設定時やメニューから `SonosRemote-Setup` AP を起動し、スマートフォン等のブラウザ（`http://192.168.4.1/`）から Wi-Fi や各種設定を NVS へ保存可能
- **OLED 自動スリープ**: 無操作時に OLED を自動消灯し、次の操作でスムーズに復帰（焼き付き防止）

---

## ハードウェア構成・配線（Plan A）

### 想定ハードウェア

- **マイコン**: ESP32-S3-WROOM-1-N16R8（16MB QIO Flash / 8MB Octal PSRAM）
- **ディスプレイ・入力モジュール**: 1.3インチ SH1106 I2C OLED（128×64, I2C アドレス `0x3C`）+ EC11 ロータリーエンコーダ + `CON` / `BAK` タクトスイッチ一体型モジュール

### ピン配線表（デフォルト: Plan A）

ESP32-S3-N16R8 では **GPIO35〜37 が Octal PSRAM に使用される** ため、これらを避けた 7 ピン直結構成（Plan A）をデフォルトとしています。ピン割り当ては `idf.py menuconfig`（`Sonos Remote Configuration`）から変更可能です。

| モジュール端子 | 機能 | ESP32-S3 GPIO | 備考 |
| :--- | :--- | :---: | :--- |
| `GND` | 電源 GND | `GND` | |
| `VCC` | 電源 3.3V | `3V3` | |
| `CON` | Confirm / Next ボタン | `GPIO4` | 内部プルアップ / Active-Low |
| `SDA` | OLED I2C SDA | `GPIO5` | I2C Master 400kHz |
| `SCL` | OLED I2C SCL | `GPIO6` | I2C Master 400kHz |
| `PSH` | EC11 プッシュボタン | `GPIO7` | 内部プルアップ / Active-Low |
| `TRA` | EC11 ロータリー A 相 | `GPIO15` | PCNT クアドラチャ入力（内部プルアップ） |
| `TRB` | EC11 ロータリー B 相 | `GPIO16` | PCNT クアドラチャ入力（内部プルアップ） |
| `BAK` | Back / Previous ボタン | `GPIO17` | 内部プルアップ / Active-Low |

---

## 操作方法・キーバインド

ボタンの長押し判定は約 `650ms`、デバウンスは約 `25ms` です。OLED が自動スリープ中の場合、最初の入力で画面が復帰します。

### ホーム画面（Now Playing）

| 操作 | 動作 |
| :--- | :--- |
| **EC11 回転（CW / CCW）** | 音量アップ / ダウン（`±vol_step`、0〜100%） |
| **PSH 短押し** | 再生 / 一時停止（Play / Pause） |
| **PSH 長押し** | ミュート切替（Mute Toggle） |
| **CON 短押し** | 次の曲（Next） |
| **BAK 短押し** | 前の曲（Previous） |
| **CON 長押し** | メインメニューを開く |
| **BAK 長押し** | お気に入り一覧（`Favorites`）を直接開く |

### メインメニュー / 一覧画面（Rooms・Favorites・System Info）

| 操作 | 動作 |
| :--- | :--- |
| **EC11 回転** | カーソル移動 |
| **CON / PSH 短押し** | 項目を決定・実行 |
| **BAK 短押し** | 前の画面に戻る（ポータル起動中はポータルを終了してホームへ） |

**メインメニュー項目**:
1. `Favorites`: Sonos お気に入り（`FV:2`）一覧を名前昇順で表示し、選択項目を再生
2. `Rooms`: 検出された Sonos ルーム一覧から操作対象を選択（NVS に保存）
3. `Rotation`: 画面回転を `0° → 90° → 180° → 270°` の 4 方向で切替（NVS に保存）
4. `Volume Mode: Group` / `Volume Mode: Solo`: グループ音量 / 個別音量の切替（NVS に保存）
5. `Rescan Sonos`: SSDP + ZoneGroupTopology による再探索
6. `Wi-Fi Setup`: SoftAP Web 設定ポータルを起動
7. `System Info`: 端末 IP、Wi-Fi RSSI、選択中ルーム IP を表示

---

## SoftAP Web 設定ポータル

以下のいずれかで SoftAP 設定ポータルが起動します。

- 初回起動時など、Wi-Fi SSID が未設定の場合（自動起動）
- 起動時の Wi-Fi 接続が約 20 秒以内に確立できなかった場合（自動起動）
- メインメニューから `Wi-Fi Setup` を選択した場合

### 設定手順

1. スマートフォンや PC から Wi-Fi AP **`SonosRemote-Setup`**（オープン接続）に接続します。
2. ブラウザで **`http://192.168.4.1/`** を開きます。
3. 以下の項目を入力し、「保存して再起動 / Save & Reboot」を押すと NVS に保存され、約 1.5 秒後に再起動します。
   - **Wi-Fi SSID / Password**（周辺の 2.4GHz AP スキャン結果からタップ入力可能。パスワード空欄時は同一 SSID の既存パスワードを維持）
   - **Default Room Name**（起動時に優先選択する Sonos ルーム名）
   - **Volume Step**（1 クリックあたりの音量変化量: `1〜10`、デフォルト `2`）
   - **OLED Sleep Timeout**（自動消灯までの秒数: `0〜600`、`0` で無効、デフォルト `45`）
   - **Display Rotation**（画面回転: `0°` / `90°` / `180°` / `270°`、デフォルト `0°`）
   - **Group Volume Mode**（グループ全体音量を操作するかどうかのチェックボックス）

> ポータル表示中は OLED が消灯せず、本体の `BAK` ボタンでいつでもキャンセルしてホーム画面へ戻れます。

---

## 日本語 1:1 ネイティブビットマップフォント

128×64 の低解像度モノクロ OLED で輪郭フォント縮小時の潰れ・にじみを防ぐため、スケーリングを行わない **X11 ネイティブビットマップフォント（`.pcf.gz`）** を EPDF v1 バイナリ（`main/jp_fonts.bin`）へパックし、フラッシュ上の `fonts` パーティションを `mmap` して 1:1 描画しています。

- **`jp_12_reg`**（高さ 13px）: `6x13.pcf.gz`（半角英数）+ `12x13ja.pcf.gz`（日本語 12×13px）
- **`jp_14_reg`**（高さ 14px）: `7x14.pcf.gz` + `7x14-JISX0201.1976-0.pcf.gz` + `k14.pcf.gz`（日本語 14×14px）

生成済みの `main/jp_fonts.bin`（約 558KB）がリポジトリに含まれており、`idf.py flash` 時に `fonts` パーティション（`0x310000`）へ自動書き込みされます。再生成する場合はホストに X11 ビットマップフォントが導入された環境で以下を実行します。

```bash
python3 tools/gen_jp_fonts.py
```

---

## ビルド・書き込み手順

### 前提環境

- **ESP-IDF v5.x**（v5.3 で動作確認済み）
- Python 3（フォント再生成時のみ）

### ビルド & フラッシュ

```bash
# ESP-IDF 環境の読み込み（環境に合わせてパスを調整）
source ~/esp/esp-idf/export.sh

# ターゲット設定（初回のみ）
idf.py set-target esp32s3

# （任意）Wi-Fi デフォルト値やピン配置・音量ステップを変更する場合
# ※ Wi-Fi 設定は書き込み後の SoftAP Web ポータルからも設定可能です
idf.py menuconfig

# ビルド・書き込み・シリアルモニタ
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

> `sdkconfig` にはメニューコンフィグで入力した Wi-Fi 認証情報が含まれるため、`.gitignore` により Git 管理対象外となっています。

### パーティション構成（`partitions.csv` / 16MB Flash）

| Name | Type | SubType | Offset | Size | 用途 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `nvs` | data | nvs | `0x9000` | `24KB` (`0x6000`) | Wi-Fi・ルーム・UI設定保存 |
| `phy_init` | data | phy | `0xf000` | `4KB` (`0x1000`) | PHY 初期化データ |
| `factory` | app | factory | `0x10000` | `3MB` (`0x300000`) | アプリケーション本体 |
| `fonts` | data | `0x40` | `0x310000` | `1MB` (`0x100000`) | 日本語ビットマップフォント (`jp_fonts.bin`) |

---

## プロジェクト構成

```text
esp_sonos_remote/
├── CMakeLists.txt              # ESP-IDF ルートプロジェクト定義
├── partitions.csv              # 16MB Flash パーティションテーブル
├── sdkconfig.defaults          # ESP32-S3-N16R8 / Octal PSRAM / HTTPD 等のデフォルト設定
├── README.md
├── tools/
│   └── gen_jp_fonts.py         # X11 .pcf.gz -> EPDF v1 (main/jp_fonts.bin) 生成スクリプト
└── main/
    ├── CMakeLists.txt          # コンポーネント登録・fonts パーティション自動書込設定
    ├── Kconfig.projbuild       # menuconfig 設定定義（Wi-Fi / ピン / I2C / UI）
    ├── board_pins.h            # Kconfig ピン・I2C マクロ定義
    ├── main.c                  # app_main エントリポイント
    ├── app_config.{h,c}        # NVS 設定管理（Kconfig フォールバック付き）
    ├── wifi_mgr.{h,c}          # Wi-Fi STA 接続・自動再接続管理
    ├── wifi_portal.{h,c}       # SoftAP + HTTP Web 設定ポータル
    ├── input_mgr.{h,c}         # PCNT EC11 エンコーダ + 3ボタン短押し/長押し検出
    ├── sh1106.{h,c}            # SH1106 I2C OLED ドライバ（ESP-IDF v5 i2c_master, +2px補正）
    ├── jp_font.{h,c}           # EPDF v1 フォントパーティション mmap 読込・グリフ検索
    ├── jp_fonts.bin            # 1:1 ビットマップ日本語フォントパック（558KB）
    ├── oled_gfx.{h,c}          # 128×64 1bpp フレームバッファ描画・UTF-8・マーキー
    ├── ui_renderer.{h,c}       # 各画面（Boot / Now Playing / Menu / Info）レンダラ
    ├── sonos_types.h           # Sonos ルーム・再生状態・お気に入り型定義
    ├── sonos_ssdp.{h,c}        # LwIP UDP マルチキャスト SSDP 探索
    ├── sonos_xml.{h,c}         # XML/DIDL-Lite パーサ・エンティティ復元・SOAP Fault 解析
    ├── sonos_soap.{h,c}        # Sonos UPnP/SOAP クライアント（再生/音量/ルーム/FV:2）
    └── app_controller.{h,c}    # 画面遷移・音量デバウンス・バックグラウンドポーリング制御
```
