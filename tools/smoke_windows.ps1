[CmdletBinding()]
param([string]$InstallDir)
$ErrorActionPreference = 'Stop'
if (!$InstallDir) {
    & "$PSScriptRoot/build_windows.ps1" -Configuration Debug -SkipBuild -SkipTests -RunIde -Check
    return
}
$prefix = (Resolve-Path -LiteralPath $InstallDir).Path
$previous = @{}
foreach ($name in 'PATH','QT_PLUGIN_PATH','QT_QPA_PLATFORM_PLUGIN_PATH','QT_QPA_PLATFORM') {
    $previous[$name] = [Environment]::GetEnvironmentVariable($name)
}
try {
    $env:PATH = "$env:SystemRoot/System32;$env:SystemRoot"
    $env:QT_PLUGIN_PATH = $null
    $env:QT_QPA_PLATFORM_PLUGIN_PATH = $null
    $env:QT_QPA_PLATFORM = 'offscreen'
    foreach ($file in 'hiasm.exe','Qt6Widgets.dll','int/hiasm.db','platforms/qwindows.dll','platforms/qoffscreen.dll',
             'sqldrivers/qsqlite.dll','hiasm-core-qt.dll','packs/_base/elements.db','packs/cpp/elements.db',
             'packs/cpp/qt/runtime/qt/scheme_diagram.cpp','packs/cpp/qt/runtime/qt/path_property.h',
             'packs/web/elements.db','packs/modules/elements.db','packs/cpp/new/QtForm.sha','packs/cpp/compiler/CodeGen.dll',
             'packs/web/compiler/CodeGen.dll','packs/modules/compiler/CodeGen.dll','packs/fasm2/elements.db',
             'packs/fasm2/fasm2.his','packs/fasm2/compiler/CodeGen.dll','packs/fasm2/compiler/windows-x64/fasmg.exe',
             'packs/fasm2/compiler/windows-x64/include/fasm2.inc','packs/fasm2/new/MainForm.sha',
             'hiasm-fasm2-runtime.dll','Qt6Xml.dll','Qt6SerialPort.dll') {
        if (!(Test-Path -LiteralPath (Join-Path $prefix $file) -PathType Leaf)) { throw "Missing: $file" }
    }
    if (Test-Path -LiteralPath (Join-Path $prefix 'qt')) { throw 'Unexpected qt subdirectory in the staged installation.' }
    $application = Join-Path $prefix 'hiasm.exe'
    $image = [IO.File]::ReadAllBytes($application)
    $peHeader = [BitConverter]::ToInt32($image, 0x3c)
    # PE signature (4 bytes), COFF header (20 bytes), then Subsystem at offset 68.
    if ([BitConverter]::ToUInt32($image, $peHeader) -ne 0x4550 -or
        [BitConverter]::ToUInt16($image, $peHeader + 24 + 68) -ne 2) {
        throw 'Installed hiasm.exe must use the Windows GUI subsystem.'
    }
    $arguments = @('--check', ('"{0}"' -f (Join-Path $prefix 'packs/cpp/new/QtForm.sha')))
    $program = Start-Process -FilePath $application -ArgumentList $arguments -PassThru -WindowStyle Hidden
    $null = $program.Handle
    if (!$program.WaitForExit(30000)) {
        $program.Kill()
        $program.WaitForExit()
        throw 'Installed IDE startup timed out'
    }
    if ($program.ExitCode -ne 0) { throw "Installed IDE failed ($($program.ExitCode))" }
} finally {
    foreach ($entry in $previous.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value, 'Process')
    }
}
Write-Output 'OK: installed Qt IDE with a system-only PATH'
