# FES (Fantasy Entertainment System)

NES 風のビデオ（PPU）およびオーディオ（APU）制約を備えたファンタジーコンソール。

ハードウェア制約準拠の 8-bit 映像・音声ライブラリ **[MOJO-8](https://github.com/remyroez/mojo-8)** を外部ライブラリとして組み込み、実際のファンタジーコンソール開発における実地試験も兼ねて開発しています。

## コンセプト・特徴（予定）

* **NES 準拠のハードウェア制約（Powered by MOJO-8）**
  * **ビデオ**: 256×240、8×8 タイル、16×16 アトリビュートセル、64 色マスターパレット、BG 4 / OBJ 4 サブパレット（各 4 色）、64 スプライト（スキャンラインあたり最大 8 個）、ハードウェアスクロール・ラスタ割り込み対応
  * **オーディオ**: 2A03 相当 5 チャンネル（Pulse×2 / Triangle×1 / Noise×1 / DMC×1）、非線形ミキサー、4-step / 5-step フレームシーケンサー、出力フィルタ
  * **ステート保存**: MOJO-8 のゼロアロケーション・決定論的ステートシリアライズによるセーブステート／リワインド基盤
* **段階的なマルチプラットフォーム展開**
  * 初期ホストは **SDL3** を軸に構築し、将来的に **WebAssembly（ブラウザ実行）** および **libretro コア（RetroArch）** 対応も見据えた境界設計を行う。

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

### ローカルの `mojo-8` ツリーで実地試験する場合

`mojo-8` 側の修正を即座に検証したい場合は、`-DFES_MOJO8_SOURCE_DIR` でローカルパスを一時指定できます。

```bash
cmake --preset debug -DFES_MOJO8_SOURCE_DIR=/Volumes/Workspace/repos/github.com/remyroez/mojo-8
cmake --build --preset debug
ctest --preset debug
```

## ドキュメント

* [`AGENTS.md`](./AGENTS.md) — 開発体制（Orca オーケストレーション役割分担・モデル切替基準）と作業ルール
* [`docs/spec.md`](./docs/spec.md) — 確定仕様書（ハードウェア制約・WASM ランタイム ABI・カートリッジ形式・ホスト仕様）
* [`docs/architecture.md`](./docs/architecture.md) — アーキテクチャ・モジュール境界設計
* [`docs/concept.md`](./docs/concept.md) — 初期コンセプト・ハードウェア仕様・Phase 1 確定論点
* [`docs/mojo8-integration.md`](./docs/mojo8-integration.md) — MOJO-8 組み込み方針・実地試験チェックリスト・フィードバック記録

## ライセンス

[zlib License](./LICENSE)
