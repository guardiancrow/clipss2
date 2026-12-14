#requires -Version 7.2
# Copyright (c) 2026 guardiancrow. MIT.
param([Parameter(Mandatory)][string]$Build)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot IconV012.psm1) -Function Read-IconPE -DisableNameChecking
$exe = Join-Path $Build clipss2.exe
$version = (Get-Item -LiteralPath $exe).VersionInfo
if ($version.FileVersion -cne '0.2.0.0' -or $version.ProductVersion -cne '0.2.0' -or
    $version.FileVersionRaw.ToString() -cne '0.2.0.0' -or $version.ProductVersionRaw.ToString() -cne '0.2.0.0') {
    throw 'Unexpected PE product or file version'
}
$files = @(Get-Item -LiteralPath $exe) + @(Get-ChildItem -LiteralPath $Build -File -Filter '*.dll')
$rows = foreach ($file in $files) {
    $pe = Read-IconPE $file.FullName
    $bytes = [IO.File]::ReadAllBytes($file.FullName)
    $optionalHeader = [BitConverter]::ToInt32($bytes, 60) + 24
    if ([BitConverter]::ToUInt32($bytes, $optionalHeader + 112 + 13 * 8)) {
        throw 'Unexpected delay import directory'
    }
    $pe
}
ConvertTo-Json -InputObject @($rows) -Depth 4
