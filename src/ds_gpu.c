/* OpenGL ES 1.x fixed-function path. Render the cartridge geometry offscreen
 * and composite the BREW overlays directly on the native RGB565 framebuffer.
 * The desktop harness uses exactly the same vertex arrays and camera. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ds_gpu.h"
#ifdef __SYMBIAN32__
#include <GLES/egl.h>
/* Filter and wrap values are enumerants. Use the ES 1.0 entry point so
 * the S60 loader does not need the later glTexParameteri export. */
#define setTextureEnum glTexParameterx
static EGLDisplay display=EGL_NO_DISPLAY;
static EGLSurface surface=EGL_NO_SURFACE;
static EGLContext context=EGL_NO_CONTEXT;
static EGLConfig config;
#else
#include <SDL.h>
#include <SDL_opengl.h>
#define setTextureEnum glTexParameteri
#define glFrustumf glFrustum
static SDL_Window *window;
static SDL_GLContext context;
#endif
static int width,height;
static unsigned char *readback;
static int unavailable;

static int ensureTarget(int w,int h)
{
    if(w==width && h==height && context) return 1;
    if(w<=0 || h<=0 || w>2048 || h>2048 || unavailable) return 0;
#ifdef __SYMBIAN32__
    if (!context) {
        const EGLint request[]={
            EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,5,EGL_GREEN_SIZE,6,
            EGL_BLUE_SIZE,5,EGL_DEPTH_SIZE,16,EGL_NONE};
        EGLint found=0;
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(!display || !eglInitialize(display,NULL,NULL) ||
            !eglChooseConfig(display,request,&config,1,&found) || !found) goto fail;
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,NULL);
        if(!context) goto fail;
    }
    {
        const EGLint attrs[]={EGL_WIDTH,w,EGL_HEIGHT,h,EGL_NONE};
        if(surface) {
            eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            eglDestroySurface(display,surface);
        }
        surface=eglCreatePbufferSurface(display,config,attrs);
        if(!surface || !eglMakeCurrent(display,surface,surface,context)) goto fail;
    }
#else
    if(!context) {
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,16);
        window=SDL_CreateWindow("OEDS",0,0,w,h,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
        if(!window || !(context=SDL_GL_CreateContext(window))) goto fail;
    } else SDL_SetWindowSize(window,w,h);
    if(SDL_GL_MakeCurrent(window,context)) goto fail;
#endif
    free(readback);
    readback=malloc((size_t)w*h*4);
    if(!readback)goto fail;
    if(!width) fprintf(stderr,"OEDS GPU: %s (%s)\n",glGetString(GL_RENDERER),glGetString(GL_VERSION));
    width=w;
    height=h;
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
    glViewport(0,0,w,h);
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
    if(tex) {glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,tex);}
    else glDisable(GL_TEXTURE_2D);
    if(blend==1) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
    if(blend==2) {glEnable(GL_BLEND);glDepthMask(GL_FALSE);}
    else {glDisable(GL_BLEND);glDepthMask(GL_TRUE);}
    if(cull) {glEnable(GL_CULL_FACE);glCullFace(cull==1?GL_BACK:GL_FRONT);}
    else glDisable(GL_CULL_FACE);
    glVertexPointer(3,GL_FLOAT,sizeof *v,v->xyz);
    glTexCoordPointer(2,GL_FLOAT,sizeof *v,v->st);
    glColorPointer(4,GL_UNSIGNED_BYTE,sizeof *v,v->modulate);
}
void DsGpu_draw(int start,int count)
{
    glDrawArrays(GL_TRIANGLES,start,count);
}
int DsGpu_read(unsigned short *dst,int pitch,int x0,int y0,int x1,int y1)
{
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,readback);
    GLenum err=glGetError();
    if(err!=GL_NO_ERROR) {
        static int logged;
        if(!logged++)fprintf(stderr,"OEDS GL error %x\n",(unsigned)err);
    }
    for(int y=y0;y<y1;y++) {
        const unsigned char *p=readback+((height-1-y)*width+x0)*4;
        unsigned short *d=dst+y*pitch+x0;
        for(int x=x0;x<x1;x++,p+=4)
            *d++=(unsigned short)((p[0]>>3)<<11|(p[1]>>2)<<5|(p[2]>>3));
    }
    return 1;
}
void DsGpu_close(void)
{
#ifdef __SYMBIAN32__
    if(display) {
        eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(surface)eglDestroySurface(display,surface);
        if(context)eglDestroyContext(display,context);
        eglTerminate(display);
    }
    display=0;surface=0;
#else
    if(context)SDL_GL_DeleteContext(context);
    if(window)SDL_DestroyWindow(window);
    window=NULL;
#endif
    context=0;width=height=0;
    free(readback);
    readback=NULL;
}
