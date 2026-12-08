#include "zoom_blit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint16_t lcd[ACE_LCD_W*ACE_LCD_H];
int main(int argc,char**argv){
  int dims[][2]={{1,1},{2,3},{15,15},{16,16},{17,300},{320,240},{240,320},{2000,16},{16,3000},{1000,5}};
  uint16_t zs[]={256,384,512,768,1024};
  for(unsigned d=0;d<sizeof dims/sizeof*dims;d++){
    int w=dims[d][0],h=dims[d][1]; size_t px=(size_t)w*h; if(px>20000000) continue;
    uint16_t*src=calloc(px,2);
    for(int rot=0;rot<2;rot++)for(int z=0;z<5;z++)for(int pan=-1;pan<=1;pan++){
      ace_view_t v={0}; v.zoom_q8=zs[z]; v.rotate_90=rot; v.pan_x=pan*30000; v.pan_y=-pan*30000;
      ace_view_clamp(&v,w,h);
      fprintf(stderr,"%dx%d rot%d z%d pan%d\n",w,h,rot,z,pan);
      ace_zoom_blit_rgb565(src,w,h,lcd,&v);
    }
    free(src);
  }
  puts("ok");
}
