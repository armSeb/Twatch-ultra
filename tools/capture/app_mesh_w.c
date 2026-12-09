#include "app_mesh.c"
void sim_mesh_sheet(void){ static binfo_t b; mc_msg_t m; mc_msg_get(103,&m); b.seq=103; b.ts=m.ts; b.kind=m.kind; b.hops=2; b.snr_q4=22; snprintf(b.who,sizeof b.who,"Yann"); sheet_open(&b); }
void sim_mesh_open(int kind, int p, const char *name){ uint8_t peer[MC_PEER_LEN]={p}; app_mesh_open_conv(kind, peer, name); }
