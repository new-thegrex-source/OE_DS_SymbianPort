/* S60 3rd Edition (Symbian 9.2 / 9.3) shell for the oe-re engine.
 * Replaces src/main.c. The game loop matches the desktop port: 15 ms ticks,
 * key repeat after 1500 ms every 100 ms, suspend on background. */

#include "oe_app.h"

#include <eikstart.h>
#include <akndef.h>
#include <aknnotewrappers.h>
#include <eikspane.h>
#include <eikbtgpc.h>
#include <e32std.h>
#include <f32file.h>
#include "ds_gpu.h"
#include <stdio.h>
#include <sys/reent.h>
extern "C" {
#include "s60_format.h"
}

/* Same stdint bypass as platform_s60.cpp: Open C's header breaks under C++. */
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

extern "C" {
#include "platform.h"
void OeS60_SetPresentTarget(CFbsBitmap* bitmap);
int Brew_quitRequested(void);
void Brew_flushDisplay(void);
void OeS60_PushKey(int aAvk, int aDown);
void OeS60_SetMinimized(int aMinimized);
void OeS60_RequestQuit(void);

/* engine entry points (app.c / brew_shim.c) */
int Brew_init(const char* data, int w, int h);
void Brew_shutdown(void);
struct Applet;
int App_resize(struct Applet* app, int w, int h);
struct Applet* App_create(int w, int h);
void App_destroy(struct Applet* app);
int App_handleEvent(struct Applet* app, int evt, int wParam, int dwParam);
void App_tick(struct Applet* app);
}

static const TUint KRepeatStart = 1500;
static const TUint KRepeatRate = 100;
static const int KKbAutorepeat = 0x40;

static struct Applet* gApp = 0;
static int gHeldKey = 0;
static TUint32 gNextRepeat = 0;

/* Use the native file server before Avkon and ESTLIB are initialized. Keep
 * the last startup only. A logging failure must never block game startup. */
static RFs bootFs;
static RFile bootFile;
static TBool bootOpen;

static void BootStep(const TDesC8& aStep)
{
	if (!bootOpen) return;
	bootFile.Write(aStep);
	bootFile.Flush();
}

static void EndBootLog()
{
	if (!bootOpen) return;
	bootOpen = EFalse;
	bootFile.Close();
	bootFs.Close();
}

static void StartBootLog()
{
	if (bootFs.Connect() != KErrNone) return;
	TFileName path(_L("C:\\data\\oeds\\startup.log"));
	path[0] = RProcess().FileName()[0];
	if (bootFile.Replace(bootFs, path, EFileWrite | EFileShareReadersOnly) != KErrNone) {
		bootFs.Close();
		return;
	}
	bootOpen = ETrue;
	BootStep(_L8("OEDS 1.0.2 E32Main\r\n"));
}

COeDocument::COeDocument(CEikApplication& aApp) : CAknDocument(aApp) {}

COeDocument* COeDocument::NewL(CEikApplication& aApp)
{
	COeDocument* self = new (ELeave) COeDocument(aApp);
	return self;
}

CEikAppUi* COeDocument::CreateAppUiL()
{
	return new (ELeave) COeAppUi;
}

void COeApplication::PreDocConstructL()
{
	/* The registration resource describes the icon, the fullscreen control
	 * has no framework-owned menus or application resource file. */
}

CApaDocument* COeApplication::CreateDocumentL()
{
	return COeDocument::NewL(*this);
}

EXPORT_C CApaApplication* NewApplication()
{
	return new COeApplication;
}

GLDEF_C TInt E32Main()
{
	StartBootLog();
	TInt result = EikStart::RunApplication(NewApplication);
	if (bootOpen) {
		TBuf8<48> line;
		line.Format(_L8("Exit before first frame, code %d\r\n"), result);
		BootStep(line);
		EndBootLog();
	}
	return result;
}

/* Follow the installer drive, including memory cards other than E:. */
static void DataDirectoryL(char* dir)
{
	TFileName exe = RProcess().FileName();
	TFileName maps(_L("C:\\data\\oeds\\"));
	maps[0] = exe[0];
	RFs fs;
	User::LeaveIfError(fs.Connect());
	TInt err = fs.MkDirAll(maps);
	fs.Close();
	if (err != KErrAlreadyExists) User::LeaveIfError(err);
	snprintf(dir, 32, "%c:/data/oeds", (int)exe[0]);
}

static void ShowFailL(const TDesC& aMsg)
{
	CAknInformationNote* note = new (ELeave) CAknInformationNote;
	note->ExecuteLD(aMsg);
}

void COeAppUi::HideFurniture()
{
	CEikStatusPane* sp = StatusPane();
	if (sp)
		sp->MakeVisible(EFalse);
	CEikButtonGroupContainer* cba = Cba();
	if (cba)
		cba->MakeVisible(EFalse);
}

void COeAppUi::ConstructL()
{
	BootStep(_L8("Avkon\r\n"));
	BaseConstructL(CAknAppUi::EAknEnableSkin | CAknAppUi::EAppOrientationAutomatic | ENoAppResourceFile);
	BootStep(_L8("Window\r\n"));
	HideFurniture();
	iContainer = COeContainer::NewL(ApplicationRect());
	AddToStackL(iContainer);
	const TSize screen = iContainer->Size();
	char dir[32];
	BootStep(_L8("Data directory\r\n"));
	DataDirectoryL(dir);
	Plat_setDataDir(dir);
	if (freopen(Plat_dataPath("oeds.log"), "a", stderr)) {
		setvbuf(stderr, NULL, _IONBF, 0);
		fprintf(stderr, "\nOEDS 1.0.2 start %dx%d\n", screen.iWidth, screen.iHeight);
	}

	BootStep(_L8("Reading ROM, BAR, MOD and language\r\n"));
	if (Brew_init(dir, screen.iWidth, screen.iHeight) != 0) {
		BootStep(_L8("Game data error, see oeds.log\r\n"));
		ShowFailL(_L("Cannot read Orcs & Elves DS game data."));
		Exit();
		return;
	}
	Plat_init(screen.iWidth, screen.iHeight, "Orcs & Elves DS");
	BootStep(_L8("Audio\r\n"));
	Audio_init();
	BootStep(_L8("App_create\r\n"));
	gApp = App_create(screen.iWidth, screen.iHeight);
	if (!gApp) {
		BootStep(_L8("App_create failed, see oeds.log\r\n"));
		ShowFailL(_L("Orcs & Elves DS startup failed."));
		Exit();
		return;
	}
	BootStep(_L8("EVT_APP_START\r\n"));
	App_handleEvent(gApp, EVT_APP_START, 0, 0);
	iTicker = CPeriodic::NewL(CActive::EPriorityStandard);
	iTicker->Start(15000, 15000, TCallBack(&COeAppUi::TickCb, this));
}

void COeAppUi::HandleResourceChangeL(TInt aType)
{
	CAknAppUi::HandleResourceChangeL(aType);
	if (aType == KEikDynamicLayoutVariantSwitch && iContainer) {
		HideFurniture();
		iContainer->ResizeL(ApplicationRect());
		gHeldKey = 0;
	}
}

COeAppUi::~COeAppUi()
{
	if (iTicker) {
		iTicker->Cancel();
		delete iTicker;
	}
	if (gApp) {
		App_handleEvent(gApp, EVT_APP_STOP, 0, 0);
		App_destroy(gApp);
		gApp = 0;
	}
	Plat_shutdown();
	Brew_shutdown();
	CloseSTDLIB();
	if (iContainer) {
		RemoveFromStack(iContainer);
		delete iContainer;
	}
}

void COeAppUi::HandleCommandL(TInt aCommand)
{
	if (aCommand == EEikCmdExit || aCommand == EAknSoftkeyExit)
		Exit();
}

void COeAppUi::HandleForegroundEventL(TBool aForeground)
{
	CAknAppUi::HandleForegroundEventL(aForeground);
	if (aForeground) {
		HideFurniture();
		if (iContainer) iContainer->ResizeL(ApplicationRect());
	}
	int suspended = aForeground ? 0 : 1;
	OeS60_SetMinimized(suspended);
	if (gApp) {
		gHeldKey = 0;
		App_handleEvent(gApp, suspended ? EVT_APP_SUSPEND : EVT_APP_RESUME, 0, 0);
		Audio_pauseAll(suspended);
	}
}

TInt COeAppUi::TickCb(TAny* aSelf)
{
	static_cast<COeAppUi*>(aSelf)->Tick();
	return KErrNone;
}

void COeAppUi::Tick()
{
	if (!gApp || Plat_isMinimized()) return;
	/* Some sliders update ApplicationRect after the Avkon notification. */
	const TRect rect = ApplicationRect();
	if (rect.Size() != iContainer->Size()) {
		TRAP_IGNORE(iContainer->ResizeL(rect));
	}
	PlatKeyEvent ev[16];
	int n = 0;
	if (!Plat_pollEvents(ev, 16, &n)) {
		Exit();
		return;
	}
	for (int i = 0; i < n; ++i) {
		if (ev[i].repeat)
			continue;
		if (ev[i].down) {
			App_handleEvent(gApp, EVT_KEY, ev[i].avk, 0);
			gHeldKey = ev[i].avk;
			gNextRepeat = Plat_uptimeMs() + KRepeatStart;
		} else if (ev[i].avk == gHeldKey) {
			gHeldKey = 0;
		}
	}
	if (gHeldKey && (TInt32)(Plat_uptimeMs() - gNextRepeat) >= 0) {
		App_handleEvent(gApp, EVT_KEY, gHeldKey, KKbAutorepeat);
		gNextRepeat += KRepeatRate;
	}
	App_tick(gApp);
	Brew_flushDisplay();
	if (Brew_quitRequested()) {
		Exit();
		return;
	}
	if (!DsGpu_direct()) iContainer->DrawNow();
	if (bootOpen) {
		BootStep(_L8("First frame OK\r\n"));
		EndBootLog();
	}
}

/* Joystick, softkeys and keypad of an S60 3rd phone (N80), translated to the
 * BREW codes the engine already understands (same mapping as the desktop port). */
TKeyResponse COeAppUi::HandleKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
{
	if (aType != EEventKeyDown && aType != EEventKeyUp && aType != EEventKey)
		return EKeyWasNotConsumed;
	/* EEventKey is the character event; the down/up pair is enough and
	 * consuming both would double every press. */
	if (aType == EEventKey)
		return EKeyWasConsumed;

	int avk = 0;
	switch (aKeyEvent.iScanCode) {
	case EStdKeyUpArrow:    avk = AVK_UP; break;
	case EStdKeyDownArrow:  avk = AVK_DOWN; break;
	case EStdKeyLeftArrow:  avk = AVK_LEFT; break;
	case EStdKeyRightArrow: avk = AVK_RIGHT; break;
	case EStdKeyDevice3:    avk = AVK_SELECT; break; /* joystick press */
	case EStdKeyDevice0:    avk = AVK_SOFT1; break;  /* left softkey: menu */
	case EStdKeyDevice1:    avk = AVK_SOFT2; break;
	case EStdKeyNkpAsterisk:
	case EStdKeyIncVolume:  avk = AVK_STAR; break;
	case EStdKeyHash:
	case EStdKeyDecVolume:  avk = AVK_POUND; break;
	case EStdKeyBackspace:  avk = AVK_CLR; break;
	case EStdKeyYes:        avk = AVK_SEND; break;
	case EStdKeyNo:
		OeS60_RequestQuit();
		avk = AVK_END;
		break;
	case EStdKeyNkp0: case '0': avk = AVK_0; break;
	case EStdKeyNkp1: case '1': avk = AVK_1; break;
	case EStdKeyNkp2: case '2': avk = AVK_2; break;
	case EStdKeyNkp3: case '3': avk = AVK_3; break;
	case EStdKeyNkp4: case '4': avk = AVK_4; break;
	case EStdKeyNkp5: case '5': avk = AVK_5; break;
	case EStdKeyNkp6: case '6': avk = AVK_6; break;
	case EStdKeyNkp7: case '7': avk = AVK_7; break;
	case EStdKeyNkp8: case '8': avk = AVK_8; break;
	case EStdKeyNkp9: case '9': avk = AVK_9; break;
	default:
		return EKeyWasNotConsumed;
	}
	OeS60_PushKey(avk, aType == EEventKeyDown ? 1 : 0);
	return EKeyWasConsumed;
}

COeContainer* COeContainer::NewL(const TRect& aRect)
{
	COeContainer* self = new (ELeave) COeContainer;
	CleanupStack::PushL(self);
	self->ConstructL(aRect);
	CleanupStack::Pop(self);
	return self;
}

void COeContainer::ConstructL(const TRect& aRect)
{
	CreateWindowL();
	ResizeL(aRect);
	ActivateL();
}

void COeContainer::ResizeL(const TRect& aRect)
{
	TSize size = aRect.Size();
	if (iBitmap && iBitmap->SizeInPixels() == size) {
		SetRect(aRect);
		return;
	}
	if (size.iWidth < 128 || size.iHeight < 128) User::Leave(KErrArgument);
	CFbsBitmap* next = new (ELeave) CFbsBitmap;
	CleanupStack::PushL(next);
	User::LeaveIfError(next->Create(size, EColor64K));
	if (gApp && !App_resize(gApp, size.iWidth, size.iHeight))
		User::Leave(KErrNoMemory);
	CleanupStack::Pop(next);
	OeS60_SetPresentTarget(next);
	delete iBitmap;
	iBitmap = next;
	SetRect(aRect);
	TDisplayMode mode = Window().DisplayMode();
	DsGpu_setWindow(&Window(), mode == EColor64K ? 16 : mode == EColor16M ? 24 : 32);
}

COeContainer::~COeContainer()
{
	OeS60_SetPresentTarget(0);
	delete iBitmap;
}

void COeContainer::Draw(const TRect& /*aRect*/) const
{
	if (!iBitmap || DsGpu_direct())
		return;
	CWindowGc& gc = SystemGc();
	gc.BitBlt(Rect().iTl, iBitmap);
}
