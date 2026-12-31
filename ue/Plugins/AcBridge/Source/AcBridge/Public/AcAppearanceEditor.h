#pragma once

#include "AcPreWorldCreationField.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Math/Color.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "AcAppearanceEditor.generated.h"

class FAcPreWorldArtAppearance;
class UAcUiButton;
class UAcUiSlider;
class UAcUiStepper;
class UHorizontalBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;
struct AcPreWorldCreationProposal;
struct FAcPreWorldCreationCatalogState;
struct FAcUiPayload;

/**
 * One choice row: its label, the value the client echoed, what it steps, and which of its arrows have anywhere to
 * go (an arrow is never disabled for a proposal in flight: the draft takes the next click).
 */
struct FAcPreWorldCreationChoiceRow
{
	FString Label;
	FString Value;
	EAcPreWorldCreationField Field = EAcPreWorldCreationField::Heritage;
	int32 Index = 0;
	bool bCanDecrease = false;
	bool bCanIncrease = false;
	/** The first row of a group (a garment and its colours): it stands a little apart from the row before it. */
	bool bStartsGroup = false;
	/**
	 * A number (an attribute, #8259) rather than a choice: NumericValue in NumericMinimum..NumericMaximum (what the
	 * credits allow), shown on a slider over SliderMinimum..SliderMaximum beside a Numeric stepper the player may
	 * type into or hold an arrow on, instead of the choice's Value.
	 */
	bool bNumeric = false;
	int32 NumericValue = 0;
	int32 NumericMinimum = 0;
	int32 NumericMaximum = 0;
	int32 SliderMinimum = 0;
	int32 SliderMaximum = 0;
	/** What the row's tooltip says under its label (an attribute's description, #10473), for the pointer and for focus; empty for none. */
	FString Help;
};

/**
 * One appearance row's swatches (#2156): a choice's colours at the current shade, or a shade field's stops, each
 * with what a click picks (the choice's value, or the stop's index), and which is chosen now.
 */
struct FAcPreWorldAppearancePicker
{
	TArray<FColor> Colors;
	TArray<int32> Values;
	int32 Selected = INDEX_NONE;
	bool bShadeStops = false;
};

/**
 * A choice row's arrow asked to move Field (Index: the attribute or skill) by Direction (-1, +1); a number row
 * (bNumeric) by how far its value moved (an arrow's 1, a typed value's or a slider drag's difference).
 */
DECLARE_DELEGATE_ThreeParams(FAcAppearanceEditorStepDelegate, EAcPreWorldCreationField, int32, int32);
/** A choice's swatch was clicked: pick Value for Field. */
DECLARE_DELEGATE_TwoParams(FAcAppearanceEditorChooseDelegate, EAcPreWorldCreationField, int32);
/** A shade stop was clicked: set Field to the stop's shade (its centre, AcPreWorldCreationAppearance::StopShade). */
DECLARE_DELEGATE_TwoParams(FAcAppearanceEditorShadeDelegate, EAcPreWorldCreationField, float);
/** Give the keyboard to an arrow (the host's own focus path: the player's in play). */
DECLARE_DELEGATE_OneParam(FAcAppearanceEditorFocusDelegate, UWidget&);

/**
 * The character's appearance editor (#2903): a column of choice rows (a label and a kit choice stepper, named
 * Creation<Field>Row / Creation<Field>Label / Creation<Field>) with a row of colour swatches under each colour row
 * and a strip of shade stops under each shade row (Creation<Field>Swatches / Creation<Field>Stops, #2156). On the
 * shell the steppers are shell-focusable; in a window they take no keyboard. The swatches are mouse-only. It builds into a vertical box its host owns, from the
 * host's widget tree, so the rows are the host's own widgets and tooling reaches them by name. Its rows and
 * swatches are pooled: a row set that does not change rebinds in place, so a click never rebuilds the control under
 * the pointer (#1928).
 *
 * It holds no authority: a step, a swatch or a stop goes to the host through its delegates, and the host's next
 * ShowRows/ShowAppearance shows what came of it. The pre-world creator routes every choice page through it (the
 * Appearance page with the swatches); a barber shows the face and hair alone (ShowAppearance).
 */
UCLASS()
class ACBRIDGE_API UAcAppearanceEditor final : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Build into Panel with WidgetTree's widgets (the host's). Call once, before anything else. In a window
	 * (bInWindow: the barber) the steppers take no keyboard (ADR 0046 section 6) and the labels are the HUD's
	 * text; on the pre-world shell they are shell-focusable at the shell's size.
	 */
	void Initialize(UWidgetTree& InWidgetTree, UVerticalBox& InPanel, bool bInWindow = false);
	/**
	 * For a narrow panel on the shell (character create over its scene, #9476): the labels take one column as wide as the
	 * widest needs, and a row with swatches is those alone, in line with its label and shell-focusable, with no arrows and
	 * no "3 of 9"; the other rows step with quiet drawn arrows. Before the first rows are shown.
	 */
	void SetCompact(bool bInCompact) { bCompact = bInCompact; }

	/**
	 * Show Rows in order, each with its arrows, and the pickers (by field) under their rows. The panel collapses
	 * with no rows. Focus remembered by RememberFocus goes back to its arrow (or its sibling once that stops at a
	 * bound).
	 */
	void ShowRows(const TArray<FAcPreWorldCreationChoiceRow>& Rows,
		const TMap<int32, FAcPreWorldAppearancePicker>& Pickers);

	/**
	 * Show Fields' rows for Proposal (AcAppearanceEditorRows::GatherRows, in the editor's own order), with the
	 * art's swatches where its colours match the catalog. CanStep says whether a step of a field in a direction
	 * would change the proposal; a shade's arrows also stop at its first and last stop.
	 */
	void ShowAppearance(const FAcPreWorldCreationCatalogState& Catalog, const AcPreWorldCreationProposal& Proposal,
		const FAcPreWorldArtAppearance* Appearance, TConstArrayView<EAcPreWorldCreationField> Fields,
		TFunctionRef<bool(EAcPreWorldCreationField Field, int32 Direction)> CanStep);

	/** Re-evaluate choice stepper column shares at the current text font and scale. */
	void RefreshChoiceRowSizing();

	/** Empty the panel of the rows (the host shows something else in it); the next ShowRows lays them out again. */
	void ClearPanel();

	/** Remember which arrow holds the keyboard now (nothing when none does), for the next ShowRows to restore. */
	void RememberFocus();
	/** Give up the remembered focus (another control took the keyboard, or the host changed page). */
	void ForgetFocus();

	/** The shown choice stepper whose arrow holds the keyboard, and which arrow (-1, +1; 0: the pad is on its row); null when none. */
	UAcUiStepper* FindFocusedStepper(int32& OutDirection) const;
	/**
	 * Show Value again on a number row (its stepper and slider) and measure its next change from it: the host
	 * found nothing to spend, so what was typed or dragged goes back.
	 */
	void ShowNumber(EAcPreWorldCreationField Field, int32 Index, int32 Value);
	/** Pass on where the player's drag left a slider. The host calls it once a frame: a mouse moves many times in one (#10297). */
	void ApplyHeldSlider();
	/** The shown row with a tooltip whose control the keyboard or the pad came to (never by a click); null when none. */
	UWidget* FindFocusedHelp() const;
	/** The shown steppers, top to bottom. */
	TArray<UAcUiStepper*> GetShownSteppers() const;
	/** The shown swatches, top to bottom, where they are how the keyboard chooses (SetCompact); else none. */
	TArray<UAcUiButton*> GetShownSwatches() const;
	/** The chosen swatch of the shown row Swatch is in: where the keyboard enters the row. Null when it is no swatch. */
	UAcUiButton* FindChosenSwatch(const UWidget& Swatch) const;
	/** The swatch Direction places along the row from Swatch; null past an end, or where Swatch is none of this editor's. */
	UAcUiButton* FindSwatchBeside(const UWidget& Swatch, int32 Direction) const;
	/** Pick a shown swatch, as a click on it does. */
	void PickSwatch(UAcUiButton& Swatch);
	/** The shown rows, top to bottom, each one stop for a gamepad (SetCompact); else none. */
	TArray<class UAcPadRow*> GetShownPadRows() const;
	/** The row the pad is on; null when it is on none of this editor's. */
	UAcPadRow* FindFocusedPadRow() const;
	/** The row Control is in; null when it is in none of this editor's. */
	UAcPadRow* FindPadRow(const UWidget& Control) const;
	/** Where the keyboard goes on in Row once the pad is put down: its chosen swatch, or an arrow that is on. */
	UWidget* FindPadRowControl(const UAcPadRow& Row) const;
	/** Moves the choice along the swatches of the row the pad is on, to its ends; false where that row has none. */
	bool StepFocusedSwatches(int32 Direction);
	/** How many rows and pickers the panel holds now. */
	int32 GetLaidOutCount() const { return LaidOutKeys.Num(); }

	FAcAppearanceEditorStepDelegate& OnStepRequested() { return StepRequested; }
	FAcAppearanceEditorChooseDelegate& OnChooseRequested() { return ChooseRequested; }
	FAcAppearanceEditorShadeDelegate& OnShadeRequested() { return ShadeRequested; }
	FAcAppearanceEditorFocusDelegate& OnFocusRequested() { return FocusRequested; }

private:
	/** The pooled row for Row's field (built on first use): its label and choice stepper. */
	UAcUiStepper* FindOrAddStepper(const FAcPreWorldCreationChoiceRow& Row);
	/** The pooled picker row for a field (built on first use); its swatches are pooled and grow as needed. */
	class UPanelWidget* FindOrAddPicker(EAcPreWorldCreationField Field);
	/** Paint each shown picker. */
	void PaintPickers(const TMap<int32, FAcPreWorldAppearancePicker>& Pickers);
	/** Give Row's widget its tooltip, or take it away. */
	void ShowHelp(const FAcPreWorldCreationChoiceRow& Row);
	void HandleStep(UAcUiStepper& Stepper, int32 Direction);
	/** A number row's value moved (an arrow, held or not, or a typed value): pass on by how much. */
	void HandleNumberChanged(UAcUiStepper& Stepper, int32 Value);
	/**
	 * A number row's slider moved (USlider's event names no slider: the one off its shown value moved). Its value waits
	 * for ApplyHeldSlider.
	 */
	UFUNCTION()
	void HandleSliderChanged(float Value);
	/** Pass on a number row's move to Value, measured from what it showed. */
	void RequestNumber(EAcPreWorldCreationField Field, int32 Index, int32 Value);
	void HandleSwatchClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> WidgetTree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Panel = nullptr;
	/** Built in a window, not the shell (Initialize). */
	bool bWindowHost = false;
	/** SetCompact. */
	bool bCompact = false;
	/** Choice steppers pooled by row key (AcAppearanceEditorRows::RowKey), with their rows and labels. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiStepper>> Steppers;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UWidget>> StepperRows;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UTextBlock>> StepperLabels;
	/** Longest shown choice label / value text recorded on the last ShowRows for dynamic sizing at large text scales. */
	FString WidestChoiceLabel;
	FString WidestChoiceValue;
	/** The rows with a tooltip now, and what it says (FAcPreWorldCreationChoiceRow::Help), by row key. */
	TMap<int32, FString> RowHelp;
	/** Each compact row whole, by row key. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcPadRow>> PadRows;
	/** A number row's slider, by row key. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiSlider>> Sliders;
	/** The editor is setting a slider's range or value itself: its change event is not the player's drag. */
	bool bSettingSliders = false;
	/** The row key of a slider moved since the last ApplyHeldSlider, and where to; unset when none has, and when the rows are bound again. */
	TOptional<int32> HeldSlider;
	int32 HeldSliderValue = 0;
	/** A number row's value as last shown, by row key: what a change is measured from. */
	TMap<int32, int32> ShownNumbers;
	/** The pickers by field, each holding its pooled swatch buttons. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<class UPanelWidget>> PickerRows;
	/** The keys of the rows and pickers the panel shows now, in order. */
	TArray<int32> LaidOutKeys;
	/** The pickers shown now, by field: what a stop click's shade is taken from. */
	TMap<int32, FAcPreWorldAppearancePicker> ShownPickers;
	/** The arrow to give the keyboard back to (RememberFocus), until it is restored or given up. */
	bool bHasPendingFocus = false;
	EAcPreWorldCreationField PendingFocusField = EAcPreWorldCreationField::Heritage;
	int32 PendingFocusIndex = 0;
	int32 PendingFocusDirection = 0;
	FAcAppearanceEditorStepDelegate StepRequested;
	FAcAppearanceEditorChooseDelegate ChooseRequested;
	FAcAppearanceEditorShadeDelegate ShadeRequested;
	FAcAppearanceEditorFocusDelegate FocusRequested;
};
