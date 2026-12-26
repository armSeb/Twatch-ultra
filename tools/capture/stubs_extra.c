/* Données factices et remplaçants des pilotes pour le simulateur de captures (build.sh). */
#include "app.h"
#include "fonts/fonts.h"
#include "ui_kit.h"
uint32_t esp_random(void){ return (uint32_t)rand() ^ (uint32_t)rand() << 16; }
int nvs_open(const char*a,int m,uint32_t*h){return -1;}
int nvs_close(){return 0;} int nvs_commit(){return 0;}
int nvs_get_blob(){return -1;} int nvs_get_i16(){return -1;} int nvs_get_u8(){return -1;} int nvs_get_u16(){return -1;} int nvs_get_u32(){return -1;} int nvs_get_i32(){return -1;} int nvs_get_str(){return -1;}
int nvs_set_blob(){return 0;} int nvs_set_i16(){return 0;} int nvs_set_u8(){return 0;}
int mbedtls_sha256(){return 0;} size_t heap_caps_get_total_size(){return 8u<<20;} int esp_ota_mark_app_valid_cancel_rollback(){return 0;}
const app_t app_wifi = { .name="Wi-Fi", .icon=SYM_WIFI, .color=0x06B6D4 };
const app_t app_tone = { .name="Tone", .icon=LV_SYMBOL_BELL, .color=0xEC4899 };
#include "meshcore/mc_port.h"
#include "meshcore/mc_region.h"
#include "power.h"
#include "ble.h"
#include <time.h>
#include <stdio.h>
#include <string.h>
static mc_msg_t M[] = {
  {101, 0, 0, MC_CONV_CHANNEL, MC_F_READ, 28, 2, {1}, "Public", "Gwen 🌿: Quelqu'un capte le relais du Mont-Saint-Michel ?"},
  {102, 0, 0, MC_CONV_CHANNEL, MC_F_READ|MC_F_OUT|MC_F_WATCH|MC_F_ACK, 0, 3, {1}, "Public", "Seb: Oui, 2 sauts depuis Avranches 👍"},
  {103, 0, 0, MC_CONV_CHANNEL, 0, 22, 2, {1}, "Public", "Yann: @[Seb] tu passes au rassemblement samedi ?"},
  {201, 0, 0, MC_CONV_CONTACT, 0, 34, 1, {2}, "Gwen 🌿", "On se retrouve au port à 18 h ? ⛵"},
};
#define NM (int)(sizeof M/sizeof M[0])
static void fixts(void){ static int d; if(d) return; d=1; uint32_t now=time(NULL); for(int i=0;i<NM;i++) M[i].ts=now-600+i*120; }
bool mc_running(void){ return true; }
bool mc_msg_get(uint32_t seq, mc_msg_t *o){ fixts(); for(int i=0;i<NM;i++) if(M[i].seq==seq){*o=M[i];return true;} return false; }
int mc_history_count(void){ return NM; }
bool mc_history_get(int i, mc_msg_t *o){ fixts(); if(i<0||i>=NM) return false; *o=M[NM-1-i]; return true; }
int mc_unread_total(uint8_t k){ return k==MC_CONV_CONTACT?1:1; }
int mc_conv_messages(uint8_t kind, const uint8_t *peer, uint32_t before, mc_msg_t *out, int max){
  fixts(); int n=0; for(int i=NM-1;i>=0&&n<max;i--) if(M[i].kind==kind&&M[i].peer[0]==peer[0]&&M[i].seq<before) out[n++]=M[i]; return n; }
int mc_conv_list(uint8_t kind, mc_conv_t *o, int max){
  uint32_t now=time(NULL);
  static const struct {uint8_t k; uint8_t p; const char*n; int u; const char*l; uint8_t h; int ago;} C[]={
    {MC_CONV_CONTACT,2,"Gwen 🌿",1,"On se retrouve au port à 18 h ? ⛵",1,60},
    {MC_CONV_CONTACT,3,"Anna",0,"Merci, bien reçu !",2,3600},
    {MC_CONV_CONTACT,4,"Erwan 📡",0,"Le relais est réparé",0,7200},
    {MC_CONV_CONTACT,5,"Loïc",0,"À demain",3,86400},
    {MC_CONV_CHANNEL,1,"Public",1,"Yann: @[Seb] tu passes au rassemblement…",0,120},
    {MC_CONV_CHANNEL,6,"#bretagne",0,"Mael: belle portée ce soir",0,5400},
    {MC_CONV_CHANNEL,7,"#test",0,"Seb: ping",0,90000},
  };
  int n=0; for(unsigned i=0;i<sizeof C/sizeof C[0];i++) if(C[i].k==kind){ if(n<max){ mc_conv_t*c=&o[n]; memset(c,0,sizeof*c); c->kind=kind; c->peer[0]=C[i].p; snprintf(c->name,sizeof c->name,"%s",C[i].n); c->unread=C[i].u; c->last_ts=now-C[i].ago; c->hops=C[i].h; snprintf(c->last,sizeof c->last,"%s",C[i].l);} n++; }
  return n; }
int mc_msg_region(uint32_t seq, char name[MC_REGION_NAME]){ snprintf(name, MC_REGION_NAME, "%s", "fr-bzh"); return MC_RGN_NAMED; }
void mc_get_status(mc_status_t *o){ memset(o,0,sizeof*o); snprintf(o->name,sizeof o->name,"Seb"); o->freq_mhz=869.618f; o->bw_khz=62.5f; o->sf=8; o->cr=8; o->tx_dbm=22; o->contacts=42; o->rx_boost=1; }
int power_percent(void){ return 78; }
bool sd_mounted(void){ return true; }
#include "sdcard.h"
int sim_sd_state = SD_MOUNTED;      /* le script passe à SD_FAILED pour la fenêtre de réparation */
void sd_get_info(sd_info_t *o){ memset(o,0,sizeof*o); o->state=sim_sd_state; o->total=1966080000ull; o->free=1530000000ull; snprintf(o->name,sizeof o->name,"SD02G"); }
/* mise à jour : point d'accès simulé, activé par le script */
const app_t app_sdr = { .name="SDR", .icon=SYM_WIFI, .color=0x22C55E };
bool sim_ota;
const esp_app_desc_t *esp_app_get_description(void){ static esp_app_desc_t d; strcpy(d.version, "0.14.2"); return &d; }
bool ota_active(void){ return sim_ota; }
const char *ota_start(void){ sim_ota = true; return NULL; }
const char *ota_ssid(void){ return "twatch-ultra-OTA"; }
const char *ota_password(void){ return "48203917"; }
const char *ota_other_version(void){ return "0.12.1"; }
const char *ota_gh_latest(void){ return "0.13.0"; }
const char *ota_gh_error(void){ return ""; }
