# FES (Fantasy Entertainment System) — Agent Instructions

このリポジトリは、8-bit 映像・音声ライブラリ **[MOJO-8](https://github.com/remyroez/mojo-8)** を用いて構築する NES 風ファンタジーコンソール **FES (Fantasy Entertainment System)** の開発プロジェクトです。
MOJO-8 を外部ライブラリとして実プロジェクトで活用し、API 設計・パッケージング・実用性を検証する実地試験も兼ねています。

## 会話開始時の必須ルール

1. まず以下のドキュメントを読み、現在のコンセプト・MOJO-8 連携方針・確定仕様を把握してから作業すること：
   * `docs/concept.md` — 初期コンセプト・方針・Phase 1 検討論点
   * `docs/mojo8-integration.md` — MOJO-8 の参照リビジョン・組み込み経路・実地試験ログ
   * `docs/spec.md`（作成後）— 確定仕様書
   * `docs/architecture.md`（作成後）— アーキテクチャ・モジュール境界設計
2. ドキュメントより実際のコード・ビルド・テスト実行結果を正（Authoritative）として扱い、推測で断定しないこと。

---

## Orca オーケストレーション体制（役割分担）

本プロジェクトは **Orca のオーケストレーション機能** を用いて、以下の 3 エージェント体制で進行する。

| 役割 | 担当エージェント | Orca `--agent` ID | 主な責務 |
| :--- | :--- | :--- | :--- |
| **リーダー（Coordinator）** | **Gemini Neon** | `antigravity` | ユーザーとの仕様調整、設計ドキュメント管理、タスク分割、Orca ワーカーへのディスパッチ・進行管理、成果物の統合・最終確認、MOJO-8 側への改善フィードバック整理 |
| **メイン実装** | **Claude Code** | `claude` | コンソールコア・実行モデル・MOJO-8 統合・SDL3 ホスト等の主要機能実装、設計に沿ったリファクタリング |
| **補助実装・テスト・監査** | **Codex** | `codex` | 単体／結合テスト・エッジケース検証・ベンチマーク作成、独立コードレビューおよび監査（メモリ安全性・境界条件・UB/警告・決定論性チェック）、補助モジュールやツール・プリセット実装 |

### オーケストレーション運用ルール

* リーダーはタスクを割り当てる際、必ず `orchestration` スキルのガイドに従い `orca orchestration` コマンドでワーカーを起動・連携する。
* 複数ワーカーが同時にファイルを編集する場合は `--worktree new-child` 等で Git worktree を分離し、編集競合を防ぐ。
* 実装後のテスト強化・コードレビュー・監査を Codex に依頼する場合は、独立した視点で検証できるよう対象範囲と確認観点（仕様整合、メモリ安全性、境界条件、ASan/UBSan、MOJO-8 制約遵守など）を明示する。
* ディスパッチされたワーカーは、指定されたスコープと確定仕様を厳守し、完了時は変更ファイル・検証コマンドの結果・残課題（および MOJO-8 側への気づきがあればその内容）を簡潔に報告する。
* **作業の重要度・複雑度に応じたモデル／effort 切替基準**（`--model` と `--effort` を都度指定する。ミスや手戻りが多い場合は上位モデル・高 effort へ引き上げる）：
  * **高難度・重要**（コアアーキテクチャ、実行ランタイム／VM、セーブステート整合性、厳密なセキュリティ／メモリ監査・独立レビュー）：
    * Claude: `claude-opus-5-6`（effort: `high`）
    * Codex: `gpt-6.3-astra`（effort: `high`）
  * **標準実装・通常検証**（SDL3 ホスト、入力・オーディオ連携、一般的な機能実装、単体・結合テスト作成）：
    * Claude: `claude-sonnet-5-6`（effort: `medium`）
    * Codex: `gpt-6.3-astra`（effort: `medium`）
  * **軽量・定型**（設定・ビルド補助、小規模修正、プリセットやサンプルデータ追加、軽微な確認）：
    * Claude: `claude-haiku-5-5`（effort: `low`）
    * Codex: `gpt-6.2-sol`（effort: `low`）

---

## MOJO-8 実地試験ルール

1. **ライブラリ境界を守る（`fes` 側へフォーク・直パッチしない）**
   * MOJO-8 は原則として外部依存（Nix Flake `find_package(mojo8)` または CMake `FetchContent`）として消費する。
   * ライブラリ側の不具合・API 不足・パッケージング上の課題を発見した場合は、`fes` 側で場当たり的な回避策を隠し持たず、**`docs/mojo8-integration.md` のフィードバックログに記録**したうえで、ユーザー確認のもと `mojo-8` リポジトリ側で修正し、`fes` の参照リビジョンを更新する。
   * 修正確認の高速化には `-DFES_MOJO8_SOURCE_DIR=/Volumes/Workspace/repos/github.com/remyroez/mojo-8` を一時利用してよい（コミット時は外部参照のピン留め状態へ戻す）。
2. **ハードウェア制約への準拠**
   * 映像・音声は MOJO-8 の PPU/APU パイプライン経由で出力し、パレット・スプライト上限・属性粒度などの NES 風制約をバイパスしない（デバッグ用オーバーレイ等のホスト UI は明確に分離する）。

---

## 技術・環境・セキュリティルール

1. **ツールチェーンの隔離（Nix Flakes + direnv）**
   * C/C++ コンパイラ・CMake・Ninja・MOJO-8・SDL3 等の依存は `flake.nix` + `.envrc`（`direnv` / `nix develop`）で管理する。ホストの Homebrew に開発ライブラリを直入れしない。
2. **ビルド・テスト・サニタイザ規律**
   * 変更後は原則 `debug` および `sanitize`（ASan + UBSan）プリセットで `-Werror` 付きビルドと `ctest` を通すこと。
3. **仕様とドキュメントの同期**
   * 仕様確定・重要な設計変更・MOJO-8 参照更新を行ったら、同じ作業の区切りで `docs/` 配下を最新化する。
4. **セキュリティ・Git 運用**
   * 機密情報（API キー、トークン、個人情報など）をコミット・出力しない。必要に応じて `gitleaks` で確認する。
   * リモート操作（`git push` や公開設定変更など）はユーザーの指示・確認のもとで行う。
5. **コミュニケーション**
   * 日本語で簡潔・実践的に回答する。

---

## よく使うコマンド

```bash
# Nix devShell 内で構成・ビルド・テスト
cmake --preset debug
cmake --build --preset debug
ctest --preset debug

# ASan + UBSan チェック
cmake --preset sanitize
cmake --build --preset sanitize
ctest --preset sanitize

# ローカル mojo-8 ツリーを使った即時検証
cmake -B build/local-mojo8 -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DFES_WARNINGS_AS_ERRORS=ON \
  -DFES_MOJO8_SOURCE_DIR=/Volumes/Workspace/repos/github.com/remyroez/mojo-8
cmake --build build/local-mojo8
ctest --test-dir build/local-mojo8 --output-on-failure
```
