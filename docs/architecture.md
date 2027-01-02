# FES (Fantasy Entertainment System) — アーキテクチャ設計書

ステータス: 確定（v0.1.0 実装反映済み）  
最終更新: 2027-01-02

本書は [docs/spec.md](./spec.md) を実現するためのモジュール境界、C11 コア／C++20 ホスト層の責務分離、WAMR および MOJO-8 の統合設計、ビルド・テスト戦略、ならびに実装マイルストーンを定義する。

---

## 1. 全体アーキテクチャ

FES は **プラットフォーム非依存の C11 コンソールコア（`libfes`）** と、それを駆動する **C++20 ホスト層（SDL3 / Emscripten / libretro）** に厳密に分離する。

```mermaid
flowchart TD
    subgraph Cartridges["カートリッジ (.wasm / .fes / .fes.png)"]
        C_GAME["WASM カートリッジ\n(公式 SDK: C11 sdk/c/fes.h / 他言語は ABI 上可能・未検証)"]
    end

    subgraph Hosts["C++20 ホスト層"]
        H_COMMON["hosts/common\n(ImGui メニュー / デバッガ / 確認ダイアログ / パレット変換)"]
        H_SDL["hosts/sdl3\n(スタンドアローン + 5種内蔵エディタ + FS)"]
        H_WEB["hosts/web\n(Emscripten + WebGL/SDL3 + IndexedDB)"]
        H_RETRO["hosts/libretro\n(RetroArch 極薄コア / UI なし)"]

        H_SDL --> H_COMMON
        H_WEB --> H_COMMON
    end

    subgraph Core["C11 コンソールコア (libfes)"]
        F_CORE["fes_core\n(ライフサイクル / 1フレーム制御)"]
        F_CART["fes_cart\n(.wasm/.fes/.fes.png ローダ / fes.meta)"]
        F_VM["fes_vm\n(WAMR 抽象層 / ABI バインディング / スナップショット)"]
        F_VID["fes_video\n(CHR バンク管理 / ラスタ中継)"]
        F_AUD["fes_audio\n(SFX・BGM ドライバ / 2A03 API)"]
        F_SAVE["fes_save / fes_state\n(永続 SRAM ポリシー / 決定論ステート統合)"]
        F_DBG["fes_debug\n(読み取り専用 PPU/APU/VM インスペクタ API)"]

        F_CORE --> F_CART
        F_CORE --> F_VM
        F_CORE --> F_VID
        F_CORE --> F_AUD
        F_CORE --> F_SAVE
        F_DBG --> F_VID
        F_DBG --> F_AUD
        F_DBG --> F_VM
    end

    subgraph External["外部ライブラリ (非フォーク・境界遵守)"]
        WAMR["WAMR (wasm-micro-runtime)\nC11 インタプリタ"]
        MOJO8["MOJO-8 (mojo8::mojo8)\nNES PPU / APU / State"]
    end

    C_GAME --> F_CART
    H_COMMON --> F_CORE
    H_COMMON --> F_DBG
    H_RETRO --> F_CORE
    F_VM --> WAMR
    F_VID --> MOJO8
    F_AUD --> MOJO8
    F_SAVE --> MOJO8
```

### レイヤー間の厳守ルール

1. **コアは OS / GUI / オーディオドライバへ一切依存しない**
   - `libfes` は標準 C11 ライブラリ、MOJO-8、WAMR のみに依存する（ファイル I/O やダイアログ表示はバイトバッファ渡しまたはホストコールバック経由）。
2. **ホストは MOJO-8 や WAMR の内部を直接触らない**
   - 映像・音声出力、デバッグ情報取得、セーブステート操作はすべて `libfes` の公開 C11 ヘッダ（`include/fes/*.h`）を経由する。
   - 例外はスタンドアローン版内蔵エディタの試聴用プレビューであり、これも `libfes` のプレビュー API（`fes_sound_preview_t`）経由で MOJO-8 を鳴らす。
3. **WASM ランタイムを `fes_vm` の裏へ完全隔離する**
   - WAMR 固有ヘッダ（`wasm_export.h` 等）は `core/src/vm_wamr.c` のみでインクルードし、上位コアやホストへ漏らさない。
   - 公開 API で実現できない処理（自動実行の抑止、グローバル・テーブル・線形メモリの保存と復元）は `core/wamr/fes_wamr_shim.c` に隔離する。WAMR の内部構造体に触れるのはこのファイルだけであり、WAMR 更新時はここを再確認する。

---

## 2. ディレクトリ構成計画

```text
fes/
├── CMakeLists.txt
├── CMakePresets.json
├── flake.nix / flake.lock
├── docs/
│   ├── concept.md
│   ├── cart-quickstart.md        # カートリッジ作成クイックスタート
│   ├── web-testing.md            # Web コアテスト (Node.js) と IndexedDB 手動確認手順
│   ├── spec.md                   # 確定仕様書
│   ├── architecture.md           # 本書
│   └── mojo8-integration.md      # MOJO-8 連携・フィードバックログ
├── core/                         # C11 コンソールコア (libfes)
│   ├── CMakeLists.txt
│   ├── wamr/                     # WAMR のビルド設定と内部アクセス用シム (fes_wamr_shim)
│   ├── include/fes/
│   │   ├── fes.h                 # 公開アンブレラヘッダ
│   │   ├── types.h               # ステータス・設定・コールバック型
│   │   ├── console.h             # 起動・カートリッジ読込・1フレーム実行・入力
│   │   ├── state.h               # セーブステート・永続 SRAM API
│   │   ├── debug.h               # PPU/APU/VM 読み取り専用インスペクタ API
│   │   ├── assets.h              # パレット LUT・内蔵アセットバイナリ検証補助
│   │   └── preview.h             # コンソールなしのサウンドバンク試聴 (fes_sound_preview_t)
│   └── src/
│       ├── core.c                # フレームパイプライン・ライフサイクル
│       ├── cart.c                # .wasm / .fes / .fes.png(feSC) / fes.meta / SHA-256
│       ├── vm_wamr.c             # WAMR 統合・ABI 登録・境界検証・VM スナップショット
│       ├── vm_bindings.c         # "fes" モジュール公開関数の実装本体
│       ├── video.c               # MOJO-8 Video 接続・CHR 1KiB バンク管理・ラスタ
│       ├── audio.c               # MOJO-8 Audio 接続・SFX/BGM ドライバ・2A03 API
│       ├── preview.c             # audio.c のドライバを専用の MOJO-8 コンテキストで動かす試聴 API
│       ├── save.c                # 永続 SRAM 管理・サイズポリシー検証
│       ├── state.c               # セーブステート結合・CRC32・アトミック復元
│       ├── hash.c                # SHA-256・CRC-32・リトルエンディアン入出力
│       ├── assets.c              # CHR 変換・サウンドバンク検証・NES 周期表
│       ├── debug.c               # インスペクタ API・ログ
│       ├── palette_2c02.c        # 標準 NES 64色 RGB888/RGBA8888 LUT
│       └── internal.h            # コア内部構造体定義
├── cmake/                        # 警告設定 (FesWarnings)・カートリッジビルド (FesCart)・Node.js での実行 (FesNode)
├── hosts/                        # C++20 ホスト群
│   ├── imgui/                    # Dear ImGui (docking) の取得とビルド (CMake のみ)
│   ├── common/                   # SDL3 / Emscripten 共通 C++20 + ImGui 層
│   │   ├── session.{hpp,cpp}     # コンソール所有・読込・SRAM・ステート (UI 非依存)
│   │   ├── app_shell.{hpp,cpp}   # メニュー・画面・ホットキー・ダイアログ・フレーム駆動
│   │   ├── debug_ui.{hpp,cpp}    # PPU/APU/OAM/ステート/ログ ImGui ウィンドウ
│   │   ├── ppu_view.{hpp,cpp}    # パターン/ネームテーブルの RGBA 描画・スクロール矩形 (純粋関数)
│   │   ├── display_layout.{hpp,cpp} # 画面の拡大率・アスペクト比・クロップ計算 (純粋関数)
│   │   ├── frame_clock.hpp       # 表示周期 -> 60 Hz フレーム数の変換
│   │   ├── audio_output.{hpp,cpp} # SDL3 オーディオストリームとキュー制御
│   │   ├── input.{hpp,cpp}       # キーボード・ゲームパッド -> 2P 分のボタン
│   │   ├── settings.{hpp,cpp}    # 設定項目と settings.ini 形式の相互変換
│   │   ├── config_file.{hpp,cpp} # 設定ファイルの保存 (差分時のみ・失敗時は間隔を空けて再試行)
│   │   ├── texture.hpp           # RGBA ストリーミングテクスチャ
│   │   ├── file_io.{hpp,cpp}     # ファイル読込・アトミック書込
│   │   ├── shell_extension.hpp   # ホスト固有のメニュー・ウィンドウを app_shell へ追加する拡張点
│   │   ├── json.{hpp,cpp}        # 厳密な JSON 読み書き (依存なし)
│   │   ├── asset_formats.{hpp,cpp} # アセット JSON <-> バイナリ変換 (UI 非依存)
│   │   └── storage.hpp           # 永続ストレージ抽象 (FS / IndexedDB)
│   ├── sdl3/                     # スタンドアローンデスクトップホスト
│   │   ├── main.cpp              # ウィンドウ・メインループ・ネイティブダイアログ
│   │   ├── cli.{hpp,cpp}         # コマンドライン引数
│   │   ├── cart_watcher.{hpp,cpp} # --watch 向けカートリッジ更新監視・デバウンス
│   │   ├── fs_storage.{hpp,cpp}
│   │   ├── file_dialogs.{hpp,cpp} # ネイティブのファイル選択 (結果はメインスレッドへ渡す)
│   │   └── editors/              # 5種内蔵エディタと .fes.png パッケージング
│   │       ├── editor_suite.*    # ShellExtension の実装 (メニュー・未保存確認・D&D)
│   │       ├── workspace.*       # 共有ワークスペース・Undo/Redo・未保存状態・ファイル
│   │       ├── source_export.*   # アセットのソース配列変換 (fes_pack_lib を使用)
│   │       ├── sound_preview.*   # fes_sound_preview_t と専用オーディオストリーム
│   │       ├── tracker.*         # コマンド列 <-> グリッドの可逆変換 (UI 非依存)
│   │       ├── edit_ops.*        # 描画ツールのデータ操作 (UI 非依存)
│   │       ├── packager.*        # .fes.png 生成 (UI 非依存) / packager_ui.*
│   │       ├── editor_ui.* / sound_ui.* / user_files.* # 共通部品
│   │       └── {palette,chr,tilemap,sfx,bgm}_editor.*
│   ├── web/                      # Emscripten ブラウザホスト
│   │   ├── main.cpp              # キャンバス・メインループ・SRAM の確認・ページ非表示時の保存
│   │   ├── idb_storage.{hpp,cpp} # Storage の IndexedDB 実装
│   │   ├── page.{h,js}           # ブラウザ API の窓口 (IndexedDB・ファイル選択・確認・エラー表示)
│   │   ├── shell.html            # ページ本体 (読込表示・D&D の案内・デモのボタン)
│   │   └── sdl3.cmake            # SDL3 の取得とビルド
│   └── libretro/                 # libretro コア (UI なし)
│       └── libretro_fes.c
├── sdk/
│   └── c/
│       └── fes.h                 # ゲーム開発用リファレンス C11 単一ヘッダ SDK
├── tools/
│   └── fes-pack/                 # CLI ツール (.fes.png 生成・アセット配列変換・検証) と、SDL3 ホストのエディタも使う fes_pack_lib
├── tests/
│   ├── mojo8_smoke.c             # MOJO-8 疎通テスト
│   ├── core/                     # C11 コア単体・結合・境界テスト (ctest)
│   ├── hosts/                    # ホスト単体・結合・UI テスト (ctest)
│   └── carts/
│       └── nes_suite/            # NES 互換性検証テストカートリッジ
└── examples/
    └── carts/
        ├── hello/                # 最小サンプルカートリッジ
        └── super_fes_bros/       # マリオ風 3 ステージサンプルゲーム
```

---

## 3. C11 コンソールコア（`libfes`）詳細設計

### 3.1 `fes_console_t` 公開 API 境界

```c
typedef struct fes_host_callbacks {
    /* 64 KiB 超の SRAM 拡張要求時に呼ばれる。true で許可、false で拒否。NULL 時は拒否。 */
    bool (*on_save_resize_request)(size_t requested_bytes, size_t current_bytes, void* user_data);
    /* デバッグログ出力通知（任意） */
    void (*on_log)(const char* utf8_msg, size_t len, void* user_data);
    void* user_data;
} fes_host_callbacks_t;

typedef struct fes_config {
    bool dev_mode;                  /* true: カートリッジ・メモリ・セーブ上限解除 */
    uint32_t frame_budget_ms;       /* 無限ループ保護用フレーム予算（0 でデフォルト） */
    fes_host_callbacks_t callbacks;
} fes_config_t;
```

ホストが毎フレーム呼び出す最小手順：
1. `fes_set_input(console, player, buttons_mask)`
2. `fes_step_frame(console)` — 内部で `fes_update` → サウンドドライバ → `mojo8_step_frame` → `mojo8_video_render` → `mojo8_audio_render` を決定論的に完了する。
3. `fes_get_framebuffer_indices(console)`（256×240 パレットインデックス）または `fes_convert_rgba8888(...)` で画面取得。
4. `fes_get_audio_pcm(console, &out_frames)` で 735 フレーム分のステレオ 16-bit PCM を取得。

**再入規則**: ホストコールバック（`on_log` / `on_save_resize_request`）の中から、コンソールを変更する API（破棄・ロード・アンロード・リセット・フレーム実行・ステート保存／復元・セーブデータの取り込み）を呼ぶと `FES_ERR_BAD_CONTEXT` で拒否する（戻り値のない関数は何もしない）。判定は `fes_console_enter()` に集約する。起動失敗を通知する `on_log` の間も起動フェーズを維持するため、同じ規則が適用される。

**ロードの順序**: 解析 → セーブデータの検証と確保 → 新しい VM の生成とエクスポート検証 → 旧カートリッジの取り外し → 起動。取り外しより後に残る失敗は、カートリッジ自身のトラップだけである。

### 3.2 WAMR 統合とセーブステート設計（`vm_wamr.c`）

* **WAMR ビルド構成**:
  * `WAMR_BUILD_INTERP=1` と `WAMR_BUILD_FAST_INTERP=1`。Emscripten を含む全ターゲットで Fast Interpreter を使う。
    * Emscripten でも Classic Interpreter を選べる（`-DFES_WAMR_FAST_INTERP=OFF`）。どちらもコアのテストに通り、ステート・映像・PCM がデスクトップ版と一致した。Fast の方がわずかに速く（約 0.38〜0.41 ms/フレーム、Classic は約 0.38〜0.42 ms。Apple Silicon の Node.js）、命令予算でトラップする位置もデスクトップ版と揃うため、Fast を既定とする。
  * **Emscripten 向けの調整**（`core/wamr/CMakeLists.txt`。WAMR のソースは変更しない）:
    * WAMR に Emscripten 用のプラットフォームはないため、`linux` を使う。必要な POSIX 関数は Emscripten が提供する。
    * ターゲットは `X86_32` とする。「32 ビット・リトルエンディアン・非整列アクセス可」という意味で選んだもので、x86 のコードは入らない。
    * Emscripten の `<stdio.h>` は `<wasi/api.h>` 経由で WASI の型を宣言し、WAMR の `platform_wasi_types.h` と重複する。後者のインクルードガード `_PLATFORM_WASI_TYPES_H` を定義して読み飛ばす。
  * `WAMR_BUILD_AOT=0`, `WAMR_BUILD_JIT=0`（決定論性・バイナリ軽量化・全ターゲット同一挙動を優先）。
  * `WAMR_BUILD_LIBC_BUILTIN=0`, `WAMR_BUILD_LIBC_WASI=0`（OS 依存インポート完全遮断）。
  * `WAMR_BUILD_BULK_MEMORY=1`（C/Rust/Zig の `memcpy`/`memset` 命令対応）。
* **メモリ境界検証とサンドボックス**:
  * `"fes"` ホスト関数へ渡される `(ptr, len)` はすべて `fes_vm_span()` で検証し（`wasm_runtime_validate_app_addr()` は失敗時に例外を設定してカートリッジをトラップさせるため使用しない）、整数オーバーフロー・境界外アクセスを即座に `FES_ERR_FAULT` として弾く。
  * 通常モードでは線形メモリ最大ページ数を **32 pages（2 MiB）** にクランプする（モジュールが宣言する `min_pages > 32` の場合は通常モードでロード拒否し、開発モードの案内エラーを返す）。
* **WASM 状態のスナップショット（フレーム境界）**:
  * フレーム境界では WASM コールスタックが空であるため、VM 状態は以下の 3 要素で完全に再現できる：
    1. **全グローバル**（LLVM 生成の `__stack_pointer` 等の非エクスポートグローバルを含む）。WAMR の `global_data` 領域を生のまま複製せず、型ごとにリトルエンディアンで記録するため、ホストのエンディアンに依存しない。
    2. **線形メモリの現在ページ数**（`cur_page_count`）および **メモリバイト列本体**（`cur_page_count * 65536` バイト）。
    3. **テーブル要素**と、`data.drop` / `elem.drop` 済みセグメントのフラグ（Reference-types / Bulk-memory により実行中に変化し得るため）。
  * 通常モードではセーブステートの線形メモリ領域を `32 * 65536` バイト（2 MiB）固定枠とし、`cur_page_count` 以降をゼロパディングすることで、`fes_state_size()` をカートリッジ起動中ずっと不変にする（libretro `retro_serialize_size()` 完全適合）。
  * 復元時、現在の `cur_page_count` とステート内 `saved_page_count` が異なる場合は、事前に確保した線形メモリブロックへ差し替えてからメモリとグローバルを上書きする（適用フェーズでは確保を行わないため失敗しない）。
  * CRC-32 は改竄を防がないため、値そのものも適用前に検証する：不変グローバルが現在値と一致すること、参照が存在する関数または null を指すこと、テーブルの大きさが宣言の範囲内であること、アクティブ／宣言的セグメントが破棄済みであること。
* **初期化関数の扱い**: WAMR はインスタンス化の時点で start 関数と `__wasm_call_ctors` 等を実行予算の外で自動実行する。シムはこれを切り離し、エクスポート名ではなく**関数番号**（`fes_wamr_autorun_t`）で保持する。名前を予約しないため、カートリッジのエクスポート名とは衝突しない。型の検査は VM 生成時、つまり旧カートリッジを取り外す前に行う。
* **インポート登録**: 全 `"fes"` 関数を WAMR の raw native 形式 1 種類で受け、`vm_bindings.c` の表（名前・シグネチャ・許可フェーズ・実装）から呼び分ける。ABI 別のアセンブリトランポリンは不要。
* **無限ループ対策**: `WAMR_BUILD_INSTRUCTION_METERING=1` による命令数制限（詳細は spec.md 3.4）。
  * **一括命令は軽減しない**: `memory.fill` / `memory.copy` / `memory.init` / `table.*` は長さによらず 1 命令と数えられる。残り命令数はインタプリタのローカル変数にあり、コアから長さに応じて減算できない。避けるには WAMR へのパッチ、カートリッジのバイトコード書き換え、または一括命令の禁止（主要コンパイラの標準出力が動かなくなる）が必要で、いずれも採らない。ホスト関数が処理するデータ量はコア側で別途制限している（1 フレーム 64 MiB。CHR の更新は表示中の各スロットへの転送量も、サウンドバンクのロードは検証の手間も加算する）。

### 3.3 CHR バンク管理と MOJO-8 アダプタ（`video.c`）

* MOJO-8 の設定は NES 忠実な `pattern_table_count = 2`, `tiles_per_pattern_table = 256` を固定維持する。
* `fes_video` 内部に CHR バンクプール（通常最大 256 バンク × 64 タイル × 16 B 2bpp = 最大 256 KiB）と、現在マップ中の 8 スロット配列 `uint32_t chr_slots[8]` を保持する。
* `fes_chr_map_1k(slot, bank_id)` または `fes_chr_set_tile()` が呼ばれたとき：
  * 既に同一バンクがマップ済みならノーオペレーション（無駄な転送を回避）。
  * 変更があったスロット（64 タイル）のみ 2bpp → 1B/px 展開し、1 スロットにつき 1 回の `mojo8_video_write_pattern_tiles()` で MOJO-8 へ同期する。バンクの一部だけを書き換えたときは、そのバンクを表示中の各スロットへ、変わった範囲だけを送る。
  * ※ 1 スキャンライン途中での CHR バンク切替（ラスタコールバック内）も MOJO-8 の `on_scanline` からそのまま反映可能。1 スロットの同期は約 2.4 µs で、その 6 割は FES 側の 2bpp 展開である（[docs/mojo8-integration.md](./mojo8-integration.md) §6.3）。
* **PPU 状態の正は MOJO-8 だけ**:
  * レジスタ・パレット・マスク・ステータス・ネームテーブル・属性・OAM・アクティブパターンテーブルの写しを FES は持たない。`fes_debug` と `fes_spr_hide` は MOJO-8 v0.1.1 の getter で読む。
  * `fes_video_regs_t` が持つのは MOJO-8 にない情報だけである：フレーム先頭の基準スクロール（スプリットは MOJO-8 のスクロールだけを変え、フレーム末に戻す）、CHR スロット、スプリットと監視の設定。
  * `fes_video_reset()` は電源投入時の値をすべて明示的に書き、MOJO-8 の既定値に依存しない。
  * `fes_video_get_status()` は前フレームの値を返す仕様だが、MOJO-8 は描画開始時にフラグを消す。そこで描画直前の値を `previous_status` に控え、描画開始後のコールバック（ラスタと `fes_on_dmc_finish`）ではそれを返す（ステートには含めない）。

### 3.4 二層オーディオアーキテクチャ（`audio.c`）

* **チャンネル所有権モデル**:
  * 5 チャンネル（Pulse0, Pulse1, Triangle, Noise, DMC）それぞれについて、毎フレーム以下の優先順位で出力を決定する：
    1. **Direct（低レベル API）**: カートリッジが `fes_apu_*` で直接設定したチャンネル（明示的リリースまたは高レベル再生命令まで維持）。
    2. **SFX（高レベル効果音）**: 再生中の効果音のうち最も優先度が高いもの。
    3. **BGM（高レベル音楽）**: 再生中の BGM トラック。
* **デバッガ向けの公開情報（`fes_debug_channel_t`）**:
  * **書き込んだ値**: 周期、デューティ、音量、モード、現在の所有者（Direct/SFX/BGM）。所有権の管理に必要なため FES が保持する。ほかに直近の PCM 波形を公開する。
  * **実際の値**: MOJO-8 v0.1.1 の `mojo8_audio_get_*_status()` で読む。発音中か、周期による消音、スイープ後の周期、音量とエンベロープ、長さ・リニアカウンタの残り、DAC の値、DMC の残りバイト数。
  * DMC サンプル RAM には getter がないため、4 KiB の写しを持つ。

* **試聴 API（`preview.c`）**:
  * SFX/BGM ドライバは `fes_console_t` ではなく `fes_audio_t`（サウンドドライバの状態と、出力先の `mojo8_context_t` への参照）だけに依存する。`fes_sound_preview_t` は同じドライバを、映像のない音声専用の MOJO-8 コンテキスト（VRAM なし、約 4.8 KB）で動かす。APU の設定は共通なので、出力はコンソールとサンプル単位で一致する（`fes_test_preview` で検証）。

### 3.5 セーブステートのアトミック性（`state.c`）

`fes_state_load(console, data, size)` は以下の 2 フェーズで実行し、失敗時にコンソール状態を一切汚さない：
1. **検証フェーズ（無破壊）**: ヘッダマジック・バージョン・カートリッジ SHA-256 一致・全体 CRC-32・各セクション境界・WASM ページ数範囲・CHR バンクインデックス妥当性・サウンドドライバと VM の値を検証。適用に必要なメモリ（デコード用の作業領域、ページ数が異なる場合の線形メモリ、バンク数が異なる場合の CHR バンクプール）もここで確保し、稼働中のバッファには触れない。
2. **適用フェーズ**: まず `mojo8_state_load()`（MOJO-8 自身がアトミック検証を行う）を実行し、成功を確認したうえで FES 内部状態・WASM VM 状態を適用する。MOJO-8 が拒否した場合は確保済みの領域を捨てるだけで元の状態が保たれる。成功後の適用は確保を伴わず、失敗しない。
   * PPU は MOJO-8 のセクションから復元し、全体の再送はしない。ただし、FES が管理する値だけは適用後に書き直す：スプライトオフセット `(0, 0)`、基準スクロール、CHR バンクから展開した 8 スロット分のパターン（一括転送で計約 20 µs）。同様に、DMC サンプル RAM も FES の写しで書き直す。両セクションの内容が食い違う細工されたステートでも、CHR バンクとパターンテーブル、DMC サンプル RAM の写しと実体は必ず一致する。

---

## 4. C++20 ホスト層設計

### 4.1 共通基盤（`hosts/common`）

スタンドアローン（SDL3）とブラウザ（Emscripten）は「内蔵エディタの有無」と「ファイル／ストレージ経路」以外はほぼ同一挙動とするため、以下を C++20 で完全共有する：

* **エミュレーションループ**: 固定 60 Hz アキュムレータ（`frame_clock.hpp`）+ SDL3 オーディオストリーム（一時停止・コマ送り・リセット・開発モード切替対応）。
  * 約 60 Hz のディスプレイで周期の揺らぎにより 0 コマと 2 コマが交互に出ないよう、各表示周期の最初の 1 コマだけ 1/4 フレーム早い実行を許す。処理落ち時は最大 4 コマで打ち切り、追いかけない。
  * 音声キューは 50 ms を目標に再生速度を ±0.5 % 以内で補正し、8 フレーム分を超えたら追加を見送る。ポーズ・リセット・ステートロード・カートリッジ交換時はキューを破棄する。
* **コマンドキュー**: メニューとホットキーは読込・リセット・ステート操作などを直接実行せず、キューへ積む。`AppShell::update()` が ImGui フレームの外、かつ `libfes` のコールバックの外でまとめて実行する。終了が決まったとき、または保存失敗の確認待ちになったときは、残りのコマンドを破棄する。
* **例外**: `Session` とファイル入出力は、メモリ不足を含む例外を操作ごとの失敗へ変換する。`AppShell` もコマンド単位で捕捉し、エラー表示にとどめて実行を続ける。正常終了を経ずに破棄された場合は、デストラクタが SRAM の保存を最後に一度試みる。
* **レイアウト**: `DockSpace` の中央に `Screen` ウィンドウを置き、デバッグウィンドウの既定位置を右（PPU / APU / VM）と下（ログ）に予約する。閉じている間は場所を取らない。配置は `imgui.ini` に、その他の設定（表示・音量・キー割当・ウィンドウ開閉）は `settings.ini` に保存する。どちらも `Storage` 経由でアトミックに置き換え（ImGui 自身のファイル書き込みは使わない）、失敗したら 30 秒空けて再試行し、終了時にもう一度試す。エディタは `Screen` と同じ中央にタブとして開く。
* **画面**: `display_layout` が物理ピクセル単位で矩形を決める。既定は 256×240・1:1・整数倍。8:7 ピクセル比、上下 8 px クロップ、整数倍 OFF を選べる。拡大率が整数でない場合は `SDL_SCALEMODE_PIXELART`（SDL 3.4 以降）で描く。
  * ImGui の座標はポイント単位なので、描画前に `SDL_SetRenderScale()` へ `DisplayFramebufferScale` を渡す（Retina 等の高密度ディスプレイ対応）。
  * `SDL_EVENT_RENDER_DEVICE_RESET` / `SDL_EVENT_RENDER_TARGETS_RESET` では、画面・デバッガ・ImGui の全テクスチャを作り直す。更新に失敗したテクスチャは描かず、次の更新で作り直す。
* **ImGui 基本メニュー**: カートリッジ読み込み、リセット、ステートスロット 0〜9 保存／読込、音声ミュート／音量、入力コンフィグ、表示スケール（整数倍スケーリング対応）、開発モード切替。
* **確認ダイアログ**: `on_save_resize_request` は、ホストが渡す同期関数 `SaveResizePrompt` へ転送する。
  * コールバックは WASM の `fes_save_write()` 実行中に呼ばれ、中断・再開できない。ここで ImGui モーダルを出すには描画ループの入れ子が必要になり、再入の危険があるうえブラウザでは成立しない。そのため **ImGui ではなく、ブロックするネイティブダイアログ**を使う。
  * SDL3 ホストは `SDL_ShowMessageBox` を使う。Enter と Escape はどちらも「拒否」とし、ゲーム操作の誤入力で許可されないようにする。表示できない場合も拒否する。ブラウザ版の方法は §4.4 を参照。
  * カートリッジ名は制御文字を除いて表示し、コールバック内ではコンソールに触れない。C++ 例外は C のコアへ伝播させず、拒否として扱う。
  * ダイアログ表示中のキー解放イベントは届かないため、起動・リセット・コマ送り・通常実行のどの経路でも、閉じた後に入力状態を消去する。
* **ネイティブダイアログ中の停止**: `Platform::is_native_dialog_open` が true を返す間（ファイル選択など）は、コンソールを進めず、音声キューを空にする。閉じたら経過時間と入力状態を捨て、追いかけ実行とキーの押しっぱなしを防ぐ。表示中は全体ショートカットも無効にする。
  * 更新と更新の間に開いて閉じたダイアログ（エディタのものを含む）は、開いた回数 `Platform::native_dialogs_shown` の変化で検出し、同じ後始末をする。
  * 表示中は、直前に予約されたコマンド（コマ送り・リセット・読込など）も実行せず、閉じるまで待たせる。終了だけは待たせず、それより前に予約されたコマンドも含めて実行する。
  * SDL3 ホストの `SdlFileDialogs::is_open()` は、ダイアログの結果を受け取るまで true を返す。選択・キャンセル・エラーのどれでも閉じた扱いになる。結果は別スレッドから届き得るため、開いている数と結果を同じロックで守る。
* **SRAM の永続化**: カートリッジの起動前に `fes_load_cartridge_with_save()` で渡す（`fes_save_import()` では `fes_init()` に間に合わない）。書き込みは変更がある場合だけで、`fes_save_commit` 要求時（最短 1 秒間隔。起動・リセット中の要求も含め、一時停止中でも回収する）、カートリッジ交換・取り外し・終了時に行う。
  * 保存できないときは交換・終了を中止し、「再試行 / 破棄 / キャンセル」を確認する。既存の SRAM が読めないときは、空データで上書きしないようロードを拒否する。
* **ステートスロットの画面**: `libfes` のステートは画面を含まないため、スロットファイルの末尾に `FESPIC01`（8 バイト）と 256×240 のパレット番号（61,440 バイト）を付け、一時停止中のロードでも保存時の画面を表示する。`fes_state_load()` は余分な末尾を無視する。この付加データがないファイルもロードでき、次のフレームまで黒画面になる。
* **カートリッジのサイズ**: 通常モードは SDL3 / Web ホスト共通で 256 MiB 上限（libretro はフロントエンド側依存）。開発モードはデスクトップ版のみ無制限（ホスト RAM 許容範囲）、ブラウザ版は 256 MiB 上限（`spec.md` §3.4、§4.4）。巨大な無関係のファイルをメモリへ読まないよう、先頭のマジックだけを先に検査する。
* **リロードとファイル監視（`--watch`）**: `File > Reload`（`Ctrl+Shift+R` / `Cmd+Shift+R`）で現在のカートリッジをクリーンリロードする（ロード成功時は直前のロード失敗ダイアログを自動で閉じる）。デスクトップ版で `--watch` を指定すると、`hosts/sdl3/cart_watcher` がロード済みカートリッジのサイズ・更新時刻の変化を監視し、200 ms 安定してから自動でリロードを要求する（ネイティブダイアログ・モーダル・終了確認中は保留）。
* **デバッグウィンドウ群**:
  * PPU インスペクタ（パターンテーブル 0/1 テクスチャ、ネームテーブル 2 画面＋スクロール枠、64色＆サブパレット、OAM 64 エントリ表）
  * APU インスペクタ（5 チャンネル状態、Direct/SFX/BGM 所有表示、スイープを反映した周期と周波数、音量・エンベロープ・カウンタ・DAC の実際の値、オシロスコープ波形表示）。文字列への変換は ImGui に依存しない `apu_view` に分け、`fes_test_host_logic` で検証する
  * VM / ステートインスペクタ（WASM メモリ使用ページ数、フレーム数、セーブステートサイズ、SRAM 使用量、デバッグログコンソール）

* **拡張点（`ShellExtension`）**: `Platform::extension` に渡した実装が、メニュー・中央のタブ・キーボードの占有・ドロップされたファイル・終了確認・テクスチャ再作成を受け持つ。`hosts/common` はエディタを参照しないため、渡さないホスト（ブラウザ版）はエディタをコンパイルしない。

### 4.2 スタンドアローン版のファイル配置

既定は `SDL_GetPrefPath("fes", "fes")`、`--data-dir <dir>` で変更できる。書き込みは一時ファイルを同期してからリネームする。

```text
<data-dir>/
├── imgui.ini / settings.ini
└── carts/<識別キー>/
    ├── save.srm
    └── slot0.state 〜 slot9.state
```

識別キー（`fes_cart_info_t::key`）はカートリッジ由来なので信用しない。英小文字・数字・`-`・`_`・途中の `.` 以外は `%XX` へ変換し、パストラバーサルと、大文字小文字を区別しないファイルシステムでの衝突、Windows の予約名を防ぐ。

読み書きの前に実パス（シンボリックリンク解決後）を求め、データディレクトリの実パスの外へ出る場合は拒否する。データディレクトリ自体がリンクであることは許す。

`fes-pack` の出力も、同じディレクトリの一時ファイルへ書き終えてからリネームする。入力（`--cover` を含む）と同じファイルへの出力は、別名やリンク経由でも拒否する（POSIX はデバイスと inode、Windows はボリュームシリアル番号とファイル ID で比較）。`embed --name` は、出力言語の予約語・処理系の予約識別子・標準ヘッダの定義名を拒否する。

エディタの保存先はユーザーが選んだファイルなので、`fes-pack` と同じ出力処理を使う（一時ファイルからの置き換え。リンクと権限は維持する）。

### 4.3 内蔵エディタ（`hosts/sdl3/editors`）

* **データの流れ**: 各エディタは `AssetWorkspace` の `Document<T>` を `change()` で書き換える。`Document` は変更ごとに一意なリビジョン番号を持ち、未保存判定とグリッドのキャッシュに使う。マウスやウィジェットを離すまでの変更は 1 つの Undo にまとめる。
* **保存済みの印**: `Document` は「最後に保存・読込したアセットファイル」と「ワークスペースファイル」の版を別々に記録する。アセットは最後に保存した版と異なれば未保存。ワークスペースはそれに加え、ファイルを持つ場合はその内容と異なるアセットがあれば未保存とする。
* **失われる変更の確認**: 新規作成・読込・D&D・終了は `EditorSuite` の `Action` として順番に処理し、対象に未保存の変更があれば保存・破棄・中止を尋ねてから実行する。終了時のアセット破棄の承認は `app_shell` の終了要求が保持し、続く SRAM の保存失敗の確認でもう一度尋ねない。
* **ショートカット**: 文字入力中とモーダル表示中は、`app_shell` の全体ショートカット（`Ctrl` / `Cmd` + `O` / `R` など）を無効にする。`Ctrl+Shift+R`（`Cmd+Shift+R`）のカートリッジリロードは、エディタにフォーカスがある間も無効とする。
* **依存の向き**: `hosts/common` は `tools/fes-pack` に依存しない（Web ホストは `FES_BUILD_TOOLS=OFF` でもビルドする）。`fes_pack_lib` を使うのは `hosts/sdl3` だけ。
* **トラッカー**: 正本は常にコマンド列。グリッドで完全に同じ音として表せる場合だけ変換し、表せない場合は理由を示してコマンド列の編集に切り替える。変換前後の PCM 一致を乱数テスト（`fes_test_tracker`）で確認する。
* **音声**: 試聴は専用の `AudioOutput` を持ち、最初の再生時に開く。選択中の 1 音だけをバンクにするため、他の音の不備に影響されない。
* **ファイル選択**: `FileDialogs` インターフェース越しに使い、テストでは偽の実装に差し替える。拡張子を補った結果が既存ファイルになる場合は、上書きせずエラーにする。

### 4.4 ブラウザ版（`hosts/web`）

`AppShell` と `Session` をそのまま使い、エディタは含めない。`Platform` には内蔵デモの一覧（`demos`）を渡し、`can_quit = false` で終了メニューを隠す。

* **ストレージ**: Emscripten の IDBFS は使わない。同期のたびに、他のタブが保存したファイルを消してしまうためである。代わりに IndexedDB（データベース `fes`）を直接使い、起動時に全ファイルをメモリへ読み込む。読み取りはメモリから返し、書き込みはメモリと IndexedDB の両方へ行う。
  * **他のタブとの同期**: 書き込みが確定したら、項目名を `BroadcastChannel` で知らせ、受け取ったタブはその項目を読み直す。未確定の変更がある項目は通知で上書きせず、確定した後に読み直す。同じ項目を複数のタブが変更した場合は、最後に確定した書き込みが残る。
  * **書き込みの分離**: トランザクションは項目ごとに分ける。ただし Chrome は、小さい書き込みの確定前に大きい書き込みが並ぶと、小さい方まで容量超過で中止する（実測）。そのためステートは他の書き込みが終わるまで待たせ、SRAM と設定は待たせない。
  * **失敗時**: 書けなかった変更はメモリに残し、10 秒ごとと、ページが隠れるときに、SRAM・設定・ステートの順で再試行する。失敗はエラーダイアログで、回復は短い通知で知らせる。未保存のままページを離れようとすると、ブラウザが確認を出す。接続が切れた場合はつなぎ直す。
  * 名前は `config/…`、`save/<識別キー>`、`state/<スロット>/<識別キー>`。ステートの中身はデスクトップ版のファイルと同じ形式である。
  * IndexedDB が使えない場合（例外・エラー・10 秒間の無応答）も、メモリだけを使って起動し、保存できないことをエラーダイアログで知らせる。
  * タブが隠れるとき（`SDL_EVENT_WINDOW_HIDDEN` / `SDL_EVENT_TERMINATING`）に SRAM・設定・レイアウトを保存する。タブを閉じる操作には割り込めないためである。
* **SRAM の確認**: `window.prompt()` で `allow` と入力した場合だけ許可し、キャンセルや空欄は拒否する。`window.confirm()` は Enter で許可されるが、Enter は Start ボタンでもあり、誤って許可しやすい。
* **ファイル選択**: `<input type="file">` を使う。開いている間は `is_native_dialog_open` が true になり、ゲームが止まる。`cancel` イベントが届かない場合に備え、ページへの次のクリックやキー入力でも閉じたとみなす。
* **ファイルの読込**: ファイル選択と D&D は同じ経路（`page.js` の `FesPicker`）を通る。SDL の D&D 処理は、中身を確かめずに全体を読み、コピーも消さないため使わない。先頭 8 バイトとサイズ（256 MiB まで）を調べてから読み込み、ファイルごとに固有のディレクトリ `/cartridges/<番号>/` へ置く。`File > Reload` の対象と読込待ちのもの以外は、`AppShell::needs_file()` で判定して削除する。
* **WebGL コンテキストの喪失**: メインループを止め、SRAM・設定・レイアウトの保存を試み、ページに理由を表示する。例外で止まる場合も同じ。その後に保存の失敗が分かった場合も、ページに追記する。
* **音声**: ブラウザは操作があるまで音を出さない。最初のクリックかキー入力で `AudioContext` を再開する。
* **キャンバス**: 大きさは CSS の `!important` で指定する。高密度ディスプレイで `SDL_CreateRenderer()` がウィンドウを作り直すと、SDL がキャンバスのインラインスタイルを 1×1 にするためである（SDL 3.4.22 で確認）。
* **内蔵デモ**: `nes_suite.fes` と `super_fes_bros.fes.png` を `fes.wasm` に埋め込む。リンカはターゲット名をモジュール名として書き込むため、`nes_suite` のターゲット名は `tests/` と同じにする。異なると SHA-256 が変わり、デスクトップ版のステートを読めない。
* **制限**: タッチ操作用のボタンはない。`Ctrl+R` など、アプリが使うキーはブラウザに渡らない（`F11` と `F12` は渡す）。

### 4.5 ターゲット別差分

| ターゲット | レンダリング / 音声 | ストレージ | 固有機能 |
| :--- | :--- | :--- | :--- |
| **`hosts/sdl3`** | SDL3 + ImGui (`imgui_impl_sdl3` + `imgui_impl_sdlrenderer3`) | ローカル FS（OS 標準データディレクトリ） | 5 種内蔵エディタ、JSON/バイナリ/ソース配列エクスポート、`.fes.png` パッケージング |
| **`hosts/web`** | Emscripten + SDL3 + ImGui（`hosts/sdl3` と同じ `SDL_Renderer` バックエンド） | IndexedDB（`page.js` から直接使用。§4.4） | ファイルピッカー・D&D 読込、内蔵デモ、エディタ除外 |
| **`hosts/libretro`** | RetroArch (`RETRO_PIXEL_FORMAT_XRGB8888`, `audio_batch_cb`) | RetroArch 管理 SRAM / ステート | ImGui 不使用、`libfes` 静的リンクのみ |

---

## 5. 依存管理・ビルド・ツールチェーン設計

* **Nix Flakes (`flake.nix`)**:
  * 既存：`cmake`, `ninja`, `pkg-config`, `python3`, `clang-tools`, `gitleaks`, `mojo8`, `sdl3`。
  * カートリッジビルド用の `wasm32` ツールチェーン：`llvmPackages.clang-unwrapped` と `lld` を環境変数 `FES_WASM_CLANG` / `FES_WASM_LD` で渡し、`cmake/FesCart.cmake` の `fes_add_cart()` が使用する。見つからない環境では該当テストだけを省略する。ソースごとにコンパイルし、コンパイラが出力する依存情報（`-MMD -MF` と `DEPFILE`）を Ninja に渡すため、カートリッジ独自のヘッダーや `fes.h` を変更しても再ビルドされる。
  * ブラウザ版は別の `devShells.web`（`cmake`, `emscripten`, `ninja`, `nodejs`, `python3` とカートリッジ用の clang / lld）を使い、既定の devShell を重くしない。Emscripten はキャッシュへライブラリを追加するが、Nix ストアは読み取り専用なので、`shellHook` が `build/emscripten-cache-<バージョン>` へ複製して `EM_CACHE` に設定する。Nixpkgs の Binaryen は Emscripten の想定より新しく、リンクのたびに警告が出るため、`EMCC_CFLAGS=-Wno-version-check` でこの警告だけを消す。
* **ブラウザ版のビルドと配信**:

  ```bash
  nix develop .#web --command sh -c "cmake --preset web && cmake --build --preset web"
  nix develop .#web --command python3 -m http.server -b 127.0.0.1 -d build/web/hosts/web 8000
  # http://localhost:8000/fes.html を開く
  ```

  * 成果物は `fes.html` / `fes.js` / `fes.wasm` の 3 ファイル。スレッドを使わないため、COOP / COEP などの特別なヘッダは要らない。
  * `web` プリセットは `FES_BUILD_WEB_HOST=ON` とし、テスト・CLI・SDL3 ホストは既定で OFF にする。デモは自動でビルドする。`FES_WEB_DEMO_DIR` にビルド済みのディレクトリ（`build/debug` など）を渡すと、それを使う。
  * C++ の例外は `-fwasm-exceptions` で有効にする。ホストが例外を操作ごとの失敗へ変換するためである。
  * `-DFES_BUILD_TESTS=ON` を付けると、コアのテストを Node.js で実行できる（`ctest --test-dir build/web`）。
* **外部 C/C++ 依存の解決（CMake）**:
  * `mojo8`: 現行の 3 段階解決（`FES_MOJO8_SOURCE_DIR` → `find_package(mojo8)` → `FetchContent`）を維持。
  * `WAMR`: コミットハッシュ固定の `FetchContent`（オフライン／Nix 化を見据え `FES_WAMR_SOURCE_DIR` 上書きオプションも併設）。
  * `Dear ImGui`: `docking` ブランチの **v1.93.1-docking**（コミット `144727fad6ded3055d388dadc4072c9c25ee1891`）に固定した `FetchContent`。`FES_IMGUI_SOURCE_DIR` でローカルソースへ差し替えられる。`FES_BUILD_SDL3_HOST`（デスクトップの既定）か `FES_BUILD_WEB_HOST`（Emscripten の既定）が有効なときだけ取得する。レイアウト初期化に内部 API の `DockBuilder`（`imgui_internal.h`）を使うため、更新時は `app_shell.cpp` を再確認する。
  * `SDL3`: `find_package(SDL3 CONFIG REQUIRED)`。SDL3 がない環境でコアだけをビルドするには `-DFES_BUILD_SDL3_HOST=OFF` を指定する。ブラウザ版は 3.4.22（コミット `4efb4a0d95e8187a77f2574d197e6843e483c5bf`）に固定した `FetchContent` で取得し、`FES_SDL3_SOURCE_DIR` でローカルソースへ差し替えられる。
  * JSON パーサ（ホスト層のみ）: 小規模な専用実装（`hosts/common/json`）。外部依存はない（C11 コア内 `fes.meta` 抽出は外部依存なしの最小 JSON スキャナで実装し、`libfes` を極小に保つ）。
* **ホストのテスト（`tests/hosts`）**: ウィンドウを開かずに `ctest` で実行する。純粋ロジック・ファイル保存・`Session` の単体テストに加え、`fes_test_app_shell` が SDL の dummy ドライバとソフトウェアレンダラで UI 全体を動かす。引数にカートリッジと出力先を渡すと各画面を BMP に保存する。`fes_test_editors_ui` は同じ方法で 5 エディタとパッケージング画面を操作する（引数は BMP の出力先）。
* **警告・サニタイザ規律**:
  * C11 コアは `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion` + `debug`/`sanitize` プリセットで `-Werror`。
  * C++20 ホストは `-std=c++20 -Wall -Wextra -Wpedantic`。
  * WAMR / ImGui 等の外部ソースは `SYSTEM` インクルードかつ外部ターゲット側警告分離とし、自前コードの `-Werror` を厳守する。
  * `sanitize` プリセットは自前コードに ASan / UBSan を適用する。**WAMR は UBSan の対象外**（`-fno-sanitize=undefined`）で、ASan だけを適用するため、WAMR 内部の未定義動作は検出されない。
  * `find_package` で見つかるビルド済みの MOJO-8（Nix devShell の既定）は、どちらのサニタイザでも計装されない。計装するには `FES_MOJO8_SOURCE_DIR` でソースからビルドする。
  * macOS では LeakSanitizer が既定で無効なので、リークも検査するには `ASAN_OPTIONS=detect_leaks=1 ctest --preset sanitize` を使う（Nix の clang が必要）。
  * `core/wamr/fes_wamr_shim.c` は WAMR の内部ヘッダーが必要とするため、C11 の**言語拡張を有効**にしてビルドする。それ以外のコアは拡張なしの `-std=c11` とする。

---

## 6. マイルストーンとオーケストレーション体制

`AGENTS.md` の 3 エージェント体制（Leader: Gemini Neon / Main Impl: Claude Code / Test & Audit: Codex）で以下の段階的マイルストーンを進行する。

| マイルストーン | ゴール | 主な成果物 |
| :--- | :--- | :--- |
| **M1: 仕様・設計確定（完了）** | 実行モデル・ABI・カートリッジ形式・ホスト境界の合意 | `docs/spec.md`, `docs/architecture.md`, `docs/mojo8-integration.md` 更新 |
| **M2: C11 コア + WAMR + テストカートリッジ（完了）** | ヘッドレスで WASM カートリッジが動作し、全 PPU/APU/CHR/SRAM/ステート検証が `ctest` (debug + sanitize) で通る | `core/` (`libfes`), `sdk/c/fes.h`, `tests/carts/nes_suite`, コア単体/結合テスト, Codex メモリ＆決定論監査 |
| **M3: SDL3 + ImGui スタンドアローン（プレイ＆デバッガ）（完了）** | デスクトップで `nes_suite` が遊べ、メニュー・ステート S/L・SRAM 確認ダイアログ・PPU/APU デバッガが動く | `hosts/common/`, `hosts/sdl3/`（プレイ＆デバッグ機能）, `tools/fes-pack`（`.fes.png` 生成） |
| **M4: 内蔵エディタ + サンプルゲーム（完了）** | 5 種内蔵エディタ（JSON/バイナリ/配列変換）と、マリオ風 3 ステージゲームが完成 | `hosts/sdl3/editors/`, `examples/carts/super_fes_bros/` |
| **M5: Emscripten + libretro + 総合監査（完了）** | ブラウザ版と RetroArch コアが動作し、全ホスト間セーブステート互換を確認、MOJO-8 フィードバックを総括 | `hosts/web/`, `hosts/libretro/`, Codex 総合セキュリティ／UB／互換性監査 |
