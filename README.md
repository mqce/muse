# muse

全高約10cm、座り姿勢のmuse型デスクトップロボット。

顔ボード（ESP32-S3）で制御・表示・音声を担当し、首（サーボ×2）・手左右（各×1）のシリアルサーボでしぐさを表現する。第1弾はカメラ無し。

## ドキュメント

| 文書 | 内容 |
| ---- | ---- |
| [hardware.md](hardware.md) | ボード、機構、電源・配線、ピン割当て |
| [software.md](software.md) | 状態遷移、表情、ビルド・構成（Muse Gadget SDK / ESP-IDF） |
| [DECISIONS.md](DECISIONS.md) | 決定ログ（決まったことの正本） |
| [AGENTS.md](AGENTS.md) | Cursor／きなこ共通の共有ルール |
| [spec/face-v4.md](spec/face-v4.md) | 12状態の顔と静止画 |
| [spec/state-actions-v1.md](spec/state-actions-v1.md) | 12状態の顔・首・手のアクション |
| [spec/state-transition-model-v1.md](spec/state-transition-model-v1.md) | 状態遷移モデル |
| [spec/state_model.yaml](spec/state_model.yaml) | 状態遷移モデルの機械可読版 |
| [spec/debug-settings-screen-spec.md](spec/debug-settings-screen-spec.md) | デバッグ設定画面 |
| [spec/fixed-voice-lines.md](spec/fixed-voice-lines.md) | 固定セリフ一覧 |

## 構成の概要

- **制御・表示・音声**：Waveshare ESP32-S3-Touch-AMOLED-1.75
- **首**：ピッチ／ヨー（Feetech SCS0009 ×2）。ロールは無し
- **手**：左右各1軸のパタパタ（SCS0009 ×2、首と共通シリアルバス）
- **サーボ配線**：拡張ヘッダのUART0（RX／TX）。PWMサーボは使わない
- **入力**：頭タッチ（GPIO16）／画面タップ／IMU ダブルタップ（会話開始・終了）
- **電源**：USB 5V給電

## リポジトリ構成

| パス | 内容 |
| ---- | ---- |
| `sdk/` | Muse Gadget SDK への結合（顔タスク、音声通話モードの設定、パッチ） |
| `src/` | 顔描画・アニメ・ムード状態遷移（SDK コンポーネントから参照） |
| `face/` | v4 の固定背景 |
| `voice/` | 固定セリフ WAV |
| `spec/` | 状態遷移モデル・状態アクション・固定セリフ一覧 |
| `third_party/muse-gadget-sdk/` | Muse Gadget SDK（git submodule） |
| `tools/` | ビルド・顔／音声アセット変換スクリプト |

## 開発クイックスタート

Muse Gadget SDK（ESP-IDF **v6.0.3**）でビルドする。

```powershell
git submodule update --init --recursive
.\tools\build.ps1 -Mode sdk
.\tools\build.ps1 -Mode flash -Port COMx
```

2 回目以降の増分は `-Mode sdk-app`。書き込みだけは `-Mode flash`（ビルドしない）。Mode の判定は `.cursor/skills/muse-build/SKILL.md`。詳細は [software.md](software.md)。
