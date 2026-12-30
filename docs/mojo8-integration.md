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
- [x] **Video PPU**（2026-12-30、`tests/core/test_video.c` で独立実装の参照レンダラと全画素一致）: タイル／ネームテーブル更新頻度、スクロール、スプライト 0 ヒット、`on_scanline` ラスタ効果の扱いやすさ
- [x] **Audio APU**（2026-12-30、`tests/core/test_audio.c`）: BGM ドライバ／効果音優先制御から `mojo8_audio_*` を叩いたときの表現力・タイミング精度・DMC コールバック
- [x] **State Serialization**（2026-12-30、`tests/core/test_state.c`。バージョン更新時の互換は未検証）: コンソール本体ステートと `mojo8_state_save()` / `mojo8_state_load()` の結合・バージョニング・リワインド性能
- [x] **エラー処理・境界条件**（2026-12-30、破損・改竄ステートの拒否を含む）: 無効パラメータ・コールバック再入・リセット時の挙動の分かりやすさ
- [ ] **C / C++ 相互運用**: ヘッダ警告ゼロ（`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`）、共有／静的リンク差異

---

## 4. フィードバック・課題ログ

実地試験中に発見した MOJO-8 側のバグ・API 改善点・ドキュメント不足・ビルド上の気づきは以下に追記し、`mojo-8` 側へ還元する。

| 日付 | 区分 | 事象・気づき | 影響範囲 | ステータス |
| :--- | :--- | :--- | :--- | :--- |
| 2026-12-30 | 運用 | `mojo-8` にリリース用 Git タグ（例: `v0.1.0`）が未作成のため、現在はコミットハッシュ `b9ebb7d` で固定している | パッケージ参照の可読性 | 記録のみ（必要に応じて `mojo-8` 側でタグ作成を検討） |
| 2026-12-30 | API 提案 | `mojo8_video_*` / `mojo8_audio_*` に VRAM（パターン・ネームテーブル・属性・パレット・OAM・スクロール）や APU チャンネル内部状態（エンベロープ残量・長さカウンタ・周波数等）を読み出す getter API が存在しない。デバッガ実装のため FES 側でシャドー状態を保持するが、APU 自律更新値の可視化には MOJO-8 側インスペクション API があると望ましい | PPU / APU デバッグインスペクタ | 記録済み（M2〜M3 の実装検証後に `mojo-8` へ提案予定） |
| 2026-12-30 | API 検討 | CHR バンク切替（1 KiB / 2 KiB / 4 KiB サブバンク）専用 API がなく、`MOJO8_SPRITE_MODE_8X16` は `tile_index & 1` でテーブル 0/1 固定仕様。FES 側では 2 テーブル構成を維持し、バンク切替時に `mojo8_video_set_pattern_tile()` で同期する。ラスタ中バンク切替の負荷が高い場合、`mojo-8` 側へバルク転送または CHR バンキング API を要望予定 | CHR バンク切替・ラスタ効果性能 | 記録済み（M2 実装で性能測定のうえ判断） |
| 2026-12-30 | 計測 | 上記 CHR 切替の実測（Release、Apple Silicon）: 1 KiB スロットの同期（`mojo8_video_set_pattern_tile()` × 64）は約 2.4 µs。毎ライン 1 スロットで +0.6 ms/フレーム、毎ライン全 8 スロットでも +4.6 ms/フレームで、60 Hz には収まる | CHR バンク切替・ラスタ効果性能 | 現状で許容。バルク転送 API は「あれば望ましい」程度 |
| 2026-12-30 | 仕様確認 | `mojo8_sprite_t` の `x` / `y` が `uint16_t` のため、`sprite_offset = (0, 0)` では左端・上端の負座標クリップを表現できない。FES では NES 忠実度を優先し現行仕様を維持、ゲーム側で左端 8px クリップ（`clip_bg_left` / `clip_sprites_left`）や上端の BG 優先度・オーバースキャン割り切り等の NES 流回避策を使う方針に決定 | スプライト表示（MOJO-8 への変更要望不要） | 解決済み（NES 準拠で維持） |
| 2026-12-30 | ドキュメント | `on_dmc_finish` は `irq_enabled` を指定した再生でのみ発火する。`audio.h` に記載はあるが、コールバック名からは読み取りにくく、FES の仕様書とテストで一度取り違えた | DMC 完了コールバック | FES 側の仕様に明記。`on_dmc_irq` のような名称か、設定項目側コメントでの補足を提案予定 |
| 2026-12-30 | 良好 | `mojo8_state_load()` がアトミックで末尾の余剰を許容し、コールバック中の再入を一律に拒否するため、FES の 2 フェーズ復元へそのまま組み込めた。ASan / UBSan でも指摘なし | ステート統合 | 記録のみ |
| 2026-12-30 | 良好 | 効果音・音楽エディタの試聴（`fes_sound_preview_t`）は、音声しか使わない `mojo8_context_t` をコンソールとは別に作って鳴らす。複数コンテキストは互いに独立し、同じ操作列から同じ PCM が得られることをテストで確認した。1 フレームの生成は約 12 µs（Debug、Apple Silicon）。映像側の領域も確保されるが、実用上の問題はない | サウンド試聴 | 記録のみ |
