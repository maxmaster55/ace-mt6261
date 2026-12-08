#include "player_core.h"
#include "ace_jpeg.h"
#include "ace_resume.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
static uint8_t *g_buf; static uint32_t g_len, g_pos;
static int rd(void*c,void*b,uint32_t n){(void)c; if(g_pos>=g_len)return 0; uint32_t k=g_len-g_pos; if(k>n)k=n; memcpy(b,g_buf+g_pos,k); g_pos+=k; return k;}
static int sk(void*c,uint64_t o){(void)c; if(o>g_len)return -1; g_pos=o; return 0;}
static uint64_t sz(void*c){(void)c;return g_len;}
static ace_player_t P; static uint16_t lcd[ACE_LCD_W*ACE_LCD_H];
static void al(int s){(void)s; write(2,"HANG\n",5); _exit(99);}
int main(int argc,char**argv){
  signal(SIGALRM,al); alarm(10);
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); g_len=ftell(f); rewind(f); g_buf=malloc(g_len+1); fread(g_buf,1,g_len,f); fclose(f);
  static mp4_stsc_entry_t stsc[ACE_MP4_MAX_STSC]; static mp4_stts_entry_t stts[ACE_MP4_MAX_STTS];
  ace_io_t io={0,rd,sk,sz};
  ace_player_init(&P);
  static avi_frame_t fr[4096];
  if(g_len>=12&&!memcmp(g_buf,"RIFF",4)){ avi_init(&P.avi,io); P.avi.video_frames=fr; P.avi.max_video_frames=4096; if(avi_probe(&P.avi)) return 0;}
  else { P.mp4.video.stsc=stsc;P.mp4.video.max_stsc=ACE_MP4_MAX_STSC;P.mp4.video.stts=stts;P.mp4.video.max_stts=ACE_MP4_MAX_STTS; }
  if(ace_player_open(&P,io)!=0) return 0;
  if(!ace_player_is_mjpeg(&P)||!P.frame_count) return 0;
  static uint8_t cbuf[256*1024]; static uint8_t pool[ACE_JPEG_POOL_SIZE] __attribute__((aligned(8)));
  static uint16_t frame[320*240];
  ace_jpeg_info_t info; ace_sample_loc_t m;
  P.frame_index=0; int n=ace_player_read_frame(&P,cbuf,sizeof cbuf,&m); if(n<=0||ace_jpeg_probe(pool,sizeof pool,cbuf,n,&info)) return 0;
  uint8_t sc=ace_jpeg_pick_scale(info.width,info.height,320*240);
  uint32_t px=(uint32_t)ace_jpeg_scaled_dim(info.width,sc)*ace_jpeg_scaled_dim(info.height,sc);
  uint16_t *fb=malloc(px*2+2); P.src_w=ace_jpeg_scaled_dim(info.width,sc); P.src_h=ace_jpeg_scaled_dim(info.height,sc);
  unsigned seed=g_len*2654435761u;
  for(int i=0;i<300;i++){
    seed=seed*1103515245+12345; int k=(seed>>16)%12;
    ace_key_t keys[]={ACE_KEY_LEFT,ACE_KEY_RIGHT,ACE_KEY_UP,ACE_KEY_DOWN,ACE_KEY_HASH,ACE_KEY_STAR,ACE_KEY_2,ACE_KEY_7,ACE_KEY_9,ACE_KEY_1,ACE_KEY_OK,ACE_KEY_0};
    ace_player_handle_key(&P,keys[k]);
    ace_player_advance(&P,(seed>>8)%400); ace_player_ms_to_next(&P);
    n=ace_player_read_frame(&P,cbuf,sizeof cbuf,&m);
    if(n>0){ uint16_t w,h; if(ace_jpeg_decode(pool,sizeof pool,cbuf,n,sc,fb,px,&w,&h)==0){P.src_w=w;P.src_h=h;}
      ace_player_render(&P,fb,lcd);}
  }
  return 0;
}
