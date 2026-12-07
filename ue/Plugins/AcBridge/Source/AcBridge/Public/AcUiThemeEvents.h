#pragma once

#include "CoreMinimal.h"
#include "Subsystems/EngineSubsystem.h"

#include "AcUiThemeEvents.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcUiThemeChanged);

/**
 * ADR 0046 P3: tells mod panels the look changed, so a panel that painted from the theme at
 * construction can re-read its colours and fonts (Blueprint: Get Engine Subsystem, then bind
 * OnThemeChanged). It fires after every repaint: a theme applied or reloaded (an overlay, a
 * theme.json edit, `ac.Ui.PanelOpacity`), and a High Contrast or Text Scale change.
 */
UCLASS()
class ACBRIDGE_API UAcUiThemeEvents : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	/** The theme, High Contrast or Text Scale changed and every registered widget has repainted. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Theme")
	FAcUiThemeChanged OnThemeChanged;

	/** OnThemeChanged for C++ listeners: it fires with it, under the same rules. */
	FSimpleMulticastDelegate& OnThemeChangedNative() { return ThemeChangedNative; }

	/** How many times the look has changed (a change counter, for polling and tests). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Theme")
	int32 GetChangeCount() const { return ChangeCount; }

	/** The engine's instance, or null before the engine is up. */
	static UAcUiThemeEvents* Get();

	/**
	 * Fire OnThemeChanged (AcTextStyle::RefreshPresentation, after the repaint). A change a listener
	 * makes while it is being told (a reload) is not called back into it: it folds into one more
	 * broadcast after this one, and no more, so a listener that reloads on every change cannot loop.
	 */
	void NotifyThemeChanged();

private:
	FSimpleMulticastDelegate ThemeChangedNative;
	int32 ChangeCount = 0;
	bool bBroadcasting = false;
	bool bChangedDuringBroadcast = false;
};
