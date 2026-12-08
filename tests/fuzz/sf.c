#include "srt_parser.h"
#include "ace_resume.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); rewind(f); char*b=malloc(n); fread(b,1,n,f); fclose(f);
  static srt_track_t t; srand(1);
  for(int it=0;it<200000;it++){ long len=n; char*m=malloc(n); memcpy(m,b,n);
    for(int j=rand()%6;j>0;j--) m[rand()%n]=rand()%3?" \r\n-:,>0123456789"[rand()%17]:rand();
    if(rand()%3==0) len=rand()%n; char*e=malloc(len?len:1); memcpy(e,m,len); srt_parse(&t,e,len); srt_find_active(&t,rand()); free(e); free(m);}
  /* resume */
  ace_resume_db_t db; for(int it=0;it<100000;it++){ uint8_t raw[sizeof db]; for(unsigned i=0;i<sizeof raw;i++)raw[i]=rand(); 
    if(it%2){ ace_resume_init(&db); memcpy(raw,&db,sizeof db);} ace_resume_load(&db,raw,sizeof db); for(int k=0;k<20;k++) ace_resume_put(&db,rand()%8,rand()); ace_resume_get(&db,3);}
  puts("ok");
}
