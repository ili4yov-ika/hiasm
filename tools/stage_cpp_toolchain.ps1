[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Destination,
    [string]$QtDir = 'C:/Qt/6.9.3/llvm-mingw_64',
    [string]$LlvmDir = 'C:/Qt/Tools/llvm-mingw1706_64',
    [string]$CMakeDir = 'C:/Qt/Tools/CMake_64',
    [string]$Ninja = 'C:/Qt/Tools/Ninja/ninja.exe',
    [switch]$SkipVerify,
    [switch]$OffscreenOnly,
    [switch]$VerifyOnly
)
$ErrorActionPreference = 'Stop'
$destinationPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
$llvm = Join-Path $destinationPath 'llvm-mingw'
$qt = Join-Path $destinationPath 'qt6'
$tools = Join-Path $destinationPath 'tools'

function Copy-Tree($Source, $Target, $ExtraArgs) {
    & robocopy.exe $Source $Target /E /MT:8 /XJ /NFL /NDL /NJH /NJS /NP /R:1 /W:1 @ExtraArgs
    if ($LASTEXITCODE -ge 8) { throw "Copy failed: $Source ($LASTEXITCODE)" }
}

if ($VerifyOnly -and $SkipVerify) { throw 'VerifyOnly and SkipVerify cannot be combined' }
if (!$VerifyOnly) {
    foreach ($required in @("$QtDir/lib/cmake/Qt6/Qt6Config.cmake", "$QtDir/bin/Qt6Widgets.dll",
            "$LlvmDir/bin/clang++.exe", "$LlvmDir/bin/i686-w64-mingw32-clang++.exe",
            "$LlvmDir/LICENSE.TXT", "$CMakeDir/bin/cmake.exe", $Ninja)) {
        if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing toolchain file: $required" }
    }
    foreach ($target in @($llvm, $qt, $tools)) {
        if (Test-Path -LiteralPath $target) { throw "Toolchain destination already exists: $target" }
    }
    # Gentee schemes build an x86 helper even when the IDE and generated app are x64.
    Copy-Tree $LlvmDir $llvm @('/XD', 'aarch64-w64-mingw32', 'armv7-w64-mingw32', 'python')
    # The Qt Qml CMake package imports plugins from qml/, including for QJSEngine-only projects.
    Copy-Tree $QtDir $qt @('/XD', 'doc', 'phrasebooks', 'qtinsight',
        '/XF', '*.debug', '*.pdb', 'config_*.summary', 'config_*.opt')
    Copy-Tree $CMakeDir $tools @('/XD', 'doc', 'man')
    Copy-Item -LiteralPath $Ninja -Destination (Join-Path $tools 'bin/ninja.exe')
}

if ($SkipVerify) { return }
foreach ($required in @("$qt/lib/cmake/Qt6/Qt6Config.cmake", "$qt/plugins/platforms/qoffscreen.dll",
        "$llvm/bin/clang++.exe", "$llvm/bin/i686-w64-mingw32-clang++.exe",
        "$tools/bin/cmake.exe", "$tools/bin/ninja.exe")) {
    if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing staged toolchain file: $required" }
}
$oldPath = $env:PATH
$oldPlatform = $env:QT_QPA_PLATFORM
$oldPlugins = $env:QT_PLUGIN_PATH
$oldPlatformPlugins = $env:QT_QPA_PLATFORM_PLUGIN_PATH
$tempRoot = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path
$verifyName = 'hiasm-toolchain-' + [guid]::NewGuid()
$verify = Join-Path $tempRoot $verifyName
New-Item -ItemType Directory -Path $verify | Out-Null
try {
    $env:PATH = "$qt/bin;$llvm/bin;$tools/bin;$env:SystemRoot/System32;$env:SystemRoot"
    $env:QT_PLUGIN_PATH = "$qt/plugins"
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $null
    $source = Join-Path $PSScriptRoot '../tests/cpp_qt_toolchain_probe.cpp'
    $console = Join-Path $verify 'console.exe'
    & "$llvm/bin/clang++.exe" -std=c++17 $source -o $console
    if ($LASTEXITCODE) { throw 'LLVM-MinGW console compilation failed' }
    & $console
    if ($LASTEXITCODE) { throw 'LLVM-MinGW console launch failed' }

    $helperProbe = Join-Path $verify 'console-x86.exe'
    & "$llvm/bin/i686-w64-mingw32-clang++.exe" -std=c++17 -static $source -o $helperProbe
    if ($LASTEXITCODE) { throw 'LLVM-MinGW x86 compilation failed (required by the Gentee helper)' }
    & $helperProbe
    if ($LASTEXITCODE) { throw 'LLVM-MinGW x86 console launch failed' }

    $qtProbe = @('-S', "$PSScriptRoot/../packs/cpp/qt", '-B', $verify, '-G', 'Ninja',
        "-DCMAKE_PREFIX_PATH=$qt", "-DCMAKE_CXX_COMPILER=$llvm/bin/clang++.exe",
        "-DCMAKE_MAKE_PROGRAM=$tools/bin/ninja.exe", "-DHIASM_SOURCE=$source", '-DHIASM_TOOLCHAIN_PROBE=ON')
    if (Test-Path -LiteralPath "$qt/lib/cmake/Qt6Qml/Qt6QmlConfig.cmake" -PathType Leaf) {
        $qtProbe += '-DHIASM_TOOL_SCRIPT=ON'
    }
    & "$tools/bin/cmake.exe" @qtProbe
    if ($LASTEXITCODE) { throw 'Bundled Qt configure failed' }
    & "$tools/bin/cmake.exe" --build $verify
    if ($LASTEXITCODE) { throw 'Bundled Qt compilation failed' }
    $platforms = if ($OffscreenOnly) { @('offscreen') } else { @('offscreen', 'windows') }
    foreach ($platform in $platforms) {
        $env:QT_QPA_PLATFORM = $platform
        $program = Start-Process -FilePath (Join-Path $verify 'program.exe') -PassThru -WindowStyle Hidden
        $null = $program.Handle
        if (!$program.WaitForExit(15000)) { $program.Kill(); throw "Bundled Qt launch timed out ($platform)" }
        if ($program.ExitCode -ne 0) { throw "Bundled Qt launch failed ($platform, exit $($program.ExitCode))" }
    }
    Write-Output 'OK: bundled LLVM-MinGW x64/x86 and Qt Widgets compile and launch with isolated PATH'
} finally {
    $env:PATH = $oldPath
    $env:QT_QPA_PLATFORM = $oldPlatform
    $env:QT_PLUGIN_PATH = $oldPlugins
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $oldPlatformPlugins
    $scratch = Get-Item -LiteralPath $verify -ErrorAction SilentlyContinue
    if ($scratch -and $scratch.Parent.FullName -eq $tempRoot -and $scratch.Name -eq $verifyName -and
        !($scratch.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $scratch.FullName -Recurse -Force
    }
}
