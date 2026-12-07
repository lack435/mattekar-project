#pragma once

#include "AcTextStyle.h"
#include "Components/Widget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Templates/Function.h"

#include "AcUiStepper.generated.h"

class SBox;
class UAcUiButton;
class UAcUiStepper;
class UAcUiTextField;
class UTextBlock;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnStepperValueChanged, UAcUiStepper*, Stepper, int32, Value);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiStepperValueEvent, UAcUiStepper&, int32);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnStepperStepRequested, UAcUiStepper*, Stepper, int32, Direction);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiStepperStepEvent, UAcUiStepper&, int32);

/**
 * ADR 0046 P3 kit: a whole number between two bounds (SetRange). A Numeric text field sits
 * between a decrease and an increase button (Compact role, "-" and "+"). A step, and a value typed
 * into the field, are clamped to the range; the button that would pass a bound is off at it. The field
 * shows the value grouped, as an item slot's count is ("12,345"); a typed value reads with or without
 * the separators (#2320). On a
 * vellum page, SetSurface(Vellum) paints its field in ink on vellum (the buttons keep their plates).
 *
 * The field takes the keyboard like any kit text field (typing is text entry; Enter or moving
 * away commits what was typed, which then reads back clamped). The buttons never take it.
 * GetValue reads what the field shows now, typed or not, clamped, so a window that saves on its
 * own schedule (a tab switch) saves what the player sees.
 *
 * Its controls are its own (IAcUiKitChrome): tooling reaches them as `<Stepper>/Decrease`,
 * `<Stepper>/Value` and `<Stepper>/Increase` (JournalTimerDays/Increase). SetValueName names what
 * it counts ("days"), which the buttons' accessible labels and tooltips say ("Increase days").
 *
 * In Choice mode (SetMode, build time) it steps through a list the window owns: the choice's name
 * (SetChoiceText) sits between "<" and ">", and an arrow only asks the window to move
 * (OnStepRequested, -1 or +1); the stepper never changes what it shows itself, so the window sets the
 * value the game confirms (ADR 0020). SetStepsAvailable turns an arrow off where the window has
 * nowhere to go. It has no field; its controls are Decrease, Value (the name) and Increase, and the
 * arrows say "Previous {name}" and "Next {name}". A handler may rebind the stepper, or take it out
 * of its panel and add it back, inside its own click.
 *
 * SetShellFocusable (build time; the shells only: the pre-world, the System Menu and Settings) builds its
 * arrows shell-focusable (UAcUiButton::SetShellFocusable) and sets a choice's name at the Shell surface's
 * text size (the two-argument form picks another surface).
 *
 * Repaints itself on a High Contrast, Text Scale or theme change (its controls do). Name it
 * `<Window><Control>`. Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Stepper (Mattekar)"))
class ACBRIDGE_API UAcUiStepper : public UWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiStepper(const FObjectInitializer& ObjectInitializer);

	/** The bounds, inclusive (a Maximum under Minimum is raised to it); the value is clamped into them. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetRange(int32 InMinimum, int32 InMaximum);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	int32 GetMinimum() const { return Minimum; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	int32 GetMaximum() const { return Maximum; }

	/** Show InValue, clamped, without firing OnValueChanged (the window set it). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetValue(int32 InValue);

	/** What the field shows now, typed or not, clamped to the range (an empty field is the minimum). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	int32 GetValue() const;

	/**
	 * Move the value by Delta, as the buttons do: clamped, and OnValueChanged fires when it moved. In
	 * Choice mode, ask to move by Delta's sign instead (OnStepRequested), when that arrow is available.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void Step(int32 Delta);

	/** What the number counts, lower case ("days"): the buttons say "Decrease days", "Increase days". */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetValueName(const FText& InValueName);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	FText GetValueName() const { return ValueName; }

	/** Numeric or Choice. Build time only: once the stepper has its controls the call is refused. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetMode(EAcUiStepperMode InMode);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	EAcUiStepperMode GetMode() const { return Mode; }

	/** Choice mode: the name of the choice shown now. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetChoiceText(const FText& InChoiceText);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	FText GetChoiceText() const { return ChoiceText; }

	/** Choice mode: which arrows have somewhere to go (an unavailable arrow is off). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetStepsAvailable(bool bDecrease, bool bIncrease);

	/** What the stepper carries back to its window with each step request. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetPayload(const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	FAcUiPayload GetPayload() const { return Payload; }

	/**
	 * Build the stepper for a shell surface (the pre-world, the System Menu and Settings): its arrows take keyboard focus and draw
	 * the shell focus edge, and a choice's name is set at the shell's text size (a Numeric field keeps
	 * the HUD size). Build time only; a window never sets it.
	 */
	void SetShellFocusable(bool bInShellFocusable);

	/**
	 * As SetShellFocusable, at a shell surface's density (#2397): its arrows and a choice's name are set on
	 * Surface (Settings keeps its 13 pt Settings surface; the pre-world is Shell). Build time only. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface InShellSurface);

	bool IsShellFocusable() const { return bShellFocusable; }

	/** What the stepper is drawn on: its field's surface (UAcUiTextField::SetSurface). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Stepper")
	void SetSurface(EAcUiSurface InSurface);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Stepper")
	EAcUiSurface GetSurface() const { return Surface; }

	/** The player changed the value: a step, or a typed value committed. Not fired by SetValue. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Stepper")
	FAcUiOnStepperValueChanged OnValueChanged;

	/** OnValueChanged for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiStepperValueEvent& OnStepperValueChanged() { return ValueChanged; }

	/** Choice mode: the player asked to move (Direction -1 or +1); the stepper itself shows no change. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Stepper")
	FAcUiOnStepperStepRequested OnStepRequested;

	/** OnStepRequested for C++ windows. */
	FAcUiStepperStepEvent& OnStepperStepRequested() { return StepRequested; }

	/**
	 * Create the stepper's own controls now, without building any Slate (a window that needs its arrows before the
	 * stepper is shown, and builds its Slate later). After SetMode and SetShellFocusable.
	 */
	void BuildControls() { EnsureControls(); }

	/** The stepper's own controls, once it has built them (on first use, never on the class default). */
	UAcUiButton* GetDecreaseButton() const { return DecreaseButton; }
	UAcUiButton* GetIncreaseButton() const { return IncreaseButton; }
	UAcUiTextField* GetField() const { return ValueField; }
	/** Choice mode: the text block that shows the choice's name. */
	UTextBlock* GetChoiceBlock() const { return ChoiceBlock; }

	//~ IAcUiKitChrome: Decrease, Value (the field, or a choice's name) and Increase.
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Create the field and the buttons on first use (never on the class default). */
	void EnsureControls();
	/** Show Value in the field, and turn off the button at a bound. */
	void ApplyValue();
	/** Turn off the button that would pass a bound, from what the field shows (typed or not). */
	void ApplyBounds();
	/** The buttons' accessible labels (and tooltips), from ValueName. */
	void ApplyLabels();
	/** Clamp Candidate to the range. */
	int32 Clamp(int64 Candidate) const;
	/** Take NewValue as the player's: show it, and fire OnValueChanged when it moved. */
	void CommitValue(int32 NewValue);
	void HandleDecreaseClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload);
	void HandleIncreaseClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload);

	UFUNCTION()
	void HandleFieldChanged(const FText& Text);

	UFUNCTION()
	void HandleFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	int32 Minimum = 0;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	int32 Maximum = 99;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	int32 Value = 0;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	FText ValueName;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	EAcUiSurface Surface = EAcUiSurface::Panel;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	EAcUiStepperMode Mode = EAcUiStepperMode::Numeric;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	FText ChoiceText;

	UPROPERTY(EditAnywhere, Category = "Stepper", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	/**
	 * Sits on a shell surface (SetShellFocusable).
	 * Not designer-editable: only the shells set it, in code; a window never does (ADR 0046 Kit exit).
	 */
	UPROPERTY()
	bool bShellFocusable = false;

	/** A shell-focusable stepper's text surface (SetShellFocusable). */
	AcTextStyle::EAcTextSurface ShellSurface = AcTextStyle::EAcTextSurface::Shell;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> ChoiceBlock = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> DecreaseButton = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextField> ValueField = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> IncreaseButton = nullptr;

	/** Holds the field at its width, which follows Text Scale and the widest value. */
	TSharedPtr<SBox> FieldBox;
	FAcUiStepperValueEvent ValueChanged;
	FAcUiStepperStepEvent StepRequested;
	/** Inside its own OnStepRequested or OnValueChanged broadcast (ReleaseSlateResources keeps the tree then). */
	bool bBroadcasting = false;
	/** Choice mode: which arrows have somewhere to go. */
	bool bDecreaseAvailable = true;
	bool bIncreaseAvailable = true;
};
