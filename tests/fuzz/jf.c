#include "ace_jpeg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); rewind(f); uint8_t*b=malloc(n); fread(b,1,n,f); fclose(f);
  srand(atoi(argv[2])); uint8_t *mut=malloc(n);
  for(int it=0;it<20000;it++){
    uint32_t len=n; memcpy(mut,b,n);
    int k=1+rand()%5; for(int j=0;j<k;j++){ int p=(rand()%3==0)? rand()%n : rand()%(n<700?n:700); mut[p]=rand()%4?rand():mut[p]^(1<<(rand()%8)); }
    if(rand()%5==0) len=rand()%n;
    /* heap-exact pool and dst so ASan sees any overrun */
    uint8_t*pool=malloc(ACE_JPEG_POOL_SIZE); ace_jpeg_info_t inf;
    uint8_t *cp=malloc(len?len:1); memcpy(cp,mut,len);
    if(ace_jpeg_probe(pool,ACE_JPEG_POOL_SIZE,cp,len,&inf)==0){
      for(uint8_t sc=0;sc<4;sc++){
        uint32_t px=(uint32_t)ace_jpeg_scaled_dim(inf.width,sc)*ace_jpeg_scaled_dim(inf.height,sc);
        if(px>4000000||px==0) continue;
        uint16_t*d=malloc(px*2); uint16_t w,h; ace_jpeg_decode(pool,ACE_JPEG_POOL_SIZE,cp,len,sc,d,px,&w,&h); free(d);
      }
    }
    free(pool); free(cp);
  }
  puts("ok");
}
