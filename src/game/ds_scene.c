/*
===========================================================================
This file is part of the Orcs & Elves client, based on Tremulous.

It is free software; you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation; either version 2 of the License, or (at your option) any later
version.
===========================================================================
*/

/* S60 cartridge renderer. GX, shader programs and animated models adapted
 * from the PC port's client/cl_dsmap.c. The live game owns the BSP, the
 * sprites and doors. No additional copy of the BSP is kept here. */
#include <stdio.h>
#include <math.h>
#include "ds_local.h"
#include "nds.h"
#include "ds_gpu.h"
#include "ds_scene.h"
typedef unsigned char byte;
typedef int qboolean;
typedef float vec3_t[3];
#define qtrue 1
#define qfalse 0
#define Com_Memcpy memcpy
#define Com_Memset memset
#define S_COLOR_RED ""
#define S_COLOR_YELLOW ""
#define DS_Lz10 Nds_lz10
#define VectorSet(a,x,y,z) do {(a)[0]=(x);(a)[1]=(y);(a)[2]=(z);} while (0)
#define VectorCopy(a,b) memcpy((b),(a),sizeof(vec3_t))
#define VectorMA(a,b,c,d) do {for(int k_=0;k_<3;k_++) (d)[k_]=(a)[k_]+(b)*(c)[k_];} while(0)
static float dsSin[1024];
static int loaded=-1,fast,failedMap=-1;
static byte *DS_LoadFile(const char *path,int *size)
{
    size_t n;
    byte *data;
    if(Nds_read(path,&data,&n))return NULL;
    *size=(int)n;
    return data;
}
#define DS_MAX_MATS		512			// the map's materials
#define DS_MAX_DYN		512			// the sprites' (rebuilt every frame)

// texture variants (from the TEXIMAGE_PARAM)
#define DS_V_CLEAR0		1			// colour 0 is transparent
#define DS_V_REPEAT		2			// repeats (S or T); else clamped
#define DS_V_FLIPS		4			// mirrored repeat in S
#define DS_V_FLIPT		8			// in T

typedef enum {
	DS_OPAQUE,
	DS_ALPHATEST,					// colour 0 clear
	DS_BLEND						// translucent texels (A3I5, A5I3) or polygon alpha
} dsBlend_t;

// which sides of a polygon are drawn: POLYGON_ATTR bits 6 (back) and 7 (front), from a list's 0x29 or a
// program's 0x16 (its flags byte & 3, 0x0204be88)
typedef enum {
	DS_CULL_NONE,					// both sides (or neither: not left out here)
	DS_CULL_BACK,					// the front only
	DS_CULL_FRONT					// the back only
} dsCull_t;

static int DS_CullOf( int sides ) {
	return sides == 2 ? DS_CULL_BACK : sides == 1 ? DS_CULL_FRONT : DS_CULL_NONE;
}
typedef struct {
	int			fmt, sLog, tLog, w, h;
	qboolean	big;				// drawn at 2/3 of its size (sprites of 96 texels for 64 units)
	int			start, end;			// LZ10 stream in texels.bin
} dsTex_t;

typedef struct {
	int			flag;				// 1: lit from the map's light grid
	int			key, pal, tex;		// key: id * 16 + frame
	int			next, prog, progLen;		// its program in ds.progs
} dsShader_t;

/* Groups of adjacent triangles stay together when the GX list is expanded.
 * Store integer bounds so the ARM can reject whole groups without doing
 * a floating point transform or uploading their vertices to the MBX. */
enum { BLOCK_VERTICES=72, DS_NODE_COUNT=sizeof(((Render *)0)->nodes)/sizeof(Node) };
typedef struct {
    const byte *list, *patches;
    int node, size, numPatches;
} dsLeaf_t;
typedef struct { int x,y,rx,ry; } Bounds;

/* Several sprites may use the same GX model. As long as its transform
 * and lighting match, retain the vertices in their existing array, with
 * no duplicate vertex buffer and no per-frame software matrix math. */
typedef struct {
    int first, count, kind, alpha;
    byte color[3];
    float matrix[16];
} dsModelRange_t;
enum { MODEL_RANGES=4 };
typedef struct {
    int used;
    dsModelRange_t range[MODEL_RANGES];
} dsModelCache_t;
typedef struct {
    int         sh;					// shader index, -1 untextured
	int			variant, blend, cull;
	int			imgW, imgH;			// the uploaded image (texture size, doubled where mirrored)
	DsVertex	*verts;				// triangles
	int			numVerts, maxVerts;
	unsigned	shader;
    float       invW, invH;
    dsModelCache_t *models;
	Bounds      *blocks;
    int         capacity;
} dsMat_t;

typedef struct {
	dsMat_t		*mats;
	int			*num, max;
} dsPool_t;

typedef struct {
	int			x, y, z;			// world units (z: 32 = standing on the floor)
	unsigned	info;				// low byte: tile; 0x4000: wall texture; 0xf00: frame; 0x78000: on a wall
	int			angle;				// 1024 a turn
	int			scale;				// 64 = 1.0 (0: 64), the game's sprite +0x15 (smaller monsters)
} dsSprite_t;
typedef struct {
	float		x1, y1, x2, y2;
	int			tex;				// the line's texture byte: shader 0x101 + it
	unsigned	flags;				// 0x10000: two tiles high
} dsDoor_t;

static struct {
	// shaders.bin, the texture data and the models
	byte		*pals, *progs, *models;
	int			palsSize, progsSize, modelsSize;
	dsTex_t		*tex;
	int			numTex;
	int			*palEnd;
	int			numPal;
	int			*modelOfs;
	int			numModels;
	dsShader_t	*shaders;
	int			numShaders;
    int         firstShader[512];

	// The cartridge stores a GX list per BSP leaf, in BSP node order.
    byte        *gx;
    dsLeaf_t    leaves[DS_NODE_COUNT];
    byte        visible[DS_NODE_COUNT];
    int         meshReady, outOfMemory, verticesWritten;
	dsMat_t		mats[DS_MAX_MATS];
	int			numMats, numTris, numLeaves;
	dsMat_t		dyn[DS_MAX_DYN];
	int			numDyn;
	byte		light[0xc00];		// 32 x 32 tiles x RGB
	qboolean	hasLight;
} ds;
static unsigned DS_U16( const byte *p ) {
	return p[0] | ( p[1] << 8 );
}

static unsigned DS_U32( const byte *p ) {
	return p[0] | ( p[1] << 8 ) | ( p[2] << 16 ) | ( (unsigned)p[3] << 24 );
}
static void DS_FreeTextures( void ) {
	free( ds.pals );
	free( ds.progs );
	free( ds.models );
	free( ds.tex );
	free( ds.palEnd );
	free( ds.modelOfs );
	free( ds.shaders );
	ds.pals = ds.progs = ds.models = NULL;
	ds.tex = NULL;
	ds.palEnd = ds.modelOfs = NULL;
	ds.shaders = NULL;
	ds.numTex = ds.numPal = ds.numModels = ds.numShaders = 0;
}

/* shaders.bin: counts (palettes, textures, models, shaders), then the textures, the palettes'
 * end offsets, the models' offsets and the shaders (each with its program) */
static qboolean DS_LoadTextures( void ) {
	byte	*b;
	int		size, p = 16, i, prev = 0;

	if ( ds.tex ) {
		return qtrue;
	}
	b = DS_LoadFile( "shaders.bin", &size );
	ds.pals = DS_LoadFile( "textures/palettes.bin", &ds.palsSize );
	ds.models = DS_LoadFile( "textures/models.bin", &ds.modelsSize );
	if ( !b || !ds.pals || !ds.models || size < 16 ) {
		fprintf(stderr, S_COLOR_RED "Orcs & Elves DS: shaders.bin or the textures are missing\n" );
		free( b );
		DS_FreeTextures();
		return qfalse;
	}
	ds.numPal = DS_U32( b );
	ds.numTex = DS_U32( b + 4 );
	ds.numModels = DS_U32( b + 8 );
	ds.numShaders = DS_U32( b + 12 );
	if ( (unsigned)ds.numPal > 0x10000 || (unsigned)ds.numTex > 0x10000 || (unsigned)ds.numModels > 0x10000 || (unsigned)ds.numShaders > 0x10000 ) {
		goto bad;
	}
	ds.tex = calloc( ds.numTex + 1, sizeof( *ds.tex ) );
	ds.palEnd = calloc( ds.numPal + 1, sizeof( *ds.palEnd ) );
	ds.modelOfs = calloc( ds.numModels + 1, sizeof( *ds.modelOfs ) );
	ds.shaders = calloc( ds.numShaders + 1, sizeof( *ds.shaders ) );
	ds.progs = malloc( size );
	if ( !ds.tex || !ds.palEnd || !ds.modelOfs || !ds.shaders || !ds.progs ) {
		goto bad;
	}
	for ( i = 0; i < ds.numTex; i++, p += 11 ) {
		dsTex_t *t = &ds.tex[i];
		if ( p + 11 > size ) {
			goto bad;
		}
		t->fmt = b[p] & 15;
		t->big = ( b[p] & 0x80 ) != 0;
		t->sLog = b[p + 1] & 7;
		t->tLog = b[p + 2] & 7;
		t->w = b[p + 3] ? b[p + 3] : 256;
		t->h = b[p + 4] ? b[p + 4] : 256;
		t->start = prev;
		t->end = prev = DS_U32( b + p + 5 );
	}
	for ( i = 0; i < ds.numPal; i++, p += 4 ) {
		if ( p + 4 > size ) {
			goto bad;
		}
		ds.palEnd[i] = DS_U32( b + p );
        if ( (unsigned)ds.palEnd[i] > (unsigned)ds.palsSize ) goto bad;
	}
	// the models' end offsets (as the palettes'): model i is modelOfs[i] .. modelOfs[i + 1]
	ds.modelOfs[0] = 0;
	for ( i = 0; i < ds.numModels; i++, p += 4 ) {
		if ( p + 4 > size ) {
			goto bad;
		}
		ds.modelOfs[i + 1] = DS_U32( b + p );
        if ( (unsigned)ds.modelOfs[i+1] > (unsigned)ds.modelsSize ) goto bad;
	}
	ds.progsSize = 0;
	for ( i = 0; i < ds.numShaders; i++ ) {
		dsShader_t	*s = &ds.shaders[i];
		int			n;
		if ( p + 8 > size || p + 8 + b[p + 7] > size ) {
			goto bad;
		}
		s->flag = b[p];
		s->key = DS_U16( b + p + 1 );
		s->pal = DS_U16( b + p + 3 );
		s->tex = DS_U16( b + p + 5 );
		n = b[p + 7];
		s->prog = ds.progsSize;
		s->progLen = n;
		Com_Memcpy( ds.progs + ds.progsSize, b + p + 8, n );
		ds.progsSize += n;
		p += 8 + n;
	}
	/* Keep the first frame fallback in file order. A sprite program can
     * request many shaders in a single frame, even when none change. */
    memset(ds.firstShader, -1, sizeof ds.firstShader);
    for (i=ds.numShaders-1; i>=0; --i) {
        int bucket=(ds.shaders[i].key >> 4) & 511;
        ds.shaders[i].next=ds.firstShader[bucket];
        ds.firstShader[bucket]=i;
    }
    free( b );
	fprintf(stderr, "Orcs & Elves DS: %d textures, %d palettes, %d shaders, %d models\n", ds.numTex, ds.numPal,
		ds.numShaders, ds.models ? ds.numModels : 0 );
	return qtrue;

bad:
	fprintf(stderr, S_COLOR_RED "Orcs & Elves DS: shaders.bin is not as expected\n" );
	free( b );
	DS_FreeTextures();
	return qfalse;
}

/* the shader of id and frame (key id * 16 + frame; frame 0, the first of the id, when there is none) */
static int DS_ShaderIndex( int id, int frame ) {
	int i, first = -1;
	for ( i = ds.firstShader[id & 511]; i >= 0; i=ds.shaders[i].next ) {
		if ( ( ds.shaders[i].key & 0xfff0 ) != ( id & 0xfff ) * 16 ) {
			continue;
		}
		if ( ( ds.shaders[i].key & 15 ) == ( frame & 15 ) ) {
			return i;
		}
		if ( first < 0 ) {
			first = i;
		}
	}
	return first;
}

static const dsTex_t *DS_ShaderTex( int sh ) {
	return sh >= 0 && sh < ds.numShaders && ds.shaders[sh].tex < ds.numTex ? &ds.tex[ds.shaders[sh].tex] : NULL;
}

/* one RGB555 palette colour as RGB */
static void DS_PalColor( int pal, int index, byte *out ) {
	int start = pal > 0 && pal <= ds.numPal ? ds.palEnd[pal - 1] : 0, end = pal < ds.numPal ? ds.palEnd[pal] : start;
	int ofs = start + index * 2;
	unsigned c = ofs + 2 <= end && ofs + 2 <= ds.palsSize ? DS_U16( ds.pals + ofs ) : 0x7c1f;
	out[0] = (byte)( ( c & 31 ) * 255 / 31 );
	out[1] = (byte)( ( ( c >> 5 ) & 31 ) * 255 / 31 );
	out[2] = (byte)( ( ( c >> 10 ) & 31 ) * 255 / 31 );
}

static void DS_UploadTexture( dsMat_t *m ) {
	const dsShader_t	*sh = &ds.shaders[m->sh];
	const dsTex_t		*t = DS_ShaderTex( m->sh );
	byte				*px = NULL, *rgba;
	int					pxSize = 0, bw, bh, x, y;

	/* The ROM already provides random access. Don't keep a second 1.1 MiB
     * copy of textures/texels.bin in the S60 application heap. */
    if (!t || t->start < 0 || t->end <= t->start || t->end-t->start > 512*1024) return;
    int packed=t->end-t->start;
    byte *stream=malloc(packed);
    if (!stream) { ds.outOfMemory=1; return; }
    if (!Nds_slice("textures/texels.bin",t->start,stream,packed))
        px = DS_Lz10(stream,packed,&pxSize);
    free(stream);
    if (!px) { ds.outOfMemory=1; return; }
    byte palette[256][3];
    static const int paletteSize[16]={0,32,4,16,256,0,8};
    int colors=paletteSize[t->fmt];
    for (int i=0;i<colors;i++) DS_PalColor(sh->pal,i,palette[i]);
	bw = 8 << t->sLog;
	bh = 8 << t->tLog;
	if (m->imgW>1024 || m->imgH>1024) {free(px);return;}
    rgba = malloc((size_t)m->imgW * m->imgH * 4);
    if (!rgba) {ds.outOfMemory=1;free(px);return;}
	for ( y = 0; y < m->imgH; y++ ) {
		for ( x = 0; x < m->imgW; x++ ) {
			byte	*o = rgba + ( y * m->imgW + x ) * 4;
			int		sx = x < bw ? x : 2 * bw - 1 - x, sy = y < bh ? y : 2 * bh - 1 - y;
			int		i, v, a = 255;

			// rows are stored w texels long (the game lays them out at the VRAM width itself);
			// past the stored texels the edge repeats
			if ( sy >= t->h ) {
				sy = t->h - 1;
			}
			if ( sx >= t->w ) {
				sx = t->w - 1;
			}
			i = sy * t->w + sx;
			switch ( t->fmt ) {
			case 1:		// A3I5
				v = i < pxSize ? px[i] : 0;
				memcpy(o, palette[v & 31],3);
				a = ( v >> 5 ) * 255 / 7;
				break;
			case 2:		// 4 colours
				v = i / 4 < pxSize ? ( px[i / 4] >> ( ( i & 3 ) * 2 ) ) & 3 : 0;
				memcpy(o, palette[v],3);
				a = v == 0 && ( m->variant & DS_V_CLEAR0 ) ? 0 : 255;
				break;
			case 3:		// 16 colours
				v = i / 2 < pxSize ? ( px[i / 2] >> ( ( i & 1 ) * 4 ) ) & 15 : 0;
				memcpy(o, palette[v],3);
				a = v == 0 && ( m->variant & DS_V_CLEAR0 ) ? 0 : 255;
				break;
			case 4:		// 256 colours
				v = i < pxSize ? px[i] : 0;
				memcpy(o, palette[v],3);
				a = v == 0 && ( m->variant & DS_V_CLEAR0 ) ? 0 : 255;
				break;
			case 6:		// A5I3
				v = i < pxSize ? px[i] : 0;
				memcpy(o, palette[v & 7],3);
				a = ( v >> 3 ) * 255 / 31;
				break;
			case 7:		// direct colour
				v = i * 2 + 1 < pxSize ? DS_U16( px + i * 2 ) : 0;
				o[0] = (byte)( ( v & 31 ) * 255 / 31 );
				o[1] = (byte)( ( ( v >> 5 ) & 31 ) * 255 / 31 );
				o[2] = (byte)( ( ( v >> 10 ) & 31 ) * 255 / 31 );
				a = ( v & 0x8000 ) ? 255 : 0;
				break;
			default:	// 4x4 compressed: not used by the game
				o[0] = o[2] = 255, o[1] = 0;
				break;
			}
			o[3] = (byte)a;
		}
	}
	free( px );

    m->shader=DsGpu_upload(rgba,m->imgW,m->imgH,m->variant&DS_V_REPEAT,m->blend!=DS_OPAQUE);
    free(rgba);
    if (!m->shader) ds.outOfMemory=1;
}
/* the material in a pool for a shader index, TEXIMAGE_PARAM and blend; NULL when it is full */
static dsMat_t *DS_Material( const dsPool_t *pool, int sh, unsigned param, int blend, int cull ) {
	const dsTex_t	*t = DS_ShaderTex( sh );
	int				variant = 0, i;
	dsMat_t			*m;

	if ( !t ) {
		sh = -1;
	} else {
		if ( param & ( 1 << 29 ) ) {
			variant |= DS_V_CLEAR0;
		}
		if ( param & ( 3 << 16 ) ) {
			variant |= DS_V_REPEAT;
		}
		if ( ( param & ( 1 << 16 ) ) && ( param & ( 1 << 18 ) ) ) {
			variant |= DS_V_FLIPS;
		}
		if ( ( param & ( 1 << 17 ) ) && ( param & ( 1 << 19 ) ) ) {
			variant |= DS_V_FLIPT;
		}
		if ( t->fmt == 1 || t->fmt == 6 ) {
			blend = DS_BLEND;
		} else if ( blend == DS_OPAQUE && ( variant & DS_V_CLEAR0 ) ) {
			blend = DS_ALPHATEST;
		}
	}
	for ( i = 0; i < *pool->num; i++ ) {
		m = &pool->mats[i];
		if ( m->sh == sh && m->variant == variant && m->blend == blend && m->cull == cull ) {
			return m;
		}
	}
	if ( *pool->num == pool->max ) {
		return NULL;
	}
	m = &pool->mats[( *pool->num )++];
	Com_Memset( m, 0, sizeof( *m ) );
	m->sh = sh;
	m->variant = variant;
	m->blend = blend;
	m->cull = cull;
	m->imgW = ( t ? 8 << t->sLog : 8 ) * ( ( variant & DS_V_FLIPS ) ? 2 : 1 );
	m->imgH = ( t ? 8 << t->tLog : 8 ) * ( ( variant & DS_V_FLIPT ) ? 2 : 1 );
	m->invW = 1.0f / m->imgW;
    m->invH = 1.0f / m->imgH;
    return m;
}

typedef struct {
	float	xyz[3], s, t;		// DS axes; s, t in texels
	byte	color[4];
} dsVtx_t;

static void DS_AddTri( dsMat_t *m, const dsVtx_t *a, const dsVtx_t *b, const dsVtx_t *c ) {
	const dsVtx_t	*v[3];
	int				k;

	if ( !m || ds.outOfMemory ) {
		return;
	}
	/* Any new triangle may replace a cached model at this offset. */
    if (m->models) {
        dsModelCache_t *cache=m->models;
        while (cache->used) {
            dsModelRange_t *last=&cache->range[cache->used-1];
            if (last->first + last->count <= m->numVerts) break;
            --cache->used;
        }
    }
    v[0] = a, v[1] = b, v[2] = c;
	if ( m->numVerts + 3 > m->maxVerts ) {
		int n = m->maxVerts ? m->maxVerts + (m->maxVerts >> 1) : 24;
        if (n > 262144) { ds.outOfMemory=1; return; }
		DsVertex	*p = realloc( m->verts, n * sizeof( DsVertex ) );
		if ( !p ) {
            ds.outOfMemory=1;
			return;
		}
		m->verts = p;
		m->maxVerts = n;
	}
	ds.verticesWritten+=3;
    for ( k = 0; k < 3; k++ ) {
		DsVertex *o = &m->verts[m->numVerts++];
		// DS (x east, y south, z up) -> Quake 3 (y north)
		o->xyz[0] = v[k]->xyz[0];
		o->xyz[1] = -v[k]->xyz[1];
		o->xyz[2] = v[k]->xyz[2];
		o->st[0] = v[k]->s * m->invW;
		o->st[1] = v[k]->t * m->invH;
		Com_Memcpy( o->modulate, v[k]->color, 4 );
	}
}

/* GX matrices: row vectors, v' = v * M; a new transform applies first (M = A * M) */
static void DS_MatMul( float *cur, const float *a ) {
	float	r[16];
	int		i, j, k;
	for ( i = 0; i < 4; i++ ) {
		for ( j = 0; j < 4; j++ ) {
			float s = 0;
			for ( k = 0; k < 4; k++ ) {
				s += a[i * 4 + k] * cur[k * 4 + j];
			}
			r[i * 4 + j] = s;
		}
	}
	Com_Memcpy( cur, r, sizeof( r ) );
}

static void DS_MatIdentity( float *m ) {
	Com_Memset( m, 0, 16 * sizeof( float ) );
	m[0] = m[5] = m[10] = m[15] = 1;
}

/* Premultiplication by these affine transforms only affects specific
 * rows. Avoid full 4x4 software floating point products on ARM. */
static void DS_Scale( float *m, float x, float y, float z ) {
    for (int i=0;i<3;i++) {
        m[i] *= x;
        m[4+i] *= y;
        m[8+i] *= z;
    }
}

static void DS_Translate( float *m, float x, float y, float z ) {
    for (int i=0;i<3;i++)
        m[12+i] += x*m[i] + y*m[4+i] + z*m[8+i];
}

static void DS_Rotate( float *m, int axis, int angle ) {
    float s=dsSin[angle & 1023], c=dsSin[(angle+256)&1023];
    int i=((axis+1)%3)*4, j=((axis+2)%3)*4;
    for (int k=0;k<3;k++) {
        float a=m[i+k], b=m[j+k];
        m[i+k]=c*a+s*b;
        m[j+k]=c*b-s*a;
    }
}

static void DS_Transform( const float *m, float x, float y, float z, float *out ) {
	out[0] = x * m[0] + y * m[4] + z * m[8] + m[12];
	out[1] = x * m[1] + y * m[5] + z * m[9] + m[13];
	out[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
}

static int DS_S10( int v ) {
	v &= 0x3ff;
	return v >= 0x200 ? v - 0x400 : v;
}

/* parameter words of the GX commands; -1 unknown */
static int DS_GxParams( int cmd ) {
	switch ( cmd ) {
	case 0x00: case 0x11: case 0x15: case 0x41: return 0;
	case 0x10: case 0x12: case 0x13: case 0x14: case 0x20: case 0x21: case 0x22: case 0x24: case 0x25:
	case 0x26: case 0x27: case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x30: case 0x31: case 0x32:
	case 0x33: case 0x40: case 0x50: case 0x60: case 0x72: return 1;
	case 0x23: case 0x71: return 2;
	case 0x1b: case 0x1c: case 0x70: return 3;
	case 0x1a: return 9;
	case 0x17: case 0x19: return 12;
	case 0x16: case 0x18: return 16;
	case 0x34: return 32;
	default: return -1;
	}
}

/* how a GX list is run: the map's leaves (textures from the patches), or a model of a sprite
 * (one texture, the sprite's matrix, light and alpha) */
typedef struct {
	const dsPool_t	*pool;
	const byte		*patches;		// map: { list offset (TEXIMAGE_PARAM), PLTT_BASE's, shader id }
	int				numPatches;
	int				fixedSh;		// model: >= 0, the texture of every polygon
	unsigned		fixedParam;
	byte			color[3];		// starting vertex colour
	int				alpha;			// 1..31, multiplies the list's polygon alpha
	int				cull;			// dsCull_t until the list sets its own (0x29)
	float			m[16];			// starting matrix
} dsRun_t;

/* runs packed GX commands into triangles */
static void DS_RunList( const byte *b, int size, const dsRun_t *run ) {
	float		m[16], stack[31][16];
	dsVtx_t		strip[4], v;
	int			sp = 0, p = 0, prim = 0, n = 0, total = 0, texSh = run->fixedSh, polyAlpha = 31, cull = run->cull, k;
	unsigned	texParam = run->fixedParam;
	float		vx = 0, vy = 0, vz = 0;
    dsMat_t *mat=NULL;

	Com_Memcpy( m, run->m, sizeof( m ) );
	Com_Memset( &v, 0, sizeof( v ) );
	v.color[0] = run->color[0], v.color[1] = run->color[1], v.color[2] = run->color[2], v.color[3] = 255;
	while ( p + 4 <= size ) {
		unsigned w = DS_U32( b + p );
		p += 4;
		for ( k = 0; k < 4; k++ ) {
			int			cmd = ( w >> ( k * 8 ) ) & 0xff, np = DS_GxParams( cmd ), par = p, i;
			qboolean	vtx = qfalse;
			float		a[16];

			if ( cmd == 0 && k > 0 ) {
				continue;
			}
			if ( np < 0 || p + np * 4 > size ) {
				return;
			}
			p += np * 4;
#define P( i ) ( (int)DS_U32( b + par + ( i ) * 4 ) )
			switch ( cmd ) {
			case 0x11:
				if ( sp < 31 ) {
					Com_Memcpy( stack[sp++], m, sizeof( m ) );
				}
				break;
			case 0x12:
				if ( sp > 0 ) {
					Com_Memcpy( m, stack[--sp], sizeof( m ) );
				}
				break;
			case 0x15:
				Com_Memcpy( m, run->m, sizeof( m ) );
				break;
			case 0x1b:
				DS_Scale( m, P( 0 ) / 4096.0f, P( 1 ) / 4096.0f, P( 2 ) / 4096.0f );
				break;
			case 0x1c:
				DS_Translate( m, P( 0 ) / 4096.0f, P( 1 ) / 4096.0f, P( 2 ) / 4096.0f );
				break;
			case 0x17:
			case 0x19:
				DS_MatIdentity( a );
				for ( i = 0; i < 12; i++ ) {
					a[( i / 3 ) * 4 + i % 3] = P( i ) / 4096.0f;
				}
				if ( cmd == 0x17 ) {
					Com_Memcpy( m, run->m, sizeof( m ) );	// (loaded relative to where the list starts)
					DS_MatMul( m, a );
				} else {
					DS_MatMul( m, a );
				}
				break;
			case 0x20:
				v.color[0] = (byte)( ( P( 0 ) & 31 ) * 255 / 31 );
				v.color[1] = (byte)( ( ( P( 0 ) >> 5 ) & 31 ) * 255 / 31 );
				v.color[2] = (byte)( ( ( P( 0 ) >> 10 ) & 31 ) * 255 / 31 );
				break;
			case 0x22:
				v.s = (short)( P( 0 ) & 0xffff ) / 16.0f;
				v.t = (short)( P( 0 ) >> 16 ) / 16.0f;
				break;
			case 0x23:
				vx = (short)( P( 0 ) & 0xffff ) / 4096.0f, vy = (short)( P( 0 ) >> 16 ) / 4096.0f;
				vz = (short)( P( 1 ) & 0xffff ) / 4096.0f;
				vtx = qtrue;
				break;
			case 0x24:
				vx = DS_S10( P( 0 ) ) / 64.0f, vy = DS_S10( P( 0 ) >> 10 ) / 64.0f, vz = DS_S10( P( 0 ) >> 20 ) / 64.0f;
				vtx = qtrue;
				break;
			case 0x25:
				vx = (short)( P( 0 ) & 0xffff ) / 4096.0f, vy = (short)( P( 0 ) >> 16 ) / 4096.0f;
				vtx = qtrue;
				break;
			case 0x26:
				vx = (short)( P( 0 ) & 0xffff ) / 4096.0f, vz = (short)( P( 0 ) >> 16 ) / 4096.0f;
				vtx = qtrue;
				break;
			case 0x27:
				vy = (short)( P( 0 ) & 0xffff ) / 4096.0f, vz = (short)( P( 0 ) >> 16 ) / 4096.0f;
				vtx = qtrue;
				break;
			case 0x28:
				vx += DS_S10( P( 0 ) ) / 4096.0f, vy += DS_S10( P( 0 ) >> 10 ) / 4096.0f, vz += DS_S10( P( 0 ) >> 20 ) / 4096.0f;
				vtx = qtrue;
				break;
			case 0x29:
				mat=NULL;
				polyAlpha = ( P( 0 ) >> 16 ) & 31;
				cull = DS_CullOf( ( P( 0 ) >> 6 ) & 3 );
				break;
			case 0x2a:
				if ( run->fixedSh >= 0 ) {
					break;
				}
				mat=NULL;
				texParam = (unsigned)P( 0 );
				texSh = -1;
				for ( i = 0; i < run->numPatches; i++ ) {
					if ( (int)DS_U32( run->patches + i * 12 ) == par ) {
						texSh = DS_ShaderIndex( (int)DS_U32( run->patches + i * 12 + 8 ), 0 );
					}
				}
				if ( !( ( texParam >> 26 ) & 7 ) ) {
					texSh = -1;		// untextured polygons
				}
				break;
			case 0x40:
				prim = P( 0 ) & 3;
				n = total = 0;
				break;
			case 0x41:
				n = total = 0;
				break;
			}
#undef P
			if ( !vtx ) {
				continue;
			}
			DS_Transform( m, vx, vy, vz, v.xyz );
			{
                if (!mat) {
                    int alpha = (polyAlpha ? polyAlpha : 31) * run->alpha / 31;
                    v.color[3] = (byte)(alpha * 255 / 31);
                    mat = DS_Material(run->pool, texSh, texParam, alpha < 31 ? DS_BLEND : DS_OPAQUE, cull);
                }
				total++;
				switch ( prim ) {
				case 0:		// triangles
					strip[n++] = v;
					if ( n == 3 ) {
						DS_AddTri( mat, &strip[0], &strip[1], &strip[2] );
						n = 0;
					}
					break;
				case 1:		// quads
					strip[n++] = v;
					if ( n == 4 ) {
						DS_AddTri( mat, &strip[0], &strip[1], &strip[2] );
						DS_AddTri( mat, &strip[0], &strip[2], &strip[3] );
						n = 0;
					}
					break;
				case 2:		// triangle strip: the last three, every other one turned around
					if ( n == 3 ) {
						strip[0] = strip[1], strip[1] = strip[2], n = 2;
					}
					strip[n++] = v;
					if ( n == 3 ) {
						if ( total & 1 ) {
							DS_AddTri( mat, &strip[0], &strip[1], &strip[2] );
						} else {
							DS_AddTri( mat, &strip[1], &strip[0], &strip[2] );
						}
					}
					break;
				default:	// quad strip: a quad per two vertices
					strip[n++] = v;
					if ( n == 4 ) {
						DS_AddTri( mat, &strip[0], &strip[1], &strip[3] );
						DS_AddTri( mat, &strip[0], &strip[3], &strip[2] );
						strip[0] = strip[2], strip[1] = strip[3], n = 2;
					}
					break;
				}
			}
		}
	}
}

/*
=======================================================================

SPRITES

=======================================================================
*/

/* the map's light at a point: the four nearest tiles' RGB, bilinear (0x02046c38) */
static void DS_LightAt( float x, float y, byte *out ) {
	int		ix = (int)x, iy = (int)y, tx = ix >> 6, ty = iy >> 6, fx = ix & 63, fy = iy & 63, k;
	const byte *l;

	if ( !ds.hasLight || tx < 0 || ty < 0 || tx > 30 || ty > 30 ) {
		out[0] = out[1] = out[2] = 255;
		return;
	}
	l = ds.light + ( ty * 32 + tx ) * 3;
	for ( k = 0; k < 3; k++ ) {
		int c = l[k] * ( 64 - fx ) * ( 64 - fy ) + l[k + 3] * fx * ( 64 - fy ) + l[k + 96] * ( 64 - fx ) * fy + l[k + 99] * fx * fy;
		out[k] = (byte)( c >> 12 );
	}
}

/* a value of a sprite program: 4 bytes { type | phase << 4, low, high, period / 32 } over time
 * (0x0204bce0): constant, sawtooth, sine, square or random between low and high (+ bias), << 12 */
static int DS_Expr( const byte *e, int bias, int time ) {
	int type = e[0] & 15, phase = ( e[0] & 0xf0 ) << 4, period = e[3] << 5, u;
	int lo = ( e[1] + bias ) * 4096, hi = ( e[2] + bias ) * 4096;
    if (!type) return lo;

	u = ( phase + ( period ? (int)( ( (long long)time * 4096 ) / period ) : 0 ) ) & 0xfff;
	switch ( type ) {
	case 1:
		return lo + (int)( ( (long long)u * ( hi - lo ) ) >> 12 );
	case 2:
	case 5:		// (a table of the game's; a sine is close)
		return (int)( ( hi - lo ) / 2 * dsSin[( u >> 2 ) & 1023] ) + ( lo + hi ) / 2;
	case 3:
		return u < 0x801 ? lo : hi;
	case 4:
		return hi > lo ? lo + rand() % ( hi - lo ) : lo;
	default:
		return lo;
	}
}

/* a quad of a sprite: corners in DS world space, texture corners in texels */
static void DS_Quad( dsMat_t *mat, vec3_t p[4], const float st[4][2], const byte *color, int alpha ) {
	dsVtx_t v[4];
	int		k;
	for ( k = 0; k < 4; k++ ) {
		VectorCopy( p[k], v[k].xyz );
		v[k].s = st[k][0];
		v[k].t = st[k][1];
		v[k].color[0] = color[0], v[k].color[1] = color[1], v[k].color[2] = color[2];
		v[k].color[3] = (byte)( alpha * 255 / 31 );
	}
	DS_AddTri( mat, &v[0], &v[1], &v[2] );
	DS_AddTri( mat, &v[0], &v[2], &v[3] );
}

static dsMat_t *DS_DynMaterial( int sh, unsigned param, int alpha, int cull ) {
	dsPool_t pool;
	pool.mats = ds.dyn;
	pool.num = &ds.numDyn;
	pool.max = DS_MAX_DYN;
	return DS_Material( &pool, sh, param, alpha < 31 ? DS_BLEND : DS_OPAQUE, cull );
}

/* a sprite program's 0x1c: what the bound texture or model is drawn as. The textures of
 * sprites are stored bottom row first: the top of a quad is t = height - 1 */
static void DS_ProgDraw( int kind, const float *m, int sh, unsigned param, const byte *color, int alpha, int cull,
		const vec3_t right ) {
	const dsTex_t	*t = DS_ShaderTex( sh );
	dsMat_t			*mat = DS_DynMaterial( sh, param, alpha, cull );
	vec3_t			p[4];
	float			st[4][2], w, h, hw;

	if ( !mat ) {
		return;
	}
	if ( kind < 0xfd ) {
		// a model: its list has no texture of its own
		dsRun_t run;
		dsPool_t pool;
		if ( !ds.models || kind >= ds.numModels || ds.modelOfs[kind] >= ds.modelOfs[kind + 1] ||
			ds.modelOfs[kind + 1] > ds.modelsSize ) {
			return;
		}
		int first=mat->numVerts, before=ds.verticesWritten;
        if(!mat->models) mat->models=calloc(1,sizeof *mat->models);
        dsModelCache_t *cache=mat->models;
        if (cache) {
            for(int i=0;i<cache->used;i++) {
                const dsModelRange_t *v=&cache->range[i];
                if(v->first==first && v->kind==kind && v->alpha==alpha &&
                   !memcmp(v->color,color,3) && !memcmp(v->matrix,m,sizeof v->matrix)) {
                    mat->numVerts+=v->count;
                    return;
                }
            }
        }
        pool.mats = ds.dyn;
		pool.num = &ds.numDyn;
		pool.max = DS_MAX_DYN;
		Com_Memset( &run, 0, sizeof( run ) );
		run.pool = &pool;
		run.fixedSh = sh;
		run.fixedParam = param;
		run.color[0] = color[0], run.color[1] = color[1], run.color[2] = color[2];
		run.alpha = alpha;
		run.cull = cull;
		Com_Memcpy( run.m, m, sizeof( run.m ) );
		DS_RunList( ds.models + ds.modelOfs[kind], ds.modelOfs[kind + 1] - ds.modelOfs[kind], &run );
        /* A model switching polygon mode can span several materials.
         * Only reuse a range if all of its vertices went into this one. */
        int count=mat->numVerts-first;
        if(cache && cache->used<MODEL_RANGES && count>0 && count==ds.verticesWritten-before) {
            dsModelRange_t *v=&cache->range[cache->used++];
            v->first=first; v->count=count; v->kind=kind; v->alpha=alpha;
            memcpy(v->color,color,3);
            memcpy(v->matrix,m,sizeof v->matrix);
        }
		return;
	}
	if ( !t ) {
		return;
	}
	w = (float)t->w;
	h = (float)( t->h - 1 );
	st[0][0] = 0, st[0][1] = h;
	st[1][0] = 0, st[1][1] = 0;
	st[2][0] = w, st[2][1] = 0;
	st[3][0] = w, st[3][1] = h;
	hw = t->big ? w / 3 : w / 2;
	if ( t->big && kind != 0xfd ) {
		h = h * 2 / 3;
	}
	if ( kind == 0xff ) {
		// facing the camera, standing on the object's origin
		vec3_t	o, up = { 0, 0, 1 };
		float	sx = (float)sqrt( m[0] * m[0] + m[1] * m[1] + m[2] * m[2] );
		float	sz = (float)sqrt( m[8] * m[8] + m[9] * m[9] + m[10] * m[10] );
		VectorSet( o, m[12], m[13], m[14] );
		VectorMA( o, -hw * sx, right, p[0] );
		VectorMA( p[0], h * sz, up, p[0] );
		VectorMA( o, -hw * sx, right, p[1] );
		VectorMA( o, hw * sx, right, p[2] );
		VectorMA( o, hw * sx, right, p[3] );
		VectorMA( p[3], h * sz, up, p[3] );
	} else if ( kind == 0xfe ) {
		// upright in the object's Y-Z plane
		DS_Transform( m, 0, hw, h, p[0] );
		DS_Transform( m, 0, hw, 0, p[1] );
		DS_Transform( m, 0, -hw, 0, p[2] );
		DS_Transform( m, 0, -hw, h, p[3] );
	} else {
		// flat on the object's X-Y plane, at its texture size
		DS_Transform( m, 0, 0, 0, p[0] );
		DS_Transform( m, 0, st[0][1], 0, p[1] );
		DS_Transform( m, w, st[0][1], 0, p[2] );
		DS_Transform( m, w, 0, 0, p[3] );
	}
	DS_Quad( mat, p, (const float ( * )[2])st, color, alpha );
}

/* runs a shader's program (0x0204c73c) from the sprite's matrix */
static void DS_RunProgram( const dsShader_t *sh, const float *base, const byte *light, int time, const vec3_t right ) {
	const byte	*pc = ds.progs + sh->prog, *end = pc + sh->progLen;
	float		m[16];
	int			bindSh = -1, alpha = 31, cull = DS_CULL_NONE, i;
	unsigned	param = 0;
	qboolean	texMatrix = qfalse;		// 0x18: the transforms move the texture (not done here)
	byte		color[3];

	Com_Memcpy( m, base, sizeof( m ) );
	color[0] = light[0], color[1] = light[1], color[2] = light[2];
	while ( pc < end ) {
		int op = *pc++, v = 0;

		if ( op <= 0x15 ) {
			if ( pc + 4 > end ) {
				return;
			}
			v = DS_Expr( pc, ( op >= 0xc && op != 0x14 ) ? -0x80 : 0, time );
			pc += 4;
		}
		switch ( op ) {
		case 8: case 9: case 10:		// scale one axis (1.0 = 64)
			if ( !texMatrix ) {
				float s[3] = { 1, 1, 1 };
				s[op & 3] = ( v >> 6 ) / 4096.0f;
				DS_Scale( m, s[0], s[1], s[2] );
			}
			break;
		case 0xb:
			if ( !texMatrix ) {
				DS_Scale( m, ( v >> 6 ) / 4096.0f, ( v >> 6 ) / 4096.0f, ( v >> 6 ) / 4096.0f );
			}
			break;
		case 0x14:
			if ( !texMatrix ) {
				DS_Scale( m, ( v >> 6 ) / 4096.0f, ( v >> 6 ) / 4096.0f, 1 );
			}
			break;
		case 0xc: case 0xd: case 0xe:	// move along one axis
			if ( !texMatrix ) {
				float t[3] = { 0, 0, 0 };
				t[op & 3] = v / 4096.0f;
				DS_Translate( m, t[0], t[1], t[2] );
			}
			break;
		case 0xf:
			if ( !texMatrix ) {
				DS_Translate( m, v / 4096.0f, v / 4096.0f, v / 4096.0f );
			}
			break;
		case 0x15:
			if ( !texMatrix ) {
				DS_Translate( m, v / 4096.0f, v / 4096.0f, 0 );
			}
			break;
		case 0x10: case 0x11: case 0x12:	// turn about one axis
			if ( !texMatrix ) {
				DS_Rotate( m, op - 0x10, v >> 9 );
			}
			break;
		case 0x13:
			if ( !texMatrix ) {
				for ( i = 0; i < 3; i++ ) {
					DS_Rotate( m, i, v >> 9 );
				}
			}
			break;
		case 0x16:					// polygon attributes: alpha
			if ( pc + 5 > end ) {
				return;
			}
			cull = DS_CullOf( pc[0] & 3 );
			alpha = DS_Expr( pc + 1, 0, time ) >> 12;
			alpha = alpha < 0 ? 0 : alpha > 31 ? 31 : alpha;
			pc += 5;
			break;
		case 0x17: {				// bind texture: u16 id, frame, flags
			int id, frame, f;
			const dsTex_t *t;
			if ( pc + 7 > end ) {
				return;
			}
			id = DS_U16( pc );
			frame = ( DS_Expr( pc + 2, 0, time ) >> 12 ) & 0xff;
			f = pc[6];
			pc += 7;
			bindSh = DS_ShaderIndex( id, frame );
			t = DS_ShaderTex( bindSh );
			param = ( t ? (unsigned)t->fmt << 26 : 0 ) | ( ( f & 1 ) << 29 ) | ( ( ( f >> 3 ) & 3 ) << 16 ) |
				( ( ( f >> 5 ) & 3 ) << 18 );
			break;
		}
		case 0x18:
			texMatrix = qtrue;
			break;
		case 0x19:
			texMatrix = qfalse;
			break;
		case 0x1a:
			if ( !texMatrix ) {
				DS_MatIdentity( m );
			}
			break;
		case 0x1b:
			Com_Memcpy( m, base, sizeof( m ) );
			break;
		case 0x1c:
			if ( pc + 1 > end ) {
				return;
			}
			if ( alpha > 0 && bindSh >= 0 ) {
				DS_ProgDraw( *pc, m, bindSh, param, color, alpha, cull, right );
			}
			pc++;
			break;
		default:					// 0..7: material colours (lighting), not used here
			if ( op > 0x1c ) {
				return;
			}
			break;
		}
	}
}

/* a shader without a program: a billboard (0x020484fc), on a wall when the sprite says so */
static void DS_Billboard( const dsSprite_t *s, int sh, const byte *light, const vec3_t right ) {
	const dsTex_t	*t = DS_ShaderTex( sh );
	dsMat_t			*mat;
	vec3_t			p[4], r, o;
	float			st[4][2], hw, h, z, scale = ( s->scale ? s->scale : 64 ) / 64.0f;

	if ( !t ) {
		return;
	}
	mat = DS_DynMaterial( sh, ( (unsigned)t->fmt << 26 ) | ( 1 << 29 ), 31, DS_CULL_NONE );
	if ( !mat ) {
		return;
	}
	hw = ( t->w - 1 ) / ( t->big ? 3.0f : 2.0f ) * scale;
	h = (float)( t->h - 1 );
	z = s->z + ( ( s->info & 0x4000000 ) ? 32.0f : -32.0f );
	VectorSet( o, (float)s->x, (float)s->y, z );
	if ( s->info & 0x8000 ) {
		VectorSet( r, -1, 0, 0 );
	} else if ( s->info & 0x10000 ) {
		VectorSet( r, 1, 0, 0 );
	} else if ( s->info & 0x40000 ) {
		VectorSet( r, 0, 1, 0 );
	} else if ( s->info & 0x20000 ) {
		VectorSet( r, 0, -1, 0 );
	} else {
		VectorCopy( right, r );
	}
	st[0][0] = 0, st[0][1] = h;
	st[1][0] = 0, st[1][1] = 0;
	st[2][0] = (float)t->w, st[2][1] = 0;
	st[3][0] = (float)t->w, st[3][1] = h;
	if ( !( s->info & 0x100000 ) != !( s->info & 0x18000 ) ) {	// (on a wall facing x it is turned around)
		int k;
		for ( k = 0; k < 4; k++ ) {
			st[k][0] = t->w - st[k][0];		// mirrored
		}
	}
	VectorMA( o, -hw, r, p[0] );
	p[0][2] += h * ( t->big ? 2.0f / 3 : 1.0f ) * scale;
	VectorMA( o, -hw, r, p[1] );
	VectorMA( o, hw, r, p[2] );
	VectorMA( o, hw, r, p[3] );
	p[3][2] = p[0][2];
	DS_Quad( mat, p, (const float ( * )[2])st, light, 31 );
}

/* a map sprite, as Render_drawSprite: the shader of its tile and frame runs its program from the
 * sprite's place and turn; without one it is a billboard */
static void DS_DrawSprite( const dsSprite_t *s, int time, const vec3_t right ) {
	int			tile = s->info & 0xff, sh;
	byte		light[3];
	float		base[16];

	if ( s->info & 0x4000 ) {
		tile += 0x101;		// a wall texture
	}
	sh = DS_ShaderIndex( tile, ( s->info >> 8 ) & 15 );
	if ( sh < 0 ) {
		return;
	}
	if ( !ds.shaders[sh].progLen ) {
		DS_LightAt( (float)s->x, (float)s->y, light );
		DS_Billboard( s, sh, light, right );
		return;
	}
	if ( ds.shaders[sh].flag & 1 ) {
		DS_LightAt( (float)s->x, (float)s->y, light );
	} else {
		light[0] = light[1] = light[2] = 255;
	}
	// in the game's order (0x02048110): the place, then the turns (GX: the last one applies first)
	DS_MatIdentity( base );
	base[12]=(float)s->x;
    base[13]=(float)s->y;
    base[14]=s->z + ( ( s->info & 0x2000000 ) ? 32.0f : -32.0f );
	if ( s->info & 0x2000000 ) {
		DS_Rotate( base, 0, 512 );		// hanging: upside down, from above
	}
	if (s->angle) DS_Rotate( base, 2, s->angle );
	if ( s->scale && s->scale != 64 ) {
		DS_Scale( base, s->scale / 64.0f, s->scale / 64.0f, s->scale / 64.0f );
	}
	DS_RunProgram( &ds.shaders[sh], base, light, time, right );
}

/* a moving line (door, gate) as DS 0x0204b3c4: an upright quad along the line, 64 units high
 * (128 with flag 0x10000), the texture of shader 0x101 + its byte (64 texels across, its rows
 * bottom first), lit from the map's light at its middle */
static void DS_DrawDoor( const dsDoor_t *d ) {
	int			sh = DS_ShaderIndex( d->tex + 0x101, 0 );
	float		h = ( d->flags & 0x10000 ) ? 128.0f : 64.0f, st[4][2];
	byte		light[3];
	vec3_t		p[4];
	dsMat_t		*mat;

	if ( sh < 0 || !DS_ShaderTex( sh ) ) {
		return;
	}
	mat = DS_DynMaterial( sh, ( (unsigned)DS_ShaderTex( sh )->fmt << 26 ) | ( 1u << 29 ) | ( 1u << 16 ), 31, DS_CULL_NONE );
	if ( !mat ) {
		return;
	}
	DS_LightAt( ( d->x1 + d->x2 ) / 2, ( d->y1 + d->y2 ) / 2, light );
	VectorSet( p[0], d->x1, d->y1, h );
	VectorSet( p[1], d->x1, d->y1, 0 );
	VectorSet( p[2], d->x2, d->y2, 0 );
	VectorSet( p[3], d->x2, d->y2, h );
	st[0][0] = 0, st[0][1] = h;
	st[1][0] = 0, st[1][1] = 0;
	st[2][0] = 64, st[2][1] = 0;
	st[3][0] = 64, st[3][1] = h;
	DS_Quad( mat, p, (const float ( * )[2])st, light, 31 );
}

static void releaseMap(void)
{
    for(int i=0;i<ds.numMats+ds.numDyn;i++) {
        dsMat_t *m=i<ds.numMats?ds.mats+i:ds.dyn+i-ds.numMats;
        free(m->verts);
        free(m->models);
        free(m->blocks);
        DsGpu_delete(m->shader);
    }
    free(ds.gx);
    ds.gx=NULL;
    ds.meshReady=ds.outOfMemory=0;
    ds.numMats=ds.numDyn=ds.numTris=ds.numLeaves=ds.hasLight=0;
    loaded=-1;
}
void DsScene_shutdown(void)
{
    releaseMap();
    failedMap=-1;
    DS_FreeTextures();
    DsGpu_close();
    Nds_close();
}
static void indexBlocks(dsMat_t *m)
{
    if(m->numVerts<=BLOCK_VERTICES) return;
    int count=(m->numVerts+BLOCK_VERTICES-1)/BLOCK_VERTICES;
    if(count>m->capacity) {
        Bounds *b=realloc(m->blocks,count*sizeof(Bounds));
        if(!b) {
            free(m->blocks);
            m->blocks=NULL;
            m->capacity=0;
            return;
        }
        m->blocks=b;
        m->capacity=count;
    }
    for(int i=0;i<m->numVerts;i+=BLOCK_VERTICES) {
        int loX=65536,loY=65536,hiX=-65536,hiY=-65536;
        for(int j=i;j<m->numVerts && j<i+BLOCK_VERTICES;j++) {
            int x=(int)m->verts[j].xyz[0],y=-(int)m->verts[j].xyz[1];
            if(x<loX)loX=x;
            if(x>hiX)hiX=x;
            if(y<loY)loY=y;
            if(y>hiY)hiY=y;
        }
        Bounds *b=&m->blocks[i/BLOCK_VERTICES];
        b->x=(hiX+loX)/2;
        b->y=(hiY+loY)/2;
        b->rx=(hiX-loX)/2+4;
        b->ry=(hiY-loY)/2+4;
    }
}

static void submit(dsMat_t *m,const Render *r)
{
    int start=-1,bound=0;
    int c=r->viewMatrix[0]>>8,s=-(r->viewMatrix[1]>>8);
    int ac=abs(c+s),as=abs(c-s);
    for(int i=0;i<m->numVerts;i+=BLOCK_VERTICES) {
        int draw=1;
        if(m->blocks && m->numVerts>BLOCK_VERTICES) {
            const Bounds *b=&m->blocks[i/BLOCK_VERTICES];
            int x=b->x-r->viewX,y=b->y-r->viewY;
            int forward=x*c-y*s,side=x*s+y*c;
            if(forward+side < -(ac*b->rx+as*b->ry) ||
               forward-side < -(as*b->rx+ac*b->ry)) draw=0;
        }
        if(draw && start<0) {
            if(!bound) {
                if(m->sh>=0 && !m->shader) {
                    DS_UploadTexture(m);
                    if(!m->shader) return;
                }
                DsGpu_material(m->verts,m->shader,m->blend,m->cull);
                bound=1;
            }
            start=i;
        }
        if(!draw && start>=0) {
            DsGpu_draw(start,i-start);
            start=-1;
        }
    }
    if(start>=0) DsGpu_draw(start,m->numVerts-start);
}
static int loadMap(const char *name,Render *r)
{
    char path[80];
    int rawSize=0, size=0, pos=0, node=0;
    if(!name || r->numNodes<1 || r->numNodes>DS_NODE_COUNT || !DS_LoadTextures())return 0;
    snprintf(path,sizeof path,"maps/%s.lz",name);
    byte *raw=DS_LoadFile(path,&rawSize);
    ds.gx=raw?Nds_lz10(raw,rawSize,&size):NULL;
    free(raw);
    if(!ds.gx)return 0;
    snprintf(path,sizeof path,"maps/%s.light",name);
    ds.hasLight=!Nds_slice(path,0,ds.light,sizeof ds.light);

    /* Each .lz entry belongs to the next leaf node of the corresponding
     * .bsp. Check all extents before keeping offsets for later frames. */
    while (pos+12<=size) {
        const byte *p=ds.gx+pos;
        unsigned hdr=DS_U32(p), bytes=DS_U32(p+4), count=DS_U32(p+8);
        while(node<r->numNodes && (r->nodes[node].args1&0x30000)) node++;
        if (node>=r->numNodes || node>=DS_NODE_COUNT || hdr<12 || hdr>(unsigned)(size-pos) ||
            bytes>(unsigned)(size-pos)-hdr || count>(hdr-12)/12) return 0;
        dsLeaf_t *l=&ds.leaves[ds.numLeaves++];
        l->node=node++;
        l->list=p+hdr;
        l->size=bytes;
        l->patches=p+12;
        l->numPatches=count;
        pos+=hdr+bytes;
    }
    while(node<r->numNodes && (r->nodes[node].args1&0x30000)) node++;
    if(pos!=size || !ds.numLeaves || node!=r->numNodes)return 0;
    loaded=r->mapId;
    fprintf(stderr,"DS %s: %d leaves (%d bytes)\n",name,ds.numLeaves,size);
    return 1;
}

/* The software pass has already clipped the BSP and linked its visible
 * leaves. Keep nearby leaves too, for meshes overhanging a partition.
 * Keep one batch per material and reuse the expanded batches across frames
 * until visibility changes. Most of the map stays in compact GX form. */
static void staticGeometry(Render *r)
{
    byte visible[DS_NODE_COUNT];
    memset(visible,0,sizeof visible);
    if(r->rSkipBSP || r->rSkipCull || !r->leavesDrawn) {
        memset(visible,1,sizeof visible);
    } else {
        const Node *head=&r->leafSentinel;
        for(const Node *n=head->visNext;n!=head;n=n->visNext)
            visible[n-r->nodes]=1;
        for(int i=0;i<ds.numLeaves;i++) {
            int k=ds.leaves[i].node;
            const uint16_t *b=r->nodes[k].bbox;
            if(r->viewX>=b[0]-80 && r->viewX<=b[2]+80 &&
               r->viewY>=b[1]-80 && r->viewY<=b[3]+80) visible[k]=1;
        }
    }
    if(ds.meshReady && !memcmp(ds.visible,visible,sizeof visible))return;
    memcpy(ds.visible,visible,sizeof visible);
    dsPool_t pool={ds.mats,&ds.numMats,DS_MAX_MATS};
    dsRun_t run;
    memset(&run,0,sizeof run);
    run.pool=&pool;
    run.fixedSh=-1;
    run.color[0]=run.color[1]=run.color[2]=255;
    run.alpha=31;
    DS_MatIdentity(run.m);
    for(int i=0;i<ds.numMats;i++) ds.mats[i].numVerts=0;
    for(int i=0;i<ds.numLeaves && !ds.outOfMemory;i++) {
        const dsLeaf_t *l=&ds.leaves[i];
        if(!visible[l->node]) continue;
        run.patches=l->patches;
        run.numPatches=l->numPatches;
        DS_RunList(l->list,l->size,&run);
    }
    ds.numTris=0;
    for(int i=0;i<ds.numMats;i++) {
        indexBlocks(ds.mats+i);
        ds.numTris+=ds.mats[i].numVerts/3;
    }
    ds.meshReady=1;
}

static int visible(int x,int y,const Render *r,int pad)
{
    int dx=x-r->viewX,dy=y-r->viewY;
    int c=r->viewMatrix[0]>>8,s=-(r->viewMatrix[1]>>8);
    int depth=dx*c-dy*s;
    int side=dx*s+dy*c;
    return depth+pad*256>=abs(side);
}

static void liveObjects(Render *r,int now,vec3_t right)
{
    dsSprite_t s;
    for(int i=0;i<ds.numDyn;i++)ds.dyn[i].numVerts=0;
    for(int i=0;i<r->numSprites;i++){
        const Sprite *sp=r->sprites+i;
        if(!(sp->info&255) || (sp->info&0x10000) || !visible(sp->x,sp->y,r,144))continue;
        /* Monsters may be visible through a partial opening even when the
         * software wall test considers their whole leaf occluded. */
        if(sp->node && !ds.visible[sp->node-r->nodes] &&
           !(sp->ent && (sp->ent->monster || (sp->ent->def && sp->ent->def->eType==2))))continue;
        s.x=sp->x; s.y=sp->y; s.z=sp->z;
        s.info=DsSprite_info(sp);
        s.angle=(s.info&0x8000)?768:(s.info&0x10000)?256:(s.info&0x40000)?512:0;
        s.scale=sp->scale?sp->scale:64;
        DS_DrawSprite(&s,now,right);
    }
    for(int i=0;i<r->numLines;i++){
        const Line *ln=r->lines+i;
        int tex=ln->dsTexture>=0?ln->dsTexture:ln->texture;
        if(tex<16 || tex>31 || (ln->flags&(0x1080000|0x40000|0x40|2)))continue;
        s.x=(ln->x1+ln->x2)>>1; s.y=(ln->y1+ln->y2)>>1; s.z=32;
        if(!visible(s.x,s.y,r,128))continue;
        s.info=tex|0x4000;
        s.angle=(ln->flags&0x100)?768:(ln->flags&0x200)?512:0;
        s.scale=64;
        DS_DrawSprite(&s,now,right);
    }
    for(int i=0;i<(uint8_t)r->numMovingLines;i++){
        const Line *ln=r->movingLines[i].line;
        if(!ln)continue;
        dsDoor_t d;
        d.x1=ln->x1; d.y1=ln->y1;
        d.x2=ln->x2; d.y2=ln->y2;
        d.tex=ln->dsTexture>=0?ln->dsTexture:ln->texture;
        d.flags=ln->flags;
        DS_DrawDoor(&d);
    }
}
int DsScene_active(void){return fast;}

int DsScene_begin(Render *r)
{
    fast=0;
    const char *name=DsMap_name(r->mapId);
    /* Release the previous meshes and GL names before allocating a new target. */
    if(loaded!=-1 && loaded!=r->mapId) releaseMap();
    if(!name || failedMap==r->mapId)return 0;
    failedMap=-1;
    float c=r->viewMatrix[0]*(1.0f/65536),s=-r->viewMatrix[1]*(1.0f/65536);
    if(!DsGpu_begin(r->viewW,r->viewH,r->viewX,-r->viewY,r->viewZ,c,s))return 0;
    if(loaded!=r->mapId) {
        for(int i=0;i<1024;i++)dsSin[i]=r->sinTable[i]*(1.0f/65536);
        if(!loadMap(name,r)) {
            fprintf(stderr,"DS scene failed to load %s, using software\n",name);
            releaseMap();
            failedMap=r->mapId;
            return 0;
        }
    }
    fast=1;
    return 1;
}
void DsScene_end(Render *r)
{
    if(!fast)return;
    vec3_t right={-r->viewMatrix[1]*(1.0f/65536),r->viewMatrix[0]*(1.0f/65536),0};
    ds.verticesWritten=0;
    staticGeometry(r);
    if(!ds.outOfMemory) liveObjects(r,r->frameTime,right);
    for(int pass=0;pass<3 && !ds.outOfMemory;pass++) {
        for(int i=0;i<ds.numMats+ds.numDyn && !ds.outOfMemory;i++){
            dsMat_t *m=i<ds.numMats?ds.mats+i:ds.dyn+i-ds.numMats;
            if(m->blend!=pass || !m->numVerts)continue;
            submit(m,r);
        }
    }
    DsGpu_read(r->framebuffer,r->dib->nPitch/2,r->clipX0,r->clipY0,r->clipX1,r->clipY1);
    fast=0;
    if(ds.outOfMemory) {
        fprintf(stderr,"DS scene %d resource allocation failed, using software\n",loaded);
        failedMap=loaded;
        releaseMap();
    }
}
