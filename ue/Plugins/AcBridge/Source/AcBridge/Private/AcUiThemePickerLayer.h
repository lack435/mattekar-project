#pragma once

#include "AcPreWorldModel.h"
#include "AcUiTheme.h"
#include "Components/SlateWrapperTypes.h"
#include "Styling/SlateTypes.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcUiThemePickerLayer.generated.h"

class UAcUiButton;
class UAcUiListRow;
class UBorder;
class UOverlay;
class UProgressBar;
class UTextBlock;
class UUserWidget;
class UVerticalBox;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;
struct FAcUiResolvedTheme;
struct FKeyEvent;

/** #7636: the theme picker's pure rules: when character select offers it by itself. */
namespace AcUiThemePicker
{
	inline constexpr int32 StyleCount = 3;

	struct FGate
	{
		EAcPreWorldPresentationMode Mode = EAcPreWorldPresentationMode::Disconnected;
		/** The roster is settled: not a waiting state and not stale. */
		bool bRosterReady = false;
		bool bChosen = false;
		/** The settings draft equals the committed values, nothing is pending, the System Menu is closed. */
		bool bSettingsIdle = false;
		/** Not the editor, not an unattended run. */
		bool bAutoOpenAllowed = false;
		/** The keybind prompt has been answered and is not open: the first-run prompts come one after the other. */
		bool bKeybindPromptDone = false;
	};

	/** Whether character select should open the picker by itself now. */
	bool ShouldOffer(const FGate& Gate);

	/** The world's one-time line about themes: what it reads from, and whether it is due now. */
	struct FHintGate
	{
		bool bInWorld = false;
		bool bShown = false;
		/** The theme in effect is the shipped look: a player who picked another has found the setting. */
		bool bDefaultTheme = false;
		/** The settings draft equals the committed values (the line's flag saves with the settings). */
		bool bSettingsIdle = false;
		/** Not the editor, not an unattended run. */
		bool bAutoOpenAllowed = false;
	};

	bool ShouldShowHint(const FHintGate& Gate);

	/** The theme's name as the player reads it. */
	FText DisplayName(EAcUiStyle Style);
}

/** What a host makes of the theme picker: its widget names, its second button, and what a choice does. */
struct FAcUiThemePickerHost
{
	/** Every widget's name starts with this ("PreWorldTheme": PreWorldThemeUse, PreWorldThemeCard1, ...). */
	FString NamePrefix;
	/** The second button: Skip at character select, Cancel in Settings; its name is the prefix and DeclineName. */
	FText DeclineLabel;
	FString DeclineName;
	/** Show Style on screen now (picking a card, and the theme the picker opened on when it is declined). */
	TFunction<void(EAcUiStyle Style)> Preview;
	/** Use this theme (true) or the second button (false), at Style; true when it was taken (Describe's saved). */
	TFunction<bool(bool bContinue, EAcUiStyle Style)> Answer;
	/** After the layer closed and the host's frame is back: give the keyboard back. */
	TFunction<void()> OnClosed;
};

/**
 * #7636: the interface theme picker. A card per theme (its name, a line on what it is, a strip of its colours) beside
 * a live preview built from the real kit: a Character window with a buffed and a drained stat, a Magic window, and
 * the three vital bars. Picking a card shows that theme at once (the host's Preview), so the whole screen and the
 * preview take it; Use this theme keeps it, the second button and Escape go back to the theme it opened on. Built as
 * a layer into its host's own widget tree, like the brightness calibration: character select hosts it for the first
 * run, Settings > Interface on demand. Keyboard: the arrows and Tab move between the cards and the buttons, and a
 * card takes the theme when it takes the focus.
 */
UCLASS()
class UAcUiThemePickerLayer final : public UObject
{
	GENERATED_BODY()

public:
	/** Build the layer into Stack, after Frame (which it hides while open). Once. */
	void Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame, FAcUiThemePickerHost InHost);
	bool IsOpen() const { return bOpen; }
	/** Show the layer on Current, the host's frame hidden; Current's card holds the keyboard. */
	void Open(EAcUiStyle Current);
	/** Pick a theme: its card shows as chosen and the host previews it. False while closed. */
	bool Select(EAcUiStyle Style);
	EAcUiStyle GetSelected() const { return Selected; }
	/** Use this theme (true) or the second button (false): answer, then close. */
	bool Answer(bool bContinue);
	/** The keys while open: Up, Down, Left, Right and Tab move between the cards and buttons. True when handled. */
	bool HandleKey(const FKeyEvent& KeyEvent);
	/** The focused control's name, or empty. */
	FString GetFocusedControlName() const;
	/** While open and none of its controls holds the keyboard, give it to the chosen card. True when open. */
	bool RestoreFocus();
	/** open=%d selected=mattekar|colorful|classic answer=none|use|decline saved=%d */
	FString Describe() const;

private:
	void BuildCards(UWidgetTree& Tree, UVerticalBox& Column);
	UWidget* BuildPreview(UWidgetTree& Tree);
	void HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	void Close();
	void Focus(UWidget* Widget) const;
	/** The plate, the cards' roles and swatches, and the preview's tones, from the theme in effect. */
	void Paint();
	TArray<UAcUiButton*> FocusOrder() const;
	FName MakeName(const TCHAR* Suffix) const;

	TWeakObjectPtr<UUserWidget> Owner;
	FAcUiThemePickerHost Host;
	UPROPERTY(Transient) TObjectPtr<UWidget> Layer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiButton>> CardButtons;
	/** Each card's colour strip, StyleCount rows of SwatchTokens' length. */
	UPROPERTY(Transient) TArray<TObjectPtr<UBorder>> Swatches;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> UseButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DeclineButton = nullptr;
	/** The preview's sample rows: the Character window's (a buffed and a drained stat) and the Magic window's. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> StatRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UProgressBar>> VitalBars;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> VitalLabels;
	/** Each theme's resolved colours, for its card's swatches (loaded once, at Build). */
	TArray<TSharedPtr<const FAcUiResolvedTheme>> StyleThemes;
	TMap<UProgressBar*, FProgressBarStyle> StockMeterStyles;
	/** The host frame's visibility before the layer hid it, given back on close. */
	ESlateVisibility FrameVisibility = ESlateVisibility::Visible;
	EAcUiStyle Selected = EAcUiStyle::Mattekar;
	/** The theme the picker opened on, which declining shows again. */
	EAcUiStyle Initial = EAcUiStyle::Mattekar;
	bool bOpen = false;
	bool bAnswered = false;
	bool bLastContinue = false;
	bool bLastSaved = false;
};
