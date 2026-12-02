# libxmp-lite 4.6.3 (MIT, voir LICENSE et NOTICE.md) : lecteur de modules
# MOD, S3M, XM et IT. Sources d'origine, sans retouche ; toutes les
# allocations sont redirigées en PSRAM (compat/xmp_psram.h).
file(GLOB SRCS "src/*.c" "src/loaders/*.c")
idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "include/libxmp-lite"
    PRIV_INCLUDE_DIRS "src" "src/loaders" "compat"
    PRIV_REQUIRES heap
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE LIBXMP_CORE_PLAYER LIBXMP_STATIC BUILDING_STATIC)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -include xmp_psram.h
    -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function -Wno-maybe-uninitialized
    -Wno-implicit-fallthrough -Wno-unused-parameter -Wno-sign-compare -Wno-array-bounds -Wno-stringop-overflow
    -Wno-format-truncation -Wno-char-subscripts)
