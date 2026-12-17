/* OpenGL ES 1.x. Prefer a native S60 window surface. Keep a pbuffer path for
 * drivers that cannot present to the current window and for PC regression tests. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ds_gpu.h"
#include "platform.h"
#ifdef __SYMBIAN32__
#include <GLES/egl.h>
#define setTextureEnum glTexParameterx
static EGLDisplay display=EGL_NO_DISPLAY;
static EGLSurface surface=EGL_NO_SURFACE;
static EGLContext context=EGL_NO_CONTEXT;
static EGLConfig config;
static void *nativeWindow;
static int windowBits;
#else
#include <SDL.h>
#include <SDL_opengl.h>
#define setTextureEnum glTexParameteri
#define glFrustumf glFrustum
static SDL_Window *window;
static SDL_GLContext context;
#endif

static int width,height,screenW,screenH,viewX,viewY,targetW,targetH;
static unsigned char *readback;
static int unavailable,direct,pending,fade=255;
static int currentMap=-1,frames,triangles,batches,overlayChanged;
static unsigned startTime;
static GLuint overlay;
static int texW,texH,overlayValid;
static unsigned short *previous,*converted;
static int prevBlend,prevCull,prevTex;

void DsGpu_setWindow(void *handle,int bits)
{
#ifdef __SYMBIAN32__
    nativeWindow=handle;
    windowBits=bits;
#else
    (void)handle; (void)bits;
#endif
}
void DsGpu_viewport(int x,int y,int w,int h,int mapId)
{
    viewX=x;viewY=y;screenW=w;screenH=h;
    if(currentMap!=mapId) {
        currentMap=mapId;
        frames=0;
        fprintf(stderr,"GPU: first view map=%d display=%dx%d\n",mapId,w,h);
    }
}
int DsGpu_direct(void) {return direct && context && !unavailable;}

static int pow2size(int n)
{
    int p=1;
    while(p<n) p*=2;
    return p;
}
static void freeOverlay(void)
{
    if(overlay && context)glDeleteTextures(1,&overlay);
    overlay=0;
    free(previous);previous=NULL;
    free(converted);converted=NULL;
    overlayValid=0;
}
static int allocateOverlay(int w,int h)
{
    GLint maximum=0;
    freeOverlay();
    texW=pow2size(w);texH=pow2size(h);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maximum);
    if(texW>maximum || texH>maximum)return 0;
    previous=malloc((size_t)w*h*2);
    converted=malloc((size_t)w*h*2);
    if(!previous || !converted)return 0;
    glGenTextures(1,&overlay);
    if(!overlay)return 0;
    glBindTexture(GL_TEXTURE_2D,overlay);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,texW,texH,0,GL_RGBA,GL_UNSIGNED_SHORT_5_5_5_1,NULL);
    return glGetError()==GL_NO_ERROR;
}
#ifdef __SYMBIAN32__
static void detachSurface(void)
{
    if(!surface)return;
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroySurface(display,surface);
    surface=EGL_NO_SURFACE;
}
static int attachSurface(int win,int w,int h)
{
    const EGLint size[]={EGL_WIDTH,w,EGL_HEIGHT,h,EGL_NONE};
    surface=win ? eglCreateWindowSurface(display,config,nativeWindow,NULL)
                : eglCreatePbufferSurface(display,config,size);
    if(surface && eglMakeCurrent(display,surface,surface,context))return 1;
    fprintf(stderr,"EGL surface win=%d %dx%d error=%x\n",win,w,h,(unsigned)eglGetError());
    detachSurface();
    return 0;
}
/* Try matching the native screen depth, then let EGL choose a compatible
 * colour depth. Avoid multisampling and slow configurations if possible. */
static int startSurface(int win,int w,int h)
{
    EGLConfig list[24];
    EGLint request[]={EGL_SURFACE_TYPE,win?EGL_WINDOW_BIT:EGL_PBUFFER_BIT,
        EGL_BUFFER_SIZE,win?windowBits:16,EGL_DEPTH_SIZE,16,EGL_NONE};
    for(int pass=0;pass<3;pass++) {
        EGLint count=0;
        if(pass)request[3]=16;
        if(!eglChooseConfig(display,request,list,24,&count))continue;
        for(int i=0;i<count && i<24;i++) {
            EGLint caveat=0,samples=0;
            eglGetConfigAttrib(display,list[i],EGL_CONFIG_CAVEAT,&caveat);
            eglGetConfigAttrib(display,list[i],EGL_SAMPLE_BUFFERS,&samples);
            if(pass<2 && (caveat==EGL_SLOW_CONFIG || samples))continue;
            config=list[i];
            context=eglCreateContext(display,config,EGL_NO_CONTEXT,NULL);
            if(!context)continue;
            if(attachSurface(win,w,h)) {
                if(!win || allocateOverlay(w,h)) {
                    direct=win;
                    fprintf(stderr,"EGL %s %dx%d caveat=%x MSAA=%d\n",
                        win?"window":"pbuffer",w,h,(unsigned)caveat,(int)samples);
                    return 1;
                }
                freeOverlay();
                detachSurface();
            }
            eglDestroyContext(display,context);
            context=EGL_NO_CONTEXT;
        }
    }
    return 0;
}
#endif

static int ensureTarget(int w,int h)
{
    if(w<=0 || h<=0 || w>2048 || h>2048 || screenW<=0 || screenH<=0 ||
       screenW>2048 || screenH>2048 || unavailable)return 0;
    if(!context) {
#ifdef __SYMBIAN32__
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(!display || !eglInitialize(display,NULL,NULL))goto fail;
        if(!(nativeWindow && !Plat_fileExists("pbuffer.txt") &&
             startSurface(1,screenW,screenH)) && !startSurface(0,w,h))goto fail;
#else
        direct=getenv("OEDS_TEST_WINDOW")!=NULL;
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,16);
        window=SDL_CreateWindow("OEDS",0,0,direct?screenW:w,direct?screenH:h,
                                SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
        if(!window || !(context=SDL_GL_CreateContext(window)))goto fail;
        if(direct && !allocateOverlay(screenW,screenH))goto fail;
#endif
        fprintf(stderr,"OEDS GPU: %s (%s) vendor=%s mode=%s\n",glGetString(GL_RENDERER),
                glGetString(GL_VERSION),glGetString(GL_VENDOR),direct?"window":"pbuffer");
    }
    int tw=direct?screenW:w,th=direct?screenH:h;
    width=w;height=h;
    if(tw==targetW && th==targetH)return 1;
    if(targetW) {
#ifdef __SYMBIAN32__
        detachSurface();
        if(!attachSurface(direct,tw,th))goto fail;
#else
        SDL_SetWindowSize(window,tw,th);
        if(SDL_GL_MakeCurrent(window,context))goto fail;
#endif
        if(direct && !allocateOverlay(tw,th))goto fail;
    }
    /* SDL also captures the window to compare it with reference images. */
#ifdef __SYMBIAN32__
    if(!direct)
#endif
    {
        free(readback);
        readback=malloc((size_t)tw*th*4);
        if(!readback)goto fail;
    }
    targetW=tw;targetH=th;
    return 1;
fail:
#ifdef __SYMBIAN32__
    fprintf(stderr,"EGL setup failed %x\n",(unsigned)eglGetError());
#else
    fprintf(stderr,"GL setup failed: %s\n",SDL_GetError());
#endif
    DsGpu_close();
    unavailable=1;
    return 0;
}
int DsGpu_begin(int w,int h,float x,float y,float z,float c,float s)
{
    /* Camera axes: right=(sin,-cos,0), up=(0,0,1), back=(-cos,-sin,0). */
    if(!ensureTarget(w,h))return 0;
    GLfloat basis[16]={s,0,-c,0, -c,0,-s,0, 0,1,0,0, 0,0,0,1};
    float v=2.0f*h/w;
    prevBlend=prevCull=prevTex=-2;
    batches=triangles=pending=0;fade=255;
    glViewport(direct?viewX:0,direct?screenH-viewY-h:0,w,h);
    glDepthMask(GL_TRUE);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustumf(-2,2,-v,v,2,4096);
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(basis);
    glTranslatef(-x,-y,-z);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glAlphaFunc(GL_GREATER,0.44f);
    glFrontFace(GL_CCW);
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    return 1;
}

unsigned DsGpu_upload(const unsigned char *rgba,int w,int h,int repeat,int alpha)
{
    GLuint id=0;
    unsigned short *pixels=malloc((size_t)w*h*2);
    if(!pixels)return 0;
    for(int i=0;i<w*h;i++,rgba+=4) {
        if(alpha) pixels[i]=(unsigned short)((rgba[0]>>4)<<12|(rgba[1]>>4)<<8|(rgba[2]>>4)<<4|(rgba[3]>>4));
        else pixels[i]=(unsigned short)((rgba[0]>>3)<<11|(rgba[1]>>2)<<5|(rgba[2]>>3));
    }
    prevTex=-2;
    glGenTextures(1,&id);
    glBindTexture(GL_TEXTURE_2D,id);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    setTextureEnum(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
#ifdef __SYMBIAN32__
    GLenum fmt=alpha?GL_RGBA:GL_RGB;
    glTexImage2D(GL_TEXTURE_2D,0,fmt,w,h,0,fmt,alpha?GL_UNSIGNED_SHORT_4_4_4_4:GL_UNSIGNED_SHORT_5_6_5,pixels);
#else
    /* Windows also has an OpenGL 1.1 implementation without packed inputs. */
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba-(size_t)w*h*4);
#endif
    free(pixels);
    return id;
}
void DsGpu_delete(unsigned id)
{
    GLuint texture=id;
    if(id && context)glDeleteTextures(1,&texture);
}
void DsGpu_material(const DsVertex *v,unsigned tex,int blend,int cull)
{
    if((int)tex!=prevTex) {
        if(tex) {
            if(prevTex<=0)glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D,tex);
        } else glDisable(GL_TEXTURE_2D);
        prevTex=(int)tex;
    }
    if(blend!=prevBlend) {
        if(blend==1) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
        if(blend==2) {glEnable(GL_BLEND);glDepthMask(GL_FALSE);}
        else {glDisable(GL_BLEND);glDepthMask(GL_TRUE);}
        prevBlend=blend;
    }
    if(cull!=prevCull) {
        if(cull) {glEnable(GL_CULL_FACE);glCullFace(cull==1?GL_BACK:GL_FRONT);}
        else glDisable(GL_CULL_FACE);
        prevCull=cull;
    }
    glVertexPointer(3,GL_FLOAT,sizeof *v,v->xyz);
    glTexCoordPointer(2,GL_FLOAT,sizeof *v,v->st);
    glColorPointer(4,GL_UNSIGNED_BYTE,sizeof *v,v->modulate);
}
void DsGpu_draw(int start,int count)
{
    ++batches;triangles+=count/3;
    glDrawArrays(GL_TRIANGLES,start,count);
}
static void countFrame(void)
{
    if(!frames)startTime=Plat_uptimeMs();
    ++frames;
    if(frames==1 || frames==31 || frames==121) {
        unsigned elapsed=Plat_uptimeMs()-startTime;
        fprintf(stderr,"GPU: map=%d frames=%d elapsed=%u ms last=%d triangles/%d draws overlay=%d rows\n",
                currentMap,frames,elapsed,triangles,batches,overlayChanged);
    }
}
static void copyPixels(unsigned short *dst,int pitch,int x0,int y0,int x1,int y1)
{
    for(int y=y0;y<y1;y++) {
        const unsigned char *p=readback+((targetH-1-y)*targetW+x0)*4;
        unsigned short *d=dst+y*pitch+x0;
        for(int x=x0;x<x1;x++,p+=4)
            *d++=(unsigned short)((p[0]>>3)<<11|(p[1]>>2)<<5|(p[2]>>3));
    }
}
int DsGpu_read(unsigned short *dst,int pitch,int x0,int y0,int x1,int y1)
{
    if(x0<0)x0=0;
    if(y0<0)y0=0;
    if(x1>width)x1=width;
    if(y1>height)y1=height;
    if(!dst || x1<=x0 || y1<=y0)return 0;
    if(direct) {
        /* Only the pixels written by the 2D game after this point will be
         * opaque. The scene itself stays on the accelerator. */
        for(int y=y0;y<y1;y++) {
            unsigned short *row=dst+y*pitch;
            for(int x=x0;x<x1;x++)row[x]=DS_SCENE_KEY;
        }
        pending=1;
        return 1;
    }
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,readback);
    GLenum err=glGetError();
    if(err!=GL_NO_ERROR) {
        fprintf(stderr,"OEDS GL error %x on pbuffer\n",(unsigned)err);
        unavailable=1;
        return 0;
    }
    copyPixels(dst,pitch,x0,y0,x1,y1);
    countFrame();
    return 1;
}
int DsGpu_fade(int level)
{
    if(!pending || !DsGpu_direct())return 0;
    fade=level<0?0:level>255?255:level;
    return 1;
}

/* Compare the HUD in screen order. A spinning main menu usually only
 * changes the scene, so no pixel data crosses to the GPU on those frames. */
static void uploadHud(const unsigned short *fb,int w,int h)
{
    int first=0,last=h;
    if(overlayValid) {
        while(first<last && !memcmp(previous+first*w,fb+first*w,w*2))++first;
        while(last>first && !memcmp(previous+(last-1)*w,fb+(last-1)*w,w*2))--last;
    }
    overlayChanged=last-first;
    if(!overlayChanged)return;
    const unsigned short *src=fb+first*w;
    int count=overlayChanged*w;
    memcpy(previous+first*w,src,count*2);
    for(int i=0;i<count;i++) {
        unsigned v=src[i];
        converted[i]=(unsigned short)(v==DS_SCENE_KEY?0:((v&0xffc0)|((v&31)<<1)|1));
    }
    glTexSubImage2D(GL_TEXTURE_2D,0,0,first,w,overlayChanged,GL_RGBA,GL_UNSIGNED_SHORT_5_5_5_1,converted);
    overlayValid=1;
}

int DsGpu_present(unsigned short *fb,int pitch,int h)
{
    if(!DsGpu_direct() || !fb)return 0;
    if(pitch!=targetW || h!=targetH) {
        pending=0;
        return 0;
    }
    static const GLfloat corners[]={-1,1,-1,-1,1,1,1,-1};
    float u=(float)pitch/texW,v=(float)h/texH;
    GLfloat uv[]={0,0,0,v,u,0,u,v};
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glVertexPointer(2,GL_FLOAT,0,corners);
    if(!pending) {
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
    } else if(fade<255) {
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glColor4f(0,0,0,(255-fade)/255.0f);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
    glDisable(GL_BLEND);
    glViewport(0,0,pitch,h);
    glColor4f(1,1,1,1);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_ALPHA_TEST);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2,GL_FLOAT,0,uv);
    glBindTexture(GL_TEXTURE_2D,overlay);
    uploadHud(fb,pitch,h);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    GLenum error=glGetError();
    if(error!=GL_NO_ERROR) {
        static int left=4;
        if(left>0) {
            --left;
            fprintf(stderr,"OEDS GL error %x map=%d\n",(unsigned)error,currentMap);
        }
        overlayValid=0;
    }
#ifdef __SYMBIAN32__
    if(!eglSwapBuffers(display,surface)) {
        fprintf(stderr,"EGL swap error %x, falling back to software\n",(unsigned)eglGetError());
        pending=0;
        unavailable=1;
        return 0;
    }
#else
    /* Capture only for SDL regression tests. S60 never reads the window. */
    glReadPixels(0,0,pitch,h,GL_RGBA,GL_UNSIGNED_BYTE,readback);
    copyPixels(fb,pitch,0,0,pitch,h);
#endif
    if(pending)countFrame();
    pending=0;fade=255;
#ifdef __SYMBIAN32__
    return 1;
#else
    return 0;
#endif
}
void DsGpu_close(void)
{
    freeOverlay();
#ifdef __SYMBIAN32__
    if(display) {
        detachSurface();
        if(context)eglDestroyContext(display,context);
        eglTerminate(display);
    }
    display=0;surface=0;
#else
    if(context)SDL_GL_DeleteContext(context);
    if(window)SDL_DestroyWindow(window);
    window=NULL;
#endif
    context=0;width=height=targetW=targetH=0;
    pending=direct=0;
    free(readback);
    readback=NULL;
}
