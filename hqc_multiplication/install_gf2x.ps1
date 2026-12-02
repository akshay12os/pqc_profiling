# Installs the new constant-time 32-bit-friendly gf2x.c into ESP-PQC's HQC (hqc-1/3/5 ref).
# The original reference file is kept as gf2x.c.reference in each folder.
#
# Run from C:\ESP32\esp-pqc, with gf2x_fast.c in the same folder:
#   powershell -ExecutionPolicy Bypass -File .\install_gf2x.ps1            # install new multiplication
#   powershell -ExecutionPolicy Bypass -File .\install_gf2x.ps1 -Restore   # back to the reference
# After installing, run patch_keccak_prof.ps1 again to re-add the profiling hooks.
param([switch]$Restore)
$ErrorActionPreference = 'Stop'

$root = Get-Location
$new  = Join-Path $root 'gf2x.c'
$hqc  = Join-Path $root 'components\liboqs\liboqs\src\kem\hqc'
$dirs = @(Get-ChildItem $hqc -Directory | Where-Object { $_.Name -match '^pqc-hqc_hqc-\d_ref$' } | ForEach-Object { $_.FullName })
if ($dirs.Count -eq 0) { throw "No pqc-hqc_hqc-*_ref folders under $hqc (run from C:\ESP32\esp-pqc)" }

foreach ($d in $dirs) {
    $f    = Join-Path $d 'gf2x.c'
    $orig = "$f.orig"          # backup made by patch_keccak_prof.ps1 (reference without hooks)
    $ref  = "$f.reference"     # our copy of the untouched reference

    if ($Restore) {
        if (-not (Test-Path $ref)) { Write-Host "No reference backup in $d"; continue }
        Copy-Item $ref $f -Force
        (Get-Item $f).LastWriteTime = Get-Date   # Copy-Item keeps the old date; make the build see the change
        if (Test-Path $orig) { Remove-Item $orig }
        Write-Host "Restored reference gf2x.c in $d"
        continue
    }

    if (-not (Test-Path $new)) { throw "gf2x_fast.c not found at $new" }
    if (-not (Test-Path $ref)) {
        if (Test-Path $orig) { Copy-Item $orig $ref } else { Copy-Item $f $ref }
    }
    if (Test-Path $orig) { Remove-Item $orig }   # hooks backup no longer matches; patch script will make a new one
    Copy-Item $new $f -Force
    (Get-Item $f).LastWriteTime = Get-Date       # make sure the build recompiles it
    Write-Host "Installed new gf2x.c in $d"
}
Write-Host "Rebuild with: idf.py fullclean; idf.py build   (in the example folder)"
if (-not $Restore) { Write-Host "For profiling, also run: powershell -ExecutionPolicy Bypass -File .\patch_keccak_prof.ps1" }
