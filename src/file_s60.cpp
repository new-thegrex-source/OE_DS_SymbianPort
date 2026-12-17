/* Native save streams for S60. The BREW cursor is independent of the file
 * server cursor, so an absolute write never depends on a buffered read. */
#include <e32base.h>
#include <f32file.h>
#include "file_s60.h"

/* GCCE 3.4's Open C stdint header needs the same bypass as platform_s60.cpp. */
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
extern "C" {
#include "game/brew_shim.h"
void Oe_warn(const char *fmt, ...);
}

static IFileMgr fileMgr;

struct IFile : public CBase {
	RFs fs;
	RFile file;
	TBool writable;
	TInt pos, length;
	char name[64];
	/* Stream_readByte/Short/Int are frequent during world restoration. */
	TBuf8<1024> cache;
	TInt cacheStart;
	~IFile() { file.Close(); fs.Close(); }
};

static TInt Path(TFileName& path, const char *name)
{
	if (!name || !*name) return KErrBadName;
	const char *p = Plat_dataPath(name);
	if (strlen(p) > (size_t)path.MaxLength()) return KErrBadName;
	path.Copy(TPtrC8((const TUint8 *)p));
	return KErrNone;
}

static int Result(const char *op, const char *name, TInt err, TBool missingOK = EFalse)
{
	int code = SUCCESS;
	if (err) {
		if (err == KErrNotFound || err == KErrPathNotFound) code = EFILENOEXISTS;
		else if (err == KErrAlreadyExists) code = EFILEEXISTS;
		else if (err == KErrDiskFull) code = EFSFULL;
		else code = EFAILED;
		if (!missingOK || err != KErrNotFound)
			Oe_warn("S60 %s %s failed (%d)", op, name ? name : "", (int)err);
	}
	fileMgr.lastError = code;
	return code;
}

extern "C" IFileMgr *IFILEMGR_Get(void) { return &fileMgr; }
extern "C" int IFILEMGR_GetLastError(IFileMgr *m) { return m->lastError; }

extern "C" IFile *IFILEMGR_OpenFile(IFileMgr *, const char *name, int mode)
{
	TFileName path;
	TInt err = Path(path, name);
	IFile *f = err ? NULL : new IFile;
	if (!f) {
		Result("allocate", name, err ? err : KErrNoMemory);
		return NULL;
	}
	strncpy(f->name, name, sizeof(f->name) - 1);
	f->writable = (mode & (_OFM_CREATE | _OFM_READWRITE | _OFM_APPEND)) != 0;
	const TUint flags = f->writable ? EFileWrite | EFileShareExclusive : EFileRead | EFileShareReadersOnly;
	err = f->fs.Connect();
	if (!err) {
		if (mode & _OFM_CREATE) err = f->file.Create(f->fs, path, flags);
		else err = f->file.Open(f->fs, path, flags);
	}
	if (!err) err = f->file.Size(f->length);
	if (Result(mode & _OFM_CREATE ? "create" : "open", name, err, !f->writable)) {
		delete f;
		return NULL;
	}
	f->pos = (mode & _OFM_APPEND) ? f->length : 0;
	return f;
}

extern "C" int IFILEMGR_Remove(IFileMgr *, const char *name)
{
	TFileName path;
	RFs fs;
	TInt err = Path(path, name);
	if (!err) err = fs.Connect();
	if (!err) err = fs.Delete(path);
	fs.Close();
	return Result("remove", name, err, ETrue);
}

extern "C" int IFILEMGR_Test(IFileMgr *, const char *name)
{
	TFileName path;
	TEntry entry;
	RFs fs;
	TInt err = Path(path, name);
	if (!err) err = fs.Connect();
	if (!err) err = fs.Entry(path, entry);
	fs.Close();
	return Result("test", name, err, ETrue);
}

static uint32_t Bytes32(TInt64 size)
{
	return size <= 0 ? 0 : size > 0xffffffffu ? 0xffffffffu : (uint32_t)size;
}

extern "C" uint32_t IFILEMGR_GetFreeSpace(IFileMgr *, uint32_t *total)
{
	RFs fs;
	TVolumeInfo info;
	TInt drive;
	TInt err = RFs::CharToDrive(Plat_dataDir()[0], drive);
	if (!err) err = fs.Connect();
	if (!err) err = fs.Volume(info, drive);
	fs.Close();
	Result("volume", Plat_dataDir(), err);
	if (total) *total = err ? 0 : Bytes32(info.iSize);
	return err ? 0 : Bytes32(info.iFree);
}

extern "C" int32_t IFILE_Size(IFile *f) { return f ? f->length : 0; }
extern "C" void IFILE_Release(IFile *f) { delete f; }

extern "C" int32_t IFILE_Read(IFile *f, void *buf, uint32_t n)
{
	if (!f || !buf || !n) return 0;
	TUint8 *out = (TUint8 *)buf;
	TInt read = 0;
	while ((uint32_t)read < n && f->pos < f->length) {
		TInt off = f->pos - f->cacheStart;
		if (off < 0 || off >= f->cache.Length()) {
			TInt count = Min(f->length - f->pos, f->cache.MaxLength());
			TInt err = f->file.Read(f->pos, f->cache, count);
			if (err || f->cache.Length() != count) {
				f->cache.Zero();
				Result("read", f->name, err ? err : KErrEof);
				return 0;
			}
			f->cacheStart = f->pos;
			off = 0;
		}
		TInt take = f->cache.Length() - off;
		if ((uint32_t)take > n - read) take = (TInt)(n - read);
		Mem::Copy(out + read, f->cache.Ptr() + off, take);
		f->pos += take;
		read += take;
	}
	return read;
}

extern "C" uint32_t IFILE_Write(IFile *f, const void *buf, uint32_t n)
{
	if (!n) return 0;
	if (!f || !f->writable || !buf || n > 0x0fffffffu || n > (uint32_t)(KMaxTInt - f->pos)) {
		Result("write", f ? f->name : NULL, KErrArgument);
		return 0;
	}
	f->cache.Zero();
	TInt err = f->file.Write(f->pos, TPtrC8((const TUint8 *)buf, (TInt)n));
	if (!err) err = f->file.Flush();
	if (Result("write/flush", f->name, err)) return 0;
	f->pos += (TInt)n;
	if (f->pos > f->length) f->length = f->pos;
	return n;
}

extern "C" int IFILE_Seek(IFile *f, int origin, int32_t offset)
{
	if (!f || (origin != _SEEK_START && origin != _SEEK_CURRENT && origin != _SEEK_END))
		return Result("seek", f ? f->name : NULL, KErrArgument);
	if (origin == _SEEK_CURRENT && !offset) return f->pos;
	TInt64 target = (TInt64)offset + (origin == _SEEK_CURRENT ? f->pos : origin == _SEEK_END ? f->length : 0);
	if (target < 0 || target > KMaxTInt || (!f->writable && target > f->length))
		return Result("seek", f->name, KErrArgument);
	TInt want = (TInt)target;
	if (want > f->length) {
		/* SetSize alone leaves the new region unspecified. The game expects
		 * every unvisited map's record to contain only zero bytes. */
		static const TUint8 zeros[4096] = {0};
		TInt err = KErrNone;
		while (!err && f->length < want) {
			TInt count = Min(want - f->length, (TInt)sizeof zeros);
			err = f->file.Write(f->length, TPtrC8(zeros, count));
			if (!err) f->length += count;
		}
		if (!err) err = f->file.Flush();
		if (Result("extend/flush", f->name, err)) return EFAILED;
	}
	f->pos = want;
	return SUCCESS;
}

extern "C" int OeS60_CopySave(const char *from, const char *to, int length)
{
	TFileName src, dst;
	RFs fs;
	RFile in, out;
	TBuf8<4096> block;
	TInt actual = 0;
	TInt err = length > 0 ? Path(src, from) : KErrArgument;
	if (!err) err = Path(dst, to);
	if (!err) err = fs.Connect();
	if (!err) err = in.Open(fs, src, EFileRead | EFileShareReadersOnly);
	if (!err) err = in.Size(actual);
	if (!err && actual != length) err = KErrCorrupt;
	if (!err) err = out.Create(fs, dst, EFileWrite | EFileShareExclusive);
	const TBool created = !err;
	for (TInt left = length; !err && left > 0; ) {
		TInt n = Min(left, block.MaxLength());
		err = in.Read(block, n);
		if (!err && block.Length() != n) err = KErrEof;
		if (!err) err = out.Write(block);
		left -= n;
	}
	if (!err) err = out.Flush();
	if (!err) err = out.Size(actual);
	if (!err && actual != length) err = KErrCorrupt;
	out.Close();
	in.Close();
	if (created && err) Result("remove incomplete copy", to, fs.Delete(dst));
	fs.Close();
	return Result("copy save", from, err) == SUCCESS;
}
