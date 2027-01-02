# FES カートリッジ クイックスタート

C11 で書いた最小カート [`examples/carts/hello/hello.c`](../examples/carts/hello/hello.c) を、ビルドして動かし、書き換えて、アセットを組み込むまでの手順です。コマンドはリポジトリのルートで実行します。公式サポートは C11 のみです（C++ は未検証）。

## 1. 準備

必要なのは wasm32 ターゲットを持つ `clang` と、リンカの `wasm-ld` です。

- **Nix**: `nix develop`（または `direnv allow`）。wasm32 用の clang は PATH に載らず、`$FES_WASM_CLANG` と `$FES_WASM_LD` で渡されます。
- **Nix 以外**: LLVM の `clang` と `lld`（`wasm-ld`）を入れます。`clang --print-targets` に `wasm32` が出れば使えます（Apple 標準の clang には含まれません）。CMake には環境変数 `FES_WASM_CLANG` / `FES_WASM_LD` で場所を指定できます。

## 2. 最小カートの構成

`hello.c` は全体を通して読める長さです。十字キーで顔のスプライトを動かし、A / B で音が鳴ります。

```c
#define FES_IMPLEMENT_MEM
#include <fes.h>

FES_CART_META("{\"schema\":1,\"id\":\"org.fes.hello\",\"title\":\"Hello FES\",\"version\":\"0.1.0\"}");

FES_EXPORT(fes_init) void fes_init(void) { /* 電源投入・リセット時に 1 回 */ }
FES_EXPORT(fes_update) void fes_update(void) { /* 毎秒 60 回 */ }
```

- **`FES_EXPORT`**: コンソールが呼ぶ関数をエクスポートします。`fes_init` と `fes_update` は必須です。
- **`FES_IMPLEMENT_MEM`**: libc がないので、コンパイラが自分で呼ぶことのある `memcpy` / `memset` などを SDK に用意させます。**ソースファイル 1 つだけ**で定義します。
- **`FES_CART_META` の `id`**: セーブデータとセーブステートは `id` ごとに保存されます。省略するとカートのハッシュが代わりになるため、**再ビルドするたびに別のゲーム扱い**になり、セーブが引き継がれません。最初に決めて、変えないでください。英数字で始まる、英数字・`-`・`_`・`.` の 64 文字以内です。`save_bytes` などの項目は [`spec.md` §5.2](./spec.md) を参照してください。

自分のゲームを始めるときは `examples/carts/hello/` をコピーし、`id`・`title`・ターゲット名を変えます。

## 3. ビルド

### 手動（1 コマンド）

Nix devShell の場合:

```sh
"$FES_WASM_CLANG" --target=wasm32-unknown-unknown -std=c11 -O2 -ffreestanding \
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -mbulk-memory -I sdk/c \
    -nostdlib "-fuse-ld=$FES_WASM_LD" \
    -Wl,--no-entry -Wl,--export-memory -Wl,-z,stack-size=16384 \
    -o hello.fes examples/carts/hello/hello.c
```

Nix 以外では `"$FES_WASM_CLANG"` を `clang` に置き換え、`"-fuse-ld=$FES_WASM_LD"` を外します。`.fes` の中身は WebAssembly そのものです。

### CMake（`fes_add_cart`）

このリポジトリのビルドに含まれています。

```sh
cmake --preset debug
cmake --build --preset debug
# -> build/debug/examples/carts/hello/hello.fes
```

[`examples/carts/hello/CMakeLists.txt`](../examples/carts/hello/CMakeLists.txt) の要点は次のとおりです。

```cmake
fes_add_cart(hello hello.c)   # hello.wasm を作る。ソースは複数指定できる
```

`fes_add_cart` の出力は `.wasm` で、`hello` ではこれを `hello.fes` にコピーしています。ヘッダの変更も自動で追跡されます。wasm32 ツールチェーンがない環境では、警告を出してカートとそのテストを省きます。

スモークテスト: `ctest --preset debug -R fes_cart_hello`

## 4. 実行と反復開発

### SDL3 ホスト

```sh
./build/debug/hosts/sdl3/fes build/debug/examples/carts/hello/hello.fes
# ビルド出力を自動監視してリロードする場合:
./build/debug/hosts/sdl3/fes --watch build/debug/examples/carts/hello/hello.fes
```

キーは矢印（または WASD）が十字、X が A、Z が B、Enter が Start です。

1. `hello.c` を編集して保存する。
2. `cmake --build --preset debug`（手動ビルドなら上のコマンド）。
3. ホストで `File > Reload`（`Ctrl+Shift+R`、macOS は `Command+Shift+R`）。`--watch` 指定時は最初のロード成功後からファイルを監視し、ビルド完了後に自動でリロードされます。起動し直さずに新しいカートが読み込まれます。

確認に使える機能:

- `Debug` メニュー: パターンテーブル、ネームテーブル、パレット、スプライト、APU、波形、ログなど。
- `fes_log_str("...")`: ログに文字列を出します。
- `Space`（または `P`）で一時停止、`F10` で 1 フレーム送り、`Ctrl+R`（macOS は Command+R）でリセット、`F5` / `F7` でステートの保存と読込。

API の多くは失敗すると負の `FES_ERR_*` を返し、何も変更しません。画面に出ないときは戻り値を確認してください。

### ブラウザ版

[ブラウザ版](https://remyroez.github.io/fes/)のページに `.fes` / `.fes.png` をドラッグ＆ドロップするだけで動きます（`File > Open Cartridge...` でも可）。再ビルドしたら、もう一度ドロップしてください。

## 5. 内蔵エディタとアセット組み込み

SDL3 ホストを引数なしで起動し、`Editors` メニューからパレット・CHR・タイルマップ・SFX・BGM の各エディタを開きます。

ルールは **編集元は JSON、カートに組み込むのはバイナリ** です。

| 段階 | 形式 | 操作（各エディタの `File` メニュー） |
| --- | --- | --- |
| 編集・Git 管理 | `.feschr.json` など | `Save as JSON...` |
| 組み込み | `.feschr` などのバイナリ | `Save as Binary...` または `Export Source Array...` |

バイナリを C の配列にするには `Export Source Array...` を使うか、`fes-pack embed` を使います（同じ実装です）。

```sh
./build/debug/tools/fes-pack/fes-pack embed player.feschr --lang c --name player_chr -o player_chr.h
```

生成したヘッダを `#include` して API に渡します。CHR は `fes_chr_load_bank_2bpp`、効果音は `fes_sfx_load_bank`、音楽は `fes_bgm_load` にそのまま渡せます。パレット（`.fespal`）とタイルマップ（`.fesmap`）はヘッダ付きなので、[`spec.md` §8.2 / §8.4](./spec.md) のオフセットからデータを取り出して渡します。

### `.fes.png` にまとめる

カートを埋め込んだ PNG です。画像として見えて、そのまま起動できます。

```sh
./build/debug/tools/fes-pack/fes-pack pack build/debug/examples/carts/hello/hello.fes -o hello.fes.png
# カバー画像を指定する場合は --cover cover.png を追加
```

GUI では `Tools > Package .fes.png...` です。

## 6. 次のステップ

- [`sdk/c/fes.h`](../sdk/c/fes.h): 全 API と定数。
- [`docs/spec.md` §4](./spec.md): 各 API の仕様（エラー、ラスタ効果、サウンド形式、セーブ）。
- [`examples/carts/super_fes_bros/`](../examples/carts/super_fes_bros/): スクロール、画面分割、BGM、セーブを使った完成ゲーム。
