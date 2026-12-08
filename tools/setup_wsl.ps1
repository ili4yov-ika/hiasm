[CmdletBinding()]
param([string]$Distribution = 'Debian', [switch]$InstallDependencies, [switch]$Gui, [switch]$VerifyGui,
      [string]$QtDir = $env:HIASM_WSL_QT_DIR)
$ErrorActionPreference = 'Stop'
if($VerifyGui) { $Gui = $true }
if(-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
    throw 'Install WSL and a Debian/Ubuntu distribution, then rerun this script.'
}
function Invoke-WslTool([string[]]$ToolArgs) {
    & wsl.exe --distribution $Distribution --exec @ToolArgs
    if ($LASTEXITCODE) { throw "WSL $($ToolArgs[0]) failed ($LASTEXITCODE) in $Distribution" }
}
if($InstallDependencies) {
    $packages = @('g++','cmake','ninja-build','python3','pkg-config','util-linux','procps')
    & wsl.exe --distribution $Distribution --user root --exec apt-get update
    if($LASTEXITCODE) { throw 'WSL apt index update failed' }
    & wsl.exe --distribution $Distribution --user root --exec apt-get install -y --no-install-recommends @packages
    if($LASTEXITCODE) { throw 'WSL development dependency installation failed' }
}
Invoke-WslTool @('g++','--version')
$cmakeVersion = @(Invoke-WslTool @('cmake','--version'))
$cmakeVersion | Write-Output
if ($cmakeVersion[0] -notmatch 'cmake version (\d+\.\d+\.\d+)' -or [version]$Matches[1] -lt [version]'3.22') {
    throw "HiAsm requires CMake 3.22 or later in $Distribution"
}
Invoke-WslTool @('ninja','--version')
Invoke-WslTool @('python3','--version')
Invoke-WslTool @('setsid','--version')
Invoke-WslTool @('/bin/kill','--version')
if($Gui) {
    if ($QtDir -and !$QtDir.StartsWith('/')) { throw 'QtDir must be an absolute path inside the WSL distribution' }
    $tempRoot = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path
    $probeName = 'hiasm-wsl-qt-' + [guid]::NewGuid().ToString('N')
    $probe = Join-Path $tempRoot $probeName
    $null = New-Item -ItemType Directory -Path $probe
    try {
        $project = @'
cmake_minimum_required(VERSION 3.22)
project(HiAsmQtProbe LANGUAGES CXX)
find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets Network Sql LinguistTools)
add_executable(probe probe.cpp)
target_compile_features(probe PRIVATE cxx_std_17)
target_compile_definitions(probe PRIVATE HIASM_TOOLCHAIN_PROBE)
target_link_libraries(probe PRIVATE Qt6::Widgets)
'@
        [IO.File]::WriteAllText((Join-Path $probe 'CMakeLists.txt'), $project, (New-Object Text.UTF8Encoding($false)))
        Copy-Item -LiteralPath "$PSScriptRoot/../tests/cpp_qt_toolchain_probe.cpp" -Destination (Join-Path $probe 'probe.cpp')
        $linuxProbe = (& wsl.exe --distribution $Distribution --exec wslpath -a ($probe.Replace('\','/')))
        if ($LASTEXITCODE -or !$linuxProbe) { throw "WSL cannot access $probe" }
        $linuxProbe = $linuxProbe.Trim()
        $configureArgs = @('cmake','-S',$linuxProbe,'-B',"$linuxProbe/build",'-G','Ninja')
        if ($QtDir) { $configureArgs += "-DCMAKE_PREFIX_PATH=$QtDir" }
        Invoke-WslTool $configureArgs
        if ($VerifyGui) {
            Invoke-WslTool @('cmake','--build',"$linuxProbe/build")
            Invoke-WslTool @('timeout','20',"$linuxProbe/build/probe")
            Write-Output 'OK WSL Qt Widgets window lifecycle'
        }
    } finally {
        $scratch = Get-Item -LiteralPath $probe -ErrorAction SilentlyContinue
        if ($scratch -and $scratch.Parent.FullName -eq $tempRoot -and $scratch.Name -eq $probeName -and
            !($scratch.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            Remove-Item -LiteralPath $scratch.FullName -Recurse -Force
        }
    }
}
Write-Output "WSL toolchain ready: $Distribution"
Write-Output 'Build and run Linux Qt projects from a Qt installation inside WSL.'
