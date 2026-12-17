#ifndef OEDS_GPU_H
#define OEDS_GPU_H

/* Coordinates are east, north, up. The color array is normalized by GL. */
typedef struct {
    float xyz[3],st[2];
    unsigned char modulate[4];
} DsVertex;

#ifdef __cplusplus
extern "C" {
#endif
/* A masked CPU overlay shares the phone's window with the live 3D view. */
#define DS_SCENE_KEY 0xf81fu
void DsGpu_setWindow(void *window, int bits);
void DsGpu_viewport(int x, int y, int w, int h, int mapId);
int DsGpu_direct(void);
int DsGpu_fade(int level);
int DsGpu_present(unsigned short *pixels, int pitch, int height);
int DsGpu_begin(int w,int h,float x,float y,float z,float c,float s);
unsigned DsGpu_upload(const unsigned char *rgba,int w,int h,int repeat,int alpha);
void DsGpu_delete(unsigned id);
void DsGpu_material(const DsVertex *v,unsigned tex,int blend,int cull);
void DsGpu_draw(int start,int count);
int DsGpu_read(unsigned short *dst,int pitch,int x0,int y0,int x1,int y1);
void DsGpu_close(void);
#ifdef __cplusplus
}
#endif
#endif
