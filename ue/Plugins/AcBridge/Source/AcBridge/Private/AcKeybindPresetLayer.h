#pragma once

#include "AcKeybindPresetPrompt.h"
#include "Components/SlateWrapperTypes.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcKeybindPresetLayer.generated.h"

class UAcUiButton;
class UBorder;
class UOverlay;
class UTextBlock;
class UUserWidget;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;
struct FKeyEvent;

/** What character select makes of the keybind prompt: what an answer does, and what happens once it closes. */
struct FAcKeybindPresetHost
{
	/** Every widget's name starts with this ("PreWorldKeybinds": PreWorldKeybindsModern, ...). */
	FString NamePrefix;
	/** The answer; true when it was saved (Describe's saved). */
	TFunction<bool(AcKeybindPresetPrompt::EAnswer Answer)> Answer;
	/** After the layer closed and the host's frame is back: give the keyboard back. */
	TFunction<void()> OnClosed;
};

/**
 * The first-run keybind prompt (#3699): Modern or Classic, each described in a line, Import from the player's retail
 * keymap when there is one (#3700), and Keep current for an account whose bindings are its own, built as a layer into character select's widget tree after the
 * brightness calibration (UAcBrightnessCalibrationLayer). It changes nothing until answered, through the host.
 */
UCLASS()
class UAcKeybindPresetLayer final : public UObject
{
	GENERATED_BODY()

public:
	/** Build the layer into Stack, after Frame (which it hides while open). Once. */
	void Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame, FAcKeybindPresetHost InHost);
	bool IsOpen() const { return bOpen; }
	/**
	 * Show the layer, the host's frame hidden. bCustomized offers Keep; a keymap file name offers Import from it
	 * (#3700). The default answer holds the keyboard.
	 */
	void Open(bool bCustomized, const FString& ImportFileName);
	/** Press an answer's button (Keep only while it is offered): answer, then close. */
	bool Answer(AcKeybindPresetPrompt::EAnswer Answer);
	/** Escape: the default answer. */
	void AnswerDefault();
	/** The keys while open: Up, Down, Left, Right and Tab move between the buttons. True when handled. */
	bool HandleKey(const FKeyEvent& KeyEvent);
	/** The focused control's name, or empty. */
	FString GetFocusedControlName() const;
	/** While open and none of its controls holds the keyboard, give it to the default answer. True when open. */
	bool RestoreFocus();
	/** open=%d customized=%d import=%d chosen=0|1 (-1 without live settings) preset=modern|classic|-1 answer=none|modern|classic|keep|import saved=%d */
	FString Describe() const;

private:
	void HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	void Close();
	void Focus(UWidget* Widget) const;
	void Paint();
	UAcUiButton* ButtonFor(AcKeybindPresetPrompt::EAnswer Answer) const;
	/** The buttons shown now, in order. */
	TArray<UAcUiButton*> ShownButtons() const;
	FName MakeName(const TCHAR* Suffix) const;

	TWeakObjectPtr<UUserWidget> Owner;
	FAcKeybindPresetHost Host;
	UPROPERTY(Transient) TObjectPtr<UWidget> Layer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ModernButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClassicButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> KeepButton = nullptr;
	/** Keep's row (its button and its line), shown only for customized bindings. */
	UPROPERTY(Transient) TObjectPtr<UWidget> KeepRow = nullptr;
	/** #3700: Import's row, shown only when the player has a retail keymap; its line names the file. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ImportButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> ImportRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ImportLine = nullptr;
	/** The host frame's visibility before the layer hid it, given back on close. */
	ESlateVisibility FrameVisibility = ESlateVisibility::Visible;
	bool bOpen = false;
	bool bCustomized = false;
	bool bImportOffered = false;
	bool bAnswered = false;
	bool bLastSaved = false;
	AcKeybindPresetPrompt::EAnswer LastAnswer = AcKeybindPresetPrompt::EAnswer::Modern;
};
