/* Simulateur de captures : affichage LVGL en mémoire, horloge simulée, écriture PPM. */
#include <sys/types.h>
#include "ui.c"
#include <time.h>
#define W 410
#define H 502
static uint16_t fb[W*H];
static int64_t s_now_us = 1000000;
int64_t esp_timer_get_time(void){ return s_now_us; }
TickType_t xTaskGetTickCount(void){ return s_now_us/1000; }
static uint32_t tick_cb(void){ return s_now_us/1000; }
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px){
    int w = a->x2-a->x1+1; uint16_t *p=(uint16_t*)px;
    for(int y=a->y1;y<=a->y2;y++) memcpy(&fb[y*W+a->x1], &p[(y-a->y1)*w], w*2);
    lv_display_flush_ready(d);
}
void sim_run(int ms){ for(int i=0;i<ms;i+=10){ s_now_us+=10000; lv_timer_handler(); } }
void sim_shot(const char *name){
    lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    char p[256]; snprintf(p,sizeof p,"%s/%s.ppm",getenv("SHOTS"),name);
    FILE *f=fopen(p,"wb"); fprintf(f,"P6 %d %d 255\n",W,H);
    for(int i=0;i<W*H;i++){ uint16_t c=fb[i]; uint8_t rgb[3]={ (c>>11)<<3|(c>>13), ((c>>5)&63)<<2|((c>>9)&3), (c&31)<<3|((c>>2)&7)}; fwrite(rgb,1,3,f);}
    fclose(f);
}
static uint8_t buf1[W*40*2], buf2[W*40*2];
void sim_init(void){
    lv_init(); lv_tick_set_cb(tick_cb);
    lv_display_t *d=lv_display_create(W,H);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buf1,buf2,sizeof buf1,LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush_cb);
}
void sim_script(void);
int main(void){ sim_init(); sim_script(); return 0; }
