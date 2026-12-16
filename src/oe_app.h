#ifndef OE_APP_H
#define OE_APP_H

#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>
#include <coecntrl.h>

static const TUid KUidOeApp = { 0xE0D5E003 };
_LIT(KOeExeName, "oe");
_LIT(KOeCaption, "Orcs & Elves");

class COeAppUi;

/* Native RGB565 blit target for the current full-screen rectangle. */
class COeContainer : public CCoeControl
{
public:
	static COeContainer* NewL(const TRect& aRect);
	~COeContainer();
	void Draw(const TRect& aRect) const;
	void ResizeL(const TRect& aRect);
private:
	void ConstructL(const TRect& aRect);
	CFbsBitmap* iBitmap;
};

class COeDocument : public CAknDocument
{
public:
	static COeDocument* NewL(CEikApplication& aApp);
	CEikAppUi* CreateAppUiL();
private:
	COeDocument(CEikApplication& aApp);
};

class COeApplication : public CAknApplication
{
public:
	TUid AppDllUid() const { return KUidOeApp; }
protected:
	CApaDocument* CreateDocumentL();
	void PreDocConstructL();
};

class COeAppUi : public CAknAppUi
{
public:
	void ConstructL();
	~COeAppUi();
	void HandleCommandL(TInt aCommand);
	void HandleResourceChangeL(TInt aType);
	void HandleForegroundEventL(TBool aForeground);
	TKeyResponse HandleKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
	COeContainer* Container() { return iContainer; }
private:
	void HideFurniture();
	static TInt TickCb(TAny* aSelf);
	void Tick();
	COeContainer* iContainer;
	CPeriodic* iTicker;
};

#endif
