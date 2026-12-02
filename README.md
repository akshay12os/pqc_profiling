# Dominant Operations of Post-Quantum Cryptography Across Platforms and a Faster, Lower-Stack HQC Multiplication for Microcontrollers

Supplementary material for the paper of the same name (CSP 2027): complete results, the proposed HQC multiplication, and every script and test application used for the measurements.

## Contents

| Folder | What it contains |
|---|---|
| `results/` | `results_full.pdf`: complete result tables for all parameter sets and platforms. `logs/`: raw outputs of the runs reported in the paper |
| `hqc_multiplication/` | The proposed HQC multiplication in two variants (`gf2x_fast.c`, `gf2x_lowmem.c`), the HQC reference (`gf2x_ref.c`), the ablation build (`gf2x_ablation.c`), a PC test (`test.sh`), the buffer-size model (`tmpbound.py`) and install scripts for ESP-PQC |
| `esp32p4/` | ESP-IDF applications: benchmark (`kem_basic`), profiling (`keccak_profile`), known-answer test (`hqc_kat`), constant-time test (`ct_test`), comparison of software multiplications (`mul_compare`), PIE vector-unit check (`pie_check`), and the patch scripts that add timing hooks |
| `linux/` | `perf` profiling (Xeon, Raspberry Pi), HQC hardware-support ablation on the Xeon, known-answer fingerprints, Core i9 driver script |
| `docs/` | `holes_derivation.md`: step-by-step correctness argument for the carry-less multiplication with a worked example |

## The HQC multiplication in one paragraph

HQC multiplies bit strings of 17,669 to 57,637 bits modulo X^n - 1 (carry-less multiplication). The HQC reference does this bit by bit on processors without a carry-less multiply instruction. Both proposed variants compute 32 x 32-bit carry-less products with 16 ordinary integer multiplications on masked operands ("multiplication with holes", known from BearSSL's constant-time GHASH; see `docs/holes_derivation.md`), use one Karatsuba step for 64-bit words, and Karatsuba recursion down to single words. They differ in memory layout: the **fast** variant uses one buffer of 4m + 64 words plus the double-length product; the **low-memory** variant folds each partial product into the n-word result immediately and keeps operand sums in the output area (about 2.6m words in total). Both are constant-time C with no secret-dependent branches or memory accesses, and are drop-in replacements for `gf2x.c` in the HQC reference / liboqs.

## Main results on the ESP32-P4 (360 MHz, -O2)

| | Reference | Fast variant | Low-memory variant |
|---|---|---|---|
| HQC speed vs reference | 1x | 5.9-8.6x | 5.6-8.2x |
| HQC peak stack vs reference | 100% | 49-61% | 34-49% |
| HQC-1 KeyGen / Encaps / Decaps (ms) | 113.7 / 226.2 / 343.4 | 18.8 / 36.1 / 58.4 | 19.6 / 37.9 / 61.0 |
| HQC-1 stack (KB) | 50.8 / 57.3 / 63.9 | 26.0 / 32.4 / 39.0 | 18.1 / 24.6 / 31.2 |

- Correctness: both variants match the reference on 3,000 products per parameter set (`hqc_multiplication/test.sh`) and reproduce the official liboqs 0.16.0 known-answer tests for HQC-1/3/5 on the ESP32-P4 (`esp32p4/hqc_kat`, compared with `linux/kat_fingerprints.sh`).
- Constant time: the ESP32-P4 multiply instructions take the same time for all operands, and a fixed-versus-random Welch t-test (dudect method) on the device finds no input-dependent timing for either variant, |t| <= 1.4 (`esp32p4/ct_test`).
- Memory: the measured stack saving agrees with the buffer-size model (`hqc_multiplication/tmpbound.py`): 24.8 / 51.4 / 83.3 KB measured vs 25.5 / 52.1 / 84.0 KB predicted for the fast variant; a further 7.9 / 15.6 / 24.9 KB measured vs 7.8 / 15.6 / 24.9 KB predicted for the low-memory variant.
- Ablation (`gf2x_ablation.c`): the word-level product alone gives 5.3-7.7x with unchanged stack; the memory layout alone halves the stack with unchanged time.

## Reproducing

### Test the multiplication on a PC
```
cd hqc_multiplication
bash test.sh          # needs gcc; prints mismatches=0 for both variants and all three sizes
python3 tmpbound.py   # buffer sizes predicted by the memory model
```

### ESP32-P4
Software: ESP-IDF v6.0.3, ESP-PQC with liboqs 0.16.0, chip revision v1.0 at 360 MHz.

1. In ESP-PQC, set `OQS_ESP32_BUILD` to `OFF` in `components/liboqs/cmake/oqs_kconfig_options.cmake`, so that the ESP32-P4 runs the same liboqs code as the other platforms (the paper reports both settings).
2. Copy the `install_*.ps1` scripts and the `gf2x_*.c` files from `hqc_multiplication/` into the ESP-PQC folder and install a variant:
   ```
   powershell -ExecutionPolicy Bypass -File .\install_lowmem.ps1          # low-memory variant
   powershell -ExecutionPolicy Bypass -File .\install_gf2x.ps1            # fast variant
   powershell -ExecutionPolicy Bypass -File .\install_gf2x.ps1 -Restore   # back to the reference
   powershell -ExecutionPolicy Bypass -File .\install_ablation.ps1 -Base 1 -Layout 0 -Threshold 1   # ablation builds
   ```
3. Build an application from `esp32p4/` inside ESP-PQC's `examples` folder:
   ```
   idf.py set-target esp32p4
   idf.py fullclean build flash monitor
   ```
   `ct_test` and `mul_compare` contain their own copies of the multiplications and need no installation step.

### Linux (Xeon, Raspberry Pi, Core i9)
Software: PQC-LEO with liboqs 0.16.0 and OpenSSL 3.6.1; HQC upstream commit 161cd4fdf6b4a5198cf40b3a1243f9f27f13e03d for the hardware-support ablation. Each script describes its use at the top.

## License

MIT (see `LICENSE`). `gf2x_ref.c` and the files derived from it come from the HQC reference implementation, which is in the public domain.
