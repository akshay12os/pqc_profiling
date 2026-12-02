# Adds cycle-profiling hooks around SLH-DSA's SHA-2 compression functions in ESP-PQC's liboqs:
#   components\liboqs\liboqs\src\sig\slh_dsa\slh_dsa_c\sha2_256.c  (sha2_256_compress)
#   components\liboqs\liboqs\src\sig\slh_dsa\slh_dsa_c\sha2_512.c  (sha2_512_compress)
# The hooks are weak no-ops, so other apps still build; only an app that defines
# sha2_prof_enter / sha2_prof_exit (examples\keccak_profile) gets measurements.
#
# Run from C:\ESP32\esp-pqc:
#   powershell -ExecutionPolicy Bypass -File .\patch_sha2_prof.ps1            # apply
#   powershell -ExecutionPolicy Bypass -File .\patch_sha2_prof.ps1 -Restore   # undo
param([switch]$Restore)
$ErrorActionPreference = 'Stop'

$dir = Join-Path (Get-Location) 'components\liboqs\liboqs\src\sig\slh_dsa\slh_dsa_c'
$targets = @(
    @{ File = (Join-Path $dir 'sha2_256.c'); Func = 'sha2_256_compress' },
    @{ File = (Join-Path $dir 'sha2_512.c'); Func = 'sha2_512_compress' }
)
foreach ($t in $targets) { if (-not (Test-Path $t.File)) { throw "Not found: $($t.File)  (run this from C:\ESP32\esp-pqc)" } }

if ($Restore) {
    foreach ($t in $targets) {
        $f = $t.File
        if (Test-Path "$f.orig") { Copy-Item "$f.orig" $f -Force; Remove-Item "$f.orig"; Write-Host "Restored $f" }
        else { Write-Host "No backup for $f (not patched?)" }
    }
    return
}

$hooks = @"

/* --- SHA-2 compression cycle-profiling hooks (paper revision). Weak no-ops unless
 *     the application defines sha2_prof_enter / sha2_prof_exit.
 *     Undo with: patch_sha2_prof.ps1 -Restore --- */
void sha2_prof_enter(void);
void sha2_prof_exit(void);
__attribute__((weak)) void sha2_prof_enter(void) {}
__attribute__((weak)) void sha2_prof_exit(void) {}

"@

foreach ($t in $targets) {
    $f = $t.File; $fn = $t.Func
    $text = [IO.File]::ReadAllText($f)
    if ($text.Contains('sha2_prof_enter')) { Write-Host "Already patched: $f"; continue }

    $re = [regex]("(?m)^(?<pre>(?:static\s+)?(?:inline\s+)?)void\s+" + $fn + "\s*\((?<params>[^)]*)\)\s*\{")
    $ms = $re.Matches($text)
    if ($ms.Count -ne 1) { throw "$($f): definition of $fn found $($ms.Count) times (expected 1)" }
    $m = $ms[0]
    $pre = $m.Groups['pre'].Value
    $params = $m.Groups['params'].Value.Trim()

    # argument names = last identifier of each parameter (array brackets removed)
    $names = @()
    foreach ($p in ($params -split ',')) {
        $q = ($p -replace '\[[^\]]*\]', '').Trim()
        $nm = [regex]::Match($q, '(\w+)\s*$')
        if (-not $nm.Success) { throw "$($f): cannot parse parameter '$p'" }
        $names += $nm.Groups[1].Value
    }
    $argList = ($names -join ', ')
    $rawPre = if ($pre -match 'static') { $pre } else { 'static ' + $pre }

    $proto = "$pre" + "void $fn($params);`n"
    $rawDef = "$rawPre" + "void $($fn)_raw($params) {"
    $new = $text.Substring(0, $m.Index) + $hooks + $proto + $rawDef + $text.Substring($m.Index + $m.Length)
    $new += "`n/* timed wrapper (paper revision) */`n" +
            "$pre" + "void $fn($params) {`n" +
            "    sha2_prof_enter();`n    $($fn)_raw($argList);`n    sha2_prof_exit();`n}`n"

    Copy-Item $f "$f.orig" -Force
    [IO.File]::WriteAllText($f, $new)
    Write-Host "Patched: $f   ($fn($params) -> args: $argList)"
}
Write-Host "Done. Rebuild examples\keccak_profile."
