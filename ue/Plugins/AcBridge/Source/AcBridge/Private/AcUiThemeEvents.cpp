#include "AcUiThemeEvents.h"

#include "Engine/Engine.h"
#include "Misc/ScopeExit.h"

UAcUiThemeEvents* UAcUiThemeEvents::Get()
{
	return GEngine != nullptr ? GEngine->GetEngineSubsystem<UAcUiThemeEvents>() : nullptr;
}

void UAcUiThemeEvents::NotifyThemeChanged()
{
	++ChangeCount;
	if (bBroadcasting)
	{
		// A listener changed the look again while being told: fold it into the follow-up below.
		bChangedDuringBroadcast = true;
		return;
	}
	bBroadcasting = true;
	ON_SCOPE_EXIT
	{
		bBroadcasting = false;
		bChangedDuringBroadcast = false;
	};
	bChangedDuringBroadcast = false;
	OnThemeChanged.Broadcast();
	ThemeChangedNative.Broadcast();
	if (bChangedDuringBroadcast)
	{
		// One more, so listeners told before that change see it; a change made during this one is
		// folded in and not broadcast again.
		bChangedDuringBroadcast = false;
		OnThemeChanged.Broadcast();
		ThemeChangedNative.Broadcast();
	}
}
