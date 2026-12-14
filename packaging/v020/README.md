# clipss2 0.2.0 Windows x64 Portable

ZIP 全体を新しい書込み可能なフォルダーへ展開し、clipss2.exe、隣接の DLL 18 本、clipss2.portable を同じ場所に置いてください。clipss2.exe --help で起動方法を確認できます。通常起動は常駐、--settings は設定画面です。

Microsoft Visual C++ Redistributable x64 を別途導入してください。使用した Build Tools と同じか新しい対応版が必要です。配布物に Runtime DLL やインストーラーは含まれません。 [Microsoft 公式案内](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist)

更新前に旧版のプロセスをすべて終了し、必要な設定と画像を保全してください。新旧の EXE と DLL は別々のフォルダーに展開してください。同一ホスト・同一ユーザーの協調プロセス間で設定の読取りと保存を直列化します。同じ schema の古い状態から全項目を保存すると、別の変更が戻る場合があります。旧版や外部ツールの書込み、別ユーザー・別ホスト間は同期対象外です。

v0.2.0 は設定の schema 1～8 を読み込みます。1～7 では「ウィンドウ全体」から始まり、設定を保存すると schema 8 に移行します。v0.1.3 は schema 8 の読み込みと上書きを拒否します。旧版に戻すときは新版を終了し、旧版のフォルダーで保全済みの旧設定を使ってください。

トレイの「クライアント領域をキャプチャ」で標準タイトルバーと外枠を除いて撮影できます。選択中は A で全体と切り替えられます。対応する表示倍率と制限は [操作の説明](https://github.com/guardiancrow/clipss2/blob/v0.2.0/docs/USAGE.md) を参照してください。

自作部分は [MIT](LICENSE) に従います。[第三者ソフトウェア通知](THIRD-PARTY-NOTICES.md)、[原文の出典](SOURCES.md)、同梱の LICENSE／PATENTS を保持してください。[Microsoft 対象コード限定条件](MICROSOFT-COMPONENT-TERMS.txt) は該当する Microsoft 由来部分に適用されます。ビルドと依存関係は BUILD-IDENTITY.json と SBOM.cdx.json を参照してください。
