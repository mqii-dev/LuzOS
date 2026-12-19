#include "luz_zip.h"
#include <stdlib.h>
#include <string.h>

/* ---- inflate ---- */
typedef struct{const unsigned char*p,*end;unsigned bitbuf;int bitcnt;} Bits;
static int bits(Bits*b,int n){
  while(b->bitcnt<n){
    if(b->p>=b->end)return -1;
    b->bitbuf|=(unsigned)(*b->p++)<<b->bitcnt; b->bitcnt+=8;
  }
  int v=(int)(b->bitbuf&((1u<<n)-1)); b->bitbuf>>=n; b->bitcnt-=n; return v;
}
typedef struct{short counts[16]; short symbols[320];} Huff;
static int huff_build(Huff*h,const unsigned char*lengths,int n){
  memset(h->counts,0,sizeof h->counts);
  for(int i=0;i<n;i++)h->counts[lengths[i]]++;
  if(h->counts[0]==n)return 0;
  int left=1;
  for(int len=1;len<16;len++){left<<=1;left-=h->counts[len];if(left<0)return -1;}
  short offs[16]={0};
  for(int len=1;len<15;len++)offs[len+1]=offs[len]+h->counts[len];
  for(int i=0;i<n;i++)if(lengths[i])h->symbols[offs[lengths[i]]++]=(short)i;
  return 0;
}
static int huff_decode(Bits*b,const Huff*h){
  int code=0,first=0,index=0;
  for(int len=1;len<16;len++){
    int bit=bits(b,1); if(bit<0)return -1;
    code|=bit;
    int count=h->counts[len];
    if(code-first<count)return h->symbols[index+(code-first)];
    index+=count; first=(first+count)<<1; code<<=1;
  }
  return -1;
}
static const short len_base[]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
  35,43,51,59,67,83,99,115,131,163,195,227,258};
static const char len_extra[]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
  3,3,3,3,4,4,4,4,5,5,5,5,0};
static const short dist_base[]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
  257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const char dist_extra[]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
  7,7,8,8,9,9,10,10,11,11,12,12,13,13};

long luz_inflate(const unsigned char*in,size_t in_len,
                 unsigned char*out,size_t out_cap){
  Bits b={in,in+in_len,0,0};
  size_t o=0;
  for(;;){
    int final=bits(&b,1), type=bits(&b,2);
    if(final<0||type<0)return -1;
    if(type==0){ /* stored */
      b.bitbuf=0;b.bitcnt=0;
      if(b.end-b.p<4)return -1;
      int len=b.p[0]|(b.p[1]<<8); b.p+=4;
      if(b.end-b.p<len||o+(size_t)len>out_cap)return -1;
      memcpy(out+o,b.p,len); o+=len; b.p+=len;
    }else{
      Huff lit,dist;
      if(type==1){ /* fixo */
        unsigned char ll[288],dd[32];
        for(int i=0;i<288;i++)ll[i]=i<144?8:i<256?9:i<280?7:8;
        for(int i=0;i<32;i++)dd[i]=5;
        if(huff_build(&lit,ll,288)||huff_build(&dist,dd,32))return -1;
      }else if(type==2){ /* dinamico */
        int hlit=bits(&b,5),hdist=bits(&b,5),hclen=bits(&b,4);
        if(hlit<0||hdist<0||hclen<0)return -1;
        hlit+=257;hdist+=1;hclen+=4;
        static const char order[]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        unsigned char cl[19]={0};
        for(int i=0;i<hclen;i++){int v=bits(&b,3);if(v<0)return -1;cl[order[i]]=(unsigned char)v;}
        Huff ch; if(huff_build(&ch,cl,19))return -1;
        unsigned char lengths[320]={0};
        int i=0;
        while(i<hlit+hdist){
          int sym=huff_decode(&b,&ch); if(sym<0)return -1;
          if(sym<16)lengths[i++]=(unsigned char)sym;
          else if(sym==16){
            if(!i)return -1; int rep=3+bits(&b,2);
            if(rep<3||i+rep>hlit+hdist)return -1;
            while(rep--){lengths[i]=lengths[i-1];i++;}
          }else if(sym==17){
            int rep=3+bits(&b,3); if(rep<3||i+rep>hlit+hdist)return -1;
            i+=rep;
          }else{
            int rep=11+bits(&b,7); if(rep<11||i+rep>hlit+hdist)return -1;
            i+=rep;
          }
        }
        if(huff_build(&lit,lengths,hlit)||
           huff_build(&dist,lengths+hlit,hdist))return -1;
      }else return -1;
      for(;;){
        int sym=huff_decode(&b,&lit); if(sym<0)return -1;
        if(sym<256){
          if(o>=out_cap)return -1;
          out[o++]=(unsigned char)sym;
        }else if(sym==256)break;
        else{
          sym-=257; if(sym>=29)return -1;
          int len=len_base[sym];
          if(len_extra[sym]){int e=bits(&b,len_extra[sym]);if(e<0)return -1;len+=e;}
          int dsym=huff_decode(&b,&dist); if(dsym<0||dsym>=30)return -1;
          int d=dist_base[dsym];
          if(dist_extra[dsym]){int e=bits(&b,dist_extra[dsym]);if(e<0)return -1;d+=e;}
          if((size_t)d>o||o+(size_t)len>out_cap)return -1;
          for(int k=0;k<len;k++){out[o]=out[o-d];o++;}
        }
      }
    }
    if(final)break;
  }
  return (long)o;
}

/* ---- ZIP (diretorio central) ---- */
static unsigned rd16(const unsigned char*p){return p[0]|(p[1]<<8);}
static unsigned rd32(const unsigned char*p){
  return p[0]|(p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);
}
#define LUZ_ZIP_MAX_ENTRY (16u*1024*1024)
static int zip_walk(const unsigned char*zip,size_t n,
                    const char*want,unsigned char**out,size_t*out_len,
                    void(*cb)(const char*,void*),void*ctx){
  if(n<22)return -1;
  size_t eocd=n-22; int found=0;
  for(size_t i=n-22;;i--){
    if(rd32(zip+i)==0x06054b50u){eocd=i;found=1;break;}
    if(i==0||n-i>66000)break;
  }
  if(!found)return -1;
  unsigned count=rd16(zip+eocd+10);
  size_t cd=rd32(zip+eocd+16);
  int listed=0;
  for(unsigned e=0;e<count;e++){
    if(cd+46>n||rd32(zip+cd)!=0x02014b50u)return -1;
    unsigned method=rd16(zip+cd+10);
    unsigned csize=rd32(zip+cd+20), usize=rd32(zip+cd+24);
    unsigned nlen=rd16(zip+cd+28), elen=rd16(zip+cd+30), clen=rd16(zip+cd+32);
    size_t lho=rd32(zip+cd+42);
    if(cd+46+nlen>n)return -1;
    char name[512]; unsigned nl=nlen<511?nlen:511;
    memcpy(name,zip+cd+46,nl); name[nl]=0;
    if(cb){cb(name,ctx);listed++;}
    if(want&&!strcmp(name,want)){
      if(usize>LUZ_ZIP_MAX_ENTRY)return -1;
      if(lho+30>n||rd32(zip+lho)!=0x04034b50u)return -1;
      unsigned lnlen=rd16(zip+lho+26), lelen=rd16(zip+lho+28);
      size_t data=lho+30+lnlen+lelen;
      if(data+csize>n)return -1;
      unsigned char*buf=malloc(usize?usize:1);
      if(!buf)return -1;
      if(method==0){
        if(csize!=usize){free(buf);return -1;}
        memcpy(buf,zip+data,usize);
      }else if(method==8){
        long got=luz_inflate(zip+data,csize,buf,usize);
        if(got!=(long)usize){free(buf);return -1;}
      }else{free(buf);return -1;}
      *out=buf; *out_len=usize; return 0;
    }
    cd+=46+nlen+elen+clen;
  }
  return cb?listed:-1;
}
unsigned char*luz_zip_extract(const unsigned char*zip,size_t zip_len,
                              const char*name,size_t*out_len){
  unsigned char*out=NULL; size_t len=0;
  if(zip_walk(zip,zip_len,name,&out,&len,NULL,NULL)!=0)return NULL;
  if(out_len)*out_len=len;
  return out;
}
int luz_zip_list(const unsigned char*zip,size_t zip_len,
                 void(*cb)(const char*,void*),void*ctx){
  return zip_walk(zip,zip_len,NULL,NULL,NULL,cb,ctx);
}
