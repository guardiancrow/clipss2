# clipss2 v0.2.0 — Windows x64 Portable

配布バイナリのうち対象となる Microsoft 由来のコードには、[Microsoft 関連条件の全文](../packaging/v020/MICROSOFT-COMPONENT-TERMS.txt) が適用されます。使用前に内容を確認し、同意する場合にのみ使用してください。ダウンロード、展開、実行だけで同意したとは扱いません。MIT と第三者ライセンスに基づく権利は維持されます。

Please read the [full Microsoft component terms](../packaging/v020/MICROSOFT-COMPONENT-TERMS.txt) before use. Use the covered Microsoft code in the binaries only if you agree. Downloading, extracting or running the software alone does not constitute acceptance. Your rights under the MIT and third-party licenses are preserved.

## タイトルバーや外枠を除いて撮影する

トレイの「クライアント領域をキャプチャ」から直接選べます。ウィンドウの選択中に A を押すと「ウィンドウ全体」と「クライアント領域のみ」が切り替わります。対象を移動したり、サイズを変えたりすると選択枠が追従します。

- 通常のウィンドウ撮影とホットキーでは前回確定した範囲を使います。選択や保存先の指定を取り消すと、元の設定が残ります。
- `--capture-window-clipboard` は毎回全体から始まり、A による変更はその回だけ有効です。
- 保存するのはクライアント領域に表示された物理画素です。ゲームの内部レンダリング解像度と画像の寸法は異なることがあります。アプリが領域内に描いたタイトルバー、メニュー、ツールバー、黒帯は残ります。

[表示倍率と DPI Awareness の対応表](SUPPORT.md) を確認してください。100% と 200% でも対象によって条件が異なります。125%・150%・175% は未検証です。範囲を確定できないときは撮影結果を出力しません。選択中は A で全体へ切り替えられます。

Windows Graphics Capture の画像原点と DWM の境界が一致する保証はありません。選択確定から Worker の初回観測までの変化や、通知の遅れによる短時間の変化を見逃すことがあります。[操作と制限](USAGE.md)

## 更新と旧版への復帰

旧版の常駐プロセスを含めてすべて終了し、設定と画像を保存してから、新版を別フォルダーに展開してください。新旧の EXE と DLL は混用しないでください。

v0.2.0 は schema 1～8 を読み込みます。1～7 では「ウィンドウ全体」が既定です。設定の保存に成功すると schema 8 に移行します。v0.1.3 は schema 8 を読み込めず、上書きを防ぎます。戻すときは新版を終了し、旧版のフォルダーで更新前の設定を復元してください。[更新手順](PORTABLE-RELEASE.md)

## 配布構成

[Microsoft Visual C++ Redistributable x64](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) が別途必要です。[第三者ソフトウェア通知](../packaging/v020/THIRD-PARTY-NOTICES.md) と [構築手順](BUILD-V020.md) を参照してください。

Portable 版は `clipss2-0.2.0-windows-x64-portable.zip`、ソースは `clipss2-0.2.0-source-<コミットの先頭12桁>.zip` です。各ファイルの SHA-256 は配布物の確定後に Release 本文に掲載します。
