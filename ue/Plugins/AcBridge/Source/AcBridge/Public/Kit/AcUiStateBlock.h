#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"

#include "AcUiStateBlock.generated.h"

class SBox;
class STextBlock;
class UAcUiButton;
class UAcUiStateBlock;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnStateActionClicked, UAcUiStateBlock*, StateBlock,
	const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiStateBlockActionEvent, UAcUiStateBlock&, const FAcUiPayload&);

/**
 * ADR 0046 P3 kit: what a list or page shows in place of its content when it has none to show:
 * empty, loading, unavailable, or an error (EAcUiStateKind), as a short title and a line of detail,
 * centred under a short rule, with an optional action (a kit button: "Clear filters"). The kind
 * decides the colour of the title and its rule: body text under a quiet horn rule for Empty, muted
 * for Loading, the warning colour for Unavailable, the negative colour for Error; the detail is
 * muted text. On a vellum page (SetSurface(Vellum)) the same weights come from the document group:
 * ink under a rule, muted ink, and the page's link colour for Unavailable and Error. Use it instead
 * of a "0 items" line or an empty list.
 *
 * The action button is the block's own control (IAcUiKitChrome): tooling reaches it as
 * `<Block>/Action` (MagicSpellState/Action), and a click carries the action's payload back to the
 * window (OnActionClicked). Nothing in it takes keyboard focus.
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Stable (ADR 0046 Contracts: its
 * reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "State Block (Mattekar)"))
class ACBRIDGE_API UAcUiStateBlock : public UWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiStateBlock(const FObjectInitializer& ObjectInitializer);

	/** What the block says: its kind, a short title ("No learned spells") and a line of detail. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|State Block")
	void SetState(EAcUiStateKind InKind, const FText& InTitle, const FText& InDetail);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|State Block")
	EAcUiStateKind GetKind() const { return Kind; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|State Block")
	FText GetTitle() const { return Title; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|State Block")
	FText GetDetail() const { return Detail; }

	/**
	 * Offer an action under the text (a short sentence-case verb, "Clear filters"), whose click
	 * carries Payload to OnActionClicked. An empty label removes the action.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|State Block")
	void SetAction(const FText& InLabel, const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|State Block")
	FText GetActionLabel() const { return ActionLabel; }

	/** What the block is drawn on: a panel (the default) or a vellum page. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|State Block")
	void SetSurface(EAcUiSurface InSurface);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|State Block")
	EAcUiSurface GetSurface() const { return Surface; }

	/** The action's button ("Action"), once the block has offered one; hidden while it offers none. */
	UAcUiButton* GetActionButton() const { return ActionButton; }

	/** The action was clicked, with its payload. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|State Block")
	FAcUiOnStateActionClicked OnActionClicked;

	/** OnActionClicked for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiStateBlockActionEvent& OnPayloadActionClicked() { return ActionClicked; }

	//~ IAcUiKitChrome: the action button (Action), once there is one.
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	/**
	 * #2495: the title and detail lines, which wrap to the block's width: a HUD panel's settle pass gives each the
	 * width it is arranged at (AcUiTextWrap::SettleLayout), so a block shown by a change wraps on that paint. C++ only.
	 */
	void ForEachWrappingText(TFunctionRef<void(STextBlock&)> Visitor) const;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	/** Keeps its Slate handles while its Slate tree is still alive (reused by TakeWidget). */
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Create the action button on first use (never on the class default). */
	void EnsureActionButton();
	/** Show the title, detail and action, collapsing what is empty. */
	void ApplyContent();
	/** Paint the rule, title and detail from the theme, contrast setting and the block's kind. */
	void ApplyTheme();
	void HandleActionClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	EAcUiStateKind Kind = EAcUiStateKind::Empty;

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	FText Title;

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	FText Detail;

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	FText ActionLabel;

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload ActionPayload;

	UPROPERTY(EditAnywhere, Category = "State Block", meta = (AllowPrivateAccess = "true"))
	EAcUiSurface Surface = EAcUiSurface::Panel;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ActionButton = nullptr;

	TSharedPtr<SBox> MyRoot;
	TSharedPtr<STextBlock> TitleBlock;
	TSharedPtr<STextBlock> DetailBlock;
	TSharedPtr<SBox> ActionBox;
	TSharedPtr<SWidget> RuleWidget;
	/** The rule's brush, which the Slate image points at (so it lives with the block). */
	FSlateBrush RuleBrush;
	FAcUiStateBlockActionEvent ActionClicked;
	FDelegateHandle PresentationRefreshHandle;
};
