#pragma once

#include "Components/ContentWidget.h"
#include "Framework/SlateDelegates.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "AcConfirmationFocusScope.generated.h"

/**
 * The Slate side of UAcConfirmationFocusScope: a focusable container. Enter confirms, before
 * any focused control inside the scope sees it; every other key is left unhandled, so it
 * bubbles on to the game viewport (Space still jumps).
 */
class SAcConfirmationFocusScope final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcConfirmationFocusScope) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_EVENT(FSimpleDelegate, OnConfirm)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetContent(const TSharedRef<SWidget>& InContent);

	bool SupportsKeyboardFocus() const override { return true; }
	FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	FSimpleDelegate OnConfirm;
};

/**
 * ADR 0046 section 6: the target of a Confirmation keyboard claim
 * (UAcUiWindowManager::ClaimKeyboard). A pending confirmation wraps its prompt in one and
 * claims the keyboard for it -- never for a button, so Space can never press one. The buttons
 * inside it take no keyboard focus (a press on one focuses the scope). Enter runs the confirm
 * action; Escape reaches the claim owner first (Escape step 4a) and runs the cancel action.
 * Internal: not Blueprintable and hidden from the UMG palette; P3's modal confirmation builds
 * on it.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcConfirmationFocusScope final : public UContentWidget
{
	GENERATED_BODY()

public:
	UAcConfirmationFocusScope(const FObjectInitializer& ObjectInitializer);

	/** What Enter and Escape do while this scope holds the claim. */
	void SetActions(TFunction<void()> InConfirmAction, TFunction<void()> InCancelAction);
	/** Run the confirm action; false without one. */
	bool Confirm();
	/** Run the cancel action; false without one. */
	bool Cancel();

	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void OnSlotAdded(UPanelSlot* InSlot) override;
	void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	void HandleSlateConfirm();

	TSharedPtr<SAcConfirmationFocusScope> MyScope;
	TFunction<void()> ConfirmAction;
	TFunction<void()> CancelAction;
};
