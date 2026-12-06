param(
    [Parameter(Mandatory = $true)][string]$SourceDir,
    [Parameter(Mandatory = $true)][string]$OutputPbo,
    [string]$Prefix = ""
)

$ErrorActionPreference = "Stop"
$srcFull = (Resolve-Path $SourceDir).Path

$prefixFile = Join-Path $srcFull '$PBOPREFIX$'
if ([string]::IsNullOrWhiteSpace($Prefix) -and (Test-Path $prefixFile)) {
    $Prefix = (Get-Content -Raw -Encoding UTF8 $prefixFile).Trim()
}

$files = Get-ChildItem -Path $srcFull -File -Recurse | Where-Object { $_.Name -ne '$PBOPREFIX$' } | Sort-Object FullName

$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
$utf8 = [System.Text.Encoding]::UTF8

function Write-CStr([System.IO.BinaryWriter]$w, [string]$s) {
    if ($s.Length -gt 0) {
        $bytes = $utf8.GetBytes($s)
        $w.Write($bytes)
    }
    $w.Write([byte]0)
}

# 1. Header property entry ('sreV')
$bw.Write([byte]0)
$bw.Write([byte[]](0x73, 0x72, 0x65, 0x56))
$bw.Write([uint32]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)
if (-not [string]::IsNullOrWhiteSpace($Prefix)) {
    Write-CStr $bw "prefix"
    Write-CStr $bw $Prefix
}
$bw.Write([byte]0)

# 2. File table entries
$payloads = @()
$epoch = New-Object DateTime(1970, 1, 1, 0, 0, 0, [DateTimeKind]::Utc)
foreach ($f in $files) {
    $rel = $f.FullName.Substring($srcFull.Length).TrimStart('\', '/').Replace('/', '\')
    $data = [System.IO.File]::ReadAllBytes($f.FullName)
    $mtime = [uint32][Math]::Max(0, [Math]::Floor(($f.LastWriteTimeUtc - $epoch).TotalSeconds))
    Write-CStr $bw $rel
    $bw.Write([uint32]0)
    $bw.Write([uint32]$data.Length)
    $bw.Write([uint32]0)
    $bw.Write([uint32]$mtime)
    $bw.Write([uint32]$data.Length)
    $payloads += ,$data
}

# 3. Terminating empty entry
$bw.Write([byte]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)
$bw.Write([uint32]0)

# 4. File payloads
foreach ($p in $payloads) {
    $bw.Write($p)
}

$bw.Flush()
$body = $ms.ToArray()

# 5. Trailing 0x00 + SHA1
$sha1 = [System.Security.Cryptography.SHA1]::Create()
$hash = $sha1.ComputeHash($body)
$bw.Write([byte]0)
$bw.Write($hash)
$bw.Flush()

$outFull = [System.IO.Path]::GetFullPath($OutputPbo)
$outParent = Split-Path -Parent $outFull
if (-not (Test-Path $outParent)) {
    New-Item -ItemType Directory -Force -Path $outParent | Out-Null
}
[System.IO.File]::WriteAllBytes($outFull, $ms.ToArray())
$bw.Dispose()
$ms.Dispose()
$sha1.Dispose()

Write-Host "Packed $($files.Count) file(s) -> $outFull ($((Get-Item $outFull).Length) bytes, prefix='$Prefix')"
