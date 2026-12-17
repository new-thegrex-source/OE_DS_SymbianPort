/*
 * Sound (Applet+0x1b67bc): 10 media channels.
 *
 * The original created one BREW IMedia (class 0x1005504, CMF/QCELP) per
 * channel, handed it the resource block as an MMD_BUFFER, set the volume and
 * played it. A registered callback (Sound_mediaNotify) restarted looping
 * sounds when the play command reported "done", or cleared the channel's
 * music flag.
 *
 * IMedia gets cached PCM from sound.zip on S60 or the desktop CMF decoder
 * and plays the PCM on the platform
 * mixer channel with the same index. The "done" notification is delivered by
 * SoundMedia_dispatch(), which App_tick calls once per tick, where the BREW
 * shell would have run the callback between events. A channel's media keeps
 * reporting "playing" until that notification has been delivered, as BREW's
 * state only changed through the shell's callbacks.
 */
#include "core_local.h"
#include "nds.h"
#include "pmd.h"
#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
#include "oe_zip.h"
#endif

/* BREW media constants used by the original (AEEMedia.h) */
enum {
	MM_PARM_MEDIA_DATA = 1,
	MM_PARM_VOLUME = 4,
	MM_CMD_PLAY = 4,
	MM_STATUS_DONE = 2,
	MM_STATE_READY = 2,
	MM_STATE_PLAY = 3,
};

#define NUM_CHANNELS 10

/* AEEMediaCmdNotify, the record Sound_mediaNotify receives */
typedef struct MediaNotify {
	int clsMedia;  /* +0x0 */
	IMedia *media; /* +0x4 */
	int cmd;       /* +0x8 */
	int subCmd;    /* +0xc */
	int status;    /* +0x10 */
} MediaNotify;

struct IMedia {
	int channel;        /* mixer channel = Sound channel index */
	const int16_t *pcm; /* decoded sound (owned by the PCM cache) */
	int samples;
	int volume;         /* 0..100 (AEE_MAX_VOLUME) */
	int state;          /* MM_STATE_READY / MM_STATE_PLAY */
	Sound *notifyUser;
	void (*notify)(Sound *, void *);
};

/* ------------------------------------------------------------ PCM cache */

typedef struct PcmEntry {
	int resId;
	int16_t *pcm;
	int samples;
} PcmEntry;

static PcmEntry pcmCache[418];
static int pcmCount;

#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
/* re/tools/make_sound.py converts each CMF block ahead of time. Keep only the
 * extracted PCM buffer, including for large music tracks. S60 is little endian. */
static void load_wav(PcmEntry *e)
{
	char name[24];
	int size = 0, fmt = 0;
	uint8_t *wav;
	App_snprintf(name, sizeof(name), "%d.wav", e->resId);
	wav = oe_zip_read("sound.zip", name, &size);
	if (!wav || size < 12 || memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVE", 4) ||
	    core_le32(wav + 4) != size - 8)
		goto invalid;
	for (int pos = 12; pos <= size - 8; ) {
		const uint8_t *chunk = wav + pos;
		int len = core_le32(chunk + 4);
		pos += 8;
		if (len < 0 || len > size - pos)
			goto invalid;
		if (!memcmp(chunk, "fmt ", 4)) {
			fmt = len >= 16 && core_le16(chunk + 8) == 1 && core_le16(chunk + 10) == 1 &&
			      core_le32(chunk + 12) == PMD_SAMPLE_RATE && core_le16(chunk + 20) == 2 &&
			      core_le16(chunk + 22) == 16;
		} else if (!memcmp(chunk, "data", 4)) {
			if (!fmt || !len || (len & 1))
				goto invalid;
			memmove(wav, wav + pos, len);
			e->pcm = (int16_t *)wav;
			e->samples = len / 2;
			return;
		}
		pos += len + (len & 1);
	}
invalid:
	free(wav);
	Oe_warn("sound.zip/%s missing or invalid (expected mono PCM16 8 kHz)", name);
}
#endif

/* Both banks add up to 17 MiB. Keep an MRU list and evict only PCM
 * which cannot be referenced by an active mixer channel. */
static void trimPcm(Sound *snd)
{
    size_t total = 0;
    for (int i=0;i<pcmCount;i++) total += 2u*pcmCache[i].samples;
    for (int i=0;i<pcmCount && total>2*1024*1024;) {
        int held=0;
        for(int ch=0;ch<NUM_CHANNELS;ch++) {
            IMedia *m=snd->channels[ch].media;
            if(m && m->pcm==pcmCache[i].pcm) {held=1;break;}
        }
        if(held) {i++;continue;}
        total-=2u*pcmCache[i].samples;
        free(pcmCache[i].pcm);
        --pcmCount;
        memmove(&pcmCache[i],&pcmCache[i+1],(pcmCount-i)*sizeof(*pcmCache));
    }
}
static PcmEntry *pcm_lookup(Sound *snd,int resId, const void *data, int size)
{
	PcmEntry *e;
	for (int i = 0; i < pcmCount; i++)
		if (pcmCache[i].resId == resId) {
            PcmEntry hit=pcmCache[i];
            memmove(&pcmCache[i],&pcmCache[i+1],(pcmCount-i-1)*sizeof(hit));
            pcmCache[pcmCount-1]=hit;
            return &pcmCache[pcmCount-1];
        }
    trimPcm(snd);
	if (pcmCount == (int)(sizeof(pcmCache) / sizeof(pcmCache[0])))
		return NULL;
	e = &pcmCache[pcmCount++];
	e->resId = resId;
	e->pcm = NULL;
	e->samples = 0;
#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
	(void)data;
	(void)size;
	load_wav(e);
#else
	if (data == NULL || size <= 0 || Pmd_decode(data, (size_t)size, &e->pcm, &e->samples) != 0) {
		Oe_warn("sound %d: cannot decode the CMF data", resId);
		e->pcm = NULL;
		e->samples = 0;
	}
#endif
	return e;
}

void SoundMedia_freeCache(void)
{
	for (int i = 0; i < pcmCount; i++)
		free(pcmCache[i].pcm);
	pcmCount = 0;
}

/* ------------------------------------------------------------ IMedia */

static IMedia *media_create(int channel)
{
	IMedia *m = calloc(1, sizeof(*m));
	if (m) {
		m->channel = channel;
		m->volume = 100;
		m->state = MM_STATE_READY;
	}
	return m;
}

static void media_release(IMedia *m)
{
	if (!m)
		return;
	if (m->state == MM_STATE_PLAY)
		Audio_stop(m->channel);
	free(m);
}

/* IMEDIA_SetMediaParm(MM_PARM_VOLUME) */
static void media_setVolume(IMedia *m, int volume)
{
	m->volume = volume;
	Audio_setVolume(m->channel, volume);
}

/* IMEDIA_Play */
static void media_play(IMedia *m)
{
	Audio_setVolume(m->channel, m->volume);
	if (m->pcm != NULL && m->samples > 0)
		Audio_play(m->channel, m->pcm, m->samples, PMD_SAMPLE_RATE, 0);
	m->state = MM_STATE_PLAY;
}

/* IMEDIA_GetState (the "state changing" flag is never set) */
static int media_getState(IMedia *m)
{
	return m->state;
}

void SoundMedia_dispatch(Sound *snd)
{
	if (!snd)
		return;
	for (int ch = 0; ch < NUM_CHANNELS; ch++) {
		IMedia *m = snd->channels[ch].media;
		MediaNotify n;
		if (!m || m->state != MM_STATE_PLAY || Audio_isPlaying(m->channel))
			continue;
		m->state = MM_STATE_READY;
		if (!m->notify)
			continue;
		memset(&n, 0, sizeof(n));
		n.media = m;
		n.cmd = MM_CMD_PLAY;
		n.status = MM_STATUS_DONE;
		m->notify(m->notifyUser, &n);
	}
}

/* ------------------------------------------------------------ Sound */

/* 0x00028190 */
int Sound_startup(Sound *snd)
{
	snd->enabled = 0;
	snd->curChannel = 0;
	snd->volume = 80;
	for (int i = 0; i < NUM_CHANNELS; i++) {
		snd->channels[i].data = NULL;
		snd->channels[i].media = NULL;
		snd->channels[i].size = 0;
		snd->channels[i].resId = 0;
		snd->channels[i].fe = 0;
		snd->channels[i].playing = 0;
	}
	return 1;
}

/* 0x00002484  IMedia callback: when a play command is done, a looping channel
 * starts again; otherwise its music flag is cleared. */
void Sound_mediaNotify(Sound *snd, void *notify)
{
	MediaNotify *n = notify;
	if (n->cmd != MM_CMD_PLAY || n->status != MM_STATUS_DONE)
		return;
	for (int ch = 0; ch < NUM_CHANNELS; ch++) {
		if (snd->channels[ch].media != n->media)
			continue;
		if (snd->channels[ch].loop == 0) {
			snd->channels[ch].playing = 0;
		} else {
			media_play(n->media);
			snd->loopCount++;
		}
	}
}

/* 0x00012954  Release the channel's media and its resource block. */
void Sound_freeChannel(Sound *snd, int ch)
{
	SoundChannel *c = &snd->channels[ch];
	if (c->media)
		media_release(c->media);
	/* ISHELL_FreeResData(data): the block belongs to the resource cache */
	c->data = NULL;
	c->media = NULL;
	c->size = 0;
	c->loop = 0;
	c->playing = 0;
	c->resId = 0;
}

/* 0x00027248 */
void Sound_freeAllChannels(Sound *snd)
{
	for (int ch = 0; ch < NUM_CHANNELS; ch++)
		Sound_freeChannel(snd, ch);
#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
	/* A map switch stops all channels before loading the new BSP. MMF
	 * owns copies in its output buffers. Once Audio_stop has detached
	 * every mixer channel, release the PCM (including menu music) now. */
	snd->pendingId = 0;
	snd->pendingFlags = 0;
	SoundMedia_freeCache();
#endif
}

/* 0x00026cd8 */
void Sound_shutdown(Sound *snd)
{
	Sound_freeAllChannels(snd);
}

/* 0x00027228  Stop looping: every channel with media plays to its end once more. */
void Sound_clearChannelFlags(Sound *snd)
{
	for (int ch = 0; ch < NUM_CHANNELS; ch++)
		if (snd->channels[ch].media != NULL)
			snd->channels[ch].loop = 0;
}

/* 0x000200cc */
void Sound_stopAll(Sound *snd)
{
	Sound_clearChannelFlags(snd);
}

/* 0x0001ca20  Is a music track (a channel with the music flag) still playing? */
int Sound_isMusicPlaying(Sound *snd)
{
	for (int ch = 0; ch < NUM_CHANNELS; ch++)
		if (snd->channels[ch].media != NULL && snd->channels[ch].playing != 0)
			return 1;
	return 0;
}

/* 0x0001ca98  First channel that is not playing (its old sound is freed), or -1.
 * The media objects of the other idle channels are released too. */
int Sound_findFreeChannel(Sound *snd)
{
	int found = -1;
	for (int ch = 0; ch < NUM_CHANNELS; ch++) {
		IMedia *m = snd->channels[ch].media;
		if (m != NULL && media_getState(m) == MM_STATE_PLAY)
			continue;
		if (found == -1) {
			Sound_freeChannel(snd, ch);
			found = ch;
		} else if (m != NULL) {
			media_release(m);
			snd->channels[ch].media = NULL;
		}
	}
	return found;
}

/* 0x0001a38c  Point channel `slot` at resource resId (raw, not inflated). */
void Sound_loadSound(Sound *snd, int slot, short resId)
{
#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
	/* OE1 passes the BREW resource ID directly, including gaps in the ID table. */
	Sound_freeChannel(snd, slot);
	snd->channels[slot].resId = resId;
#else
	InputStream res;
	if (snd->channels[slot].data != NULL)
		Sound_freeChannel(snd, slot);
	InputStream_ctor(&res, snd->app, 0);
	if (!Resource_open(&res, resId, 0)) {
		App_setErrorCode(g_app, 0x16);
	} else {
		snd->channels[slot].resId = resId;
		snd->channels[slot].size = InputStream_getSize(&res);
		snd->channels[slot].data = InputStream_getResData(&res);
	}
	InputStream_dtor(&res, 0);
#endif
}

/* 0x00020020  New media object for channel ch playing the channel's data. */
void Sound_createMedia(Sound *snd, int ch)
{
	SoundChannel *c = &snd->channels[ch];
	IMedia *m;
	PcmEntry *pcm;
	if (c->media) {
		media_release(c->media);
		c->media = NULL;
	}
	m = media_create(ch); /* ISHELL_CreateInstance(0x1005504) */
	if (m == NULL)
		return;
	/* MM_PARM_MEDIA_DATA = {MMD_BUFFER, data + header length (0 here), size} */
	pcm = pcm_lookup(snd,c->resId, c->data, c->size);
	if (!pcm || !pcm->pcm || !pcm->samples) {
		media_release(m);
		return;
	}
	m->pcm = pcm->pcm;
	m->samples = pcm->samples;
	media_setVolume(m, snd->volume);
	m->notify = Sound_mediaNotify; /* IMEDIA_RegisterNotify(Sound_mediaNotify, app->sound) */
	m->notifyUser = snd->app->sound;
	c->media = m;
}

/* Music tracks: while one of them plays (music flag set), no other sound starts. */
static int is_music(int resId)
{
	switch (resId) {
	case 0x139c: case 0x1413: case 0x141c: case 0x1424: case 0x1432:
	case 0x1433: case 0x1434: case 0x1435: case 0x157c: case 0x157d:
		return 1;
	default:
		return 0;
	}
}

/* 0x0001dfd4  Play resource resId. flags & 1 loops; flags & 2 only stops the
 * loops and records the request (pendingId/pendingFlags) for later.
 * volume -1 keeps the global volume. (priority is unused in O&E 1.) */
void Sound_play(Sound *snd, int resId, int flags, int priority, int volume)
{
	SoundChannel *c;
	int sampleId = resId;
	(void)priority;
	if (snd->enabled == 0)
		return;
#if defined(__SYMBIAN32__) || defined(OE_WAV_AUDIO)
	/* orig 0x1dfd4: a queued music cue is discarded on the next tick if the
	 * previous tune still owns a channel. End that tune on an explicit
	 * request to change tracks. Ordinary effects keep their original priority. */
	if ((flags & 2) && is_music(resId)) {
		for (int i = 0; i < NUM_CHANNELS; i++)
			if (snd->channels[i].playing)
				Sound_freeChannel(snd, i);
	}
#endif
	snd->curChannel = Sound_findFreeChannel(snd->app->sound);
	if (snd->curChannel < 0)
		return;
	if (flags & 2) {
		Sound_clearChannelFlags(snd);
		snd->pendingId = (int16_t)resId;
		snd->pendingFlags = (uint8_t)(flags & ~2);
		return;
	}
	if (Sound_isMusicPlaying(snd))
		return;
	if ((unsigned)(resId-10000)<292) {
        static unsigned char headers[292][24], choice[292];
        static int ready;
        if(!ready) ready=!Nds_slice("sounds/headers.bin",4,headers,sizeof headers);
        if(ready) {
            unsigned k=(unsigned)(resId-10000);
            const unsigned char *h=headers[k];
            int variants=1+(h[3]>>6);
            int sel=core_le16(h+6+2*(choice[k]++ % variants));
            if((unsigned)sel<292)sampleId=10000+sel;
            volume=((volume<0?snd->volume:volume)*h[4]+64)/128;
        }
    }
	Sound_loadSound(snd, snd->curChannel, (short)sampleId);
	Sound_createMedia(snd, snd->curChannel);
	c = &snd->channels[snd->curChannel];
	/* Emitters use the logical DS id to recognise and stop their
	 * channel even when the cartridge selects a different WAV. */
	c->resId = (int16_t)resId;
	c->loop = (uint8_t)(flags & 1);
	c->playing = (uint8_t)is_music(resId);
	if (c->media == NULL)
		return; /* (the phone would have crashed: no media / no resource) */
	if (volume != -1)
		media_setVolume(c->media, volume);
	media_play(c->media);
	snd->loopCount++;
}

/* 0x0002be88 */
void Sound_applyVolume(Sound *snd)
{
	for (int ch = 0; ch < NUM_CHANNELS; ch++)
		if (snd->channels[ch].media)
			media_setVolume(snd->channels[ch].media, snd->volume);
}

/* 0x0002c358 */
int Sound_volumeDown(Sound *snd, int d)
{
	snd->volume -= d;
	if (snd->volume < 0)
		snd->volume = 0;
	Sound_applyVolume(snd);
	return snd->volume;
}

/* 0x0002c378 */
int Sound_volumeUp(Sound *snd, int d)
{
	snd->volume += d;
	if (snd->volume > 100)
		snd->volume = 100;
	Sound_applyVolume(snd);
	return snd->volume;
}
