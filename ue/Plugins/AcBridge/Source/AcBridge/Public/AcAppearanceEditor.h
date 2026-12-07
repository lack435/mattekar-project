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

/** A choice row's arrow asked to move Field (Index: the attribute or skill) by Direction (-1, +1). */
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

	/** Empty the panel of the rows (the host shows something else in it); the next ShowRows lays them out again. */
	void ClearPanel();

	/** Remember which arrow holds the keyboard now (nothing when none does), for the next ShowRows to restore. */
	void RememberFocus();
	/** Give up the remembered focus (another control took the keyboard, or the host changed page). */
	void ForgetFocus();

	/** The shown choice stepper whose arrow holds the keyboard, and which arrow (-1, +1); null when none. */
	UAcUiStepper* FindFocusedStepper(int32& OutDirection) const;
	/** The shown steppers, top to bottom. */
	TArray<UAcUiStepper*> GetShownSteppers() const;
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
	UHorizontalBox* FindOrAddPicker(EAcPreWorldCreationField Field);
	/** Paint each shown picker. */
	void PaintPickers(const TMap<int32, FAcPreWorldAppearancePicker>& Pickers);
	void HandleStep(UAcUiStepper& Stepper, int32 Direction);
	void HandleSwatchClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> WidgetTree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Panel = nullptr;
	/** Built in a window, not the shell (Initialize). */
	bool bWindowHost = false;
	/** Choice steppers pooled by row key (AcAppearanceEditorRows::RowKey), with their rows and labels. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiStepper>> Steppers;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UWidget>> StepperRows;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UTextBlock>> StepperLabels;
	/** The pickers by field, each holding its pooled swatch buttons. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UHorizontalBox>> PickerRows;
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
