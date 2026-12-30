# MOJO-8 Integration & Field-Test Log

最終更新: 2026-12-30

本ドキュメントは、FES における **[MOJO-8](https://github.com/remyroez/mojo-8)** の組み込み構成と、実地試験で得られた検証結果・改善フィードバックを記録する。

---

## 1. 参照バージョン（ピン留め状態）

| 項目 | 値 |
| :--- | :--- |
| **リポジトリ** | `https://github.com/remyroez/mojo-8` |
| **バージョン** | `0.1.0` |
| **ピン留めコミット** | `b9ebb7d089f1415db63aa667a1682beb6be5e78d` |
| **参照元箇所** | `flake.nix`（`inputs.mojo-8.url`）、`CMakeLists.txt`（`FES_MOJO8_GIT_TAG`） |

※ リビジョンを更新する際は、`flake.nix`（+ `flake.lock`）と `CMakeLists.txt` の `FES_MOJO8_GIT_TAG` を必ず同時に揃える。

---

## 2. 依存解決の優先順位

`CMakeLists.txt` は以下の順で `mojo8::mojo8` ターゲットを解決する。

1. **ローカルソースツリー上書き（`FES_MOJO8_SOURCE_DIR`）**
   * `mojo-8` 側のバグ修正や API 追加を手元で即時検証したいときに使用（`add_subdirectory`）。
2. **インストール済み CMake パッケージ（`find_package(mojo8 0.1 CONFIG)`）**
   * Nix Flake の `devShell`（`pkgs.mojo8` オーバーレイ）または `CMAKE_PREFIX_PATH` 経由で自動解決される主軸経路。
3. **CMake `FetchContent` フォールバック（`FES_MOJO8_ALLOW_FETCHCONTENT=ON`）**
   * Nix を使用しない環境（Windows / Emscripten / 素の CMake 環境）で、`FES_MOJO8_GIT_TAG` のピン留めコミットを自動取得する。

---

## 3. 実地試験チェックリスト

### A. パッケージング・ビルド導入
- [x] Nix Flake（`inputs.mojo-8` + `overlays.default`）で `nix develop` が評価・構築できる（2026-12-30 確認済み）
- [x] `nix develop` 内で `find_package(mojo8 0.1 CONFIG)` が追加オプションなしで成功する（2026-12-30 確認済み）
- [x] `debug` / `sanitize`（ASan + UBSan）プリセットで `-Werror` 付きビルド・`ctest` が通る（2026-12-30 確認済み）
- [x] 非 Nix 環境（または `FES_MOJO8_ALLOW_FETCHCONTENT=ON`）で `FetchContent` フォールバックが動作する（2026-12-30 確認済み）
- [x] `-DFES_MOJO8_SOURCE_DIR` によるローカル `mojo-8` 差し替えが動作する（2026-12-30 確認済み）
- [ ] （将来）WebAssembly（Emscripten）および Windows（MSVC）での組み込み検証

### B. ランタイム・API 実用性（開発進行に合わせて検証）
- [ ] **Video PPU**: タイル／ネームテーブル更新頻度、スクロール、スプライト 0 ヒット、`on_scanline` ラスタ効果の扱いやすさ
- [ ] **Audio APU**: BGM ドライバ／効果音優先制御から `mojo8_audio_*` を叩いたときの表現力・タイミング精度・DMC コールバック
- [ ] **State Serialization**: コンソール本体ステートと `mojo8_state_save()` / `mojo8_state_load()` の結合・バージョニング・リワインド性能
- [ ] **エラー処理・境界条件**: 無効パラメータ・コールバック再入・リセット時の挙動の分かりやすさ
- [ ] **C / C++ 相互運用**: ヘッダ警告ゼロ（`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`）、共有／静的リンク差異

---

## 4. フィードバック・課題ログ

実地試験中に発見した MOJO-8 側のバグ・API 改善点・ドキュメント不足・ビルド上の気づきは以下に追記し、`mojo-8` 側へ還元する。

| 日付 | 区分 | 事象・気づき | 影響範囲 | ステータス |
| :--- | :--- | :--- | :--- | :--- |
| 2026-12-30 | 運用 | `mojo-8` にリリース用 Git タグ（例: `v0.1.0`）が未作成のため、現在はコミットハッシュ `b9ebb7d` で固定している | パッケージ参照の可読性 | 記録のみ（必要に応じて `mojo-8` 側でタグ作成を検討） |
