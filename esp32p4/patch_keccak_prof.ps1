# Adds cycle-profiling hooks in ESP-PQC's liboqs:
#   - around the Keccak-f[1600] permutation, in both implementations used on the ESP32:
#       1. components\liboqs\ports\fips202_kyber.c            (ML-KEM-768, ML-DSA-65)
#       2. liboqs ...\plain-64bits\KeccakP-1600-opt64.c       (all other liboqs SHA-3 users)
#   - around HQC's polynomial multiplication vect_mul (hqc-1/3/5 ref gf2x.c)
# The hooks are weak no-ops, so other apps (kem_basic, signature_basic) still build;
# only an app that defines keccak_prof_enter/keccak_prof_exit gets measurements.
#
# Run from C:\ESP32\esp-pqc:
#   powershell -ExecutionPolicy Bypass -File .\patch_keccak_prof.ps1            # apply
#   powershell -ExecutionPolicy Bypass -File .\patch_keccak_prof.ps1 -Restore   # undo
param([switch]$Restore)
$ErrorActionPreference = 'Stop'

$root = Get-Location
$f1 = Join-Path $root 'components\liboqs\ports\fips202_kyber.c'
$f2 = Join-Path $root 'components\liboqs\liboqs\src\common\sha3\xkcp_low\KeccakP-1600\plain-64bits\KeccakP-1600-opt64.c'
$hqcDir = Join-Path $root 'components\liboqs\liboqs\src\kem\hqc'
$gf2x = @(Get-ChildItem $hqcDir -Recurse -Filter gf2x.c -ErrorAction SilentlyContinue | Where-Object { $_.FullName -match '_ref\\' } | ForEach-Object { $_.FullName })
foreach ($f in @($f1, $f2)) {
    if (-not (Test-Path $f)) { throw "Not found: $f  (run this from C:\ESP32\esp-pqc)" }
}

if ($Restore) {
    foreach ($f in @($f1, $f2) + $gf2x) {
        if (Test-Path "$f.orig") { Copy-Item "$f.orig" $f -Force; Remove-Item "$f.orig"; Write-Host "Restored $f" }
        else { Write-Host "No backup for $f (not patched?)" }
    }
    return
}

$hooks = @"

/* --- Keccak cycle-profiling hooks (paper revision). Weak no-ops unless the
 *     application defines keccak_prof_enter / keccak_prof_exit.
 *     Undo with: patch_keccak_prof.ps1 -Restore --- */
void keccak_prof_enter(void);
void keccak_prof_exit(void);
__attribute__((weak)) void keccak_prof_enter(void) {}
__attribute__((weak)) void keccak_prof_exit(void) {}

"@

function Update-Source($path, [scriptblock]$edit, $marker = 'keccak_prof_enter') {
    $text = [IO.File]::ReadAllText($path)
    if ($text.Contains($marker)) { Write-Host "Already patched: $path"; return }
    $new = & $edit $text
    if (-not (Test-Path "$path.orig")) { Copy-Item $path "$path.orig" }
    [IO.File]::WriteAllText($path, $new)
    Write-Host "Patched: $path"
}

# 1) fips202_kyber.c: rename the static permutation to *_raw and add a timed wrapper
Update-Source $f1 {
    param($t)
    $re = [regex]'static\s+void\s+KeccakF1600_StatePermute\s*\(\s*uint64_t\s+state\s*\[\s*25\s*\]\s*\)\s*\{'
    if ($re.Matches($t).Count -ne 1) { throw "fips202_kyber.c: permutation definition not found exactly once" }
    $t = $re.Replace($t, 'static void KeccakF1600_StatePermute_raw(uint64_t state[25]) {', 1)

    $i = $t.IndexOf('static void keccak_init(')
    if ($i -lt 0) { throw "fips202_kyber.c: keccak_init not found" }
    $c = $t.LastIndexOf('/*', $i)          # start of keccak_init's comment block
    $wrapper = "static void KeccakF1600_StatePermute(uint64_t state[25]) {`n" +
               "  keccak_prof_enter();`n  KeccakF1600_StatePermute_raw(state);`n  keccak_prof_exit();`n}`n`n"
    $t = $t.Insert($c, $wrapper)

    $inc = $t.IndexOf('#include <string.h>')
    if ($inc -lt 0) { throw "fips202_kyber.c: #include <string.h> not found" }
    $eol = $t.IndexOf("`n", $inc) + 1
    $t.Insert($eol, $hooks)
}

# 2) KeccakP-1600-opt64.c: same for KeccakP1600_Permute_24rounds
Update-Source $f2 {
    param($t)
    $re = [regex]'void\s+KeccakP1600_Permute_24rounds\s*\(\s*void\s*\*\s*state\s*\)\s*\{'
    if ($re.Matches($t).Count -ne 1) { throw "opt64.c: KeccakP1600_Permute_24rounds definition not found exactly once" }
    $t = $re.Replace($t, 'static void KeccakP1600_Permute_24rounds_raw(void *state) {', 1)

    $m = [regex]::Match($t, 'void\s+KeccakP1600_Permute_12rounds\s*\(')
    if (-not $m.Success) { throw "opt64.c: KeccakP1600_Permute_12rounds not found" }
    $wrapper = "void KeccakP1600_Permute_24rounds(void *state) {`n" +
               "  keccak_prof_enter();`n  KeccakP1600_Permute_24rounds_raw(state);`n  keccak_prof_exit();`n}`n`n"
    $t = $t.Insert($m.Index, $wrapper)

    $k = $t.IndexOf('static void KeccakP1600_Permute_24rounds_raw(')
    $t.Insert($k, $hooks)
}

# 3) HQC gf2x.c (ref, all levels): wrap vect_mul
$mulHooks = @"

/* --- HQC multiplication cycle-profiling hooks (paper revision). Weak no-ops unless
 *     the application defines hqc_mul_prof_enter / hqc_mul_prof_exit. --- */
void hqc_mul_prof_enter(void);
void hqc_mul_prof_exit(void);
__attribute__((weak)) void hqc_mul_prof_enter(void) {}
__attribute__((weak)) void hqc_mul_prof_exit(void) {}

"@
foreach ($g in $gf2x) {
    Update-Source $g {
        param($t)
        $re = [regex]'void\s+vect_mul\s*\(\s*uint64_t\s*\*\s*o\s*,\s*const\s+uint64_t\s*\*\s*a1\s*,\s*const\s+uint64_t\s*\*\s*a2\s*\)\s*\{'
        if ($re.Matches($t).Count -ne 1) { throw "$($g): vect_mul definition not found exactly once" }
        $m = $re.Match($t)
        $t = $re.Replace($t, 'static void vect_mul_raw(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {', 1)
        $t = $t.Insert($m.Index, $mulHooks)
        $t + "`n/* timed wrapper (paper revision) */`n" +
             "void vect_mul(uint64_t *o, const uint64_t *a1, const uint64_t *a2) {`n" +
             "  hqc_mul_prof_enter();`n  vect_mul_raw(o, a1, a2);`n  hqc_mul_prof_exit();`n}`n"
    } 'hqc_mul_prof_enter'
}
if ($gf2x.Count -eq 0) { Write-Host "Note: no HQC ref gf2x.c found; HQC multiplication not instrumented." }

Write-Host "Done. Rebuild the app that defines the hooks (examples\keccak_profile)."
