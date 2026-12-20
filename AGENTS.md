# AGENTS.md — 共有ルール

このリポジトリは muse ロボット（全高約10cm・座り姿勢）のソフトウェア／ハードウェアの正本。
開発は Cursor（ローカル）と、ユーザーのパーソナルエージェント「きなこ」（Muse）とのチャットの両方で進む。両者の情報共有はこのリポジトリ経由で行う。

## 決定事項の扱い（最重要）

- 決まったことは [DECISIONS.md](DECISIONS.md) に集約する。作業を始める前に DECISIONS.md と、関係する `hardware.md` / `software.md` / `spec/` の現行内容を確認すること。
- 新しく決まったこと・決定の変更があったら、**同じコミットで** DECISIONS.md に追記し、`hardware.md` / `software.md` / `spec/` の該当箇所も更新する。コードだけ・文書だけの片寄せ更新をしない。
- 未決のことを確定したかのように書かない。未決は「未決」と明記する（例：プッシュトゥトークの方式は 2026-12-01 に未決へ戻した）。
- チャットで決まったことは、きなこが「何を push するか」の概要をユーザーに伝えてから、main へ直接 push して反映する（PR は使わない）。Cursor 側で決まったことは Cursor が同じルールで反映する。

## 正本の置き場所

| 内容 | 正本 |
| ---- | ---- |
| 決定ログ | `DECISIONS.md` |
| ハードウェア構成 | `hardware.md` |
| ソフトウェア構成・ビルド | `software.md` |
| 状態遷移モデル等の仕様 | `spec/`（状態遷移は `spec/state-transition-model-v1.md`） |
| 表情アセット | `design/muse-expressions-v4/`（PNG が正本、`src/generated/` は生成物） |
| 固定セリフ | `voice/` と `spec/fixed-voice-lines.md` |

## ビルド

ビルド方法は [software.md](software.md) と `.cursor/skills/muse-build/SKILL.md` に従う。
