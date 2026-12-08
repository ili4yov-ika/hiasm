[CmdletBinding()]
param([string]$WinePrefix = 'build/wine-hiasm4', [switch]$InstallRuntime)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if(-not (Get-Command wineboot -CommandType Application -ErrorAction SilentlyContinue)) {
    throw 'Wine is not installed. Install it with the Linux package manager, then rerun this script.'
}
$prefix = if([System.IO.Path]::IsPathRooted($WinePrefix)) { $WinePrefix } else { Join-Path $root $WinePrefix }
$prefix = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($prefix)
$oldPrefix = $env:WINEPREFIX
try {
    $env:WINEPREFIX = $prefix
    New-Item -ItemType Directory -Force -Path $prefix | Out-Null
    & wineboot -u
    if($LASTEXITCODE -ne 0) { throw "wineboot failed with exit code $LASTEXITCODE" }
    if($InstallRuntime) {
        if(-not (Get-Command winetricks -ErrorAction SilentlyContinue)) { throw 'winetricks is required for -InstallRuntime' }
        & winetricks -q corefonts vcrun2019
        if($LASTEXITCODE -ne 0) { throw "winetricks failed with exit code $LASTEXITCODE" }
    }
} catch {
    $env:WINEPREFIX = $oldPrefix
    throw
}
Write-Output "Wine prefix ready: $prefix"
Write-Output 'Use this prefix when launching the Qt IDE with legacy HiAsm 4 projects.'
