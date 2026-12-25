# GPS_Racechrono_sample

u-blox M10搭載GNSS受信機とESP32-C6をUARTで接続し、位置情報をRaceChronoへ送るサンプルです。USBシリアルにもNMEAデータを出力します。

このフォルダだけでArduino IDEからビルドできます。以下はSeeed Studio XIAO ESP32-C6を使用する例です。記載した構成を含め、すべての機器や環境での動作を保証するものではありません。受信機には、本プログラムが使用するUBX設定コマンドとNMEA出力への対応が必要です。

確認に使用したハードウェア構成は、u-blox UBX-M10050-KB搭載GNSS受信機とSeeed Studio XIAO ESP32-C6です。起動時にGPSモジュールのファームウェアバージョンを読み取り、本プログラムとの互換性を確認します。互換性を確認できない場合、GNSS設定は行いません。

## 用意するもの

- XIAO ESP32-C6
- UARTで通信できるu-blox M10搭載GNSS受信機（使用例：UBX-M10050-KB）とアンテナ
- USBデータ通信に対応したUSBケーブル、配線材、PC
- BLEまたはWi-Fiに対応したスマートフォンとRaceChrono

### 配線例

電源を切ってから接続してください。下記はXIAO ESP32-C6での例です。受信機の電源電圧とUART信号電圧は機器の仕様書を確認してください。ESP32-C6のGPIOに5V信号を直接入力しないでください。

| GNSS受信機 | XIAO ESP32-C6 | 役割 |
| --- | --- | --- |
| 電源入力 | XIAO ESP32-C6の3V3 | 動作確認構成では3V3端子から給電。受信機の電圧・消費電流が端子仕様内か確認すること |
| GND | GND | グランドを共通にする |
| TX / TXD | D9 / GPIO20 | 受信機からボードへ送信 |
| RX / RXD | D8 / GPIO19 | ボードから受信機へ送信 |

TXとRXは交差して接続します。ボードのLEDはGPIO15、BOOTボタンはGPIO9を使用します。XIAO ESP32-C6ではいずれも基板上の部品を使用します。

起動時に受信機のUART速度や測位・出力設定を変更します。他の機器と共用する受信機では、元の設定を確認してから使用してください。

## Webブラウザーから書き込む

[Web書き込みページ](https://mk-craftech.github.io/GPS_RaceChrono_sample/)では、XIAO ESP32-C6向けの「無線LAN + USBシリアル出力」と「BLE + USBシリアル出力」を選べます。PCのChromeまたはEdgeでページを開き、ボードをUSBで接続してください。Arduino IDEのインストールは不要です。書き込み後は、どちらの版もUSBシリアル（115200 bps）でNMEAを出力します。

設定を残したいときは、書き込み画面で「Erase device」のチェックを外したまま進めます。以前とパーティション構成が異なる場合に備え、必要な設定は事前に記録してください。

## Arduino IDEの準備

1. [Arduino IDE公式サイト](https://www.arduino.cc/en/software/)から、ご利用のOS向けArduino IDEをインストールします。
2. Arduino IDEの「基本設定」の「追加のボードマネージャのURL」に以下を追加します。既に別のURLがある場合は、既存の設定を残して追加してください。

   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```

3. 「ボードマネージャ」でEspressif Systemsの`esp32`を検索し、**3.1.3**をインストールします。
4. BLEを使う場合は「ライブラリマネージャ」で`NimBLE-Arduino`を検索し、**2.6.0**をインストールします。`Preferences`はESP32ボードパッケージに含まれます。

上記のバージョンをビルド時の基準としています。他のバージョンでは動作未確認です。

## スケッチを開く

1. GitHubのリポジトリページで「Code」→「Download ZIP」を選び、ZIPを展開します。
2. `GPS_RaceChrono_sample`フォルダを丸ごと保持したまま、Arduino IDEで`GPS_RaceChrono_sample.ino`を開きます。フォルダ名と`.ino`ファイル名は同じにしてください。
3. ボードに`XIAO_ESP32C6`を選び、USB接続後に対応するシリアルポートを選択します。シリアルポート番号は接続するPCごとに異なります。
4. Arduino IDEのToolメニューでは、次の設定で書き込みを確認しています。`USB CDC On Boot`を`Enabled`、`Flash Size`を`4MB`、`Upload Speed`を`921600`、`Erase All Flash Before Sketch Upload`を`Disabled`にします。ポートが見つからない場合は、ケーブルや接続を確認してください。

### フォルダの中身

| ファイル・フォルダ | 役割 |
| --- | --- |
| `GPS_RaceChrono_sample.ino` | 初期化と繰り返し処理 |
| `config.h` | GPIOや初期モードなどの設定 |
| `src` | 補助ソースとヘッダー |
| `build_opt.h` | ビルド用の定義 |
| `partitions.csv` | BLE・Wi-Fi共通のパーティション表 |
| `LICENSE` | GPS_Racechrono_sample のMITライセンス |

Arduino IDEは`src`内のソースもコンパイルします。タブに表示されていなくてもフォルダごと保持してください。

BLEとWi-Fiは同じ`partitions.csv`を使います。「Partition Scheme」は標準のままで切り替えられます。以前の併用版で「No OTA」を選んだ場合は標準に戻してください。SPIFFSの位置が変わるため、独自に使用している場合は書き込み前にバックアップしてください。

## RaceChronoの接続方式を選ぶ

`config.h`の次の2つの定義を表のとおりに設定し、再ビルドして書き込んでください。初期状態ではどちらも無効です。

| 接続方式 | `ENABLE_RACECHRONO_DIY` | `ENABLE_RACECHRONO_NMEA0183` |
| --- | --- | --- |
| 無線なし | 0 | 0 |
| BLE | 1 | 0 |
| Wi-Fi（AP・NMEA TCP・Web設定） | 0 | 1 |

両方を`1`にするとコンパイルエラーになります。`build_opt.h`に同名の`-D`指定がある場合はそちらが優先されるので、`config.h`で切り替える場合は該当する`-D`行を削除してください。`build_opt.h`だけを変更すると古いビルド結果が残る場合があります。Arduino CLIでは`arduino-cli compile --clean`で再ビルドできます。

### Wi-Fiで接続する

1. スマートフォンを初期SSID `GPS-WIFI_XXXXXX` に接続します。末尾の6桁は同じボードのBLE名と共通です（例 `GPS-WIFI_5A9CEA` と `RC_GPS_5A9CEA`）。初期パスワードは開発用の `12345678` です。インターネット接続がなくても接続を維持してください。
2. 信頼できる端末のブラウザーで `http://192.168.4.1/` を開き、現在のパスワードを入力してSSIDやパスワードを変更します。SSIDは制御文字を含まない1〜32バイト、パスワードは印字可能な半角ASCII文字（空白を含む）8〜63文字です。SSIDだけを変更する場合は新しいパスワードと確認欄を空欄にします。設定通信はHTTPです。保存後は自動で再起動するため、設定したSSIDとパスワードで接続し直します。
3. RaceChronoの「設定」→「その他のデバイスを追加」→「RaceChrono DIY」で「TCP/IP」を選択し、`192.168.4.1`、ポート`2000`を指定します。APIはNMEA 0183を有効、RC2/RC3を無効にします。GPSの受信確認時は他のGPS入力を無効にしてください。

TCPクライアントは2台まで同時に接続できます。M10から受け取ったチェックサム検証済みのRMCとGGAを未測位時も含めて、両方に同じ順序で送信します。3台目のTCP接続は受け付けません。送信が詰まった端末のために、未送信のセンテンスを最大10秒（共用バッファ512文）保持し、復帰した端末に順に送ります。10秒を過ぎた未送信のセンテンスは破棄します。GNトーカーIDを認識しない場合は`config.h`の`kNmeaForceGp`を`true`に変更して再ビルドすると、Wi-Fi出力のみGPに変換し、チェックサムを再計算します。

同じIPアドレスから再接続すると、その端末の以前のTCP接続が置き換わります。設定ページを開いて「GPS TCP (2000)」を見ると、現在のTCP接続数、端末のIPアドレス、端末ごとの送信行数を確認できます。再読み込みすると最新の値が表示されます。

同じ測位時刻のRMCとGGAは、そろった時点で1回のTCP送信にまとめます。片方だけの場合は約15 ms待ってから単独で送信します。

Wi-Fi有効時はBOOTボタンを短押しして離すと測位モードが切り替わります。Wi-Fi設定を初期化するには、起動後にBOOTを10秒以上押し、LEDが高速点滅したら離してください。SSIDとパスワードが初期値に戻り、自動で再起動します。

## ボードに合わせた設定

`.ino`と同じフォルダの`config.h`を開き、使用するボードに合わせてGPIO番号を変更します。値は基板の`D8`などの名前ではなく、ESP32のGPIO番号です。

```cpp
constexpr int kGpsRxPin = 20;      // ボードのRX: 受信機TXに接続
constexpr int kGpsTxPin = 19;      // ボードのTX: 受信機RXに接続
constexpr int kModeButtonPin = 9;  // モード切替ボタン
constexpr int kLedPin = 15;        // 状態表示LED
```

上記はXIAO ESP32-C6の設定例です。ボタンは内部プルアップを使い、押すとLOWになる接続です。LEDもLOWで点灯する構成です。別のボードでは、GPIOの制限、LEDの極性、ボタンの配線、起動時に使用されるピンを確認してください。ピン番号の変更だけで他のボードに対応できるとは限りません。

`kDefaultMode`は保存済みのモードがない場合の初期値です。現在の設定は`0`で、下表のモード1に対応します。保存済み設定がある場合はそちらが優先されます。

## ビルドと書込み

1. Arduino IDEの「検証」でコンパイルします。
2. ボードとシリアルポートを確認し、「書き込み」を押します。
3. 書込みに失敗する場合は、USB接続を確認し、必要に応じてBOOTを押しながらRESETを押して書込みモードにしてから再試行します。

スケッチ付属のパーティション表を使用します。全フラッシュ消去を有効にしないでください。書込み方法やパーティションの変更によって保存済み設定が失われる場合があるため、必要な設定は事前に記録してください。新しいファームウェアは個体登録や秘密鍵認証を使用しません。

## 使い方と動作確認

1. 配線を確認して電源を入れ、アンテナを空が見える場所に置きます。屋内では測位しにくいことがあります。
2. 起動時にLEDが保存済みモード番号の回数だけ点滅します。その後、未測位時は短い2回点滅、測位後は短い1回点滅を繰り返します。
3. Wi-Fiの場合は「Wi-Fiで接続する」の手順に従ってください。BLEの場合は、スマートフォンのRaceChrono外部GPSデバイス設定で`RC_GPS_`に続く英数字の名前のデバイスを探して接続します。位置情報が受信されることを確認します。
4. BOOTボタンを押すたび、モードは1→2→3→1の順に切り替わります。起動時に押したままの場合は、いったん離してから押してください。

iPhoneおよびAndroid版のRaceChronoで、本機からのGPSデータ受信を確認しています。

| モード | 主な衛星系 | 設定上の目標更新頻度 |
| --- | --- | --- |
| 1 | GPS + QZSS | 25 Hz |
| 2 | GPS + QZSS + Galileo | 20 Hz |
| 3 | GPS + QZSS + Galileo + BeiDou + GLONASS | 10 Hz |

値は目標であり、受信機の機種・設定・受信環境によっては達成できません。LEDのモード点滅は受付通知であり、設定成功や更新頻度を保証するものではありません。

補正設定の初期値はSLASです。補正設定はモード1〜3とは別に保存されます。USBシリアルの診断モードで`corr off`、`corr sbas`、`corr slas`を入力すると切り替えられます。

動作確認に使用したGPSモジュールはハイパフォーマンスモードに設定していませんが、モード1で25 Hz動作を確認しています。ハイパフォーマンスモードに変更すると、25 Hzをより安定して維持し、測位結果が改善する可能性があります。ただし、この設定変更は不可逆であり、本サンプルでは設定・動作確認をしていません。

### USBシリアル

Arduino IDEのシリアルモニタでボードのポートを開き、通信速度を`115200`にします。起動直後はNMEAが出力されます。モード番号`1`〜`3`は改行なしでも送れます。

| 入力 | 動作 |
| --- | --- |
| `dbg` + 改行 | 診断表示へ切り替え |
| `nmea` + 改行 | NMEA表示へ戻す |
| `status` + 改行 | 診断モードでGPS設定と状態を表示 |
| `help` + 改行 | 診断モードでコマンド一覧を表示 |
| `corr off` / `corr sbas` / `corr slas` + 改行 | 診断モードで補正を選択 |

診断表示の`[GPS]`で受信状態・測位・更新頻度、`[RATE60]`で60秒の測定結果を確認できます。受信機の実際の更新頻度やRaceChrono側の記録も確認してください。

Wi-Fi版で受信が止まる場合は、USBシリアルを診断モード（`dbg`）にして停止前後のログを確認します。`[GPS]` の `RMC` と `GGA` はGNSS入力の累計です。`[WiFi]` の `stations` はWi-Fi接続端末数、`clients` はTCP接続数、`sent` は全クライアントへの送信センテンス数の累計です。`input_dropped` はTCP送信タスクに渡せなかった数、`client_dropped` は各端末への送信待ちから破棄した数、`disconnects` は切断数です。

`[WiFi TCP]` には端末ごとの送信済みセンテンス数 `sent`、TCP送信呼び出し数 `writes`、送信が詰まっている時間 `stall_ms` とその最大値 `max_stall_ms`、直近の送信エラー番号 `send_errno`、電波強度 `rssi_dbm` が出ます。`rssi_dbm=0` は値を取得できなかったことを示します。

## 困ったとき

- **シリアルポートが出ない**：USBデータ対応ケーブルと接続先を確認し、必要なドライバがあればボードの案内に従って導入します。
- **書込みに失敗する**：ボードとポート、BOOT操作、他のアプリによるポート使用を確認します。必要なら書込み速度を下げて再試行します。
- **GPSを受信・測位できない**：受信機の電源、GND、TX/RXの交差、GPIO設定、信号電圧、アンテナと空の見通しを確認します。初期通信速度の探索対象は115200と38400 bpsです。
- **接続対象が見つからない・接続できない**：ボードの電源とスマートフォンの設定を確認し、他の端末との接続を解除して再試行します。
- **更新頻度が低い**：屋外で受信環境、選択モードと受信機の対応状況を確認し、診断表示とアプリの記録で実測してください。

## ライセンス

GPS_Racechrono_sample のスケッチとWeb書き込みページはMITライセンスで配布します。著作権表示とライセンス全文を保持してください。[MIT License](LICENSE)

Web書き込みページは、Apache License 2.0のESP Web Tools 10.5.2をunpkgから読み込みます。[ESP Web Toolsの配布元とライセンス](https://www.npmjs.com/package/esp-web-tools)

ファームウェアの依存コンポーネントには、以下のライセンスが適用されます。

| コンポーネント | ライセンス・入手先 |
| --- | --- |
| Arduino-ESP32 | ArduinoコアにはLGPL 2.1以降の部分が含まれます。その他の構成要素にも各ライセンスが適用されます。[ソースとライセンス情報](https://github.com/espressif/arduino-esp32/tree/3.1.3) |
| NimBLE-Arduino 2.6.0 | Apache License 2.0。[ソース・LICENSE・NOTICE](https://github.com/h2zero/NimBLE-Arduino/tree/2.6.0) |

Wi-Fi機能で使用するArduino-ESP32 3.1.3付属ライブラリの主なライセンス表記を以下に示します。各リンクからソースファイルごとの表記を確認できます。

| ライブラリ | 用途 | 主なライセンス |
| --- | --- | --- |
| [WiFi](https://github.com/espressif/arduino-esp32/tree/3.1.3/libraries/WiFi/src) | アクセスポイントの起動 | LGPL 2.1以降 |
| [Network](https://github.com/espressif/arduino-esp32/tree/3.1.3/libraries/Network/src) | NMEAのTCP配信 | TCPクライアント・サーバーはLGPL 2.1以降、ネットワーク管理部分はApache License 2.0 |
| [WebServer](https://github.com/espressif/arduino-esp32/tree/3.1.3/libraries/WebServer/src) | Wi-Fi設定画面の提供 | LGPL 2.1以降 |
| [FS](https://github.com/espressif/arduino-esp32/tree/3.1.3/libraries/FS/src) | WebServerの依存ライブラリ | LGPL 2.1以降 |
| [Preferences](https://github.com/espressif/arduino-esp32/tree/3.1.3/libraries/Preferences/src) | Wi-FiのSSID・パスワードと測位設定の保存 | Apache License 2.0 |

Web書き込みページの「ファームウェアのライセンス・対応ソース」から、配布した版のスケッチ、Arduino-ESP32 3.1.3の対応ソース、依存部品のライセンス本文とNOTICE、ビルド情報を取得できます。ファームウェアはArduino-ESP32のLGPL 2.1対象部分を静的にリンクしています。[LGPL 2.1第6条](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html#section6) [Apache License 2.0第4条](https://www.apache.org/licenses/LICENSE-2.0#redistribution)

### 配布版を再ビルド・再リンクする

書き込みページから取得したスケッチのZIPを展開し、`GPS_RaceChrono_sample` フォルダで実行します。公開ビルドと同じArduino CLI 1.2.0とPython 3.8以降を用意します。

```text
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.1.3 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install NimBLE-Arduino@2.6.0
python tools/build_web_installer.py --output .web-build
```

無線LAN版とBLE版は `.web-build/firmware/` 以下に生成されます。ビルド条件と配布バイナリのSHA-256は、書き込みページから取得できる `build-info.txt` に記載しています。

Arduino-ESP32を改変して再リンクする場合は、検証用のArduino CLI環境に同じバージョンをインストールします。`arduino-cli config dump` の `directories.data` を確認し、その下の `packages/esp32/hardware/esp32/3.1.3/` にある対象ファイルを、配布したArduino-ESP32のZIPから取り出して改変した同じパスのファイルに置き換えます。たとえば無線LANライブラリは `libraries/WiFi/` にあります。次のコマンドを実行すると、一時ビルドフォルダで無線LAN版とBLE版をコンパイル・リンクし、別の出力フォルダに生成します。

```text
python tools/build_web_installer.py --output .web-build/relinked
```
