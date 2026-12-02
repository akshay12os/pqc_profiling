# Adds call counters to Falcon's emulated floating-point functions (clean implementation):
#   components\liboqs\liboqs\src\sig\falcon\pqclean_falcon-{512,1024}_clean\fpr.c
# Each of fpr_scaled/add/mul/div/sqrt/expm_p63 calls falcon_fpr_hit(k) on entry. The hook
# is a weak no-op, so other apps still build; examples\keccak_profile defines it.
# Run from C:\ESP32\esp-pqc:   .\patch_fpr_prof.ps1   (apply)   .\patch_fpr_prof.ps1 -Restore   (undo)
param([switch]$Restore)
$ErrorActionPreference = 'Stop'
$base = Join-Path (Get-Location) 'components\liboqs\liboqs\src\sig\falcon'
$files = @((Join-Path $base 'pqclean_falcon-512_clean\fpr.c'), (Join-Path $base 'pqclean_falcon-1024_clean\fpr.c'))
foreach ($f in $files) { if (-not (Test-Path $f)) { throw "Not found: $f  (run this from C:\ESP32\esp-pqc)" } }

if ($Restore) {
    foreach ($f in $files) {
        if (Test-Path "$f.orig") { Copy-Item "$f.orig" $f -Force; Remove-Item "$f.orig"; Write-Host "Restored $f" }
        else { Write-Host "No backup for $f (not patched?)" }
    }
    return
}

$hook = @"

/* --- Falcon fpr call counters (paper revision). Weak no-op unless the application
 *     defines falcon_fpr_hit. Undo with: patch_fpr_prof.ps1 -Restore --- */
void falcon_fpr_hit(int k);
__attribute__((weak)) void falcon_fpr_hit(int k) { (void)k; }

"@
$ids = @{ 'fpr_scaled' = 0; 'fpr_add' = 1; 'fpr_mul' = 2; 'fpr_div' = 3; 'fpr_sqrt' = 4; 'fpr_expm_p63' = 5 }

foreach ($f in $files) {
    $t = [IO.File]::ReadAllText($f)
    if ($t.Contains('falcon_fpr_hit')) { Write-Host "Already patched: $f"; continue }
    $found = @()
    foreach ($name in $ids.Keys) {
        $re = [regex]("(?m)^" + $name + "\s*\([^)]*\)\s*\{")
        $ms = $re.Matches($t)
        if ($ms.Count -ne 1) { throw "$($f): definition of $name found $($ms.Count) times (expected 1)" }
        $m = $ms[0]
        $t = $t.Substring(0, $m.Index + $m.Length) + "`n`tfalcon_fpr_hit($($ids[$name]));" + $t.Substring($m.Index + $m.Length)
        $found += $name
    }
    $inc = [regex]::Match($t, '(?m)^#include "inner.h".*$')
    if (-not $inc.Success) { throw "$($f): #include `"inner.h`" not found" }
    $t = $t.Insert($inc.Index + $inc.Length, $hook)
    Copy-Item $f "$f.orig" -Force
    [IO.File]::WriteAllText($f, $t)
    Write-Host "Patched: $f  ($($found -join ', '))"
}
Write-Host "Done. Rebuild examples\keccak_profile."
