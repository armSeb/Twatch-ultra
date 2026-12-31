#include "app_mesh.c"
void sim_mesh_sheet(void){ static binfo_t b; mc_msg_t m; mc_msg_get(103,&m); b.seq=103; b.ts=m.ts; b.kind=m.kind; b.hops=2; b.snr_q4=22; snprintf(b.who,sizeof b.who,"Yann"); sheet_open(&b); }
void sim_mesh_open(int kind, int p, const char *name){ uint8_t peer[MC_PEER_LEN]={p}; app_mesh_open_conv(kind, peer, name); }
void sim_mesh_tab(int t){ m_tab=t; update_tabs(); lv_buttonmatrix_set_button_ctrl(v_tabs, t, LV_BUTTONMATRIX_CTRL_CHECKED); tab_switch_async(NULL); }
void sim_mesh_regions(int pick){ if(pick) mc_region_set(c_conv.peer,"fr-bzh"); reg_open(pick, pick?c_conv.peer:NULL, pick?"Public":NULL); }
static bool sim_send(const char *t, void *ud){ return false; }
void sim_mesh_compose(int mode){ settings_get()->kb_mode=mode; compose_prefill(77+mode, "On se retrouve au port ? ⛵"); compose_open(v_scr, "Gwen 🌿", 77+mode, 158, 0, sim_send, NULL); }
