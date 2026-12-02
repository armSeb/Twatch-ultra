/*
 * xmp_psram.h — inclus de force dans chaque fichier de libxmp-lite : toutes
 * les allocations du module (motifs, pistes, échantillons, tampons du
 * mixeur) vont en PSRAM. La RAM interne reste au Wi-Fi, au BLE et au DMA.
 */
#pragma once
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#define XMP_PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define malloc(n)     heap_caps_malloc((n), XMP_PSRAM_CAPS)
#define calloc(n, m)  heap_caps_calloc((n), (m), XMP_PSRAM_CAPS)
#define realloc(p, n) heap_caps_realloc((p), (n), XMP_PSRAM_CAPS)
