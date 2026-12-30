# FES (Fantasy Entertainment System) — 確定仕様書

ステータス: 確定（M1 ベースライン）  
最終更新: 2026-12-30

本書は、8-bit 映像・音声ライブラリ **[MOJO-8](https://github.com/remyroez/mojo-8)** を基盤とする NES 風ファンタジーコンソール **FES (Fantasy Entertainment System)** の機能・ハードウェア制約・WASM ランタイム ABI・カートリッジ形式・ホスト要件の確定仕様を定める。

---

## 1. 設計原則

1. **NES 忠実度の厳守と段階的拡張**
   - 映像（PPU）と音声（APU）は MOJO-8 経由で NES（2C02 / 2A03）相当の制約を厳守する。
   - ファンタジーコンソールとしての快適さが著しく損なわれる領域のみ、ハードウェアの本質を壊さない範囲で段階的に拡張を検討する（拡張機能は仕様に明記し、デフォルトは NES 準拠とする）。
2. **ゲームエンジンとして使いやすいランタイム API**
   - カートリッジ（WASM）へ公開する API は MOJO-8 の内部構造体をそのまま露出せず、任意の言語から扱いやすい平坦なゲームエンジン API として設計する。
3. **言語非依存・マルチホスト統一実行**
   - ゲーム開発言語を限定せず、標準 WebAssembly にコンパイルできれば動作する。
   - 全ホスト（スタンドアローン / ブラウザ / libretro）で同一の C11 コンソールコアと WASM ランタイム（WAMR）を用い、決定論性とセーブステート完全互換を保証する。
4. **MOJO-8 ライブラリ境界の遵守**
   - MOJO-8 への直パッチやフォークは行わず、課題は [docs/mojo8-integration.md](./mojo8-integration.md) に記録して上流へ還元する。

---

## 2. 仮想ハードウェア仕様（FES Console-8 Profile）

### 2.1 ビデオ（PPU）

MOJO-8 を以下の固定パラメータで構成する。

| 項目 | 仕様 | MOJO-8 設定値 / 備考 |
| :--- | :--- | :--- |
| 解像度 | 256 × 240 px（60 Hz 固定論理フレーム） | `width=256, height=240` |
| タイルサイズ | 8 × 8 px（2 bpp 相当、0=透過） | `tile_width=8, tile_height=8` |
| 属性粒度 | 16 × 16 px（1 ブロック = 2×2 タイル） | `attribute_cell_width=16, height=16` |
| マスターパレット | 64 色（標準 2C02 系 RGB LUT を FES 内蔵） | `palette_size=64` |
| サブパレット | BG × 4、OBJ × 4（各 4 色、index 0 透過） | `bg_palette_count=4, obj_palette_count=4, colors_per_palette=4` |
| アクティブパターンテーブル | 2 テーブル × 各 256 タイル（合計 512 タイル） | `pattern_table_count=2, tiles_per_pattern_table=256` |
| ネームテーブル | 2 画面（各 32×30 タイル、16×15 属性ブロック） | `nametable_count=2` |
| ミラーリング | Horizontal / Vertical / Single | `MOJO8_MIRROR_{HORIZONTAL,VERTICAL,SINGLE}` |
| スプライト | 最大 64 個、1 スキャンライン最大 8 個 | `max_sprites=64, max_sprites_per_scanline=8` |
| スプライトサイズ | 8×8 または 8×16（グローバル切替） | `MOJO8_SPRITE_MODE_{8X8,8X16}` |
| スプライト座標系 | 画面左上 `(0, 0)` 基準 | `sprite_offset=(0, 0)`（使いやすさ優先） |
| ステータス・ラスタ効果 | スプライト 0 ヒット、オーバーフロー、スキャンライン／ヒットコールバック | `on_scanline`, `on_sprite0_hit` |

#### CHR バンク切り替え仕様（FES 管理方式）

MOJO-8 v0.1.0 は 2 パターンテーブル構成とし（8×16 スプライトの `tile_index & 1` ルールとの両立、および MOJO-8 ステートサイズ抑制のため）、CHR バンク切り替えは **FES コンソールコア側** で管理する。

* **バンク単位**: 1 バンク = **1 KiB 相当（64 タイル × 8×8 2bpp）**（内部では MOJO-8 転送効率のため展開または 2bpp 保持し、切替時に MOJO-8 のパターンテーブルへ反映）。
* **マッピングスロット**: 2 つのアクティブパターンテーブル（計 512 タイル）を **8 つの 1 KiB スロット（スロット 0〜3 が Table 0、スロット 4〜7 が Table 1）** に分割し、任意のスロットへ任意の CHR バンクを割り当てられる（4 KiB 単位の一括切替 API も提供）。
* **上限**:
  * 通常モード: 最大 **256 バンク**（CHR 256 KiB 相当、16,384 タイル）。
  * 開発モード: 上限緩和（アクセスされたバンクまで動的拡張、最大 65,536 バンク）。

### 2.2 オーディオ（APU）

| 項目 | 仕様 | MOJO-8 設定値 / 備考 |
| :--- | :--- | :--- |
| クロック / サンプルレート | 1,789,773 Hz / 44,100 Hz | `clock_hz=1789773, sample_rate=44100` |
| 出力チャンネル | ステレオ 2ch バッファ（デフォルト中央＝NES モノラル相当） | `output_channels=2`（将来パン拡張余地） |
| 音源構成 | Pulse × 2 / Triangle × 1 / Noise × 1 / DMC × 1 | NES 2A03 準拠 |
| DMC サンプル RAM | 4 KiB | `dmc_memory_bytes=4096` |
| ミキサー / シーケンサ | NES 非線形ミキサー / 4-step フレームシーケンサ / フィルタ有効 | `NES_NONLINEAR`, `4_STEP`, `enable_filter=true` |

### 2.3 入力（コントローラ）

NES 準拠の 8 ボタン × 2 プレイヤー（Port 0 / Port 1）。

| ビット | マスク | ボタン |
| :--- | :--- | :--- |
| 0 | `0x01` | A |
| 1 | `0x02` | B |
| 2 | `0x04` | Select |
| 3 | `0x08` | Start |
| 4 | `0x10` | Up |
| 5 | `0x20` | Down |
| 6 | `0x40` | Left |
| 7 | `0x80` | Right |

---

## 3. ゲーム実行モデル（WASM ランタイム）

### 3.1 ランタイムと対応言語

* **組み込みランタイム**: **WAMR (`wasm-micro-runtime`)** を C11 コンソールコアへ統合し、デスクトップ（SDL3）、ブラウザ（Emscripten）、libretro の全ホストで同一ランタイム（インタプリタモード）により実行する。
* **対象 WebAssembly 規格**: WebAssembly Core 1.0 + Sign-extension / Non-trapping float-to-int / Bulk-memory / Multi-value / Reference-types（主要言語コンパイラの標準出力範囲）。SIMD・スレッド・Tail call・Memory64 は対象外。
* **許可するインポート**: モジュール名 `"fes"` のホスト関数のみ。WASI（`wasi_snapshot_preview1`）や OS 依存インポートは許可せず、完全サンドボックスで実行する。
* **対応開発言語**: C / C++ / Rust / Zig / AssemblyScript / TinyGo など、標準 WASM を出力できる任意の言語。
* **リファレンス SDK**: リポジトリ同梱の C11 単一ヘッダ **`sdk/c/fes.h`**（`wasm32-unknown-unknown` 向け、外部 libc 不要）を ABI の基準実装とする。

### 3.2 カートリッジのエクスポート関数

カートリッジは以下の関数をエクスポートする。

| 関数名 | シグネチャ | 必須 | 説明 |
| :--- | :--- | :---: | :--- |
| `memory` | WebAssembly Memory | 必須 | 線形メモリ（ホストとのデータ受け渡しに使用） |
| `fes_init` | `() -> void` | 必須 | 起動時・ハードリセット時に 1 回呼ばれる初期化関数 |
| `fes_update` | `() -> void` | 必須 | 毎フレーム（60 Hz）1 回呼ばれるゲーム更新関数 |
| `fes_on_sprite0_hit` | `(x: i32, y: i32) -> void` | 任意 | スプライト 0 ヒット発生時コールバック（有効化時のみ） |
| `fes_on_scanline` | `(scanline: i32) -> void` | 任意 | 指定スキャンライン描画前コールバック（有効化時のみ） |
| `fes_on_dmc_finish` | `() -> void` | 任意 | `fes_apu_dmc_play` に `bit1=irq` を指定した非ループ DMC サンプルの再生完了時コールバック |

* **起動順序**: WASM の start セクション → `_initialize`（エクスポートされていれば。なければ `__wasm_call_ctors`）→ `fes_init`。いずれも実行予算の対象。
* 必須エクスポートの欠落、またはシグネチャ不一致のカートリッジはロードを `FES_ERR_BAD_FORMAT` で拒否し、実行中のカートリッジと未保存の SRAM を維持する。起動順序で使われる `_initialize` / `__wasm_call_ctors` も `() -> void` でなければ同様に拒否する（start セクションも実行されない）。
* 起動処理中にトラップした場合は `FES_ERR_TRAP` を返し、カートリッジ未装填の状態になる。この時点で以前のカートリッジは既に取り外されている。

### 3.3 1 フレーム実行サイクル（決定論的順序）

1. ホストから 1P/2P の現在入力ビットマスクを受け取り、前フレームとの差分から `held` / `pressed` / `released` を確定する。
2. `fes_update()` を 1 回実行する。
3. FES 内蔵の高レベルサウンドドライバ（BGM / SFX シーケンサ）を 1 ティック（1/60 秒）進め、優先度に従って MOJO-8 APU へ適用する（低レベル直接制御と競合しないチャンネル管理ルールに従う）。
4. `mojo8_step_frame()` を呼ぶ。
5. `mojo8_video_render()` を呼ぶ（描画中に設定されたスプリット適用および `fes_on_scanline` / `fes_on_sprite0_hit` を発火）。
6. `mojo8_audio_render()` で 1 フレーム分の PCM（44,100 / 60 = 735 サンプルフレーム）を生成する（途中で `fes_on_dmc_finish` を発火可能）。
7. フレーム境界へ到達する。**セーブステートの保存・復元はこのフレーム境界でのみ行う。**

### 3.4 メモリ上限・安全制約

| 項目 | 通常モード | 開発モード |
| :--- | :--- | :--- |
| WASM 線形メモリ最大サイズ | **2 MiB（32 pages）** 固定上限 | 65,535 pages（約 4 GiB、ホスト RAM 許容範囲） |
| カートリッジサイズ上限 | 制限なし（ホスト RAM 許容範囲。将来制限導入時も開発モードは無制限） | 無制限（ホスト RAM 許容範囲） |
| テーブル要素数（宣言最小値） | 65,536 | 無制限 |
| セーブデータ（SRAM）サイズ | 64 KiB まで自動許可 / 64 KiB 超〜1 MiB 確認ダイアログ（libretro は 64 KiB 固定上限） | 2 GiB − 1（`INT32_MAX`）バイトまで確認なし（ホスト RAM 許容範囲） |
| 無限ループ対策 | 1 フレーム実行予算ガード（タイムアウトまたはステップ上限超過でトラップ＆安全停止） | 緩和または任意解除 |

* **実行予算**: 実時間ではなく **実行命令数** で計測する（同じインタプリタ構成なら全ホストで同じ箇所で停止する）。`frame_budget_ms` の 1 ms を 100,000 命令とみなし、既定は 200 ms（2,000 万命令）、開発モードは 10 倍、`FES_FRAME_BUDGET_UNLIMITED` は開発モードのみ有効。起動時の各関数は 10 フレーム分、描画・音声コールバックは 1 回あたり 1/100 フレーム分（下限なし。1 ms なら 1 回 1,000 命令）。
* ホスト関数が 1 フレームに処理したデータ量が 64 MiB を超えた場合と、`fes_on_dmc_finish` が 1 フレームに 256 回を超えた場合もトラップする。
* **SRAM の開発モード上限**: ABI の `offset` / `len` と `fes_save_get_size` の戻り値が符号付き 32 bit のため、開発モードでも `INT32_MAX` バイトを超えられない（超過は `FES_ERR_LIMIT`）。
* **既知の限界（一括命令）**: WAMR は `memory.fill` / `memory.copy` / `memory.init` と `table.fill` / `table.copy` / `table.init` / `table.grow` を、長さによらず 1 命令と数える。通常モードでも 1 命令で最大 2 MiB を処理できるため、悪意あるカートリッジは予算内で理論上 TiB 単位の転送を行い、1 フレームを長時間占有し得る（メモリ境界は常に検証され、サンドボックスは破られない）。信頼できないカートリッジを扱うホストは、UI とは別のスレッドまたはプロセスでコアを動かすなど、応答性を独自に確保すること。理由は [architecture.md](./architecture.md) §3.2 を参照。
* **トラップ後**: 音声を無音にし、理由をログへ記録する。以後の `fes_step_frame()` は、リセット・ステートロード・別カートリッジのロードまで `FES_ERR_TRAP` を返す。

---

## 4. ランタイム公開 API 仕様（`"fes"` インポート）

すべての公開関数はモジュール名 `"fes"` からインポートされる。エラー時は負のステータスコード（`0 = FES_OK`, `< 0 = エラー`）を返し、ポインタ＋長さ引数はすべて WASM 線形メモリ境界を検証する（境界外アクセスはトラップせずエラー返却）。失敗した呼び出しは状態を変更しない。

| コード | 名前 | 意味 |
| ---: | :--- | :--- |
| `0` | `FES_OK` | 成功 |
| `-1` | `FES_ERR_INVALID_ARG` | 不正な長さ、未知のモード／フラグ |
| `-2` | `FES_ERR_OUT_OF_RANGE` | インデックス・座標・値が範囲外 |
| `-3` | `FES_ERR_FAULT` | `(ptr, len)` が線形メモリ外 |
| `-4` | `FES_ERR_LIMIT` | サイズ・リソース上限超過 |
| `-5` | `FES_ERR_DENIED` | ユーザーまたはホストが拒否 |
| `-6` | `FES_ERR_BAD_CONTEXT` | 現在のコールバック内では使用不可 |
| `-7` | `FES_ERR_OUT_OF_MEMORY` | ホストのメモリ不足 |
| `-8` | `FES_ERR_BAD_FORMAT` | 不正なサウンドバンク |
| `-9` | `FES_ERR_UNSUPPORTED` | 未知のバージョン、または必要なコールバックが未エクスポート |

`-10` 以下はホスト API 専用（`core/include/fes/types.h`）。

### 4.1 システム・入力

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_frame_count` | `() -> i64` | 起動から完了した論理フレーム数（最初の `fes_update` では 0） |
| `fes_btn_held` | `(player: i32) -> i32` | 押下中ボタンマスク（`player`: 0 or 1） |
| `fes_btn_pressed` | `(player: i32) -> i32` | 今フレームで押されたボタンマスク |
| `fes_btn_released` | `(player: i32) -> i32` | 今フレームで離されたボタンマスク |
| `fes_rand_u32` | `() -> i32` | コンソール内蔵 PRNG（PCG32。セーブステート対象・決定論的、起動時シード 0） |
| `fes_rand_seed` | `(seed: i32) -> void` | PRNG シード設定 |
| `fes_log` | `(ptr: i32, len: i32) -> void` | デバッグコンソールへの UTF-8 ログ出力（libretro では無効またはログ転送） |

### 4.2 ビデオ — パレット・マスク・ステータス

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_pal_set_backdrop` | `(color_idx: i32) -> i32` | 共通背景色（0..63）設定 |
| `fes_pal_set_bg` | `(pal_idx: i32, c1: i32, c2: i32, c3: i32) -> i32` | BG サブパレット `0..3` の色 1..3 を設定（色 0 は透過固定） |
| `fes_pal_set_obj` | `(pal_idx: i32, c1: i32, c2: i32, c3: i32) -> i32` | OBJ サブパレット `0..3` の色 1..3 を設定 |
| `fes_video_set_mask` | `(flags: i32) -> i32` | `bit0: show_bg, bit1: show_sprites, bit2: clip_bg_left, bit3: clip_sprites_left` |
| `fes_video_get_status` | `() -> i32` | 前フレームのラッチ状態（`bit0: sprite0_hit, bit1: sprite_overflow`） |

### 4.3 ビデオ — CHR バンク・パターン

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_chr_load_bank_2bpp` | `(bank_id: i32, ptr: i32, len: i32) -> i32` | NES 標準 2bpp 形式（16 B/タイル）を `bank_id` の先頭タイル以降へロード。`len` は 1 タイル以上の整数倍で、後続バンクへまたがってよい |
| `fes_chr_load_bank_indexed` | `(bank_id: i32, ptr: i32, len: i32) -> i32` | 1 B/ピクセル（値 0..3、64 B/タイル）形式をロード。長さの規則は同上 |
| `fes_chr_set_tile` | `(bank_id: i32, tile_in_bank: i32, ptr: i32, len: i32) -> i32` | バンク内 1 タイル（`len=16` で 2bpp、`len=64` で indexed）を書き換え |
| `fes_chr_map_1k` | `(slot: i32, bank_id: i32) -> i32` | 1 KiB スロット `0..7`（0..3=Table0, 4..7=Table1）へ `bank_id` をマップ |
| `fes_chr_map_4k` | `(table_idx: i32, bank_id_base: i32) -> i32` | テーブル `0` または `1` へ連続 4 バンク（`bank_id_base..+3`）を一括マップ |
| `fes_chr_set_bg_table` | `(table_idx: i32) -> i32` | BG 使用パターンテーブル（0 or 1）選択 |
| `fes_chr_set_obj_table` | `(table_idx: i32) -> i32` | 8×8 スプライト使用パターンテーブル（0 or 1）選択 |

### 4.4 ビデオ — 背景（ネームテーブル・スクロール）

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_bg_set_mirroring` | `(mode: i32) -> i32` | `0=Horizontal, 1=Vertical, 2=Single` |
| `fes_bg_set_scroll` | `(x: i32, y: i32) -> i32` | スクロール位置設定（任意の値を `0..511`, `0..479` へラップ） |
| `fes_bg_set_tile` | `(nt: i32, tx: i32, ty: i32, tile: i32) -> i32` | ネームテーブル `nt(0..1)` の `(tx, ty)` にタイル `0..255` 設定 |
| `fes_bg_set_attr` | `(nt: i32, bx: i32, by: i32, pal: i32) -> i32` | 属性ブロック `(bx: 0..15, by: 0..14)` に BG パレット `0..3` 設定 |
| `fes_bg_write_tiles` | `(nt: i32, ptr: i32, count: i32) -> i32` | ネームテーブル全体一括書き込み（`u8[960]`、32×30 タイル） |
| `fes_bg_write_attrs` | `(nt: i32, ptr: i32, count: i32) -> i32` | 属性テーブル全体一括書き込み（`u8[240]`、16×15 ブロック） |
| `fes_bg_clear` | `(nt: i32, tile: i32, pal: i32) -> i32` | ネームテーブルを単一タイル・パレットで初期化 |

### 4.5 ビデオ — スプライト（OAM）

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_spr_set_mode` | `(mode: i32) -> i32` | `0=8x8, 1=8x16` |
| `fes_spr_set` | `(idx: i32, x: i32, y: i32, tile: i32, pal: i32, flags: i32) -> i32` | OAM `0..63` 設定。`flags`: `bit0=BEHIND_BG, bit1=FLIP_H, bit2=FLIP_V`。負の座標は `FES_ERR_OUT_OF_RANGE`（SDK の `fes_spr_draw` は画面外を非表示にする） |
| `fes_spr_hide` | `(idx: i32) -> i32` | 指定スプライトを非表示化 |
| `fes_spr_clear_all` | `() -> i32` | 全 64 スプライトを非表示・初期化 |

### 4.6 ビデオ — ラスタ効果（画面分割・コールバック）

ラスタコールバック内では `fes_bg_set_scroll`, `fes_pal_*`, `fes_chr_map_*`, `fes_chr_set_*`, `fes_video_set_mask` と、参照系・`fes_log`・`fes_rand_*` のみが有効。`fes_on_dmc_finish` 内ではオーディオ関数（バンクのロードを除く）と参照系・`fes_log`・`fes_rand_*` が有効。それ以外は `FES_ERR_BAD_CONTEXT` を返す。

* コールバック内で書き換えたレジスタは、実機と同様に次フレームへ持ち越される。必要なら `fes_update` で戻す。
* `fes_raster_set_split` によるスクロールはそのフレーム限りで、フレーム末に `fes_bg_set_scroll` の値へ戻る。

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_raster_clear` | `() -> void` | 登録済みスプリット・スキャンライン監視を全解除 |
| `fes_raster_set_split` | `(slot: i32, scanline: i32, scroll_x: i32, scroll_y: i32) -> i32` | 宣言的スクロール分割（最大 8 スロット、`scanline = -1` で解除）。WASM 呼び出しコストなしで高速に画面分割可能 |
| `fes_raster_watch_scanline` | `(scanline: i32, enable: i32) -> i32` | 指定行（または `-1` で全行）で `fes_on_scanline(y)` を発火 |
| `fes_raster_watch_sprite0` | `(enable: i32) -> i32` | スプライト 0 ヒット時に、該当ラインの描画後 `fes_on_sprite0_hit(x, y)` を発火 |

### 4.7 オーディオ — 高レベル API（SFX / BGM ドライバ）

内蔵エディタで作成したバイナリデータ（FES Audio Format）を直接ロードして再生する。SFX は使用チャンネルを BGM から一時優先借用し、終了後に BGM へ自動復帰する。

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_sfx_load_bank` | `(ptr: i32, len: i32) -> i32` | SFX バンクバイナリをドライバへ登録 |
| `fes_sfx_play` | `(sfx_id: i32, priority: i32) -> i32` | 効果音再生（優先度 `0..255`、大きいほど優先。同順位は後勝ち。同じ効果音は頭から再生し直す） |
| `fes_sfx_stop` | `(sfx_id: i32) -> i32` | 指定効果音停止（`-1` で全 SFX 停止） |
| `fes_bgm_load` | `(ptr: i32, len: i32) -> i32` | BGM トラックバイナリを登録 |
| `fes_bgm_play` | `(song_id: i32, loop: i32) -> i32` | BGM 再生開始 |
| `fes_bgm_stop` | `() -> i32` | BGM 停止 |
| `fes_bgm_pause` | `(paused: i32) -> i32` | BGM 一時停止／再開 |

* 効果音は最大 8 個を同時に管理し、チャンネルごとに最も優先度の高いものが鳴る。空きがなく、最も弱い効果音より優先度が低い場合は `FES_ERR_LIMIT` を返す。
* 借用中も BGM は裏で進行し、効果音の終了後は現在位置から復帰する。

#### FES Audio Format v1（`.fessfx` / `.fesbgm`）

SFX と BGM はマジックだけが異なる「サウンドバンク」。整数はリトルエンディアン、オフセットはバンク先頭から数え、全体は 64 KiB 以下。ロード時に全コマンドを検証し、不正なら `FES_ERR_BAD_FORMAT` を返す。

| 構造 | レイアウト |
| :--- | :--- |
| バンクヘッダ | `u8[4]` マジック（`FSFX` / `FBGM`）, `u8` version = 1, `u8` flags = 0, `u16` 件数（1..256）, `u32[件数]` エントリのオフセット |
| エントリ | `u8` チャンネルマスク（bit0 Pulse1, 1 Pulse2, 2 Triangle, 3 Noise, 4 DMC）, `u8[3]` 予約 0, `u32[]` 使用チャンネルごとのストリームオフセット |

ストリームは 1 チャンネル分のコマンド列で、ドライバが毎フレーム、待ちが発生するまで実行する。

| バイト列 | コマンド | 動作 |
| :--- | :--- | :--- |
| `00..7F` | NOTE | 発音して現在の長さだけ待つ。Pulse / Triangle は MIDI ノート、Noise は bit0-3 = 周期表番号・bit4 = ショートモード、DMC は bit0-3 = レート番号 |
| `80` | END | 終端（ループ規則は下記） |
| `81` | REST | 消音して現在の長さだけ待つ |
| `82 n` | LENGTH | 長さを `n` フレーム（1..255）に設定。初期値 1 |
| `83 v` | VOLUME | `$4000` と同じ配置: bit0-3 音量／エンベロープ周期、bit4 固定音量、bit5 ループ。初期値 `1F` |
| `84 d` | DUTY | Pulse デューティ 0..3。初期値 2 |
| `85 s` | SWEEP | `$4001` と同じ配置。初期値 0 |
| `86 n` | HOLD | 何も変えずに `n` フレーム待つ |
| `87 lo hi` | PERIOD | タイマー周期を直接設定（DMC 以外、待ちなし） |
| `88` | LOOP | ループ開始位置 |
| `89 o l` | SAMPLE | DMC RAM の `o * 64` から `l * 16 + 1` バイトを選択 |

END に達すると、`loop` 指定の BGM は LOOP 位置（なければストリーム先頭）へ戻る。SFX は LOOP がある場合のみ、停止されるまで繰り返す。それ以外は終了してチャンネルを解放する。

* **待ちのないループ**: 1 フレームの間に待ち（NOTE / REST / HOLD）を挟まず END に 2 回達したストリームは、無限ループとみなして終了する。待ちのない有限のコマンド列は、長さにかかわらず同じフレーム内で最後まで実行される。
* **SWEEP の適用時期**: SWEEP は値を予約するだけで、次の NOTE または PERIOD で適用される。それまでに VOLUME / DUTY / HOLD などを実行しても、鳴っている音のスイープは変わらない。

詳細は `core/include/fes/assets.h` を参照。

### 4.8 オーディオ — 低レベル API（2A03 チャンネル直接制御）

NES 互換テストや独自サウンドドライバ向けに 5 チャンネルを直接制御できる。直接制御を呼んだチャンネルは `fes_bgm_play` 等が上書きするまで直接制御モードとなる（`fes_apu_release` でチャンネルごとの明示的な解放も可能）。`fes_apu_dmc_write` と `fes_apu_dmc_level` は所有権を変更しない。

**`fes_apu_dmc_stop` は DMC チャンネルの所有権を取得する**（停止中に呼んでも同じ）。5 チャンネルすべてを直接制御で消音した後にサウンドドライバへ戻す場合は、`fes_apu_release(-1)`（DMC だけなら `fes_apu_release(4)`）を呼ぶ。呼ばない間、再生中の BGM / SFX の DMC パートは鳴らない（新しく再生した音は、使用チャンネルを自動的に取り戻す）。

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_apu_pulse` | `(ch: i32, period: i32, duty: i32, vol_env: i32, sweep: i32, len_flags: i32) -> i32` | Pulse `0..1` 設定（ビットパック引数でシンプルに渡す） |
| `fes_apu_triangle` | `(period: i32, linear: i32, len_flags: i32) -> i32` | Triangle 設定 |
| `fes_apu_noise` | `(period: i32, short_mode: i32, vol_env: i32, len_flags: i32) -> i32` | Noise 設定 |
| `fes_apu_dmc_write` | `(offset: i32, ptr: i32, len: i32) -> i32` | DMC 4 KiB サンプル RAM へ書き込み |
| `fes_apu_dmc_play` | `(period: i32, offset: i32, len: i32, flags: i32) -> i32` | DMC 再生開始（`bit0=loop, bit1=irq`） |
| `fes_apu_dmc_stop` | `() -> i32` | DMC 停止（チャンネルは直接制御になる） |
| `fes_apu_dmc_level` | `(level_7bit: i32) -> i32` | 7-bit DAC 直接設定（0..127） |
| `fes_apu_dmc_active` | `() -> i32` | 再生中なら 1、停止中なら 0 |
| `fes_apu_release` | `(ch: i32) -> i32` | チャンネル `0..4`（`-1` で全て）をサウンドドライバへ返却（そのフレームのドライバ処理から有効） |
| `fes_apu_note_to_period` | `(ch_type: i32, midi_note: i32) -> i32` | MIDI ノート番号（0..127）→ 2A03 タイマー周期変換ヘルパ。`ch_type`: `0=Pulse, 1=Triangle, 2=Noise, 3=DMC`（2 と 3 は下位 4 bit を NES 周期表の番号とする） |

**ビットパック引数**（SDK の `FES_ENV_*` / `FES_SWEEP` / `FES_LEN*` / `FES_LINEAR*` が生成する。未定義ビットは `FES_ERR_INVALID_ARG`）:

| 引数 | ビット |
| :--- | :--- |
| `vol_env` | 0-3 音量または減衰周期, 4 固定音量, 5 エンベロープループ, 6 エンベロープ再始動 |
| `sweep` | 0-7 `$4001` と同じ（0-2 shift, 3 negate, 4-6 period, 7 enable）, 8 リロード |
| `len_flags` | 0-7 長さ（1/120 秒単位）, 8 長さカウンタ有効, 9 リロード, 10 位相リセット（Pulse のみ）, 11 チャンネル消音 |
| `linear` | 0-6 長さ（1/240 秒単位）, 7 control, 8 リニアカウンタ有効, 9 リロード |

### 4.9 セーブデータ（永続 SRAM）

| 関数 | シグネチャ | 説明 |
| :--- | :--- | :--- |
| `fes_save_get_size` | `() -> i32` | 現在の永続セーブデータサイズ（バイト） |
| `fes_save_read` | `(offset: i32, ptr: i32, len: i32) -> i32` | セーブデータ読み込み（成功時読込バイト数。末尾を越える分は切り詰め） |
| `fes_save_write` | `(offset: i32, ptr: i32, len: i32) -> i32` | セーブデータ書き込み（サイズ拡張時はホストの制限／確認ポリシー適用） |
| `fes_save_commit` | `() -> i32` | 永続ストレージへのフラッシュ要求 |

---

## 5. カートリッジ形式仕様

### 5.1 受付拡張子と判別規則

ホストは以下の拡張子を受け付け、ファイル先頭マジックバイトで形式を判別する。

| 拡張子 | 実体フォーマット | 判別マジック |
| :--- | :--- | :--- |
| `.wasm` | 標準 WebAssembly バイナリ | `\x00asm` (`00 61 73 6D`) |
| `.fes` | `.wasm` と同一（FES カートリッジであることを明示する拡張子） | `\x00asm` |
| `.fes.png` | カートリッジ埋め込み PNG 画像 | `\x89PNG\r\n\x1a\n` |

### 5.2 メタデータ（WASM カスタムセクション `fes.meta`）

`.wasm` / `.fes` 内に任意の WASM カスタムセクション名 **`fes.meta`** を埋め込める（UTF-8 JSON 形式）。省略可能であり、存在しない場合はファイル名とハッシュからフォールバック値を生成する。

```json
{
  "schema": 1,
  "id": "org.fes.super-fes-bros",
  "title": "Super FES Bros.",
  "author": "FES Team",
  "version": "0.1.0",
  "save_bytes": 4096
}
```

* **カートリッジ識別キー**: `fes.meta.id` が有効文字列（英数字・`-`・`_`・`.`、先頭は英数字、最大 64 文字）であればそれを、未指定時は WASM バイナリの SHA-256 先頭 16 バイトの 16 進文字列を使用する。
* **不正な JSON**: RFC 8259 に反する JSON（先頭ゼロの数値、`tru` のような不正リテラルなど。未知のフィールドの値も検査する）は、メタデータ全体を無視して「存在しない」場合と同じ扱いにする。カートリッジのロードは失敗しない。
* `fes_cart_inspect()` はコンテナとメタデータだけを調べ、WASM の完全な検証は行わない。成功しても `fes_load_cartridge()` が拒否する場合がある。

### 5.3 PNG 埋め込み形式（`.fes.png`）

PNG 仕様（ISO/IEC 15948）に完全準拠したプライベート補助チャンク **`feSC`** を使用する（`f`=ancillary, `e`=private, `S`=reserved uppercase, `C`=unsafe-to-copy）。

* 一般的な画像ビューア・OS サムネイルでは通常の PNG 画像（パッケージアート）としてそのまま表示され、画質劣化や画像解像度による容量制限を受けない。
* **`feSC` チャンクペイロード構造（リトルエンディアン）**:

| オフセット | 型 | フィールド | 説明 |
| :--- | :--- | :--- | :--- |
| 0 | `u8` | `version` | `1` 固定 |
| 1 | `u8` | `compression` | `0 = uncompressed (raw WASM)`（将来 `1 = zlib` 拡張予約） |
| 2 | `u16` | `flags` | `0` 予約 |
| 4 | `u32` | `uncompressed_size` | 展開後 WASM バイト長 |
| 8 | `u32` | `payload_crc32` | 展開後 WASM の IEEE 802.3 CRC-32 |
| 12 | `u8[]` | `payload` | WASM バイナリ本体 |

* 複数の `feSC` チャンクが存在する場合、`IDAT` がない場合、`IEND` の長さが 0 でない場合は不正フォーマットとして拒否する。

---

## 6. セーブステート & セーブデータ仕様

### 6.1 セーブステート（決定論的スナップショット）

* **取得可能タイミング**: フレーム境界のみ（コールバック実行中は禁止）。
* **固定サイズ性**: 通常モードではカートリッジ起動後に `fes_state_size()` が一定値となる（WASM 線形メモリ領域は最大 2 MiB 分を固定確保し、使用中ページ数以降をゼロパディング）。これにより libretro の `retro_serialize_size()` 要件とリワインドに適合する。
* **バイナリ構造（リトルエンディアン）**:
  1. `FesStateHeader`（96 バイト）: `u8[8]` Magic `FESST01\0`, `u32` Format Version = 1, `u32` ヘッダサイズ, `u64` Total Size, `u8[32]` Cart SHA-256, `u32` CRC-32（自身を 0 とみなした全体）, `u32` 予約, `u64` × 3 各セクションのサイズ, `u64` 予約
  2. `FesCoreState`（フレーム数、入力ラッチ、PRNG 状態、CHR バンクデータ＆マッピング、ラスタ分割設定、サウンドドライバ状態、デバッグシャドー補完値）
  3. `Mojo8State`（`mojo8_state_save()` の生バイナリそのまま）
  4. `WasmVmState`（現在線形メモリページ数、型ごとにリトルエンディアンで記録したグローバル、テーブル、破棄済みセグメントのフラグ、線形メモリ本体）
* **対象外**: 永続セーブデータ（SRAM）、次フレーム用の入力（`next_input`）、ホスト設定、直前フレームの画面と PCM。
  * **SRAM を含めない理由**: SRAM は実機の電池バックアップに相当し、ホストがファイルとして別に永続化する。ステートに含めると、古いステートのロードで新しいセーブデータが巻き戻って失われる。また SRAM は実行中に拡張され得るため、ステートの固定サイズ性も崩れる。したがって、ロード後に SRAM を読むカートリッジの挙動は、その時点の SRAM に依存する。リプレイなど完全な再現が必要なホストは、SRAM も併せて保存・復元する。
  * **入力は毎フレーム再送する**: `fes_set_input()` で設定した次フレーム用の入力はステートに含まれず、ロードしても変わらない。ホストは `fes_step_frame()` の前に毎回 `fes_set_input()` を呼ぶこと。`pressed` / `released` の判定に使う直前フレームの入力（`held`）はステートに含まれる。
* **アトミック復元**: ロード時はヘッダ・バージョン・カートリッジハッシュ・CRC-32・MOJO-8 ステート整合性に加え、サウンドドライバの値（再生中の番号、コマンド境界、チャンネル値）と VM の値（不変グローバル、参照、テーブルの大きさ、破棄できないセグメント）を全検証してから適用する。失敗時は CHR バンク数を含むコンソール状態を一切変更しない。ステート末尾の余剰バイトは無視する。

### 6.2 セーブデータ（永続 SRAM）と悪意あるカートリッジ対策

| 要求サイズ | スタンドアローン（SDL3） | ブラウザ（Emscripten） | libretro コア |
| :--- | :--- | :--- | :--- |
| `0 .. 64 KiB` | 自動許可 | 自動許可（IndexedDB 保存） | 許可（RetroArch SRAM 64 KiB 固定） |
| `64 KiB 超 .. 1 MiB` | **ユーザー確認ダイアログ**を表示し許可時のみ拡張 | **ユーザー確認ダイアログ**を表示し許可時のみ拡張 | 拒否（`FES_ERR_LIMIT`） |
| `1 MiB 超` | 通常モードは拒否 / **開発モードは `INT32_MAX` バイトまで確認なしで許可** | 通常モードは拒否 / **開発モードは `INT32_MAX` バイトまで確認なしで許可** | 拒否 |

* ホストへの確認要求はコアのコールバック `on_save_resize_request(requested_bytes, current_bytes, user_data) -> bool` 経由で行い、コア自身は UI に依存しない。
* ロード時に渡されたセーブデータが上限を超える場合（`FES_ERR_LIMIT`）と、その領域を確保できない場合（`FES_ERR_OUT_OF_MEMORY`）は、実行中のカートリッジを取り外す前に失敗する。
* 一度拒否されたら、カートリッジを読み直すまで再確認せず `FES_ERR_DENIED` を返す（確認ダイアログの連発を防ぐ）。

---

## 7. ホスト別機能マトリクス

| 機能 | スタンドアローン（SDL3 + ImGui） | ブラウザ版（Emscripten + ImGui） | libretro コア |
| :--- | :---: | :---: | :---: |
| カートリッジ再生（`.wasm` / `.fes` / `.fes.png`） | ○ | ○ | ○ |
| 60 Hz 映像・44.1 kHz 音声・2P 入力 | ○ | ○ | ○ |
| 基本メニュー（読込・リセット・ポーズ・設定） | ○ | ○ | RetroArch 側提供 |
| セーブステート（複数スロット S/L） | ○ | ○（IndexedDB） | ○（`retro_serialize*`） |
| 永続セーブデータ（SRAM + 確認ダイアログ） | ○ | ○（IndexedDB） | ○（64 KiB 固定） |
| 開発モード（サイズ無制限） | ○ | ○ | 対象外 |
| デバッグインスペクタ（PPU / APU / ステート / ログ） | ○ | ○ | 対象外 |
| 内蔵アセットエディタ（5 種） | ○ | 対象外 | 対象外 |
| `.fes.png` パッケージング出力 | ○ | 対象外 | 対象外 |

---

## 8. 内蔵エディタ & データフォーマット仕様（スタンドアローン版）

コードエディタは持たず、アセット制作に特化した以下の 5 エディタを ImGui で実装する。

1. **パレットエディタ**: 64 色マスターパレットからの BG/OBJ サブパレット編集・プレビュー。
2. **CHR / スプライトエディタ**: 8×8 タイル（4 色インデックス）のドット絵編集、8×8 / 8×16 プレビュー、バンク管理。
3. **タイルマップエディタ**: 32×30 ネームテーブルおよび 16×15（16×16 px 単位）属性パレットの編集・スクロール確認。
4. **SFX エディタ**: 2A03 チャンネル（Pulse/Triangle/Noise/DMC）を使ったフレーム単位の効果音波形・エンベロープ編集と即座の試聴（MOJO-8 実音源で鳴らす）。
5. **BGM トラッカーエディタ**: 4〜5 チャンネルのステップシーケンサ／パターン編集と MOJO-8 実音源によるリアルタイム再生。

### 入出力フォーマットとソース組み込み

* **読み書き形式**:
  * **JSON 形式**（`.fespal.json`, `.feschr.json`, `.fesmap.json`, `.fessfx.json`, `.fesbgm.json`）: 編集・バージョン管理向け。
  * **バイナリ形式**（`.fespal`, `.feschr`, `.fesmap`, `.fessfx`, `.fesbgm`）: ランタイム API（`fes_chr_load_bank_2bpp`, `fes_sfx_load_bank`, `fes_bgm_load` 等）へそのまま渡せるコンパクト形式。
* **ゲームソースへの組み込み手段**:
  1. 言語の直接埋め込み機能でバイナリを読み込む（C23 `#embed`、Rust `include_bytes!`、Zig `@embedFile` 等）。
  2. エディタの「ソース配列エクスポート」または CLI 変換ツール（`fes-pack`）により、C/C++ ヘッダ配列・Rust `const &[u8]`・Zig 配列等へ変換する。

---

## 9. 検証・デモカートリッジ要件

### 9.1 NES 互換性検証テストカートリッジ（`tests/carts/nes_suite`）

ゲーム内メニューから上下＋A ボタンで全テスト項目を順に確認できる診断用カートリッジ（C11 + `sdk/c/fes.h` 製）。ヘッドレス自動テスト（特定フレームのピクセル／PCM ハッシュ比較）にも併用する。

1. **Palette & Backdrop**: 64 色マスターパレット一覧、BG/OBJ 4 サブパレット、index 0 透過検証。
2. **Tile & Attribute Grid**: 8×8 タイル配置と 16×16 属性セル境界の視覚確認。
3. **Scroll & Mirroring**: 4 方向スクロール、Horizontal / Vertical / Single ミラーリング切替。
4. **Sprites & OAM Quirks**: 64 スプライト表示、8×8 / 8×16 モード切替、H/V 反転、BG 背後優先度、9 個横並びによる 8/ライン上限＆オーバーフローフラグ検証。
5. **Raster & Sprite 0 Hit**: スプライト 0 ヒットによる上部固定 HUD＋下部横スクロール、複数スキャンライン分割（波打ち／視差スクロール）。
6. **CHR Bank Switching**: 1 KiB スロット動的アニメーション（水・コイン等）および 4 KiB 全体切替。
7. **APU 5-Channel & Sound Driver**: Pulse1/2（Duty 4 種・Sweep・Envelope）、Triangle（Linear Counter）、Noise（Long/Short）、DMC（サンプル再生・完了コールバック）、および高レベル SFX/BGM 優先借用テスト。
8. **Input, SRAM & Save State**: 1P/2P 全 8 ボタン入力モニター、SRAM 読み書き永続性確認、カウンタ表示によるステート復元決定論性確認。

### 9.2 最小サンプルゲーム（`examples/carts/super_fes_bros`）

スーパーマリオブラザーズ風の 3 ステージ構成横スクロールアクションゲーム（C11 + `sdk/c/fes.h` 製）。

* **ステージ構成（全 3 ステージ）**:
  * **Stage 1-1（地上）**: 基本ジャンプ・ブロック破壊・ハテナブロック・コイン・敵踏みつけ・ゴールポール。
  * **Stage 1-2（地下）**: パレット＆CHR バンク切替による地下テーマ、天井・狭い足場・連続コイン。
  * **Stage 1-3（城）**: 溶岩／リフト・強敵配置・クリア演出（エンディング＋ループ）。
* **活用する FES 機能**:
  * 上部ステータスバー固定（スプライト 0 ヒットまたはスプリットによる画面分割）＋下部横スクロール。
  * 1 KiB CHR バンク切替による背景コイン／ハテナブロックのタイルアニメーション。
  * 高レベル SFX（ジャンプ・コイン・踏破・ダメージ・パワーアップ）＋ ステージ別 BGM。
  * ハイスコア・クリア状態の永続 SRAM 保存。
