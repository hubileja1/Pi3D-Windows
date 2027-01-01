/* Minimal RGB PNG writer with stored deflate blocks. Fails if the file exists. */
#ifndef APR_PNG_H
#define APR_PNG_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t png_crc(const uint8_t *p,size_t n){
    uint32_t c=~0u;
    while(n--){c^=*p++;for(int k=0;k<8;k++)c=c&1?0xedb88320u^(c>>1):c>>1;}
    return ~c;
}
static void png_be(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static int png_chunk(FILE *f,const char *type,const uint8_t *data,uint32_t n){
    uint8_t *b=malloc(n+12);
    if(!b)return 0;
    png_be(b,n);memcpy(b+4,type,4);if(n)memcpy(b+8,data,n);png_be(b+8+n,png_crc(b+4,n+4));
    int ok=fwrite(b,1,n+12,f)==n+12;
    free(b);return ok;
}
static int png_write(const char *name,const uint8_t *rgba,uint32_t w,uint32_t h){
    size_t row=1+3*(size_t)w,raw=row*h,blocks=(raw+65534)/65535,at=2,pos=0;
    uint8_t *z=malloc(raw+blocks*5+6);
    FILE *f=fopen(name,"wbx");
    if(!z||!f){free(z);if(f)fclose(f);return 0;}
    uint32_t a=1,b=0;
    z[0]=0x78;z[1]=1;
    for(;pos<raw;pos++){
        if(pos%65535==0){
            uint32_t n=raw-pos>65535?65535:(uint32_t)(raw-pos);
            z[at++]=raw-pos<=65535;z[at++]=n;z[at++]=n>>8;z[at++]=~n;z[at++]=(~n)>>8;
        }
        size_t x=pos%row,y=pos/row;
        uint8_t v=x?rgba[4*(y*w+(x-1)/3)+(x-1)%3]:0;
        z[at++]=v;a=(a+v)%65521;b=(b+a)%65521;
    }
    png_be(z+at,b<<16|a);at+=4;
    uint8_t ihdr[13]={0};
    png_be(ihdr,w);png_be(ihdr+4,h);ihdr[8]=8;ihdr[9]=2;
    int ok=fwrite("\x89PNG\r\n\x1a\n",1,8,f)==8 && png_chunk(f,"IHDR",ihdr,13) &&
           png_chunk(f,"IDAT",z,(uint32_t)at) && png_chunk(f,"IEND",NULL,0);
    free(z);
    return fclose(f)==0 && ok;
}
#endif