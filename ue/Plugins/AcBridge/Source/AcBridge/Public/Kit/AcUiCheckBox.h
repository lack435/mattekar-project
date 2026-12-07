#pragma once

#include "AcTextStyle.h"
#include "Components/CheckBox.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiCheckBox.generated.h"

class UAcUiCheckBox;
class UTextBlock;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FAcUiOnCheckChangedPayload, UAcUiCheckBox*, CheckBox,
	bool, bIsChecked, const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcUiCheckBoxPayloadEvent, UAcUiCheckBox&, bool, const FAcUiPayload&);

/**
 * ADR 0046 P3 kit: the check box. It paints itself from the theme (a dark control.checkFill box
 * with a horn edge, lifted to control.checkHoverFill under the pointer, and a check mark in
 * control.markEdge when checked), owns its label (body text), and carries a payload back to its
 * window with each change (OnCheckChangedPayload), so one handler serves a row of filters. It never
 * takes keyboard focus, so Space never toggles it in-world: only a click does. A shell (the System
 * Menu and Settings) builds it SetShellFocusable: then it takes the keyboard (Space toggles it while it
 * holds it, as UCheckBox's) and draws the shell focus edge (2 px color.text) just outside itself.
 *
 * Its label fills the width beside the box, so a label set to wrap (GetLabelText()->SetAutoWrapText)
 * wraps at the row's width. Repaints itself on a High Contrast, Text Scale or theme change. Name it
 * `<Window><Control>` (MagicSchool1): tooling finds it by that name, and a generated name fails
 * conformance.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Check Box (Mattekar)"))
class ACBRIDGE_API UAcUiCheckBox : public UCheckBox
{
	GENERATED_BODY()

public:
	UAcUiCheckBox(const FObjectInitializer& ObjectInitializer);

	/** The label beside the box: a short sentence-case word or phrase. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Check Box")
	void SetLabel(const FText& InLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Check Box")
	FText GetLabel() const { return Label; }

	/**
	 * The box's size: Regular (16 units, the default) or Large (24, for a settings row whose box stands beside
	 * stepper arrows). Its corners, edges and check mark scale with it; Text Scale leaves it alone.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Check Box")
	void SetBoxSize(EAcUiCheckBoxSize InBoxSize);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Check Box")
	EAcUiCheckBoxSize GetBoxSize() const { return BoxSize; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Check Box")
	void SetPayload(const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Check Box")
	FAcUiPayload GetPayload() const { return Payload; }

	/** The player checked or cleared the box, with the payload it carries (OnCheckStateChanged fires too). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Check Box")
	FAcUiOnCheckChangedPayload OnCheckChangedPayload;

	/** OnCheckChangedPayload for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiCheckBoxPayloadEvent& OnPayloadCheckChanged() { return PayloadCheckChanged; }

	/**
	 * Build the check box for a shell surface (the System Menu and Settings): it takes keyboard focus and
	 * draws the shell focus edge while it holds it, and its label is set on Surface (Settings keeps its 13 pt
	 * Settings surface). Build time only: once the check box is built the call is refused with a warning. A
	 * window never sets it. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable,
		AcTextStyle::EAcTextSurface InShellSurface = AcTextStyle::EAcTextSurface::Shell);

	bool IsShellFocusable() const { return bShellFocusable; }

	/** A shell-focusable check box that holds the keyboard now, so it draws the focus edge. */
	bool IsShowingShellFocus() const;

	/** The label's text block, once the check box has a label. */
	UTextBlock* GetLabelText() const { return LabelText; }

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Create the label on first use and make it the check box's content. */
	void EnsureLabel();
	/** Paint the box in each state and the label from the current theme and contrast setting. */
	void ApplyTheme();

	UFUNCTION()
	void HandleCheckStateChanged(bool bIsChecked);

	UPROPERTY(EditAnywhere, Category = "Check Box", meta = (AllowPrivateAccess = "true"))
	FText Label;

	UPROPERTY(EditAnywhere, Category = "Check Box", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	UPROPERTY(EditAnywhere, Category = "Check Box", meta = (AllowPrivateAccess = "true"))
	EAcUiCheckBoxSize BoxSize = EAcUiCheckBoxSize::Regular;

	/**
	 * Sits on a shell surface: takes keyboard focus and draws the shell focus edge (SetShellFocusable).
	 * Not designer-editable: only the shells set it, in code; a window never does (ADR 0046 Kit exit).
	 */
	UPROPERTY()
	bool bShellFocusable = false;

	/** A shell-focusable check box's label surface (SetShellFocusable). */
	AcTextStyle::EAcTextSurface ShellSurface = AcTextStyle::EAcTextSurface::Shell;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> LabelText = nullptr;

	FAcUiCheckBoxPayloadEvent PayloadCheckChanged;
	FDelegateHandle PresentationRefreshHandle;
};
