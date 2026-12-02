# Installs one configuration of gf2x_ablation.c into ESP-PQC's HQC (hqc-1/3/5 ref folders).
#
# Run from C:\ESP32\esp-pqc, with gf2x_ablation.c in the same folder:
#   powershell -ExecutionPolicy Bypass -File .\install_ablation.ps1 -Base 0 -Layout 0 -Threshold 16   # = reference
#   powershell -ExecutionPolicy Bypass -File .\install_ablation.ps1 -Base 1 -Layout 0 -Threshold 1    # base case only
#   powershell -ExecutionPolicy Bypass -File .\install_ablation.ps1 -Base 0 -Layout 1 -Threshold 16   # layout only
#   powershell -ExecutionPolicy Bypass -File .\install_ablation.ps1 -Base 1 -Layout 1 -Threshold 1    # = proposed
# Optional threshold sweep of the proposed version: -Base 1 -Layout 1 -Threshold 2 / 4 / 8 / 16
#
# Then:  powershell -ExecutionPolicy Bypass -File .\patch_keccak_prof.ps1   (re-adds the timing hooks)
#        cd examples\keccak_profile; idf.py fullclean build flash monitor
# Restore the reference afterwards with install_gf2x.ps1 -Restore.
param([Parameter(Mandatory)][int]$Base, [Parameter(Mandatory)][int]$Layout, [Parameter(Mandatory)][int]$Threshold)
$ErrorActionPreference = 'Stop'

$root = Get-Location
$src  = Join-Path $root 'gf2x_ablation.c'
if (-not (Test-Path $src)) { throw "gf2x_ablation.c not found in $root" }
$hqc  = Join-Path $root 'components\liboqs\liboqs\src\kem\hqc'
$dirs = @(Get-ChildItem $hqc -Directory | Where-Object { $_.Name -match '^pqc-hqc_hqc-\d_ref$' } | ForEach-Object { $_.FullName })
if ($dirs.Count -eq 0) { throw "No pqc-hqc_hqc-*_ref folders under $hqc (run from C:\ESP32\esp-pqc)" }

$header = "#define GF2X_BASE $Base`n#define GF2X_LAYOUT $Layout`n#define KARATSUBA_THRESHOLD $Threshold`n"
$body   = [IO.File]::ReadAllText($src)

foreach ($d in $dirs) {
    $f    = Join-Path $d 'gf2x.c'
    $ref  = "$f.reference"
    $orig = "$f.orig"
    if (-not (Test-Path $ref)) {   # keep the untouched reference once
        if (Test-Path $orig) { Copy-Item $orig $ref } else { Copy-Item $f $ref }
    }
    if (Test-Path $orig) { Remove-Item $orig }
    [IO.File]::WriteAllText($f, $header + $body)
    (Get-Item $f).LastWriteTime = Get-Date
    Write-Host "Installed BASE=$Base LAYOUT=$Layout THRESHOLD=$Threshold in $d"
}
