# FES (Fantasy Entertainment System)

NES 風のビデオ（PPU）およびオーディオ（APU）制約を備えたファンタジーコンソール。

ハードウェア制約準拠の 8-bit 映像・音声ライブラリ **[MOJO-8](https://github.com/remyroez/mojo-8)** を外部ライブラリとして組み込み、実際のファンタジーコンソール開発における実地試験も兼ねて開発しています。

* **ブラウザ版ライブデモ（GitHub Pages）**: https://remyroez.github.io/fes/

## コンセプト・特徴

* **NES 準拠のハードウェア制約（Powered by MOJO-8）**
  * **ビデオ**: 256×240、8×8 タイル、16×16 アトリビュートセル、64 色マスターパレット、BG 4 / OBJ 4 サブパレット（各 4 色）、64 スプライト（スキャンラインあたり最大 8 個）、ハードウェアスクロール・ラスタ割り込み対応
  * **オーディオ**: 2A03 相当 5 チャンネル（Pulse×2 / Triangle×1 / Noise×1 / DMC×1）、非線形ミキサー、4-step / 5-step フレームシーケンサー、出力フィルタ
  * **ステート保存**: MOJO-8 のゼロアロケーション・決定論的ステートシリアライズによるセーブステート／リワインド基盤
* **マルチプラットフォーム統一実行（全ホスト間セーブステート互換）**
  * 同一の C11 コンソールコア（`libfes` + WAMR + MOJO-8）を **SDL3 デスクトップ（5 種内蔵エディタ＋デバッガ）**、**WebAssembly ブラウザ版（Emscripten）**、**libretro コア（RetroArch）** の全 3 ホストで統一実行。
* **カートリッジ SDK**
  * 公式サポートは C11 の [`sdk/c/fes.h`](./sdk/c/fes.h)。他言語は標準 WASM ABI 経由で理論上利用可能ですが、未検証です。
* **v0.1 の信頼モデル**
  * 現行のデスクトップ／ブラウザホストは UI スレッドからコアを分離していないため、v0.1 は信頼できるカートリッジの実行を前提としています（詳細: [`docs/spec.md`](./docs/spec.md) §3.4）。

## 開発環境・クイックスタート

### Nix Flakes + direnv（推奨）

[`flake.nix`](./flake.nix) で `MOJO-8`・`SDL3`・CMake・Ninja・clang-tools を一括固定しています。

```bash
direnv allow
# または direnv を使わない場合:
nix develop

cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

### Nix を使わない場合（CMake `FetchContent` フォールバック）

C11 / C++20 コンパイラ、CMake 3.21+、Ninja（任意）、SDL3 が揃っていれば、`find_package(mojo8)` が見つからない場合に自動的にピン留め済みコミットから MOJO-8・WAMR・Dear ImGui を取得します。SDL3 を導入せずコアとテスト・CLI のみビルドする場合は `-DFES_BUILD_SDL3_HOST=OFF` を指定してください。

```bash
cmake --preset debug
cmake --build --preset debug
ctest --preset debug

# スタンドアローンホストでテストカートリッジ／サンプルゲームを起動
./build/debug/hosts/sdl3/fes ./build/debug/tests/nes_suite.fes
./build/debug/hosts/sdl3/fes ./build/debug/examples/carts/super_fes_bros/super_fes_bros.fes.png

# 引数なしで起動し、メニューの Editors / Tools からアセットエディタと .fes.png 作成を使う
./build/debug/hosts/sdl3/fes

# .fes.png カートリッジパッケージング CLI
./build/debug/tools/fes-pack/fes-pack --help
```

### ブラウザ版（Emscripten）

Emscripten は既定の devShell とは別の `.#web` に入っています。初回は SDL3・MOJO-8・WAMR・Dear ImGui のソースを取得し、WebAssembly 向けにビルドします。

```bash
# ビルド（index.html / fes.html / fes.js / fes.wasm が build/web/hosts/web/ にできる）
nix develop .#web --command sh -c "cmake --preset web && cmake --build --preset web"

# ローカルで配信し、http://127.0.0.1:8000/ を開く（file:// では動きません）
nix develop .#web --command python3 -m http.server -b 127.0.0.1 -d build/web/hosts/web 8000
```

* `main` ブランチへのプッシュ（または手動実行）により、[`.github/workflows/deploy-pages.yml`](./.github/workflows/deploy-pages.yml) が GitHub Pages（`https://remyroez.github.io/fes/`）へ自動デプロイします。

* Node.js で wasm32 コアを検証する `web-tests` プリセットの実行方法と IndexedDB の手動確認手順は [Web 版のテスト](./docs/web-testing.md) を参照してください。
* `nes_suite` と Super FES Bros. を内蔵しています。画面下のボタンか `File > Built-in Demos` から起動できます。
* 手元のカートリッジは、`File` メニューかドラッグ＆ドロップで読み込みます。セーブデータ・ステート・設定はブラウザの IndexedDB に保存されます。
* デモをビルドし直さず、デスクトップ版のビルド結果を使うには `cmake --preset web -DFES_WEB_DEMO_DIR=build/debug` を指定します。
* Nix を使わない場合は、環境変数 `FES_EMSCRIPTEN_TOOLCHAIN` に emsdk の `Emscripten.cmake` を指定して `web` プリセットを使います（未検証）。デモのビルドには `wasm32` 対応の clang と `wasm-ld` も必要です。

### libretro コア（RetroArch）

通常ビルドで共有ライブラリ `build/<preset>/hosts/libretro/fes_libretro.{dylib,so,dll}` も同時に生成されます（`-DFES_BUILD_LIBRETRO_CORE=OFF` で無効化可、SDL3/ImGui 非依存）。詳細とコアオプションは [`hosts/libretro/README.md`](./hosts/libretro/README.md) を参照してください。

### ローカルの `mojo-8` ツリーで実地試験する場合

`mojo-8` 側の修正を即座に検証したい場合は、`-DFES_MOJO8_SOURCE_DIR` でローカルパスを一時指定できます。

```bash
cmake --preset debug -DFES_MOJO8_SOURCE_DIR=/Volumes/Workspace/repos/github.com/remyroez/mojo-8
cmake --build --preset debug
ctest --preset debug
```

## ドキュメント

* [`docs/cart-quickstart.md`](./docs/cart-quickstart.md) — カートリッジ作成クイックスタート
* [`docs/spec.md`](./docs/spec.md) — 確定仕様書（ハードウェア制約・WASM ランタイム ABI・カートリッジ形式・ホスト仕様）
* [`docs/concept.md`](./docs/concept.md) — 初期コンセプト・ハードウェア仕様・Phase 1 確定論点
* [`docs/architecture.md`](./docs/architecture.md) — アーキテクチャ・モジュール境界設計
* [`docs/mojo8-integration.md`](./docs/mojo8-integration.md) — MOJO-8 組み込み方針・実地試験チェックリスト・フィードバック記録
* [`AGENTS.md`](./AGENTS.md) — 開発体制（Orca オーケストレーション役割分担・モデル切替基準）と作業ルール（開発者・エージェント向け）

## ライセンス

[zlib License](./LICENSE)
