# nes_suite — NES 互換性検証テストカートリッジ（`docs/spec.md` §9.1）

- ビルド成果物: `build/<preset>/tests/nes_suite.fes`
- ヘッドレス検証: `ctest --preset debug -R fes_cart_nes_suite`
- ファイル: `nes_suite.c`（カートリッジ）、`test_nes_suite.c`（テストドライバ）、`tests/CMakeLists.txt`（登録）

## 操作

メニュー: 上/下/Select で選択、A/Start で開始。各テストは B か Start でメニューへ戻る。
8 番だけは全ボタンを監視するため **Select+Start 同時押し**で戻る（仕様の「B（または Start）」からの意図的な差異）。

| # | テスト | 操作 | ヘッドレス検証内容 |
|---|--------|------|--------------------|
| 1 | Palette & Backdrop | A: 背景色切替 | 64 色すべてが描画され配置が正しい。index 0 が背景色を透過 |
| 2 | Tile & Attribute Grid | A: 市松/列/行、左右: 16×16 枠 / 8×8 タイル | 属性値、切替ごとの画面変化 |
| 3 | Scroll & Mirroring | 十字: スクロール、A: V→Single→H、Select: 自動 | スクロール値とラップ、3 モードの画面差、HUD 固定 |
| 4 | Sprites & OAM | A: 8×8/8×16、左右: 最下段 8/9 個 | 64 個表示、反転・優先度、9 個目の欠落、オーバーフローフラグの ON/OFF |
| 5 | Raster & Sprite 0 | A: ヒット HUD / 視差 / 波、左右: コールバック / 宣言的スプリット | ヒットフラグと座標 (8,31)、HUD 静止・下部スクロール |
| 6 | CHR Bank Switching | A: 4K セット A/B、左右: 8 / 1 フレーム周期、Select: 一時停止 | スロット 2 がバンク 12〜15 を巡回、4K 切替と復帰 |
| 7 | APU & Sound Driver | 上下: 行、左右: オプション、A: 再生、Select: 消音 | 全オプションで非ゼロ PCM、DMC 完了回数、BGM→SFX 借用→BGM 復帰、一時停止/停止 |
| 8 | Input, SRAM & State | A: 値+1 保存、B: 読込、左: 消去 | 1P/2P 全ボタン表示、コミット要求、再起動後の SRAM 永続化 |

全画面共通: メニューからの巡回、非ブランクかつ画面ごとに異なるフレーム、
`fes_state_save` → 進行 → `fes_state_load` 後の 24 フレームの映像・PCM 完全一致、
カートリッジが `FAIL` ログを出さないこと（API 呼び出しのエラーは `FAIL line N` を記録する）。

## コア・SDK 側の気づき（対応済み）

- `fes_apu_dmc_stop` は DMC チャンネルの所有権を取る。全消音では直後に `fes_apu_release(-1)` が必要
  → `docs/spec.md` §4.8 と `sdk/c/fes.h` に明記した。
- カートリッジ独自ヘッダーの変更が追跡されなかった
  → `cmake/FesCart.cmake` が依存情報（DEPFILE）を使うようになり、ヘッダーを分けても再ビルドされる。
  `.fes` は引き続き `tests/CMakeLists.txt` 側で `.wasm` からコピーする。
