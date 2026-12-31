#include "AcFullScreenKey.h"

#include "AcInputActionCatalog.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

static bool IsEnter(const FKey& Key)
{
	return Key == EKeys::Enter || Key == AcInputKeys::NumPadEnter;
}

FAcFullScreenKey::FAcFullScreenKey(TFunction<bool()> InSend)
	: Send(MoveTemp(InSend))
{
}

bool FAcFullScreenKey::HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event)
{
	if (!IsEnter(Event.GetKey()))
	{
		return false;
	}
	if (!Event.IsRepeat())
	{
		// AltGr is Ctrl+Alt.
		bOwned = Event.IsAltDown() && !Event.IsControlDown() && Send();
	}
	return bOwned;
}

bool FAcFullScreenKey::HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event)
{
	if (!bOwned || !IsEnter(Event.GetKey()))
	{
		return false;
	}
	bOwned = false;
	return true;
}
