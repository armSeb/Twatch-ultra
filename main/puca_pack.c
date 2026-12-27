/* puca_pack.c — voir puca_pack.h */
#include "puca_pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "src/libs/tjpgd/tjpgd.h"
#ifdef ESP_PLATFORM
#include "miniz.h"                       /* tinfl de la ROM */
extern const uint8_t pak0[] asm("_binary_puca_pak_start");
extern const uint8_t pak1[] asm("_binary_puca_pak_end");
#else
#include <zlib.h>
static uint8_t *pak0, *pak1;             /* simulateur : lu dans $PUCA_PAK */
static void pak_open(void)
{
    if (pak0) return;
    FILE *f = fopen(getenv("PUCA_PAK"), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    pak0 = malloc((size_t)n);
    pak1 = pak0 + fread(pak0, 1, (size_t)n, f);
    fclose(f);
}
#endif

typedef struct { char name[16]; uint32_t off, len, raw; } ent_t;       /* raw = 0 : non compressé */

#define NKEEP 128                       /* maillages, icônes (une entrée par taille) */
typedef struct { const ent_t *e; int px; void *data; lv_image_dsc_t dsc; } keep_t;
EXT_RAM_BSS_ATTR static keep_t s_keep[NKEEP];
static int s_n;

static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

static const ent_t *find(const char *name)
{
#ifndef ESP_PLATFORM
    pak_open();
    if (!pak0) return NULL;
#endif
    if (pak1 - pak0 < 8 || memcmp(pak0, "PPAK", 4)) return NULL;
    uint32_t n = *(const uint32_t *)(pak0 + 4);
    const ent_t *e = (const ent_t *)(pak0 + 8);
    for (uint32_t i = 0; i < n; i++)
        if (!strncmp(e[i].name, name, sizeof e[i].name)) return &e[i];
    return NULL;
}

static bool inflate_to(const ent_t *e, void *dst)
{
    const uint8_t *src = pak0 + e->off;
#ifdef ESP_PLATFORM
    tinfl_decompressor *inf = ps(sizeof *inf);       /* ~11 Ko : pas sur la pile */
    if (!inf) return false;
    tinfl_init(inf);
    size_t in = e->len, out = e->raw;
    tinfl_status st = tinfl_decompress(inf, src, &in, dst, dst, &out, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    heap_caps_free(inf);
    return st == TINFL_STATUS_DONE && out == e->raw;
#else
    z_stream z = { 0 };
    inflateInit2(&z, -15);
    z.next_in = (Bytef *)src; z.avail_in = e->len; z.next_out = dst; z.avail_out = e->raw;
    inflate(&z, Z_FINISH);
    bool ok = z.total_out == e->raw;
    inflateEnd(&z);
    return ok;
#endif
}

static keep_t *kept(const ent_t *e, int px)
{
    for (int i = 0; i < s_n; i++) if (s_keep[i].e == e && s_keep[i].px == px) return &s_keep[i];
    return NULL;
}

static void *load(const ent_t *e)
{
    void *p = ps(e->raw);
    if (p && !inflate_to(e, p)) { heap_caps_free(p); p = NULL; }
    return p;
}

const p3_mesh_t *pk_mesh(const char *name)
{
    const ent_t *e = find(name);
    if (!e) return NULL;
    keep_t *k = kept(e, 0);
    if (k) return k->data;
    if (s_n >= NKEEP) return NULL;
    void *p = load(e);
    if (!p) return NULL;
    s_keep[s_n++] = (keep_t){ .e = e, .data = p };
    return p;
}

const uint8_t *pk_props(void)
{
    const ent_t *e = find("props");
    return e ? pak0 + e->off : NULL;
}

const uint8_t *pk_sound(const char *name, uint32_t *len)
{
    char b[16];
    snprintf(b, sizeof b, "s:%s", name);
    const ent_t *e = find(b);
    *len = e ? e->len : 0;
    return e ? pak0 + e->off : NULL;
}

#define IW 72
const lv_image_dsc_t *pk_icon(const char *name, int px)
{
    char b[16];
    snprintf(b, sizeof b, "@%s", name);
    const ent_t *e = find(b);
    if (!e || px < 8 || px > IW) return NULL;
    keep_t *k = kept(e, px);
    if (k) return &k->dsc;
    if (s_n >= NKEEP) return NULL;
    uint8_t *s = load(e);                             /* RGB565 puis alpha */
    size_t n = (size_t)px * px;
    uint8_t *d = s ? ps(n * 3) : NULL;
    if (!d) { heap_caps_free(s); return NULL; }
    const uint16_t *sc = (const uint16_t *)s;
    const uint8_t *sa = s + IW * IW * 2;
    uint16_t *dc = (uint16_t *)d;
    uint8_t *da = d + n * 2;
    /* réduction par moyenne pondérée des pixels couverts (couleur × alpha) */
    for (int y = 0; y < px; y++)
        for (int x = 0; x < px; x++) {
            int x0 = x * IW * 16 / px, x1 = (x + 1) * IW * 16 / px, y0 = y * IW * 16 / px, y1 = (y + 1) * IW * 16 / px;
            uint32_t r = 0, g = 0, bl = 0, a = 0, w = 0;
            for (int j = y0 >> 4; j << 4 < y1; j++)
                for (int i = x0 >> 4; i << 4 < x1; i++) {
                    int wx = LV_MIN(x1, (i + 1) << 4) - LV_MAX(x0, i << 4), wy = LV_MIN(y1, (j + 1) << 4) - LV_MAX(y0, j << 4);
                    uint32_t q = (uint32_t)(wx * wy), al = sa[j * IW + i], t = q * al >> 4;
                    uint16_t c = sc[j * IW + i];
                    r += (c >> 11) * t; g += (c >> 5 & 63) * t; bl += (c & 31) * t;
                    a += t; w += q;
                }
            dc[y * px + x] = a ? (uint16_t)((r / a) << 11 | (g / a) << 5 | (bl / a)) : 0;
            da[y * px + x] = (uint8_t)(w ? LV_MIN(255, (a << 4) / w) : 0);
        }
    heap_caps_free(s);
    k = &s_keep[s_n++];
    *k = (keep_t){ .e = e, .px = px, .data = d };
    k->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    k->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    k->dsc.header.w = k->dsc.header.h = (uint32_t)px;
    k->dsc.header.stride = (uint32_t)px * 2;
    k->dsc.data = d;
    k->dsc.data_size = n * 3;
    return &k->dsc;
}

/* ------------------------------------------------------------------ JPEG */
typedef struct { const uint8_t *p, *end; uint16_t *dst; int w, h; } jio_t;

static size_t jin(JDEC *jd, uint8_t *buf, size_t n)
{
    jio_t *j = jd->device;
    if (n > (size_t)(j->end - j->p)) n = (size_t)(j->end - j->p);
    if (buf) memcpy(buf, j->p, n);
    j->p += n;
    return n;
}

static int jout(JDEC *jd, void *bmp, JRECT *r)
{
    static const uint8_t B[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    jio_t *j = jd->device;
    const uint8_t *s = bmp;                           /* B, V, R (LVGL) */
    for (int y = r->top; y <= r->bottom; y++)
        for (int x = r->left; x <= r->right; x++, s += 3) {
            if (x >= j->w || y >= j->h) continue;
            int t = B[y & 3][x & 3];
            int c0 = (s[2] + (t >> 1)) >> 3, c1 = (s[1] + (t >> 2)) >> 2, c2 = (s[0] + (t >> 1)) >> 3;
            j->dst[y * j->w + x] = (uint16_t)(LV_MIN(c0, 31) << 11 | LV_MIN(c1, 63) << 5 | LV_MIN(c2, 31));
        }
    return 1;
}

bool pk_photo(const char *name, uint16_t *dst, int w, int h)
{
    const ent_t *e = find(name);
    if (!e) return false;
    JDEC *jd = ps(sizeof *jd);
    void *pool = heap_caps_malloc(8192, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!pool) pool = ps(8192);
    jio_t io = { pak0 + e->off, pak0 + e->off + e->len, dst, w, h };
    bool ok = jd && pool && jd_prepare(jd, jin, pool, 8192, &io) == JDR_OK && jd_decomp(jd, jout, 0) == JDR_OK;
    heap_caps_free(pool);
    heap_caps_free(jd);
    return ok;
}

bool pk_mask(const char *name, uint8_t *dst, int n)
{
    const ent_t *e = find(name);
    return e && e->raw == (uint32_t)n && inflate_to(e, dst);
}

void pk_free(void)
{
    for (int i = 0; i < s_n; i++) heap_caps_free(s_keep[i].data);
    s_n = 0;
}
