[CmdletBinding()]
param(
    [string]$QtDir = $env:HIASM_QT_DIR,
    [string]$CompilerDir = $env:HIASM_QT_COMPILER_DIR,
    [string]$Ninja = $env:HIASM_NINJA,
    [string]$CMake = $env:HIASM_CMAKE,
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [string]$BuildDir,
    [string]$InstallDir,
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$RtcgOnly,
    [switch]$LegacyBridge,
    [switch]$RunIde,
    [switch]$Check
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (!$BuildDir) {
    $buildName = if ($RtcgOnly) { "rtcg-windows-mingw_x64-$($Configuration.ToLowerInvariant())" }
                  else { "Windows_LLVM-MinGW-x64-$Configuration" }
    $BuildDir = Join-Path $root "build/$buildName"
}
if ($RtcgOnly -and $InstallDir) { throw 'InstallDir requires a complete Qt build' }
if ($RtcgOnly -and $RunIde) { throw 'Launching an application requires the Qt build' }
if ($Check -and !$RunIde) { throw 'Check requires RunIde' }
$BuildDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDir)
if ($InstallDir) { $InstallDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($InstallDir) }
if (!$QtDir) { $QtDir = 'C:/Qt/6.9.3/llvm-mingw_64' }
$QtDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($QtDir)
$sdkTools = [IO.Path]::GetFullPath((Join-Path $QtDir '../../Tools'))
$runTests = !$SkipTests -and !$RtcgOnly
if (!$SkipBuild -or $runTests -or $InstallDir) {
    if (!$CMake) {
        $preferredCMake = Join-Path $sdkTools 'CMake_64/bin/cmake.exe'
        if (Test-Path -LiteralPath $preferredCMake -PathType Leaf) { $CMake = $preferredCMake }
        else { $CMake = 'cmake.exe' }
    }
    $CMake = (Get-Command $CMake -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
}
if ($runTests) {
    $CTest = Join-Path (Split-Path -Parent $CMake) 'ctest.exe'
    if (!(Test-Path -LiteralPath $CTest -PathType Leaf)) { throw "CTest not found next to CMake: $CTest" }
}
if (!$SkipBuild) {
    if (!$RtcgOnly -and !(Test-Path -LiteralPath (Join-Path $QtDir 'lib/cmake/Qt6/Qt6Config.cmake') -PathType Leaf)) {
        throw "Qt SDK not found: $QtDir. Set HIASM_QT_DIR to the Qt installation prefix."
    }
    if (!$CompilerDir) { $CompilerDir = Join-Path $sdkTools 'llvm-mingw1706_64/bin' }
    $compilerCandidate = Join-Path $CompilerDir 'clang++.exe'
    if (!(Test-Path -LiteralPath $compilerCandidate -PathType Leaf)) { $compilerCandidate = Join-Path $CompilerDir 'g++.exe' }
    $compiler = (Resolve-Path -LiteralPath $compilerCandidate).Path
    if (!$Ninja) {
        $preferredNinja = Join-Path $sdkTools 'Ninja/ninja.exe'
        if (Test-Path -LiteralPath $preferredNinja -PathType Leaf) { $Ninja = $preferredNinja }
        else { $Ninja = 'ninja.exe' }
    }
    $Ninja = (Get-Command $Ninja -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
} elseif (($runTests -or $InstallDir) -and !(Test-Path -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt') -PathType Leaf)) {
    throw "A configured build is required for -SkipBuild: $BuildDir"
}
$oldPath = $env:PATH
$oldPlatform = $env:QT_QPA_PLATFORM
function Invoke-Tool($Program, $ToolArgs, [switch]$Quiet) {
    if ($Quiet) {
        $ErrorActionPreference = 'Continue'
        $output = & $Program @ToolArgs 2>&1
        if ($LASTEXITCODE -ne 0) {
            $details = ($output | Select-Object -Last 60) -join [Environment]::NewLine
            throw "$Program failed (exit $LASTEXITCODE):`n$details"
        }
        return
    }
    & $Program @ToolArgs
    if ($LASTEXITCODE -ne 0) { throw "$Program failed (exit $LASTEXITCODE)" }
}
try {
    if (!$SkipBuild) { $env:PATH = "$(Split-Path -Parent $compiler);$oldPath" }
    if (!$RtcgOnly -and (Test-Path -LiteralPath (Join-Path $QtDir 'bin') -PathType Container)) {
        $env:PATH = "$(Join-Path $QtDir 'bin');$env:PATH"
    }
    if (!$SkipBuild) {
        $configureArgs = @('-S', $root, '-B', $BuildDir, '-G', 'Ninja',
            "-DCMAKE_BUILD_TYPE=$Configuration", '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
            "-DCMAKE_CXX_COMPILER=$compiler", "-DCMAKE_MAKE_PROGRAM=$Ninja")
        if ($RtcgOnly) { $configureArgs += '-DHIASM_BUILD_RTCG_ONLY=ON' }
        else {
            $configureArgs += @('-DHIASM_BUILD_RTCG_ONLY=OFF',
                '-DBUILD_TESTING=ON', "-DCMAKE_PREFIX_PATH=$QtDir")
            if ($LegacyBridge) { $configureArgs += '-DHIASM_BUILD_CGBRIDGE=ON' }
        }
        Invoke-Tool $CMake $configureArgs
        $buildArgs = @('--build', $BuildDir, '--parallel', '6')
        if ($RtcgOnly) { $buildArgs += @('--target', 'rtcg_codegen') }
        Invoke-Tool $CMake $buildArgs
    }
    if ($runTests) { Invoke-Tool $CTest @('--test-dir', $BuildDir, '--output-on-failure', '--no-tests=error') }
    if ($RtcgOnly) {
        $codegen = Join-Path $BuildDir 'packs/cpp/compiler/CodeGen.dll'
        if (!(Test-Path -LiteralPath $codegen -PathType Leaf)) { throw "Missing RTCG output: $codegen" }
        Write-Output "Built: $codegen"
    }
    if ($InstallDir) {
        Invoke-Tool $CMake @('--install', $BuildDir, '--prefix', $InstallDir) -Quiet
        Write-Output "Installed Qt HiAsm: $InstallDir"
    }
    if ($RunIde) {
        $launch = @{FilePath = (Join-Path $BuildDir 'hiasm.exe'); Wait = $true; PassThru = $true}
        if ($Check) {
            $env:QT_QPA_PLATFORM = 'offscreen'
            $launch.ArgumentList = '--check'
            $launch.WindowStyle = 'Hidden'
        }
        $program = Start-Process @launch
        if ($program.ExitCode -ne 0) { throw "$($launch.FilePath) failed (exit $($program.ExitCode))" }
    }
} finally {
    $env:PATH = $oldPath
    $env:QT_QPA_PLATFORM = $oldPlatform
}
