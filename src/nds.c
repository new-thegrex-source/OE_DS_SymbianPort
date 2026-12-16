/* Minimal NitroFS reader for the Orcs & Elves YOEE cartridge. No memory
 * mapping, 16 MB ROM copy or writeable extraction directory required. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "nds.h"

typedef unsigned char u8;
typedef struct { char path[80]; unsigned ofs, len; } Entry;
static Entry files[256];
static int fileCount;
static FILE *rom;
static unsigned limit;
static unsigned u16(const u8 *p) {return (unsigned)p[0] | ((unsigned)p[1]<<8);}
static unsigned u32(const u8 *p) {return u16(p) | (u16(p+2)<<16);}

static int readAt(unsigned pos, void *buf, size_t size)
{
    if (!rom || pos>limit || size>limit-pos || fseek(rom,(long)pos,SEEK_SET)) return -1;
    return fread(buf,1,size,rom)==size ? 0 : -1;
}
void Nds_close(void)
{
    if (rom) fclose(rom);
    rom=NULL;
    fileCount=0;
}

static int folder(const u8 *fnt, unsigned fs, const u8 *fat, unsigned n,
                  unsigned id, const char *path, unsigned depth)
{
    char full[80];
    unsigned p, fid;
    if (depth>7 || id*8+8>fs) return -1;
    p=u32(fnt+id*8);
    fid=u16(fnt+id*8+4);
    while (p<fs) {
        unsigned tag=fnt[p++], len=tag&127, off=strlen(path);
        if (!tag) return 0;
        if (!len || p+len>fs || off+len+2>=sizeof full) return -1;
        memcpy(full,path,off);
        if(off) full[off++]='/';
        memcpy(full+off,fnt+p,len);
        full[off+len]=0;
        p+=len;
        if (tag&128) {
            if(p+2>fs || folder(fnt,fs,fat,n,u16(fnt+p)&4095,full,depth+1)) return -1;
            p+=2;
        } else {
            if (fid>=n || fileCount>=256) return -1;
            unsigned a=u32(fat+fid*8), b=u32(fat+fid*8+4);
            if(a>b || b>limit) return -1;
            Entry *e=&files[fileCount++];
            strcpy(e->path,full);
            e->ofs=a;
            e->len=b-a;
            fid++;
        }
    }
    return -1;
}
int Nds_init(void)
{
    u8 hdr[0x60], *buf=NULL;
    unsigned fs,ts;
    long len;
    if(rom) return 0;
    rom=fopen(Plat_dataPath("rom.nds"),"rb");
    if (!rom || fseek(rom,0,SEEK_END) || (len=ftell(rom)) < (long)sizeof hdr) goto fail;
    limit=(unsigned)len;
    if (readAt(0,hdr,sizeof hdr) || memcmp(hdr+12,"YOEE",4)) goto fail;
    fs=u32(hdr+68);
    ts=u32(hdr+76);
    if(fs<8 || fs>65536 || ts<8 || ts>2048 || !(buf=malloc(fs+ts))) goto fail;
    if (readAt(u32(hdr+64),buf,fs) || readAt(u32(hdr+72),buf+fs,ts) ||
        folder(buf,fs,buf+fs,ts/8,0,"",0) || !fileCount) goto fail;
    free(buf);
    return 0;
fail:
    free(buf);
    Nds_close();
    return -1;
}
static const Entry *findEntry(const char *name)
{
    if (!name || Nds_init()) return NULL;
    for(int i=0;i<fileCount;i++) {
        const char *a=name, *b=files[i].path;
        while (*a && *b && ((*a>='A'&&*a<='Z'?*a+32:*a)==(*b>='A'&&*b<='Z'?*b+32:*b))) {a++;b++;}
        if(!*a && !*b)return &files[i];
    }
    return NULL;
}
int Nds_slice(const char *path,size_t offset,void *out,size_t size)
{
    const Entry *e=findEntry(path);
    if(!e || !out || offset>e->len || size>e->len-offset)return -1;
    return readAt(e->ofs+(unsigned)offset,out,size);
}
unsigned char *Nds_lz10(const unsigned char *src,int len,int *outSize)
{
    if(!src || len<4 || src[0]!=16)return NULL;
    int n=(int)(u32(src)>>8);
    if(!n || n>4194304)return NULL;
    u8 *out=malloc((size_t)n+1);
    if(!out) return NULL;
    int p=4,d=0;
    while(d<n) {
        if(p>=len)goto fail;
        int flags=src[p++];
        for(int mask=128;mask && d<n;mask>>=1) {
            if(p>=len)goto fail;
            if(flags&mask) {
                if(p+2>len)goto fail;
                int m=(src[p]>>4)+3;
                int dist=((src[p]&15)<<8)+src[p+1]+1;
                p+=2;
                if(dist>d)goto fail;
                while(m-- && d<n) {out[d]=out[d-dist];d++;}
            } else out[d++]=src[p++];
        }
    }
    out[n]=0;
    *outSize=n;
    return out;
fail:
    free(out);
    return NULL;
}
int Nds_read(const char *path,u8 **out,size_t *size)
{
    const Entry *e=findEntry(path);
    int lz=0,n=0;
    *out=NULL;
    *size=0;
    if(!e && path && strlen(path)<76) {
        char full[80];
        strcpy(full,path);
        strcat(full,".lz");
        e=findEntry(full);
        lz=1;
    }
    if(!e || e->len>4194304)return -1;
    u8 *raw=malloc(e->len+1);
    if(!raw || readAt(e->ofs,raw,e->len)) {free(raw);return -1;}
    raw[e->len]=0;
    if(lz) {
        *out=Nds_lz10(raw,(int)e->len,&n);
        free(raw);
        if(!*out)return -1;
        *size=(size_t)n;
    } else {
        *out=raw;
        *size=e->len;
    }
    return 0;
}
