/* S60 host. The engine already renders in native RGB565 screen pixels.
 * See audio_s60.cpp for the MMF output stream. */

#include <fbs.h>
#include <e32std.h>
#include <f32file.h>
#include <hal.h>
#include <hwrmvibra.h>
#include "file_s60.h"

/* Open C stdint.h on GCCE 3.4.3 names __int8_t before defining it when the
 * header is pulled in from C++. Supply the types and skip that header.
 * Must come before any libc header that includes stdint.h. */
#ifndef _STDINT_H_
#define _STDINT_H_
#define _STDINT_H
typedef signed char int8_t;
typedef unsigned char uint8_t;
typedef signed short int16_t;
typedef unsigned short uint16_t;
typedef signed int int32_t;
typedef unsigned int uint32_t;
typedef signed long long int64_t;
typedef unsigned long long uint64_t;
typedef uint32_t uintptr_t;
typedef int32_t intptr_t;
#endif

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* STDLIB has no C99 snprintf. */
extern "C" {
#include "s60_format.h"
}
#include <unistd.h>

extern "C" {
#include "platform.h"
#include "game/brew_shim.h"
}

static CFbsBitmap* gPhone;
static CHWRMVibra* gVibra;
static int gPhonePitch, gPhoneWidth, gPhoneHeight;
static char gDataDir[256] = "c:/data/oeds/";
static int gVirtClock;
static unsigned gVirtNow;
static int gMinimized;
static int gQuit;

enum { KQ = 64 };
static PlatKeyEvent gQ[KQ];
static int gQh, gQt;

extern "C" void OeS60_SetPresentTarget(CFbsBitmap* bitmap)
{
	gPhone = bitmap;
	if (bitmap) {
		TSize size = bitmap->SizeInPixels();
		gPhoneWidth = size.iWidth;
		gPhoneHeight = size.iHeight;
		gPhonePitch = bitmap->ScanLineLength(gPhoneWidth, EColor64K) / 2;
	}
}

extern "C" void OeS60_PushKey(int aAvk, int aDown)
{
	int n = (gQt + 1) % KQ;
	if (n == gQh)
		return;
	gQ[gQt].avk = aAvk;
	gQ[gQt].down = aDown;
	gQ[gQt].repeat = 0;
	gQt = n;
}

extern "C" void OeS60_SetMinimized(int aMinimized)
{
	gMinimized = aMinimized;
	if (aMinimized) Plat_vibrate(0);
}
extern "C" void OeS60_RequestQuit(void) { gQuit = 1; }

extern "C" int Plat_init(int, int, const char*)
{
	gQuit = 0;
	return 0;
}

extern "C" void Plat_shutdown(void)
{
	Plat_vibrate(0);
	delete gVibra;
	gVibra = 0;
	Audio_shutdown();
	gPhone = 0;
}

extern "C" void Plat_setVirtualClock(int enabled, uint32_t nowMs)
{
	gVirtClock = enabled;
	gVirtNow = nowMs;
}

extern "C" int Plat_virtualClock(void) { return gVirtClock; }

extern "C" uint32_t Plat_uptimeMs(void)
{
	if (gVirtClock)
		return gVirtNow;
	/* ENanoTickPeriod is in MICROseconds per NTickCount tick. The old code divided by
	 * 1e6 (that is seconds) and multiplied in 32 bits (wraps after ~70 min). */
	static TInt period = 0;
	if (period <= 0) {
		TInt p = 0;
		period = (HAL::Get(HALData::ENanoTickPeriod, p) == KErrNone && p > 0) ? p : 1000;
	}
	return (uint32_t)(((TUint64)User::NTickCount() * (TUint64)period) / 1000u);
}

extern "C" int Plat_isMinimized(void) { return gMinimized; }

extern "C" void Plat_delay(uint32_t ms) { User::After(ms * 1000); }

extern "C" void Plat_setWindowTitle(const char* /*title*/) {}

extern "C" void Plat_vibrate(int ms)
{
	/* A zero duration means "stop" to BREW but "continuous" to HWRM. */
	if (ms <= 0 || gMinimized) {
		if (gVibra) {
			TRAP_IGNORE(gVibra->StopVibraL());
		}
		return;
	}
	if (!gVibra) {
		TRAP_IGNORE(gVibra = CHWRMVibra::NewL());
	}
	if (gVibra && gVibra->VibraSettings() == CHWRMVibra::EVibraModeON) {
		TRAP_IGNORE(gVibra->StartVibraL(ms));
	}
}

/* Keep the FBS heap locked only for the copy, never across file I/O,
 * audio callbacks or a layout switch. Scanlines are word aligned. */
extern "C" void Plat_present(const uint16_t* fb, int pitchPixels)
{
	if (!gPhone || !fb || pitchPixels != gPhoneWidth) return;
	gPhone->LockHeap();
	TUint16* dst = (TUint16*)gPhone->DataAddress();
	if (pitchPixels == gPhonePitch)
		memcpy(dst, fb, gPhoneHeight * gPhonePitch * 2);
	else
		for (int y = 0; y < gPhoneHeight; y++)
			memcpy(dst + y * gPhonePitch, fb + y * pitchPixels, gPhoneWidth * 2);
	gPhone->UnlockHeap();
}

extern "C" int Plat_pollEvents(PlatKeyEvent* ev, int max, int* count)
{
	int n = 0;
	while (n < max && gQh != gQt) {
		ev[n++] = gQ[gQh];
		gQh = (gQh + 1) % KQ;
	}
	*count = n;
	return gQuit ? 0 : 1;
}

extern "C" void Plat_setDataDir(const char* dir)
{
	if (!dir)
		return;
	strncpy(gDataDir, dir, sizeof(gDataDir) - 1);
	gDataDir[sizeof(gDataDir) - 1] = 0;
	for (int k = 0; gDataDir[k]; ++k)
		if (gDataDir[k] == '\\')
			gDataDir[k] = '/';
	int n = (int)strlen(gDataDir);
	if (n > 0 && gDataDir[n - 1] != '/') {
		if (n + 1 < (int)sizeof(gDataDir)) {
			gDataDir[n] = '/';
			gDataDir[n + 1] = 0;
		}
	}
}

extern "C" const char* Plat_dataDir(void) { return gDataDir; }

extern "C" const char* Plat_dataPath(const char* name)
{
	static char buf[512];
	snprintf(buf, sizeof(buf), "%s%s", gDataDir, name ? name : "");
	for (char *p = buf; *p; ++p)
		if (*p == '/') *p = '\\';
	return buf;
}

extern "C" int Plat_fileRead(const char* name, uint8_t** data, size_t* len)
{
	const char* path = Plat_dataPath(name);
	FILE* f = fopen(path, "rb");
	if (!f)
		return -1;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return -1;
	}
	long n = ftell(f);
	if (n < 0) {
		fclose(f);
		return -1;
	}
	rewind(f);
	uint8_t* p = (uint8_t*)malloc((size_t)n + 1);
	if (!p) {
		fclose(f);
		return -1;
	}
	size_t got = fread(p, 1, (size_t)n, f);
	fclose(f);
	if (got != (size_t)n) { free(p); return -1; }
	p[got] = 0;
	*data = p;
	*len = got;
	return 0;
}

extern "C" int Plat_fileWrite(const char* name, const void* data, size_t len)
{
	FILE* f = fopen(Plat_dataPath(name), "wb");
	if (!f)
		return -1;
	size_t n = fwrite(data, 1, len, f);
	return fclose(f) == 0 && n == len ? 0 : -1;
}

extern "C" int Plat_fileRemove(const char* name)
{
	return IFILEMGR_Remove(IFILEMGR_Get(), name) == SUCCESS ? 0 : -1;
}

/* Commit staged saves on the installation volume, after closing the file.
 * The names are the engine's short ASCII slot names. Plat_dataPath uses a
 * shared buffer, so copy the first path before obtaining the second one. */
extern "C" int OeS60_MoveData(const char* from, const char* to)
{
	TFileName src, dst;
	const char* p = Plat_dataPath(from);
	if (strlen(p) > (size_t)src.MaxLength()) return 0;
	src.Copy(TPtrC8((const TUint8*)p));
	p = Plat_dataPath(to);
	if (strlen(p) > (size_t)dst.MaxLength()) return 0;
	dst.Copy(TPtrC8((const TUint8*)p));
	RFs fs;
	TInt err = fs.Connect();
	if (!err) {
		err = fs.Rename(src, dst);
		fs.Close();
	}
	if (err) fprintf(stderr, "RFs::Rename %s -> %s failed: %d\n", from, to, err);
	return err == KErrNone;
}

extern "C" int Plat_fileExists(const char* name)
{
	return IFILEMGR_Test(IFILEMGR_Get(), name) == SUCCESS;
}
