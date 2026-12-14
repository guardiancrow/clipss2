# v0.2.0 を Windows x64 で構築する

製品のスコープは `release-v020`、製品版は 0.2.0 です。コーデックは 3f の構成を使い、依存関係は [Phase 5 の固定入力](../cmake/security/sec-maint-v013/5/source-inputs-v1.json) と照合します。旧版そのものを構築する場合は、その版の公開タグを使ってください。

## 依存関係の準備

1. 別のフォルダーに [v0.1.3 のソース](https://github.com/guardiancrow/clipss2/tree/v0.1.3) を用意します。その版の [構築手順](BUILD-V013.md) の「ツールと作業領域」「固定ソースと依存」を、Phase 5 の `-Mode Seal` が成功するところまで実行してください。既に同じ条件で検証済みなら、その作業領域を読み取り専用の供給元にできます。
2. 同じ x64 開発者環境の PowerShell 7.7.0 で、下の最初の行に旧作業領域の絶対パスを指定します。v0.2.0 のソースのルートで、新しい作業名を使って実行してください。各コマンドが失敗したら、その時点で止めてください。

~~~powershell
$sourceRun = (Resolve-Path '../clipss2-0.1.3/build/sec-maint-v013/5/public-v013-01').Path
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$env:CLIPSS2_RELEASE_RUN = 'public-v020-01'
$run = Join-Path $PWD ('build/release-v020/' + $env:CLIPSS2_RELEASE_RUN)
New-Item -ItemType Directory -Path $run
foreach ($name in 'installed','managed-jpegli-src','managed-jpegli-v2') {
    Copy-Item -LiteralPath (Join-Path $sourceRun $name) -Destination $run -Recurse -Force
}
$env:VCPKG_ROOT = Join-Path $run 'vcpkg'
New-Item -ItemType Directory -Path $env:VCPKG_ROOT
foreach ($name in 'scripts','.vcpkg-root','vcpkg.exe') {
    Copy-Item -LiteralPath (Join-Path $sourceRun "vcpkg/$name") -Destination $env:VCPKG_ROOT -Recurse -Force
}
$env:TEMP = Join-Path $run 'tmp'
$env:TMP = $env:TEMP
New-Item -ItemType Directory -Path $env:TEMP
~~~

## 製品の構築と試験

~~~powershell
$preset = 'windows-x64-shipping-v2-v020'
$python = (Get-Command python -CommandType Application | Select-Object -First 1).Source
cmake --preset $preset "-DPython3_EXECUTABLE=$python"
cmake --build --preset $preset
Copy-Item packaging/clipss2.portable "$run/build"
ctest --preset $preset
& "$run/build/clipss2.exe" --help
& $python -B tools/package_v020.py --run $run --check
~~~

Ninja の Release /MD で構築します。自動インストールは無効です。構成時にルート manifest の差が製品版だけであることを検証し、インストール済みファイル、feature、ABI と台帳を照合します。結果は作業領域の `dependency-binding.json` に記録します。旧版の CMake キャッシュや製品オブジェクトは持ち込まないでください。

通常は対話可能なデスクトップで全試験を実行します。過去の比較入力を使う追加試験は、対象の入力を用意した場合に構成時に `-DCLIPSS2_MAINT_HISTORICAL_TESTS=ON` を指定します。旧版の構築スクリプトは旧版専用です。

`--check` は [配布定義](../packaging/public/profile-v020.json) に従い、検証用の Portable ZIP を作ります。正式候補には、変更のない Git 作業ツリーと別の新規作業領域で構築をやり直し、最後のコマンドから `--check` を外します。構成時と同じコミットと tree を確認し、candidate フォルダーに Portable とソースの ZIP を作ります。これらの操作で公開や受入は行いません。
