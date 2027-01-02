# FES 監査レポート対応計画（2027-01-02）

対象監査: [`docs/audit-2027-01-02.md`](./audit-2027-01-02.md)（対象コミット `04983d8` / v0.1.0）  
策定日: 2027-01-02  
ステータス: **Phase A・Phase B 完了（Phase A は `origin/main` へ push 済み / Phase B は全検証通過・ローカル `main` 統合済み）**

> **実績（2027-01-02）**:
> * **Phase A（A-1〜A-6）**: 実装・A-2 独立監査・テスト補強・最終検証（`debug` 31/31、`sanitize` 31/31、`.#web` Emscripten ビルド、全追跡ファイル `gitleaks` 0 件）を完了し、`origin/main` へ push 済み（`ee4dfa8` まで）。
> * **Phase B（B-1〜B-4）**: 実装・Claude Opus 独立コードレビュー（合格：高・中 0 件）・全プリセット検証（`debug` 31/31、`sanitize` 31/31、`web` 警告ゼロ、`web-tests` Node.js 15/15 合格）を完了し、ローカル `main` へ統合済み（未 push）。

---

## 1. 精査体制と基本方針

### 1.1 3 エージェント精査体制（重要度・複雑度に応じたモデル配分）

| 担当 | エージェント / モデル（effort） | 精査スコープ |
| :--- | :--- | :--- |
| **リーダー（統括・統合）** | Gemini Neon (`high`) | 全体方針・MOJO-8 実地試験目的との整合・タスク分割・意見統合・最終計画策定 |
| **Codex-1（高難度・重要）** | `codex` / `gpt-6.3-astra` (`high`) | 32-bit 開発モードのステート長オーバーフロー、脅威モデル（スレッド分離・識別キー・読込上限）、`save_bytes` 契約差異、計画全体クロスレビュー |
| **Codex-2（標準）** | `codex` / `gpt-6.3-astra` (`medium`) | GitHub Actions CI と Pages デプロイ分離、Nix Flake・プラットフォーム範囲、テスト網羅性 |
| **Claude-1（高難度・重要）** | `claude` / `claude-opus-5-6` (`high`) | アーキテクチャ論点、SDK／カート API・任意言語表記、内蔵エディタ・ホスト体験・サンプルゲーム、計画全体クロスレビュー |
| **Claude-2（軽量・定型）** | `claude` / `claude-haiku-5-5` (`low`) | ドキュメント間の進捗ラベル・構成図の矛盾棚卸し、カート作者向け最小ガイド構成案 |

### 1.2 現開発段階（v0.1.0）における基本方針

FES は「遊べる・作れる NES 風ファンタジーコンソール」かつ「MOJO-8 の実地試験プロジェクト」として立ち上げた直後の v0.1.0 である。Grok の監査は「不特定の第三者へ配布する完成品」基準の指摘を含むため、以下の基準で現実的にトリアージする：

* **今すぐ対応（Phase A）**: 継続的な品質の土台（CI）、実際の安全性バグ、読者や開発者を誤誘導する明確な仕様／ドキュメント矛盾、最小コストで効果が大きいオンボーディング導線に絞る。
* **次段階の DX 改善（Phase B）**: 必須ではないが開発体験を一段上げる小規模改善（開発の余力・要望に応じて実施）。
* **将来対応（Later）**: 配布フェーズや次マイルストーン以降で検討すべき大改修（スレッド分離、キー分離＋削除/移行 UI、多画面マップ、他言語実証、Windows/非 Nix 対応、E2E/ファジング等）。
* **対応不要（Won't Fix / By Design）**: NES 準拠や FES の設計思想上意図的に採用しないもの、および実コード精査により誤認と判明した項目。

---

## 2. 監査レポートに対する事実確認・訂正事項

3 者による実コード照合の結果、監査レポートの指摘は大半が正確であった一方、以下の 7 点については実コード・仕様との差異が確認された。

1. **ステートスロットの他カートからの読み取り（Codex-1 確認）**: 監査は「同じ `id` を書いた別カートが SRAM とステートスロットを読み書きできる」としたが、実際は `core/src/state.c` がステート復元時に Cart SHA-256 全体を照合して別バイナリを拒否するため、**別カートによるステート読み取りは成立しない**（同一キーのファイル上書き競合のみ発生）。一方、**SRAM の共有・読み書きは事実**。
2. **ブラウザでの 4 GiB 確保と 32-bit ステート折り返し（Codex-1 確認）**: `core/src/state.c` / `vm_wamr.c` / `core/wamr/fes_wamr_shim.c` / `hash.c` の加算未検査は**事実であり修正すべきバグ**。ただし手元の `build/web/hosts/web/fes.wasm` 自体の線形メモリ最大は 32,768 pages（2 GiB）のため、ブラウザで 4 GiB 確保は到達不能。32-bit 開発モード一般の防御チェックとして修正する。
3. **`fes_spr_draw` の左端クリップ（Claude-1 確認）**: 監査は「左から滑り込ませられない」としたが、`FES_MASK_CLIP_SPRITES_LEFT` 併用により左 8 px が隠れるため滑らかな出現が可能（`super_fes_bros` で実証済み、NES 準拠仕様として `docs/mojo8-integration.md` で決定済み）。上端のみ NES 流の割り切り。
4. **2 つの `fes.h` の取り違えリスク（Claude-1 確認）**: ホストは `<fes/fes.h>`、カートは `<fes.h>` であり、`core/include/` 直下に `fes.h` は存在しないため、パス指定ミス時は取り違えではなくコンパイルエラーになる。
5. **`README.md` の「任意言語」表記（Claude-1・Claude-2 確認）**: `README.md` には「任意言語」の文言はなく、該当するのは `docs/spec.md` §1・§3.1、`docs/concept.md`、`docs/architecture.md` の図。
6. **`hosts/libretro` の実行スレッド（Codex-1 確認）**: `hosts/libretro/libretro_fes.c` は呼出元同期であり、UI スレッドと同一かはフロントエンド（RetroArch）側依存で断定不可。
7. **ローカルの古い失敗ログ（Codex-2 確認）**: `LastTestsFailed.log` の失敗記録は後続の 2026-12-31 06:45 の全 30 件成功ログより古く、現行障害の根拠ではない。

また、監査レポートに記載のなかった追加発見として以下を確認した：
* `docs/concept.md` §5 と `docs/architecture.md` §6 でマイルストーン番号（M0〜M4 vs M1〜M5）の意味が食い違っている（Claude-2）。
* `sdk/c/fes.h` の先頭コマンド例の `clang` は、Nix devShell ではホスト用を指す（wasm 用は `FES_WASM_CLANG` / `FES_WASM_LD` 環境変数渡し）（Claude-1）。
* `docs/spec.md` は AssemblyScript / TinyGo まで列挙しているが、C 以外の検証記録がなく、`sdk/c/fes.h` 冒頭の「C++ 対応」も未検証（`fes_add_cart` は `-std=c11` 固定）。また `fes-pack` に `fes.meta` 後付け機能もない（Claude-1）。

---

## 3. 3 者意見の統合と全項目トリアージ

### 3.1 Phase A：今対応する項目（最優先・最小高効果セット）

| ID | 領域 | 対応項目 | 根拠・3 者合意内容 | 規模 |
| :--- | :--- | :--- | :--- | :---: |
| **A-1** | CI・品質基盤 | **GitHub Actions `ci.yml` 新設**（Ubuntu x86_64 単一ジョブ・`nix develop` で `debug` と `sanitize` の `ctest --no-tests=error`、`ctest -N` で `fes_cart_nes_suite` 登録確認、`gitleaks` 作業ツリー軽量チェック） | コアの正しさと Pages ビルドを分離。素の Ubuntu は `SDL3 CONFIG REQUIRED` の追加整備が重いため Nix ベースが最短・再現性最高。**決定（Q3）**: まず独立 `ci.yml` で開始し、安定確認後に Pages デプロイの前提条件化を検討する。※Linux CI の `sanitize` では macOS で既定無効の LeakSanitizer が働くため、初回に既存リークが出た場合は無効化せず原因確認する。 | M |
| **A-2** | コア安全性 | **32-bit 開発モードのステート長オーバーフロー修正** | `core/wamr/fes_wamr_shim.c`（312–318）の補助長計測から `core/src/vm_wamr.c` / `core/src/state.c` / `core/src/hash.c` まで `uint64_t` で統一計測し、`u32` 制約（補助長）と `SIZE_MAX`（総長）を分けて検証する。表現不能時は `fes_state_size` が 0、`fes_state_save` が書込前に `FES_ERR_LIMIT` を返す。`core/include/fes/state.h` に契約を明記し、`Session` 側も 0 判定と `kPictureBytes` 加算を確認。**64-bit CI でも空振りしないよう**、合計計算を上限値引数の純粋関数に分け、`UINT32_MAX` 等の合成境界値テストで検証する（4 GiB 実確保不要）。 | S〜M |
| **A-3** | 信頼モデル・安全ガード | **信頼モデルの明文化・開発モード常時表示・デスクトップ通常読込上限 256 MiB 統一** | (1) **決定（Q1）**: `docs/spec.md` §3.4、`README.md`、Web 画面に「現行の SDL3 / Web ホストは UI 非分離、libretro は呼出元同期であり、v0.1 は信頼済みカートリッジ前提（境界検査でサンドボックス保護を行うが、悪意あるカートはフレーム実行で長時間応答を止め得る）」を明記。(2) 開発モードの常時表示をメニューバーへ追加（稼働中カートが開発モードか／次回ロード設定かを区別）。(3) **決定（Q2）**: デスクトップ通常モードの読込上限を Web と同じ **256 MiB** へ統一（開発モードは無制限維持）。`docs/spec.md` §3.4、`docs/architecture.md` §4.1、`tests/hosts/test_session.cpp`（`test_large_files`）を同期更新する。 | S |
| **A-4** | セーブ／ステート契約 | **`save_bytes` ヘッダ／仕様の整合化**＋**識別キー仕様の注記** | (1) `core/src/save.c` と `tests/core/test_save.c` の実装を正とし、`core/include/fes/console.h` と `docs/spec.md` §§5.2, 6.2 を「非空の持込 SRAM がない場合、`save_bytes` は希望値として扱われ、拒否・上限超過時は論理長 0 で起動する」旨に修正。(2) **決定（Q2）**: 識別キーは v0.1（信頼済みカート前提）では現行の `fes.meta.id` 優先を維持し、`spec.md` §5.2 へトレードオフ（同一 `id` の SRAM 共有・ステートスロット上書き競合、ただし別 WASM のステート復元は SHA-256 照合で拒否）を明記。ステート／SRAM の SHA-256 分離は将来対応へ送る。 | S |
| **A-5** | ドキュメント整合 | **進捗表記・構成図・対応言語・設計非対象表記の全面同期** | `docs/concept.md`（M0 現在表記とマイルストーン番号の整理）、`docs/spec.md` / `docs/architecture.md`（M1 ベースライン見出し・M2〜M5 マイルストーン表、`libretro_fes.c` 修正、`tests/hosts/` 追記、`mojo8_smoke.c` M0 表記整理、マップのエンティティ／当たり判定・カメラ非保持の一言明記、`CHR / スプライトエディタ` のメタスプライト非対応注記）、`AGENTS.md`（`（作成後）` 削除）、`README.md`（文書一覧で `AGENTS.md` を開発者向け末尾へ移動）、および対応言語表記（「公式サポート SDK は C11、C++ および他言語は WASM ABI 上可能だが未検証」）の統一。 | S |
| **A-6** | カート作者 DX | **`sdk/c/fes.h` 修正＋最小カート `hello`＋1 枚ガイド新設** | (1) `sdk/c/fes.h` 先頭コメントを `-I sdk/c`、`FES_IMPLEMENT_MEM`、`FES_WASM_CLANG` 等を含む実際に動く例へ修正。「C++ 対応」は未検証と整合させ、`fes_spr_draw` に左端クリップ（`FES_MASK_CLIP_SPRITES_LEFT`）の説明を追記。(2) `docs/cart-quickstart.md` を新設し、最小カート作成 → ビルド → 起動 → `Reload` → `fes.meta.id` 設定 → エディタ素材（編集元 JSON／組込バイナリ）の `embed` までを 1 枚で案内。(3) 最小サンプル `examples/carts/hello` を既存 `examples`・wasm32 有効時のみビルドするよう `CMakeLists.txt` へ登録し、ロードして数フレーム進めるスモークテストを付けて陳腐化を防ぐ。 | S〜M |

### 3.2 Phase B：次段階の DX 改善（Phase A 後、余力・需要に応じて実施）

| ID | 領域 | 項目 | 概要・方針 | 規模 |
| :--- | :--- | :--- | :--- | :---: |
| **B-1** | ホスト DX | `File > Reload` ショートカット＆任意 `--watch` | デスクトップ版で外部エディタ開発の回転率を上げる。状態引き継ぎは行わずクリーンリロード。 | S〜M |
| **B-2** | SDK | ネームテーブル矩形転送の `static inline` ヘルパー | ABI を変えず `sdk/c/fes.h` に範囲事前検査付きヘルパーを追加。ホスト関数化は実測ボトルネック時のみ。 | S |
| **B-3** | Web UX | 狭幅端末での操作環境案内 | **決定（Q4）**: 画面幅 700px 以下で操作説明が消える問題に対し、Phase B で「キーボード／ゲームパッド推奨」を表示する（S）。仮想タッチボタン実装は将来対応。 | S |
| **B-4** | Web テスト | Node.js Web コアテストの運用整備 & IndexedDB 手動確認手順 | `.#web` で通常の `build/web` とは別ビルドディレクトリ（例：`build/web-tests`）に `-DFES_BUILD_TESTS=ON -DFES_BUILD_WEB_HOST=OFF` で構成・`ctest --no-tests=error` する手順／任意 CI を整備。IndexedDB はまず手動チェックリスト化。 | S |

### 3.3 将来対応（Later — 現段階では手を付けない）

* **Web 版の仮想タッチ操作**: スマートフォン向け操作は将来対応（Phase B の B-3 では狭幅画面への案内表示のみ）。
* **スレッド／Web Worker／プロセス分離**: 未知カートの正式サポート段階まで見送り（WAMR 中断機構・デバッガ同期参照・同期 SRAM ダイアログ・Web COOP/COEP 制約など大規模設計変更が必要）。根本対策として WAMR 上流への一括命令コスト課金提案は将来検討。
* **未知カート向けセーブ／ステート分離＋削除・移行 UI**: 未知カート正式対応時に、SRAM・ステート双方の SHA-256 分離、別ビルド上書き警告、孤立データ削除 UI、明示的セーブ移行を一体で設計する。
* **エディタ拡張**: 多画面マップ（FMAP v2）→ 16×16（2×2 タイル）CHR 編集・範囲コピー → メタスプライト形式の順で段階拡張。エディタワークスペースの自動退避も将来検討。
* **他言語（Rust / Zig）最小実証カート**: CI 安定後の次マイルストーンで 1 本だけ追加し ABI の言語非依存を実証（全 API バインディングは作らない）。必要に応じて `fes-pack` の `fes.meta` 後付け機能を検討。
* **マルチプラットフォーム・配布基盤**: Windows (MSVC) 検証、Intel Mac (`x86_64-darwin`)、非 Nix Emscripten 検証、`flake.nix` の `checks` 化、リリースバイナリ／タグ自動化（外部配布開始時期が決まってから）。
* **高度な検証基盤**: Web IndexedDB 自動 E2E テスト、専用ファザー（libFuzzer 等）、`core/src/internal.h` のモジュール分割（次の大型機能追加時）。

### 3.4 対応不要（Won't Fix / By Design）

* **コードエディタ内蔵・ブラウザ版エディタ**: `docs/spec.md` §§7–8 の設計方針通り対象外。
* **マップエディタのエンティティ・当たり判定、カメラ抽象**: ゲーム固有の責務でありコンソール／フォーマット側は持たない（A-5 でドキュメントに明記）。
* **`fes.h` のリネーム**: `<fes/fes.h>` と `<fes.h>` で実害なく、改名コストのみ大きい。
* **WAMR 単一ランタイムの排他ロック化**: 現行ホストは単一コンソール・単一スレッド。複数同時埋め込み需要が出るまで不要。
* **`fes_set_dev_mode` の即時切替化**: 仕様・テスト固定済み（次回ロード適用で安全）。
* **`fes_spr_draw` の画面外挙動変更**: NES 準拠で決定済み（コメント補足のみ A-6 で実施）。
* **BGM バイナリへの編集メタ（`name`, `frames_per_row`）追加**: 編集元は JSON が仕様通り。
* **`save_bytes` 過大希望時のエラー化**: 既存実装・テスト通り論理長 0 で起動する仕様を維持（文書のみ A-4 で整合）。
* **Super FES Bros. の大幅拡張**: 最小 3 面サンプルの要件を満たしている。
* **WAMR の UBSan 有効化 / Nix 経由 MOJO-8 の常時サニタイザ計装 / 古いローカル失敗ログ**: `docs/architecture.md` に理由記載済み（MOJO-8 は更新時にローカルソースビルドで補完）。

---

## 4. Phase A 実装時の作業分割・モデル配分案（承認後に着手）

ユーザー承認後、以下の順序と役割・モデル配分で進める（競合する作業は `--worktree new-child` で分離）。

| 順 | タスク | 担当エージェント | モデル / effort | 備考 |
| :---: | :--- | :--- | :--- | :--- |
| 1 | **A-1**: `.github/workflows/ci.yml` 新設（独立実行） | Codex（実装・構成確認） | `gpt-6.3-astra` (`medium`) | 先頭で CI 基盤を立て、後続変更をすべて CI 上で検証。Linux `sanitize` の LeakSanitizer 初回挙動に留意し、報告時は無効化せず原因確認する（Pages ゲート化は安定後に検討） |
| 2 | **A-2**: 32-bit 開発モードのステート長オーバーフロー修正＋合成境界値テスト | Claude（実装）→ Codex（監査・テスト検証） | Claude `claude-opus-5-6` (`high`) / Codex `gpt-6.3-astra` (`high`) | コア安全性・ステート整合（高難度）。`fes_wamr_shim.c`〜`state.c`・`Session` まで一貫検証 |
| 3 | **A-3(2)(3)**: 開発モード常時表示（稼働中／次回設定を区別）＋デスクトップ通常 256 MiB 上限＆`test_session.cpp` 更新 | Claude（実装）→ Codex（テスト検証） | Claude `claude-sonnet-5-6` (`medium`) / Codex `gpt-6.3-astra` (`medium`) | ホスト UI・セッション（標準） |
| 4 | **A-6**: `sdk/c/fes.h` 修正＋最小カート `examples/carts/hello`（ビルド＋起動スモークテスト）＋`docs/cart-quickstart.md` | Claude（実装・執筆） | `claude-sonnet-5-6` (`medium`) | SDK・サンプル・ガイド（標準） |
| 5 | **A-3(1) / A-4**: API 契約・信頼モデル・安全性の仕様反映（`spec.md` §§3.4, 5.2, 6.2、`console.h`、`state.h`、`README.md`、Web 案内文） | Claude（編集）→ Codex（契約整合チェック） | Claude `claude-sonnet-5-6` (`medium`) / Codex `gpt-6.3-astra` (`medium`) | 契約・安全性に関わる文書のため中位モデルで厳密対応 |
| 6 | **A-5**: 進捗表記・構成図・対応言語・設計非対象表記の定型同期（`concept.md`, `architecture.md`, `AGENTS.md`, `README.md` 等） | Claude（編集）＋ Gemini（最終確認） | Claude `claude-haiku-5-5` (`low`) | 定型ドキュメント同期（軽量） |
| 7 | **最終検証**: `debug` + `sanitize` ビルド・`ctest`・Web ビルド確認・`gitleaks`・差分監査 | Codex（独立検証）＋ Gemini（最終確認） | Codex `gpt-6.3-astra` (`medium`) | 全変更統合後の最終ゲート |

---

## 5. ユーザー方針決定結果（2027-01-02 確定）

| 項目 | 決定事項 |
| :--- | :--- |
| **Q1（v0.1 公開方針）** | 現行ホストは UI 非分離（libretro は呼出元同期）・信頼済みカートリッジ前提、公式サポート言語は C11 のみ（C++・他言語は ABI 上可能だが未検証）として仕様・README に明文化する。 |
| **Q2（識別キー & 読込上限）** | 識別キーは現行（`fes.meta.id` 優先）を維持して仕様へトレードオフを明記。デスクトップ通常モードの読込上限は Web と同じ **256 MiB** に統一する（開発モードは無制限維持）。 |
| **Q3（CI と Pages デプロイ）** | まず独立した `ci.yml` で開始し、Linux CI（LeakSanitizer 含む）の安定確認後に Pages デプロイの前提条件化を検討する。 |
| **Q4（Web デモのタッチ操作）** | 当面は Phase B で狭幅画面へ「キーボード／ゲームパッド推奨」の案内を表示するのみとし、仮想タッチ操作は将来対応へ回す。 |

---

## 6. 3 者クロスレビュー結果（最終確認）

計画初版に対して Codex・Claude・Gemini の 3 者でクロスレビューを実施し、すべての指摘を反映して最終合意した。

| エージェント | モデル（effort） | 初版判定 | 主な反映内容 |
| :--- | :--- | :--- | :--- |
| **Codex** | `gpt-6.3-astra` (`high`) | 条件付き承認 → **反映完了** | ① ステートキー変更時の既存スロット不可視化指摘を反映（Phase A から外し将来対応へ）、② `save_bytes` 0 開始を「非空の持込 SRAM がない場合」へ限定、③ `fes_wamr_shim.c` からの補助長 `u32` と総長 `SIZE_MAX` の分離検証、④ `libretro` 呼出元同期表記と開発モード表示（稼働中／次回設定の区別）、⑤ 最終検証に Web ビルド確認・B-4 の別ビルドディレクトリ追記 |
| **Claude** | `claude-opus-5-6` (`high`) | 条件付き承認 → **反映完了** | ① ステートキー分離がブラウザ IndexedDB の全読込へ孤立ステートを蓄積させる問題を指摘→Phase A から除外、② A-2 の 64-bit CI 空振り防止（上限値引数の純粋関数＋合成境界値テスト）、③ A-1 (CI) を順序 1 へ繰り上げ＋Linux LeakSanitizer 留意事項追記、④ A-3(1) 担当漏れ補完＆契約・安全性文書を `claude-sonnet-5-6` (`medium`) へ昇格、⑤ `sdk/c/fes.h` C++ 未検証の整合・`hello` の起動スモークテスト・§3.4 非保持明記の A-5 組込・Q1〜Q4 の焦点化 |
| **Gemini（リーダー）** | Gemini Neon (`high`) | **最終承認** | 3 者の技術的指摘・コスト対効果・v0.1.0 の開発段階バランス（「詰めすぎない」原則）に矛盾がないことを確認し、本計画を最終版として確定 |
