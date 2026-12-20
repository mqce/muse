# museロボット ソフトウェア

Muse Gadget SDK（ESP-IDF）上で顔表示・タッチ入力・状態遷移・Muse の音声通話を動かすファームウェア。

ハードウェア構成は [hardware.md](hardware.md) を参照。状態遷移の正本は [spec/state-transition-model-v1.md](spec/state-transition-model-v1.md)。

## ディレクトリ構成

| パス | 役割 |
| ---- | ---- |
| `sdk/face/` | 顔タスク、IDF ディスプレイ実装（`display_idf.cpp`）、CMake コンポーネント |
| `sdk/realtime/` | Muse 音声通話モードの設定（`sdkconfig.defaults`） |
| `sdk/patches/` | SDK submodule への結合パッチ（`muse-face.patch`） |
| `src/` | 顔レイヤー合成・アニメ・ムード状態遷移、固定クリップ再生 API、生成アセット |
| `face/` | 表情 PNG（`tools/convert_faces.py` が `src/generated/` へ変換） |
| `voice/` | 固定セリフ WAV（`tools/convert_voice.py` が 16 kHz PCM へ変換） |
| `spec/` | 状態遷移モデル・状態アクション・固定セリフ一覧 |
| `third_party/muse-gadget-sdk/` | [muse-gadget-sdk](https://github.com/facebookincubator/muse-gadget-sdk) submodule |
| `tools/build.ps1` | Mode 付きエントリポイント |
| `tools/build_muse_sdk.ps1` | パッチ適用・アセット変換・`idf.py` 呼び出し |

画面タッチはボード API（`muse_board_t::touch_read`）経由。頭なでは GPIO16、会話 PTT は GPIO17 のタッチセンサー（PTT のトリガー方式は再検討中で未決。現行実装はこのタッチ方式。[DECISIONS.md](DECISIONS.md) 参照）。表示は `display.h` の API を `sdk/face/display_idf.cpp` が実装する。

## ビルド

変更内容に応じて Mode を選ぶ（詳細は `.cursor/skills/muse-build/SKILL.md`）。

```powershell
.\tools\build.ps1 -Mode sdk           # 初回・構成変更後（ccache 可）
.\tools\build.ps1 -Mode sdk-app       # 2 回目以降の増分（app 区画）
.\tools\build.ps1 -Mode flash -Port COMx   # 既存 bin の書き込みのみ（ビルドしない）
```

`build_muse_sdk.ps1` 直呼びも可。

```powershell
.\tools\build_muse_sdk.ps1
.\tools\build_muse_sdk.ps1 -IdfPath D:\esp\esp-idf-v6.0.3
.\tools\build_muse_sdk.ps1 -Target flash -Port COMx
```

ビルド時に次を行う。

1. `sdk/patches/muse-face.patch` を submodule へ適用（未適用時）
2. `tools/convert_faces.py` で従来のレイヤーを、`tools/convert_portrait.py` で固定背景と12状態の輪郭を `src/generated/` に変換
3. `tools/convert_voice.py` で `voice/*.wav` → `src/generated/`
4. `sdk/realtime/sdkconfig.defaults` を生成済み `sdkconfig` へ反映し、削除した VOICEVOX の設定行が残っていれば取り除く
5. `idf.py`（対象ボード Waveshare 1.75、ビルド dir `build-muse-waveshare-s3-175`）

| 項目 | 値 |
| ---- | -- |
| 対象ボード | Waveshare ESP32-S3-Touch-AMOLED-1.75（プロファイル `s3n` / `waveshare-s3-175`） |
| 必要 IDF | **v6.0.3**（例: `C:\esp\esp-idf-v6.0.3`） |
| 成果物 | `third_party/muse-gadget-sdk/esp32/build-muse-waveshare-s3-175/muse-gadget.bin` |

### 初回セットアップ（Windows）

```powershell
git submodule update --init --recursive

# ESP-IDF v6.0.3（未導入の場合）
git clone -b v6.0.3 --depth 1 --recurse-submodules --shallow-submodules https://github.com/espressif/esp-idf.git C:\esp\esp-idf-v6.0.3
cmd /c "cd /d C:\esp\esp-idf-v6.0.3 && install.bat esp32s3"
```

SDK トークン未設定でもビルドは通る。実機ペアリング前に [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens) のトークンを `CONFIG_GADGET_SDK_TOKEN` へ設定する（`idf.py menuconfig`、または書き込み後にシリアルで `>sdk_token=mgst_…`）。

### 書き込み（参考）

```powershell
.\tools\build.ps1 -Mode flash -Port COMx
```

## 状態遷移

SDK のモード（BOOT / IDLE / LISTENING / THINKING / SPEAKING / ERROR / OFF）を最上位とし、IDLE 配下にムードのサブステートを持つ。詳細・数値は [spec/state-transition-model-v1.md](spec/state-transition-model-v1.md) と [spec/state_model.yaml](spec/state_model.yaml)。顔・首・手のアクションは [spec/state-actions-v1.md](spec/state-actions-v1.md)。

パラメータ（RAM のみ。電源 OFF 時の永続化は未決）:

| 名前 | 範囲 | 初期値 |
| ---- | ---- | ------ |
| 幸福度 | 0〜10 | 5 |
| ねむけ | 0〜100 | 30 |
| たいくつ | 0〜100 | 20 |

IDLE サブステート:

| 状態 | 主な入り方 |
| ---- | ---------- |
| 通常 | 初期／回復時の再判定 |
| 幸福 | 幸福度 ≥ 8（出口は ≤ 5） |
| すねてる | 幸福度 = 0 が 30 分継続 |
| ねむい | ねむけ ≥ 70 |
| ねてる | ねむけ ≥ 90（起床は ≤ 20） |
| 接続エラー | Link / Wi-Fi / Muse 到達の致命状態が 5 秒継続（ねてる間は起きてから判定） |

優先度: `OFF > BOOT > ERROR > LISTENING / THINKING / SPEAKING > IDLE`。会話終了時はパラメータからサブステートを再判定する。

タッチ（画面）:

- 500ms 未満のタップ → 顔タッチ（たいくつ −10、ねむいときねむけ −10）
- 長押しやこすりは無視する

頭タッチ（GPIO16、TTP223、タッチ中 High、未接続時はプルダウンで Low）:

- 500ms ホールド、または 1.5 秒以内に 3 回タッチ → なで（幸福度 +1、たいくつ −20）

会話タッチ（GPIO17、TTP223、タッチ中 High、未接続時はプルダウンで Low）:

- 短く押す（300ms 未満）と Muse のハンズフリー音声通話を開始する。通話中にもう一度押すと通話を終了する。BOOT ボタンと同じ経路（`muse_input_touch_talk`）
- 長押し（600ms 以上）は音声メモを送る。音声メモへの返事はテキストで届き、キャプションとして表示する（読み上げはしない）
- BOOT ボタンも従来どおり使える
- ※トリガー方式は未決（2026-12-01 に再検討へ）。候補は顔の長押し（CST9217、保持 0.5〜0.8 秒）とお腹の物理ボタン。上記は現行実装の仕様

なで／顔タッチの瞬間、目をエラーと同じつぶれ目、口を通常の口にして約 1.2 秒重ねる。

## 顔

状態ごとの顔は [spec/face-v4.md](spec/face-v4.md) を正とする。静止画は `design/muse-expressions-v4/`。

12状態の顔は [固定背景](face/anim/plate.png) に左右の目と口を描く。背景は肌・頬・輪郭だけを含む 466×466 の PNG。第4案の原画から各部品の上端と下端を横方向に各65点ずつ抽出し、実機にはその座標と背景の RGB565 を入れる。エラーのつぶった目だけは線で描く。原画の解析は PC 側だけで行う。

状態のあいだでは、部品の幅と上下の輪郭を経過時間に沿って補間する。まばたきでは目だけを閉じた曲線に寄せ、元の表情へ戻す。各状態の顔の動きは [spec/face-v4.md](spec/face-v4.md) に合わせる。聞いているは通常と同じ顔とまばたきにする。考え中と起動中は寝てると同じ顔にし、8〜15 秒に1回、口を少し開いて戻す。電源オフも寝てると同じ顔にし、まばたきのあと閉じたまま止まる。接続エラーはエラーと同じ顔にし、5〜8 秒おきに一度だけ目を開けてすぐ閉じる。話している口は 150ms 周期で開閉する。静止中は再描画しない。首・手の制御は含まない。なでや顔タッチの一時反応は従来のレイヤー `face/*.png` を使う。

Windows では Python、Pillow、NumPy と Tk を使い、リポジトリ直下から `python tools/preview_states.py` で確認する。`1`〜`9` と `0` で通常からエラー、`q` 起動中、`w` 電源オフ、`Space` まばたき、`Esc` 終了。プレビューは原画から直接輪郭を読み、実機と同じタイミング設定を使う。色は実機では RGB565 に丸められる。

## 固定セリフ（デバイス内 WAV）

[voice/](voice/) の WAV（Muse 通話モードの声を録音して切り出したもの、2026-12-20改定）を 16 kHz に変換して埋め込む。TTS サーバー不要。

| クリップ | 発動 |
| -------- | ---- |
| `wake_up` | ねてる → 通常（「起きたよ」） |
| `happy` | 幸福へ入ったとき（「ふんふん」） |
| `nee_nee` | 通常かつたいくつ ≥ 80 が 1 分継続（以後 10 分間隔。「ねえねえ」） |
| `sleepy_1` / `sleepy_2` | ねむい（DROWSY）へ入ったとき、ランダムでどちらか 1 回 |
| `touch` | 顔の短タッチ（「あっ」）1 回 |
| `happy` / `laugh_short_2` / `ehehe` | なでたとき 1 回、100%発声。ふんふん 50%、笑い 30%、えへへ 20% |
| `waa` | 持ち上げられた時（「わー」）。検知は未実装で clip のみ |

詳細は [spec/fixed-voice-lines.md](spec/fixed-voice-lines.md)。

## 対話（Muse の音声通話モード）

2026-12-21 に、対話を Muse の音声通話モードへ切り替えた。VOICEVOX は使わず、実装を削除した。

通話は SDK の `CONFIG_MUSE_REALTIME_VOICE=y` で有効にする。設定は `sdk/realtime/sdkconfig.defaults` に書く。マイクの音声を Muse の VM へ送り、VM から届く通話の音声をスピーカーで再生する。通話の声はデバイスからは指定せず、Muse 側の声を使う。

会話入力を短く押す（300ms 未満）とハンズフリー通話を始める。通話中にもう一度押すと終了する。通話は、Muse が終了したとき、何も話されず再生もされない状態が既定の 45 秒続いたとき、通話が既定の 900 秒に達したときにも終わる。

長押し（600ms 以上）は音声メモを送る。音声メモへの返事はテキストで届くため、読み上げずキャプションとして表示する。
