#include "mp4_demux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE*F; static long cnt;
static int rd(void*c,void*b,uint32_t n){(void)c;cnt++;return fread(b,1,n,F);}
static int sk(void*c,uint64_t o){(void)c;return fseek(F,o,SEEK_SET);}
static uint64_t sz(void*c){(void)c;long p=ftell(F);fseek(F,0,SEEK_END);long e=ftell(F);fseek(F,p,SEEK_SET);return e;}
int main(int c,char**v){F=fopen(v[1],"rb");mp4_demux_t d;ace_io_t io={0,rd,sk,sz};mp4_init(&d,io);
 static mp4_stsc_entry_t a[512];static mp4_stts_entry_t b[256];d.video.stsc=a;d.video.max_stsc=512;d.video.stts=b;d.video.max_stts=256;
 int r=mp4_open(&d);printf("open %d samples %u chunks %u stsc %u stts %u\n",r,d.video.sample_count,d.video.chunk_count,d.video.stsc_count,d.video.stts_count);
 for(unsigned i=0;i<d.video.stsc_count;i++)printf(" stsc first=%u spc=%u\n",a[i].first_chunk,a[i].samples_per_chunk);
 ace_sample_loc_t l; long c0=cnt; mp4_get_sample(&d,&d.video,d.video.sample_count-1,&l); printf("reads for last sample: %ld\n",cnt-c0);}
