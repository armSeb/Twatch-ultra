/* formicon.c — icône d'une forme : rendu par le moteur de la montre sur noir et
 * sur blanc (l'écart donne la transparence), 288×288 en PAM sur la sortie. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "puca3d.h"
#include "puca_actor.h"
#define N 288
static uint16_t fb[2][N * N];
static void bg(uint16_t *p, int x, int y, int w, int n, void *c)
{
    for (int j = 0; j < n; j++) for (int i = 0; i < w; i++) p[j * P3_TW + i] = c ? 0xFFFF : 0;
}
int main(int argc, char **argv)
{
    int f = atoi(argv[1]);
    static actor_t a;
    light3_t l = { { .16f, .17f, .24f }, { 1.05f, 1, .92f }, { .9f, .9f, 1 }, .25f };
    if (argc < 2 || !p3_init() || !actor_palettes(0, &l, f == AF_GOAT) || !actor_set(&a, f, 0, 0)) return 1;
    a.yaw = -0.85f; a.next_blink = 1e9f; a.look_yaw = -.25f;
    actor_update(&a, .01f, 0);
    float h = actor_height(&a);
    p3_cam_t cam = { .08f, -8, h * .55f, .02f, 0, 0, N * 7.3f / (h * 1.05f), N / 2, N / 2, 2 };
    for (int k = 0; k < 2; k++) { p3_begin(fb[k], N, N, &cam, bg, k ? fb : NULL); actor_draw(&a, 5); p3_end(0, 0, N, N); }
    printf("P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", N, N);
    for (int i = 0; i < N * N; i++) {
        int g0 = (fb[0][i] >> 5 & 63) * 255 / 63, g1 = (fb[1][i] >> 5 & 63) * 255 / 63, al = 255 - (g1 - g0);
        if (al < 0) al = 0;
        if (al > 255) al = 255;
        int c[3] = { (fb[0][i] >> 11) * 255 / 31, g0, (fb[0][i] & 31) * 255 / 31 };
        for (int k = 0; k < 3; k++) putchar(al ? (c[k] * 255 / al > 255 ? 255 : c[k] * 255 / al) : 0);
        putchar(al);
    }
    return 0;
}
