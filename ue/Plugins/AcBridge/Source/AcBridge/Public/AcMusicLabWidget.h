#pragma once

#include "AcHudPanel.h"
#include "AcMusicLabState.h"
#include "AcMusicLabWidget.generated.h"

class UAcMusicDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiDropdown;
class UAcUiStepper;
class UAcUiWindowFrame;
class UTextBlock;
class UVerticalBox;
struct FAcUiPayload;

UCLASS()
class ACBRIDGE_API UAcMusicLabWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcMusicLabWidget(const FObjectInitializer& ObjectInitializer);
	void BindDomain(UAcMusicDomain& InDomain);
	void ShowState(const FAcMusicLabState& InState);
	void SetLabOpen(bool bOpen);
	bool IsLabOpen() const { return bLabOpen; }
	// Synthetic gallery presentation only; never sends controls or starts a recording.
	bool ShowGalleryPose(FName Pose);
	void NativeConstruct() override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	void BuildBody(UVerticalBox& Body);
	void Refresh();
	void ApplyControls();
	void HandleCheck(UAcUiCheckBox& Check, bool bChecked, const FAcUiPayload& Payload);
	void HandleChoice(UAcUiDropdown& Dropdown, FName Key);
	void HandleMelody(UAcUiStepper& Stepper, int32 Value);
	void HandleRestore(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleRecord(UAcUiButton& Button, const FAcUiPayload& Payload);

	TWeakObjectPtr<UAcMusicDomain> Domain;
	FAcMusicLabState State{};
	FAcMusicLabState GalleryState{};
	bool bGalleryPose = false;
	bool bLabOpen = false;
	int32 LastShownMelody = INDEX_NONE;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> Chrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NowPlaying = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Phrase = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Layers = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Volume = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> Enabled = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> Preview = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> Biome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> Danger = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> Creature = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> Instrument = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> Melody = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Restore = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Record = nullptr;
};
