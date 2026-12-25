#pragma once

#include "Components/ContentWidget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"

#include "AcUiConfirmation.generated.h"

class SAcUiResponsiveRow;
class SBorder;
class SBox;
class UAcConfirmationFocusScope;
class UAcHudPanel;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiStepper;
class UAcUiTextArea;
class UTextBlock;
class UWidgetTree;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnConfirmationAnswered, UAcUiConfirmation*, Confirmation,
	const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiConfirmationEvent, UAcUiConfirmation&, const FAcUiPayload&);

/**
 * ADR 0046 P3 kit: a confirmation, inline form. It wraps the controls that ask (its content: an
 * Abandon button, a row of actions). Ask puts the question in their place, on a raised plate, with
 * two buttons: Confirm (named by its action, in a role: Destructive for what cannot be undone) and
 * Cancel. An answer, by click, key or its window, puts the content back and says which it was
 * (OnConfirmed, OnDismissed), with the payload the question carried.
 *
 * While it asks, it claims the keyboard for the prompt (EAcUiClaim::Confirmation;
 * UAcUiWindowManager::ClaimKeyboard): Enter confirms, Escape dismisses it before anything else in
 * the game, and every other key, Space included, reaches the game. A claim refused while the player
 * types is granted once the typing ends. A question asked with EAcUiClaim::None claims nothing, so
 * Enter still opens chat and only a click answers it. Either way its window's Escape dismisses a
 * pending question before the window closes, and closing the window dismisses it
 * (UAcUiWindowManager). The buttons never take keyboard focus.
 *
 * Asked inside a scroll box, it scrolls that box (the nearest one it is in) the least that shows the whole
 * question and both answers, once they are laid out (#2205: a question taller than the control it replaces,
 * asked at the fold, put its answers under it).
 *
 * The prompt is the confirmation's own (IAcUiKitChrome): tooling reaches its buttons as
 * `<Confirmation>/Confirm` and `<Confirmation>/Cancel` (JournalAbandonPrompt/Confirm) and its
 * question as `<Confirmation>/Question`. It is not a window frame: a panel adopts only a
 * UAcUiWindowFrame.
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Stable (ADR 0046 Contracts: its
 * reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Confirmation (Mattekar)"))
class ACBRIDGE_API UAcUiConfirmation : public UContentWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiConfirmation(const FObjectInitializer& ObjectInitializer);

	/**
	 * Ask Question in place of the content ("Abandon Olthoi Infestation? Its progress is lost."),
	 * with Confirm labelled ConfirmLabel (a short verb, "Abandon") in ConfirmRole. A question already
	 * pending is replaced without an answer.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Confirmation")
	void Ask(const FText& InQuestion, const FText& InConfirmLabel,
		EAcUiButtonRole InConfirmRole = EAcUiButtonRole::Primary, const FAcUiPayload& InPayload = FAcUiPayload(),
		EAcUiClaim InClaim = EAcUiClaim::Confirmation);

	/**
	 * Ask for a quantity ("Drop how many Pyreals?"): as Ask, with a stepper between the question and
	 * the buttons, from Minimum to Maximum, starting at Value; ValueName says what it counts (its
	 * buttons read "Increase <ValueName>"). The answer's handler reads GetQuantity. Tooling reaches
	 * the stepper as `<Confirmation>/Quantity`.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Confirmation")
	void AskQuantity(const FText& InQuestion, const FText& InConfirmLabel, int32 Minimum, int32 Maximum,
		int32 Value, const FText& ValueName, EAcUiButtonRole InConfirmRole = EAcUiButtonRole::Primary,
		const FAcUiPayload& InPayload = FAcUiPayload(), EAcUiClaim InClaim = EAcUiClaim::Confirmation);

	/** The quantity the last AskQuantity shows now (what the player typed or stepped to), clamped; 0 after a plain Ask. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	int32 GetQuantity() const;

	/** The pending (or last) question asks for a quantity. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	bool IsAskingQuantity() const { return bAskingQuantity; }

	/**
	 * #4010: ask for words ("Inscribe the Leather Cap"): as Ask, with a text area under the question that starts
	 * with InitialText and takes the keyboard, so the player types at once. Enter in it is a new line, so the question
	 * claims nothing (EAcUiClaim::None): Confirm is a click, and Escape hands the keyboard back, then dismisses it as
	 * any window's Escape does. The answer's handler reads GetText. Tooling reaches the area as `<Confirmation>/Text`.
	 */
	void AskText(const FText& InQuestion, const FText& InConfirmLabel, const FString& InitialText,
		EAcUiButtonRole InConfirmRole = EAcUiButtonRole::Primary, const FAcUiPayload& InPayload = FAcUiPayload());

	/** What the last AskText's area holds now; empty after any other question. */
	FString GetText() const;

	/** The pending (or last) question asks for words. */
	bool IsAskingText() const { return bAskingText; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	bool IsPending() const { return bPending; }

	/**
	 * Answer yes, as the Confirm button and Enter do: the content comes back, the keyboard goes
	 * back to the game, and OnConfirmed fires. False when nothing is pending.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Confirmation")
	bool Confirm();

	/**
	 * Answer no, as the Cancel button, Escape and the window closing do: as Confirm, with
	 * OnDismissed. False when nothing is pending.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Confirmation")
	bool Dismiss();

	/** The Cancel button's label: "Cancel" by default ("Keep" reads better where Confirm gives something up). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Confirmation")
	void SetCancelLabel(const FText& InLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	FText GetQuestion() const { return Question; }

	/**
	 * #2301: the pending question's words change (a name that arrived after it was asked); its buttons,
	 * payload, claim and quantity stay as they are. False when nothing is pending.
	 */
	bool Reword(const FText& InQuestion);

	/** The payload the pending (or last) question carries. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	FAcUiPayload GetPayload() const { return Payload; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Confirmation")
	EAcUiClaim GetClaim() const { return Claim; }

	/** The question was answered yes, with the payload it carried. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Confirmation")
	FAcUiOnConfirmationAnswered OnConfirmed;

	/** The question was answered no (Cancel, Escape, or its window closed), with the payload it carried. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Confirmation")
	FAcUiOnConfirmationAnswered OnDismissed;

	/** OnConfirmed and OnDismissed for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiConfirmationEvent& OnPayloadConfirmed() { return Confirmed; }
	FAcUiConfirmationEvent& OnPayloadDismissed() { return Dismissed; }

	/**
	 * On a shell surface, whose keyboard is the player's: both answers take a gamepad's focus, and a question asked while
	 * the pad leads starts on Cancel. Nothing with ac.Gamepad off. C++ only.
	 */
	void SetPadFocusable(bool bInPadFocusable);

	EAcUiButtonRole GetConfirmRole() const { return ConfirmRole; }
	/** The prompt's buttons and the focusable container its claim holds, once it has been built. */
	UAcUiButton* GetConfirmButton() const { return ConfirmButton; }
	UAcUiButton* GetCancelButton() const { return CancelButton; }
	UAcUiStepper* GetQuantityStepper() const { return QuantityStepper; }
	UAcUiTextArea* GetTextArea() const { return TextArea; }
	UAcConfirmationFocusScope* GetFocusScope() const { return FocusScope; }

	/** A confirmation in Tree is asking (a window's Escape dismisses it before the window closes). */
	static bool IsAnyPendingIn(const UWidgetTree& Tree);
	/** Every question now waiting for its answer, the latest last. */
	static TArray<UAcUiConfirmation*> FindPending();
	/** Dismiss every pending confirmation in Tree (its window closed, or Escape reached it); how many. */
	static int32 DismissAllIn(const UWidgetTree& Tree);

	//~ IAcUiKitChrome: the prompt's question (Question) and buttons (Confirm, Cancel).
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	/** Keeps its Slate handles while its Slate tree is still alive (reused by TakeWidget). */
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	/** Create the prompt (plate, question, buttons, focus scope) on first use (never on the class default). */
	void EnsurePrompt();
	/** Show the content or the prompt, and put the question, labels and roles on the prompt. */
	void ApplyContent();
	/** Lay a built prompt out again now, so the words just put on it paint this frame (#2313). */
	void RemeasurePrompt();
	/**
	 * #2495: in a HUD panel, the panel lays out again on the paint that shows the prompt or puts the content back,
	 * so a question that wraps (or the controls it replaced) is laid out at this paint's width.
	 */
	void RequestOwnerLayoutSettle() const;
	/** Paint the plate and the question from the theme and contrast setting (the buttons paint themselves). */
	void ApplyTheme();
	/** Claim the keyboard for the prompt through the window manager of the panel it is in. */
	void RequestClaim();
	/** End this prompt's claim, or its request still pending, and give the keyboard back to the game. */
	void ReleaseClaim();
	/** Scroll the nearest scroll box the prompt is in until the prompt shows whole (Ask), over its first paints. */
	void ScrollPromptIntoView();
	/** Stop asking and fire Event with the question's payload. */
	bool Answer(bool bConfirmed);
	void HandleConfirmClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload);
	void HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload);

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	FText Question;

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	FText ConfirmLabel;

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	FText CancelLabel;

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	EAcUiButtonRole ConfirmRole = EAcUiButtonRole::Primary;

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	EAcUiClaim Claim = EAcUiClaim::Confirmation;

	UPROPERTY(EditAnywhere, Category = "Confirmation", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	/** The container the claim holds: Enter reaches it first, Escape reaches its cancel (step 4a). */
	UPROPERTY(Transient)
	TObjectPtr<UAcConfirmationFocusScope> FocusScope = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> QuestionText = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ConfirmButton = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> CancelButton = nullptr;

	/** The quantity a question asks for (AskQuantity); collapsed for a plain question. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiStepper> QuantityStepper = nullptr;

	/** The words a question asks for (AskText); collapsed for any other. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextArea> TextArea = nullptr;

	/** Holds the content while nothing is asked. */
	TSharedPtr<SBox> ContentBox;
	/** The prompt's Slate plate and responsive row (buttons move below the question when narrow). */
	TSharedPtr<SBorder> PromptPlate;
	TSharedPtr<SAcUiResponsiveRow> PromptRow;
	FSlateBrush PromptPlateBrush;
	FAcUiConfirmationEvent Confirmed;
	FAcUiConfirmationEvent Dismissed;
	FDelegateHandle PresentationRefreshHandle;
	bool bPending = false;
	bool bAskingQuantity = false;
	bool bAskingText = false;
	bool bPadFocusable = false;
};
