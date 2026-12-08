# Convert INI files to UTF-8. Use -Path to select a file or directory and
# -AnsiCodePage 1251 to also convert Windows-1251 files.
[CmdletBinding(SupportsShouldProcess)]
param(
    [string]$Path = '.',
    [switch]$NoBom,
    [switch]$Backup,
    [int]$AnsiCodePage = 0
)

$ErrorActionPreference = 'Stop'
$source = Get-Item -LiteralPath $Path
$files = if ($source.PSIsContainer) {
    Get-ChildItem -LiteralPath $source.FullName -File -Filter '*.ini' | Sort-Object Name
} elseif ($source.Extension -eq '.ini') { $source }
$utf8 = New-Object Text.UTF8Encoding($false, $true)
$targetEncoding = New-Object Text.UTF8Encoding(!$NoBom)
$ansi = $null
if ($AnsiCodePage -gt 0) {
    if ('System.Text.CodePagesEncodingProvider' -as [type]) {
        [Text.Encoding]::RegisterProvider([Text.CodePagesEncodingProvider]::Instance)
    }
    $ansi = [Text.Encoding]::GetEncoding($AnsiCodePage)
}

foreach ($file in $files) {
    if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
    $bytes = [IO.File]::ReadAllBytes($file.FullName)
    if (!$bytes.Length -or [Array]::IndexOf($bytes, [byte]0) -ge 0) { continue }
    $hasBom = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
    $offset = if ($hasBom) { 3 } else { 0 }
    try {
        $text = $utf8.GetString($bytes, $offset, $bytes.Length - $offset)
        if ($hasBom -eq !$NoBom) { continue }
    } catch [Text.DecoderFallbackException] {
        if (!$ansi -or $hasBom) {
            Write-Warning "Skipping $($file.FullName): invalid UTF-8. Specify the source ANSI code page if applicable."
            continue
        }
        $text = $ansi.GetString($bytes)
    }
    if ($PSCmdlet.ShouldProcess($file.FullName, 'Convert to UTF-8')) {
        if ($Backup) { [IO.File]::Copy($file.FullName, "$($file.FullName).bak", $false) }
        [IO.File]::WriteAllText($file.FullName, $text, $targetEncoding)
        Write-Output "Converted: $($file.FullName)"
    }
}
