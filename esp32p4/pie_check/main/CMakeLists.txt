# If one of the pie_mul_*.S files fails to assemble, delete it from this list and
# rebuild: the C code has a fallback, and the program reports that test as skipped.
idf_component_register(SRCS "main.c"
                            "v1_real.c" "v1_stub.c" "v1_nox.c"
                            "v3_real.c" "v3_stub.c" "v3_nox.c"
                            "v5_real.c" "v5_stub.c" "v5_nox.c"
                            "pie_xor.S" "pie_mul_s16.S" "pie_mul_u16.S"
                       INCLUDE_DIRS ".")
