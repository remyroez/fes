# MOJO-8 Integration & Field-Test Log

最終更新: 2026-12-31

本ドキュメントは、FES における **[MOJO-8](https://github.com/remyroez/mojo-8)** の組み込み構成と、実地試験で得られた検証結果・改善フィードバックを記録する。

---

## 1. 参照バージョン（ピン留め状態）

| 項目 | 値 |
| :--- | :--- |
| **リポジトリ** | `https://github.com/remyroez/mojo-8` |
| **バージョン** | `0.1.1`（タグ `v0.1.1`） |
| **ピン留めコミット** | `d949cc35a89b3713cd6d12e01e3f5900dfec8b75`（`flake.lock` が記録。`v0.1.1` が指すコミット） |
| **参照元箇所** | `flake.nix`（`inputs.mojo-8.url`）、`CMakeLists.txt`（`FES_MOJO8_GIT_TAG`） |

※ リビジョンを更新する際は、`flake.nix`（+ `flake.lock`）と `CMakeLists.txt` の `FES_MOJO8_GIT_TAG` を必ず同時に揃える。新しい API が必要になったときは、`CMakeLists.txt` の `find_package(mojo8 <版>)` と `tests/mojo8_smoke.c` の `version_is_supported()` が持つ最低バージョン（現在はどちらも 0.1.1）も揃えて上げる。スモークテストは最低バージョン以上なら通るので、`FES_MOJO8_SOURCE_DIR` で次の版を試すときに変更は要らない。

※ `FES_MOJO8_GIT_TAG` はキャッシュ変数なので、`FetchContent` を使う既存のビルドディレクトリ（`build/web` など）には古い値が残り、更新が反映されない。更新後は一度 `cmake --preset web -U FES_MOJO8_GIT_TAG` で構成し直す。

---

## 2. 依存解決の優先順位

`CMakeLists.txt` は以下の順で `mojo8::mojo8` ターゲットを解決する。

1. **ローカルソースツリー上書き（`FES_MOJO8_SOURCE_DIR`）**
   * `mojo-8` 側のバグ修正や API 追加を手元で即時検証したいときに使用（`add_subdirectory`）。
2. **インストール済み CMake パッケージ（`find_package(mojo8 0.1.1 CONFIG)`）**
   * Nix Flake の `devShell`（`pkgs.mojo8` オーバーレイ）または `CMAKE_PREFIX_PATH` 経由で自動解決される主軸経路。
3. **CMake `FetchContent` フォールバック（`FES_MOJO8_ALLOW_FETCHCONTENT=ON`）**
   * Nix を使用しない環境（Windows / Emscripten / 素の CMake 環境）で、`FES_MOJO8_GIT_TAG` のタグを自動取得する。

---

## 3. 実地試験チェックリスト

### A. パッケージング・ビルド導入
- [x] Nix Flake（`inputs.mojo-8` + `overlays.default`）で `nix develop` が評価・構築できる（2026-12-30 確認済み）
- [x] `nix develop` 内で `find_package(mojo8 0.1 CONFIG)` が追加オプションなしで成功する（2026-12-30 確認済み）
- [x] `debug` / `sanitize`（ASan + UBSan）プリセットで `-Werror` 付きビルド・`ctest` が通る（2026-12-30 確認済み）
- [x] 非 Nix 環境（または `FES_MOJO8_ALLOW_FETCHCONTENT=ON`）で `FetchContent` フォールバックが動作する（2026-12-30 確認済み）
- [x] `-DFES_MOJO8_SOURCE_DIR` によるローカル `mojo-8` 差し替えが動作する（2026-12-30 確認済み）
- [x] WebAssembly（Emscripten 6.0.9）での組み込み検証（2026-12-31 確認済み。`FetchContent` で取得し、変更なしで警告ゼロ。詳細は §4）
- [ ] （将来）Windows（MSVC）での組み込み検証

### B. ランタイム・API 実用性（開発進行に合わせて検証）
- [x] **Video PPU**（2026-12-30、`tests/core/test_video.c` で独立実装の参照レンダラと全画素一致）: タイル／ネームテーブル更新頻度、スクロール、スプライト 0 ヒット、`on_scanline` ラスタ効果の扱いやすさ
- [x] **Audio APU**（2026-12-30、`tests/core/test_audio.c`）: BGM ドライバ／効果音優先制御から `mojo8_audio_*` を叩いたときの表現力・タイミング精度・DMC コールバック
- [x] **State Serialization**（2026-12-30、`tests/core/test_state.c`。2026-12-31 に v0.1.1 で再確認）: コンソール本体ステートと `mojo8_state_save()` / `mojo8_state_load()` の結合・バージョニング・リワインド性能
- [x] **エラー処理・境界条件**（2026-12-30、破損・改竄ステートの拒否を含む）: 無効パラメータ・コールバック再入・リセット時の挙動の分かりやすさ
- [x] **C / C++ 相互運用**（2026-12-31、C11 `libfes` 静的リンク・C++20 ホスト経由・`fes_libretro` 共有ライブラリリンクで `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` 警告ゼロ。なおホストからは MOJO-8 ヘッダを直接 include せず C11 `libfes` 境界を維持）

---

## 4. フィードバック・課題ログ

実地試験中に発見した MOJO-8 側のバグ・API 改善点・ドキュメント不足・ビルド上の気づきは以下に追記し、`mojo-8` 側へ還元する。

| 日付 | 区分 | 事象・気づき | 影響範囲 | ステータス |
| :--- | :--- | :--- | :--- | :--- |
| 2026-12-30 | 運用 | 初期導入時はコミットハッシュ `b9ebb7d` で固定していたが、`mojo-8` 側で `v0.1.0` タグ作成済みであることを 2026-12-31 に確認 | パッケージ参照の可読性 | 解決済み（次回参照更新時にタグ指定へ切替可） |
| 2026-12-30 | API 提案 | `mojo8_video_*` / `mojo8_audio_*` に VRAM（パターン・ネームテーブル・属性・パレット・OAM・スクロール）や APU チャンネル内部状態（エンベロープ残量・長さカウンタ・周波数等）を読み出す getter API が存在しない。デバッガ実装のため FES 側でシャドー状態を保持するが、APU 自律更新値の可視化には MOJO-8 側インスペクション API があると望ましい | PPU / APU デバッグインスペクタ | **v0.1.1 で解決・確認済み**（[mojo-8#1](https://github.com/remyroez/mojo-8/issues/1)、§6.1） |
| 2026-12-30 | API 検討 | CHR バンク切替（1 KiB / 2 KiB / 4 KiB サブバンク）専用 API がなく、`MOJO8_SPRITE_MODE_8X16` は `tile_index & 1` でテーブル 0/1 固定仕様。FES 側では 2 テーブル構成を維持し、バンク切替時に `mojo8_video_set_pattern_tile()` で同期する。ラスタ中バンク切替の負荷が高い場合、`mojo-8` 側へバルク転送または CHR バンキング API を要望予定 | CHR バンク切替・ラスタ効果性能 | **v0.1.1 で解決・確認済み**（一括転送 API。[mojo-8#3](https://github.com/remyroez/mojo-8/issues/3)、§6.3） |
| 2026-12-30 | 計測 | 上記 CHR 切替の実測（Release、Apple Silicon）: 1 KiB スロットの同期（`mojo8_video_set_pattern_tile()` × 64）は約 2.4 µs。毎ライン 1 スロットで +0.6 ms/フレーム、毎ライン全 8 スロットでも +4.6 ms/フレームで、60 Hz には収まる | CHR バンク切替・ラスタ効果性能 | 現状で許容（v0.1.1 での再計測は §6.3） |
| 2026-12-30 | 仕様確認 | `mojo8_sprite_t` の `x` / `y` が `uint16_t` のため、`sprite_offset = (0, 0)` では左端・上端の負座標クリップを表現できない。FES では NES 忠実度を優先し現行仕様を維持、ゲーム側で左端 8px クリップ（`clip_bg_left` / `clip_sprites_left`）や上端の BG 優先度・オーバースキャン割り切り等の NES 流回避策を使う方針に決定 | スプライト表示（MOJO-8 への変更要望不要） | 解決済み（NES 準拠で維持） |
| 2026-12-30 | ドキュメント | `on_dmc_finish` は `irq_enabled` を指定した再生でのみ発火する。`audio.h` に記載はあるが、コールバック名からは読み取りにくく、FES の仕様書とテストで一度取り違えた | DMC 完了コールバック | **v0.1.1 で解決・確認済み**（[mojo-8#2](https://github.com/remyroez/mojo-8/issues/2)、§6.2） |
| 2026-12-30 | 良好 | `mojo8_state_load()` がアトミックで末尾の余剰を許容し、コールバック中の再入を一律に拒否するため、FES の 2 フェーズ復元へそのまま組み込めた。ASan / UBSan でも指摘なし | ステート統合 | 記録のみ |
| 2026-12-30 | 良好 | 効果音・音楽エディタの試聴（`fes_sound_preview_t`）は、音声しか使わない `mojo8_context_t` をコンソールとは別に作って鳴らす。複数コンテキストは互いに独立し、同じ操作列から同じ PCM が得られることをテストで確認した。1 フレームの生成は約 12 µs（Debug、Apple Silicon）。映像側の領域も確保されるが、実用上の問題はない | サウンド試聴 | **v0.1.1 で解決・確認済み**（音声専用コンテキスト。[mojo-8#3](https://github.com/remyroez/mojo-8/issues/3)、§6.3） |
| 2026-12-31 | 良好 | Emscripten 6.0.9（wasm32）で、`FetchContent` で取得したソースが変更も追加設定もなしにビルドできた（`-Werror` で警告ゼロ）。コアのテストも Node.js 上で全て通過した | ブラウザ版のビルド | 記録のみ |
| 2026-12-31 | 良好 | ステートは 64 ビット（macOS arm64）と 32 ビット（wasm32）で互換。2 本のカートリッジに同じ入力を 600 フレーム与えたところ、FES のステート（`mojo8_state_save()` の出力を含む）が 1 バイトも違わず、互いのステートを読み込んだ後の映像と PCM も完全に一致した | ホスト間のステート互換・決定論性 | 記録のみ |
| 2026-12-31 | 良好 | v0.1.0 → v0.1.1 は、ソースを変えずに差し替えるだけでビルドと全テストが通った。`mojo8_state_save()` の形式とサイズ（42,044 バイト）も変わらない | バージョン更新 | 記録のみ |
| 2026-12-31 | 計測 | `mojo8_video_write_pattern_tiles()` は 1 KiB（64 タイル）で約 0.95 µs。`mojo8_video_set_pattern_tile()` × 64 の約 1.09 µs と大差がない。1 バイトずつ調べて途中で抜ける値の検証（`mojo8_all_below()`）が時間の大半を占めるとみられる。途中で抜けずに結果をまとめる形にすればコンパイラがベクトル化でき、速くなる可能性がある | CHR バンク切替の性能 | 未起票（低優先。現状で実用上の問題なし） |
| 2026-12-31 | API 検討 | DMC サンプル RAM を読み出す getter はない（書き込みは `mojo8_audio_dmc_write_memory()`）。FES は `fes_debug_get_dmc_memory()` のために 4 KiB の写しを持ち続け、ステートにも両方が入る | デバッガ・ステートサイズ | 未起票（低優先） |

---

## 5. M1〜M5 実地試験総括（MOJO-8 側への還元ポイント）

※ v0.1.0 時点の総括。以下の改善候補は、すべて v0.1.1 で対応された（§6）。

FES の全マイルストーン（M1 仕様〜M5 デスクトップ／ブラウザ／libretro 全 3 ホスト・5 種内蔵エディタ・サンプルゲーム）を通して、**MOJO-8 v0.1.0 (`b9ebb7d`) を 1 行もフォーク・改変することなく**実戦投入を完走できた。

* **特に優秀だった点**:
  * Nix Flake + CMake `FetchContent` の二段解決がネイティブ（macOS arm64）および Emscripten 6.0.9（wasm32）の両方でソース無変更・警告ゼロで機能。
  * `mojo8_state_save()` / `mojo8_state_load()` の固定サイズ・ゼロアロケーション・アトミック検証・バイト順独立設計により、**64-bit デスクトップ ⇔ 32-bit ブラウザ（Emscripten）⇔ libretro（RetroArch）の全 3 ホスト間で 1 バイトも違わない完全決定論セーブステート互換**を達成。
  * 複数コンテキストの完全独立性により、エディタ試聴用（`fes_sound_preview_t`）とゲーム実行用コンテキストを安全に共存できた。
* **MOJO-8 次期バージョンへ提案する改善候補（優先度順）**:
  1. **デバッグ／インスペクション用 getter API の追加**（PPU VRAM・パレット・OAM・スクロール、および APU 内部のエンベロープ残量・長さカウンタ等の読み出し）。
  2. **リリース用 Git タグ（例: `v0.1.0`）の作成**（パッケージ参照の可読性向上）。
  3. **`on_dmc_finish` コールバック仕様の明確化**（`irq_enabled` 指定時のみ発火する旨の命名／コメント補強）。
  4. **（任意・低優先）CHR パターンテーブルのバルク転送 API**（現状 1 KiB 64 タイル転送が約 2.4 µs で十分実用範囲）。

---

## 6. v0.1.1 での解決確認

2026-12-31、FES に組み込んで確認した。

### 6.1 インスペクション getter（[mojo-8#1](https://github.com/remyroez/mojo-8/issues/1)）

* **PPU**: FES が持っていたレジスタ・パレット・ネームテーブル・OAM の写しをすべて廃止し、MOJO-8 を唯一の正とした。`fes_debug_get_video()` と `fes_debug_get_pattern_table()` は getter で直接読む。FES に残るのは、MOJO-8 にない情報（フレーム先頭の基準スクロール、CHR スロットとバンクプール、ラスタ設定）だけである。
* **ステート**: 写しがなくなり、FES のステートは 2,888 バイト小さくなった（形式はバージョン 2。`spec.md` §6.1）。
* **APU**: スイープ後の周期、音量とエンベロープ、長さ・リニアカウンタ、DAC の値、DMC の残りバイト数を `fes_debug_channel_t` で公開し、APU インスペクタに表示する。
* **注意点**: MOJO-8 のステータスフラグは描画開始時に消える。`fes_video_get_status()` は「前フレームの値」と定めているため、描画の直前に控えた値を、同じフレームのコールバック（ラスタと `fes_on_dmc_finish`）へ返す。
* **速度**（Release、Apple Silicon）: `fes_debug_get_video()` は約 0.03 → 0.17 µs、`fes_debug_get_pattern_table()` は約 6.1 → 0.54 µs。
* **確認したテスト**: `fes_test_video`（参照レンダラとの全画素一致を含む）、`fes_test_audio`、`fes_test_state`、`fes_mojo8_smoke`。

### 6.2 `on_dmc_finish` の説明（[mojo-8#2](https://github.com/remyroez/mojo-8/issues/2)）

`audio.h` の `mojo8_audio_config_t::on_dmc_finish` に「`irq_enabled` が true で `loop` が false の場合だけ呼ばれる」と明記された。MOJO-8 の `docs/audio-spec.md` §6.4 にも、すべての完了で発火するわけではないという注記がある。動作は変わっておらず、FES の仕様（`spec.md` §3.2）と `fes_test_audio` の `test_dmc` に一致する。

### 6.3 パターンの一括転送と音声専用コンテキスト（[mojo-8#3](https://github.com/remyroez/mojo-8/issues/3)）

* **一括転送**: CHR スロットの同期と部分的なタイル更新は、連続する範囲を展開し、1 スロットにつき 1 回の `mojo8_video_write_pattern_tiles()` で送る。
* **音声専用コンテキスト**: `fes_sound_preview_t` は `mojo8_video_config_t` をすべて 0 にして作る。`mojo8_video_is_enabled()` は false になり、VRAM は確保されない。PCM はコンソール本体と完全に一致する（`fes_test_preview`）。

計測結果（Release、Apple Silicon、中央値。どちらも MOJO-8 v0.1.1 を使い、「前」は変更前の FES）：

| 項目 | 前 | 後 |
| :--- | ---: | ---: |
| 1 KiB スロットの同期 | 2.46〜2.50 µs | 2.44〜2.48 µs |
| 全 8 スロットの同期 | 19.2〜19.6 µs | 19.7〜20.1 µs |
| 試聴の作成と破棄 | 0.97〜0.98 µs | 0.54 µs |
| 試聴 1 フレーム（4 チャンネル発音） | 14.7〜15.7 µs | 15.5〜15.6 µs |
| 試聴用 MOJO-8 コンテキストの確保量 | 42,456 バイト | 4,824 バイト |
| 試聴用 MOJO-8 コンテキストのステート | 42,044 バイト | 4,412 バイト |

* **スロットの同期は速くならなかった**。内訳は、FES 側の 2bpp 展開が約 1.5 µs、転送が約 1.09 µs（1 タイルずつ）から約 0.95 µs（一括）で、差は計測のばらつきに埋もれる。速くするなら、まず `fes_chr_unpack_tile()` の改善が効く。
* 現状でも毎ライン 1 スロットの切替で約 0.6 ms/フレームに収まるため、対応は必要になってからでよい。一括転送の利点は、呼び出しが 1 回で済み、範囲全体がアトミックに更新されることにある。
