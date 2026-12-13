[CmdletBinding()]
param(
    [string]$Root = '',
    [switch]$SkipNegative,
    [string]$Python = 'py'
)

$ErrorActionPreference = 'Stop'
if (!$Root) { $Root = Join-Path $PSScriptRoot '..' }
$Root = (Resolve-Path -LiteralPath $Root).Path

$pythonArgs = @()
if ([IO.Path]::GetFileNameWithoutExtension($Python) -eq 'py') { $pythonArgs += '-3' }
function Invoke-Sqlite([string]$Database, [string]$Sql, [switch]$Writable) {
    $ErrorActionPreference = 'Continue'
    $mode = if ($Writable) { 'rw' } else { 'ro' }
    $output = & $Python @pythonArgs "$PSScriptRoot/sqlite_query.py" $Database $Sql $mode 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "SQLite command failed for ${Database}: $($output -join [Environment]::NewLine)"
    }
    return @($output | ForEach-Object { $_.ToString().Trim() } | Where-Object { $_ })
}

function Assert-Catalog([string]$Database, [string]$Name, [string[]]$Required) {
    $integrity = Invoke-Sqlite $database 'PRAGMA integrity_check;'
    if (($integrity -join '') -ne 'ok') { throw "Integrity check failed for ${Name}: $($integrity -join ' ')" }
    $tables = @(Invoke-Sqlite $database "SELECT name FROM sqlite_master WHERE type='table';")
    foreach ($table in $Required) {
        if ($tables -notcontains $table) { throw "Required table $table is missing from $Name" }
    }
}

$catalogs = @(
    @{Name = 'int/hiasm.db'; Sources = @('resources/hiasm.db','resources/hiasm.sql'); Options = @('--cpp-registration');
      Tables = @('localization','commands','menus','menu_commands','packs','projects','params','compilers','pack_compilers')}
)
foreach ($pack in '_base','cpp','web','modules','fasm2') {
    $catalogs += @{Name = "packs/$pack/elements.db"; Sources = @("packs/$pack/elements.sql"); Options = @(); Tables = @('groups','elements')}
}
foreach ($catalog in $catalogs) {
    $temp = [IO.Path]::GetTempFileName()
    try {
        $sources = @($catalog.Sources | ForEach-Object { Join-Path $Root $_ })
        $options = $catalog.Options
        & $Python @pythonArgs "$PSScriptRoot/build_database.py" @options $temp @sources
        if ($LASTEXITCODE -ne 0) { throw "Could not stage $($catalog.Name)" }
        Assert-Catalog $temp $catalog.Name $catalog.Tables
        if ($catalog.Name -eq 'int/hiasm.db' -and
            (Invoke-Sqlite $temp "SELECT count(*) FROM packs WHERE codename='cpp';") -ne '1') {
            throw 'The staged database must register the C++ package exactly once'
        }
        Write-Output "OK $($catalog.Name): integrity and required tables"
        if (!$SkipNegative -and $catalog.Name -eq 'packs/_base/elements.db') {
            Invoke-Sqlite $temp 'DROP TABLE elements;' -Writable | Out-Null
            try {
                Assert-Catalog $temp 'negative fixture' $catalog.Tables
                throw 'Validation accepted the negative fixture'
            } catch {
                if ($_.Exception.Message -ne 'Required table elements is missing from negative fixture') { throw }
            }
            Write-Output 'OK negative fixture: missing elements table detected'
        }
    }
    finally {
        Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue
    }
}
