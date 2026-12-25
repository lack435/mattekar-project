#pragma once

#include "CoreMinimal.h"
#include "AcInputActionCatalog.h"
#include "Kit/AcUiButton.h"
#include "AcSettingsBindingButton.generated.h"

class UAcSettingsWidget;
class UAcUiButtonPrompt;

/**
 * One typed binding slot: a kit word button (#2397) built shell-focusable by Settings. The button never owns
 * persistence or conflict policy.
 */
UCLASS()
class ACBRIDGE_API UAcSettingsBindingButton final : public UAcUiButton
{
	GENERATED_BODY()

public:
	void Configure(UAcSettingsWidget* InOwner, FName InActionId,
		EAcInputBindingDevice InDevice, EAcInputBindingSlot InSlot);
	FName GetActionId() const { return ActionId; }
	EAcInputBindingDevice GetDevice() const { return Device; }
	EAcInputBindingSlot GetBindingSlot() const { return BindingSlot; }
	/** #9506: a pad button's picture over the button, in place of its words; null for a button of words. */
	void SetPicture(UAcUiButtonPrompt* InPicture) { Picture = InPicture; }
	UAcUiButtonPrompt* GetPicture() const { return Picture; }
	/**
	 * #2511: record the binding the button's words were made from; false when they were made from the same one
	 * already (the label and accessible label need not be made again).
	 */
	bool SetShownBinding(bool bBound, const FString& Chord, bool bChanged, bool bChangedMarkersSuppressed);
	/** The shown control's full name ("Middle Mouse Button"); empty when unbound. */
	const FString& GetShownChord() const { return ShownChord; }

private:
	UFUNCTION() void HandleBindingClicked();
	UPROPERTY(Transient) TObjectPtr<UAcSettingsWidget> Owner;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> Picture = nullptr;
	FName ActionId;
	EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot BindingSlot = EAcInputBindingSlot::Primary;
	/** What the words were last made from (SetShownBinding); none before the first. */
	bool bHasShownBinding = false;
	bool bShownBound = false;
	FString ShownChord;
	bool bShownChanged = false;
	bool bShownChangedMarkersSuppressed = false;
};
