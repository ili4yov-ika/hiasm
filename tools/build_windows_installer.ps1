[CmdletBinding()]
param(
    [string]$MakeNsis = $env:HIASM_MAKENSIS,
    [switch]$RuntimeOnly
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
if (!$MakeNsis) {
    $MakeNsis = (Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    if (!$MakeNsis) { $MakeNsis = "${env:ProgramFiles(x86)}/NSIS/makensis.exe" }
}
$MakeNsis = (Resolve-Path -LiteralPath $MakeNsis).Path
if (!(Test-Path -LiteralPath (Join-Path $root 'thirdparty/MicrosoftEdgeWebview2Setup.exe') -PathType Leaf)) {
    throw 'Missing thirdparty/MicrosoftEdgeWebview2Setup.exe'
}
# A fresh prefix prevents untracked files from an earlier install entering the payload.
$stageParent = [IO.Path]::GetFullPath((Join-Path $root 'build/windows-installer'))
$stageName = 'qt-' + [guid]::NewGuid().ToString('N')
$stage = Join-Path $stageParent $stageName
& "$PSScriptRoot/build_qt_windows.ps1" -Configuration Release -InstallDir $stage
& "$PSScriptRoot/smoke_windows.ps1" -InstallDir $stage
if (!$RuntimeOnly) {
    $paths = @{}
    if ($env:HIASM_QT_DIR) {
        $paths.QtDir = (Resolve-Path -LiteralPath $env:HIASM_QT_DIR).Path
        $sdkTools = [IO.Path]::GetFullPath((Join-Path $paths.QtDir '../../Tools'))
        $paths.LlvmDir = Join-Path $sdkTools 'llvm-mingw1706_64'
        $paths.CMakeDir = Join-Path $sdkTools 'CMake_64'
        $paths.Ninja = Join-Path $sdkTools 'Ninja/ninja.exe'
    }
    if ($env:HIASM_QT_COMPILER_DIR) {
        $paths.LlvmDir = Split-Path -Parent (Resolve-Path -LiteralPath $env:HIASM_QT_COMPILER_DIR).Path
    }
    if ($env:HIASM_CMAKE) {
        $cmakeExe = (Get-Command $env:HIASM_CMAKE -CommandType Application | Select-Object -First 1).Source
        $paths.CMakeDir = Split-Path -Parent (Split-Path -Parent $cmakeExe)
    }
    if ($env:HIASM_NINJA) {
        $paths.Ninja = (Get-Command $env:HIASM_NINJA -CommandType Application | Select-Object -First 1).Source
    }
    & "$PSScriptRoot/stage_cpp_toolchain.ps1" -Destination "$stage/packs/cpp/compiler" -OffscreenOnly @paths
}
$cache = Get-Content -LiteralPath "$root/build/Windows_LLVM-MinGW-x64-Release/CMakeCache.txt"
$versionLine = $cache | Select-String '^CMAKE_PROJECT_VERSION:STATIC=(\d+\.\d+\.\d+\.\d+)$' | Select-Object -First 1
if (!$versionLine) { throw 'Could not read the four-component project version from CMakeCache.txt' }
$version = $versionLine.Matches.Groups[1].Value
$outputDir = if ($RuntimeOnly) { Join-Path $root 'build/runtime' } else { Join-Path $root 'build' }
[IO.Directory]::CreateDirectory($outputDir) | Out-Null
$output = Join-Path $outputDir 'HiAsm_Setup-x64.exe'
$compiledInstaller = "$stage.exe"
& $MakeNsis /V2 "/DBUILD_DIR=$stage" "/DOUTPUT_FILE=$compiledInstaller" "/DPRODUCT_VERSION=$version" "$PSScriptRoot/nsis_installer.nsi"
if ($LASTEXITCODE) { throw "NSIS failed ($LASTEXITCODE)" }
if (Test-Path -LiteralPath $output) {
    [IO.File]::Replace($compiledInstaller, $output, [NullString]::Value)
} else {
    [IO.File]::Move($compiledInstaller, $output)
}
Write-Output "Installer: $output"
$scratch = Get-Item -LiteralPath $stage
if ($scratch.Parent.FullName -eq $stageParent -and $scratch.Name -eq $stageName -and
    !($scratch.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    Remove-Item -LiteralPath $scratch.FullName -Recurse -Force
}
