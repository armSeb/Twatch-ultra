/*
 * puca_pack.h — données de l'app Púca (assets/puca.pak, fabriqué par
 * tools/puca3d/pack.py) : maillages, décors en JPEG avec leur masque de ciel,
 * icônes. Le pack reste en flash ; ce qui sert est décompressé en PSRAM.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "puca3d.h"

/* maillage par nom ("horse", "apple"…), gardé jusqu'à pk_free() ; NULL si absent */
const p3_mesh_t *pk_mesh(const char *name);
/* table des couleurs des objets : 64 × RVB 8 bits */
const uint8_t *pk_props(void);
/* son « nom » (24 kHz mono, ADPCM IMA), lu directement en flash ; NULL si absent */
const uint8_t *pk_sound(const char *name, uint32_t *len);
/* icône (dessinée en 72×72) réduite à px × px, gardée jusqu'à pk_free() */
const lv_image_dsc_t *pk_icon(const char *name, int px);
/* décor JPEG → RGB565 tramé (dst : w × h) */
bool pk_photo(const char *name, uint16_t *dst, int w, int h);
/* masque du relief : 0 ciel … 255 relief */
bool pk_mask(const char *name, uint8_t *dst, int n);
void pk_free(void);
