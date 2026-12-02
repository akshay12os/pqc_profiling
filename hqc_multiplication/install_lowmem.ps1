# Installs gf2x_lowmem.c into ESP-PQC's HQC (hqc-1/3/5 ref folders).
#
# Run from C:\ESP32\esp-pqc, with gf2x_lowmem.c in the same folder:
#   powershell -ExecutionPolicy Bypass -File .\install_lowmem.ps1                 # default: same speed, ~58% less buffer memory
#   powershell -ExecutionPolicy Bypass -File .\install_lowmem.ps1 -TopSplit 4     # smaller still, ~1.8x more multiplication work
#   powershell -ExecutionPolicy Bypass -File .\install_lowmem.ps1 -TopSplit 8     # smallest, ~2.4x more multiplication work
#
# Then:  powershell -ExecutionPolicy Bypass -File .\patch_keccak_prof.ps1   (re-adds the timing hooks)
#        cd examples\keccak_profile; idf.py fullclean build flash monitor   (cycles + stack)
#        cd ..\hqc_kat;             idf.py fullclean build flash monitor   (must still match the official vectors)
# Restore the reference afterwards with install_gf2x.ps1 -Restore.
param([int]$TopSplit = 0, [int]$Threshold = 1)
$ErrorActionPreference = 'Stop'

$root = Get-Location
$src  = Join-Path $root 'gf2x_lowmem.c'
if (-not (Test-Path $src)) { throw "gf2x_lowmem.c not found in $root" }
$hqc  = Join-Path $root 'components\liboqs\liboqs\src\kem\hqc'
$dirs = @(Get-ChildItem $hqc -Directory | Where-Object { $_.Name -match '^pqc-hqc_hqc-\d_ref$' } | ForEach-Object { $_.FullName })
if ($dirs.Count -eq 0) { throw "No pqc-hqc_hqc-*_ref folders under $hqc (run from C:\ESP32\esp-pqc)" }

$header = "#define TOP_SPLIT $TopSplit`n#define KARATSUBA_THRESHOLD $Threshold`n"
$body   = [IO.File]::ReadAllText($src)

foreach ($d in $dirs) {
    $f    = Join-Path $d 'gf2x.c'
    $ref  = "$f.reference"
    $orig = "$f.orig"
    if (-not (Test-Path $ref)) {
        if (Test-Path $orig) { Copy-Item $orig $ref } else { Copy-Item $f $ref }
    }
    if (Test-Path $orig) { Remove-Item $orig }
    [IO.File]::WriteAllText($f, $header + $body)
    (Get-Item $f).LastWriteTime = Get-Date
    Write-Host "Installed low-memory gf2x.c (TOP_SPLIT=$TopSplit, THRESHOLD=$Threshold) in $d"
}
