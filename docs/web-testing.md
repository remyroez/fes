# Web 版のテスト

## 1. Node.js による wasm32 コアテスト（`web-tests`）

リポジトリのルートで実行する。

```bash
nix develop .#web --command sh -c "cmake --preset web-tests && cmake --build --preset web-tests && ctest --preset web-tests --no-tests=error"
```

`web-tests` は `web` の Emscripten・Ninja・Release・警告のエラー化を継承し、Web ホストを無効、テストとサンプルを有効にする。通常の配信用ビルド（`build/web`）と CMake のキャッシュ変数が衝突しないよう、出力先を `build/web-tests` に分けている。

Node.js 上で C11 コア、WAMR、MOJO-8 の連携、32 ビット環境でのステート保存・復元、同じ入力に対する映像・音声の決定論性を検証する。ブラウザ UI、`hosts/web/page.js`、IndexedDB は次の手順で別途確認する。

## 2. ブラウザ版 IndexedDB の手動確認

```bash
nix develop .#web --command sh -c "cmake --preset web && cmake --build --preset web"
nix develop .#web --command python3 -m http.server -b 127.0.0.1 -d build/web/hosts/web 8000
```

テスト用プロファイルで <http://127.0.0.1:8000/> を開く。開発者ツールの IndexedDB でデータベース `fes` のストア `files` を表示し、保存後は一覧を更新してキーと `time` を確認する。ブラウザ名・バージョンと各項目の結果を記録する。

- [ ] **SRAM** — `File > Built-in Demos` から `nes_suite` を起動し、8 番「Input, SRAM & State」に入る。1P の A で `SRAM VALUE` を増やし、値を控える。`save/<識別キー>` の更新後にページを再読み込みし、同じデモの 8 番で B を押すと値が一致する。
- [ ] **ステート** — 8 番の画面で `Emulation > Save State` のスロット 1 に保存する。Select + Start でメニューに戻り、別の画面をスロット 2 に保存する。`state/1/<識別キー>` と `state/2/<識別キー>` を確認し、ページ再読み込み後に同じデモを起動する。`Emulation > Load State` で各スロットの画面が復元される。
- [ ] **タブ間同期** — 同じ URL のタブ A・B で同じデモを開く。A でスロット 1 を別の画面に更新し、確定後に B でページを再読み込みせずロードできる。逆方向も試す。`BroadcastChannel`（`fes-store`）は確定した項目名を通知する。同じスロットを両方で更新した場合は最後に書き込みが確定した内容が残る。
- [ ] **非表示時の保存** — 片方のタブだけで SRAM の値、設定、ウィンドウ配置を変え、タブを閉じずに別タブへ切り替える。戻って `save/` と `config/` の更新を確認し、再読み込み後も変更が残る。
- [ ] **永続化できない場合** — サイトのストレージを禁止して再読み込みする。IndexedDB のエラー時（無応答なら約 10 秒後）に保存不可のダイアログが出ても起動し、同一ページ内でステートを保存・ロードできる。再読み込み後はその変更が残らない。プライベートモードで一時的に IndexedDB が使える場合は通常の保存動作を確認する。
- [ ] **容量超過と復旧** — ストレージを許可して起動し、開発者ツールでサイトの容量上限を現在の使用量近くに下げる。空きスロットに保存し、失敗ダイアログとメモリ上でのロードを確認する。離脱確認が出たらキャンセルする。ページを開いたまま上限を戻し、約 10 秒ごとの再試行で `Everything is stored now` が出ること、再読み込み後もロードできることを確認する。再度失敗させ、上限を戻してすぐ別タブへ切り替えた場合も再試行される。再試行の順は SRAM、設定、ステート。

実装は [idb_storage.cpp](../hosts/web/idb_storage.cpp)、[page.js](../hosts/web/page.js)、設計は [アーキテクチャ §4.4](./architecture.md) を参照。
