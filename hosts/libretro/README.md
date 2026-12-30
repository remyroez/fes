# FES libretro コア

RetroArch で FES の `.wasm`、`.fes`、`.fes.png` を再生できます。PNG はカートリッジを埋め込んだものに限ります。

## ビルドと起動

リポジトリのルートから実行します。

```sh
nix develop
cmake --preset debug -DFES_BUILD_LIBRETRO_CORE=ON
cmake --build --preset debug --target fes_test_libretro
ctest --preset debug -R '^fes_test_libretro$'
retroarch -L build/debug/hosts/libretro/fes_libretro.dylib build/debug/tests/nes_suite.fes
```

Linux では `.so`、Windows では `.dll` を指定します。メニューからは「コアをロード」で `fes_libretro` を選び、「コンテンツをロード」でカートリッジを開きます。
コアだけをビルドする場合は `--target fes_libretro` を指定します。SDL3 ホストは `-DFES_BUILD_SDL3_HOST=OFF` で省けます。

## 操作と表示

RetroPad の十字キー、A、B、Select、Start を 2 人分使えます。映像は 60 fps の XRGB8888、音声は 44.1 kHz のステレオです。クイックメニューのコアオプションは次のフレームから反映されます。

| オプション | 既定値 | 変更時の動作 |
| --- | --- | --- |
| Crop Overscan (`fes_overscan_crop`) | `disabled` で 256×240 | `enabled` で上下を 8 px ずつ切り、256×224 にする |
| Aspect Ratio (`fes_aspect_ratio`) | `1:1` で正方形ピクセル | `ntsc` で表示全体を 4:3 にする |

## 保存

- RetroArch が管理する `.srm` は 64 KiB 固定です。拡張要求は `FES_ERR_LIMIT` で拒否します。
- コアは `libfes` の SRAM を直接公開します。ロード後に RetroArch が書き込んだ内容が起動直後と異なる場合、初回フレームまたはそれ以前のステート保存時に取り込み、VM を再初期化します。これにより `fes_init()` で読み取る記録も初回画面に反映されます。
- ステートは通常モードの `libfes` 形式で、SRAM は含みません。ステートを戻しても永続データは維持されます。初回フレーム前にステートを復元したときは、その地点から再開します。

[libretro.h](https://github.com/libretro/RetroArch/blob/cc846f85751c34d1e426ab5e4eb6f0a2d15bf964/libretro-common/include/libretro.h) は RetroArch チームの MIT ライセンスです。ライセンス本文はヘッダ冒頭にあります。
