#pragma once

#include "AcBrightnessCalibration.h"
#include "Components/SlateWrapperTypes.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcBrightnessCalibrationLayer.generated.h"

class UAcUiButton;
class UBorder;
class UImage;
class UOverlay;
class UAcUiSlider;
class UUserWidget;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;
struct FKeyEvent;

/** How the calibration was last answered, for the tooling's status. */
enum class EAcBrightnessCalibrationAnswer : uint8
{
	None,
	Continue,
	Skip,
};

/** What a host makes of the calibration: its widget names, its second button, and what an answer does. */
struct FAcBrightnessCalibrationHost
{
	/** Every widget's name starts with this ("PreWorldCalibration": PreWorldCalibrationContinue, ...). */
	FString NamePrefix;
	/** The second button: Skip at character select, Cancel in Settings; its name is the prefix and DeclineName. */
	FText DeclineLabel;
	FString DeclineName;
	/** The second button's tooltip; empty: none. */
	FText DeclineTooltip;
	/** Continue (true) or the second button (false) at Value; true when it was taken (Describe's saved). */
	TFunction<bool(bool bContinue, float BrightnessEV)> Answer;
	/** After the layer closed and the host's frame is back: give the keyboard back. */
	TFunction<void()> OnClosed;
};

/**
 * The brightness calibration (#1961 part 2, #2440): six emblem symbols on pure black, a Brightness slider, and
 * Continue or a second button, built as a layer into its host's own widget tree (so its audio, conformance, text
 * check and focus reporting see it). Character select hosts it for the first run (answers save through the
 * settings subsystem); Settings hosts it on demand (Continue sets the Brightness row's draft). It keeps its own EV
 * and changes nothing until answered, through the host.
 */
UCLASS()
class UAcBrightnessCalibrationLayer final : public UObject
{
	GENERATED_BODY()

public:
	/** Build the layer into Stack, after Frame (which it hides while open). Once. */
	void Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame, FAcBrightnessCalibrationHost InHost);
	bool IsOpen() const { return bOpen; }
	/** Show the layer from BrightnessEV, the host's frame hidden, focus on Continue. */
	void Open(float BrightnessEV);
	float GetValue() const { return Value; }
	/** Move the brightness (clamped to the Brightness range); repaints the symbols. */
	void SetValue(float BrightnessEV);
	/** Press Continue (true) or the second button (false): answer, then close. */
	void Answer(bool bContinue);
	/** The keys while open: Left/Right step, Up/Down/Tab move between the buttons. True when handled. */
	bool HandleKey(const FKeyEvent& KeyEvent);
	/** Repaint when the tuning changed under an open calibration (a cvar set live). */
	void Tick();
	/** The focused control's name, or empty. */
	FString GetFocusedControlName() const;
	/** While open and none of its controls holds the keyboard, give it to Continue. True when open. */
	bool RestoreFocus();
	/** open=%d ev=%.2f calibrated=0|1 (-1 without live settings) answer=none|continue|skip saved=%d levels=a,b,c,d,e,f */
	FString Describe() const;
	/** The linear grey each symbol paints now. */
	const TArray<float>& GetLevels() const { return Levels; }

private:
	void HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	UFUNCTION()
	void HandleSliderChanged(float NewValue);
	void Close();
	void Focus(UWidget* Widget) const;
	void Repaint(bool bForce);
	void Paint();
	void RefreshAccessibleText();
	FName MakeName(const TCHAR* Suffix) const;

	TWeakObjectPtr<UUserWidget> Owner;
	FAcBrightnessCalibrationHost Host;
	UPROPERTY(Transient) TObjectPtr<UWidget> Layer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> Slider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ContinueButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DeclineButton = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UImage>> Symbols;
	TArray<float> Levels;
	float Value = 0.0f;
	/** The host frame's visibility before the layer hid it, given back on close. */
	ESlateVisibility FrameVisibility = ESlateVisibility::Visible;
	bool bOpen = false;
	bool bLastSaved = false;
	EAcBrightnessCalibrationAnswer LastAnswer = EAcBrightnessCalibrationAnswer::None;
};
