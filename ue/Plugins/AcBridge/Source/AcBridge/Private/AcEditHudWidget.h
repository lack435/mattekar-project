#pragma once

#include "AcHudPanel.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "AcEditHudWidget.generated.h"

class UAcEditHudDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiConfirmation;
class UAcUiContextMenu;
class UAcUiStepper;
class UAcUiTabStrip;
class UBorder;
class UTextBlock;
struct FAcUiPayload;

/** #2402: one of the element's own options in its menu: a caption over a choice stepper. */
struct FAcEditHudElementMenuOption
{
	FText Caption;
	FText ChoiceLabel;
	bool bHasPrevious = false;
	bool bHasNext = false;
};

/** ADR 0046 P5-3: what the element menu shows for one HUD element (UAcEditHudDomain builds it). */
struct FAcEditHudElementMenuState
{
	FText Name;
	bool bCanHide = false;
	bool bHidden = false;
	/** #8565: hiding it asks first (Chat and its tab windows). */
	bool bAsksBeforeHide = false;
	/** #8565: hidden, it still shows while the player types (Chat itself, not a tab window). */
	bool bShowsWhileTyping = false;
	bool bCanScale = false;
	double Scale = 1.0;
	double Opacity = 1.0;
	/** #2402: the element's own options (UAcHudPanel::GetElementOptions), under Opacity; at most MaxElementOptions. */
	TArray<FAcEditHudElementMenuOption> Options;
	/** The character has its own entry for it (Reset element has something to drop). */
	bool bCanReset = false;
	/** What it follows once reset: the account default or the game's. */
	bool bResetsToAccount = false;
};

/**
 * ADR 0046 P5-1 (#2304): the Edit HUD toolbar (panel EditHud), top centre under the game's messages while the
 * HUD is being edited: a title, one line saying how, and three kit buttons, Done (Primary), Reset and Cancel
 * (Secondary; Escape is Cancel). Non-modal: it holds no keyboard and nothing else waits on it. It places
 * itself (no HUD layout: it is never dragged or saved) and blocks world presses over its plate only.
 * UAcEditHudDomain owns it while editing.
 *
 * P5-3: it also holds the element menu (`EditHudElementMenu`, a kit context menu) an element's settings button (#2316)
 * or a right-click on its handle opens: the element's name, "Show on the HUD" (a kit check box), Size and Opacity (kit choice
 * steppers, steps of 5%), the element's own options (#2402: a caption over a choice stepper each, `EditHudElementOption0`
 * on; the vitals' Layout) and its Reset, which says what the element follows afterwards.
 *
 * #2316 (review 23): Reset, Cancel and the element menu's Reset ask first, in place at the button (kit confirmations
 * `EditHudResetPrompt`, `EditHudCancelPrompt`, `EditHudElementResetPrompt`; Destructive, a no keeps everything);
 * Cancel asks only when the session changed something. Two hint lines say how to move an element (by its name bar)
 * and that Alt places it freely, and a segmented Grid control (`EditHudGrid`: Off, 4, 8, 16, 32) sets the snap grid,
 * a machine setting (UAcEditHudDomain::SetGridSize).
 */
UCLASS()
class ACBRIDGE_API UAcEditHudWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/**
	 * The plate's home top, under the Remote Arrow's zone (#8743: the top margin, the top row's 132, a column gap, its 180
	 * and another gap), so the arrow's name bar is never under the toolbar. #8836: where the plate there would cover a
	 * shown HUD element (a small layout), it moves to the clear spot nearest home (PlaceClearOf).
	 */
	static constexpr float TopOffset = 352.0f;
	/** #2402: the element menu has room for this many of an element's own options. */
	static constexpr int32 MaxElementOptions = 4;

	UAcEditHudWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the buttons to Domain (null detaches). */
	void SetEditHudDomain(UAcEditHudDomain* InDomain);
	UAcUiButton* GetDoneButton() const { return DoneButton; }
	UAcUiButton* GetResetButton() const { return ResetButton; }
	UAcUiButton* GetCancelButton() const { return CancelButton; }
	UAcUiConfirmation* GetResetPrompt() const { return ResetPrompt; }
	UAcUiConfirmation* GetCancelPrompt() const { return CancelPrompt; }
	UAcUiConfirmation* GetElementResetPrompt() const { return ElementResetPrompt; }
	UAcUiConfirmation* GetElementHidePrompt() const { return ElementHidePrompt; }
	UAcUiTabStrip* GetGridStrip() const { return GridStrip; }

	/** #2316: ask Cancel's question at the Cancel button (already asking: it stays). False with no toolbar built. */
	bool AskCancel();
	/** Answer every question the toolbar is asking no (Escape, the session ending); true when one was asked. */
	bool DismissPrompts();
	/**
	 * #8836: put the plate at its home (top centre at TopOffset) or, where that covers one of Obstacles (the shown HUD
	 * elements' frames, canvas layout units), at the clear spot nearest it (AcEditHudToolbarPlacement). Before its first
	 * layout it stays at its authored place.
	 */
	void PlaceClearOf(TConstArrayView<FBox2D> Obstacles);

	/** Open the element menu with its top-left at ScreenPosition (absolute), showing State. */
	void OpenElementMenu(const FAcEditHudElementMenuState& State, const FVector2D& ScreenPosition);
	/** Show State in the element menu (open or not). */
	void ShowElementMenuState(const FAcEditHudElementMenuState& State);
	void CloseElementMenu();
	bool IsElementMenuOpen() const;
	UAcUiContextMenu* GetElementMenu() const { return ElementMenu; }
	UAcUiCheckBox* GetElementShownCheck() const { return ElementShownCheck; }
	UAcUiStepper* GetElementScaleStepper() const { return ElementScaleStepper; }
	UAcUiStepper* GetElementOpacityStepper() const { return ElementOpacityStepper; }
	/** #2402: the stepper of the element's Index'th option, or null past MaxElementOptions or before the menu is built. */
	UAcUiStepper* GetElementOptionStepper(int32 Index) const;
	UTextBlock* GetElementOptionCaption(int32 Index) const;
	UAcUiButton* GetElementResetButton() const { return ElementResetButton; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual bool TakesHudLayout() const override { return false; }

private:
	void HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	UAcUiButton* MakeButton(FName Name, const FText& Label, const FText& Tooltip, int32 Action);
	/** The plate blocks world presses while the toolbar shows. */
	void SyncPointerBlocker();
	/** How to move an element, for the mouse or the gamepad. */
	void ApplyHints();
	/** The element menu's content: its name, the check box, the two steppers and Reset. */
	UWidget* BuildElementMenu();
	void HandleShownChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleScaleStep(UAcUiStepper& Stepper, int32 Direction);
	void HandleOpacityStep(UAcUiStepper& Stepper, int32 Direction);
	void HandleOptionStep(UAcUiStepper& Stepper, int32 Direction);
	/** A confirmation wrapping Asker, whose no reads KeepLabel; its yes runs the action (HandlePromptConfirmed). */
	UAcUiConfirmation* MakePrompt(FName Name, UWidget& Asker, const FText& KeepLabel);
	bool AskReset();
	/** #8565: ask before hiding the menu's element, in place of its "Show on the HUD" check box. */
	bool AskHideElement();
	bool AskResetElement();
	/** The element menu closed (any way, an outside click too): its pending questions go with it. */
	void HandleElementMenuClosed(UAcUiContextMenu& Menu);
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** Show the domain's grid size on the Grid control. */
	void SyncGridStrip();
	/** #8689: apply ACUI plate padding, non-wrapping hints and button gap (or restore Mattekar defaults). */
	void ApplyThemeChrome();
	UFUNCTION()
	void HandleGridSelected(int32 TabIndex);

	UPROPERTY(Transient)
	TObjectPtr<UAcEditHudDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> HintText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> AltHintText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> DoneButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ResetButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> CancelButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> ElementMenu = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> ElementNameText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiCheckBox> ElementShownCheck = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiStepper> ElementScaleStepper = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiStepper> ElementOpacityStepper = nullptr;
	/** #2402: the option rows, MaxElementOptions of each, the unused ones collapsed. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> ElementOptionCaptions;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiStepper>> ElementOptionSteppers;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ElementResetButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiConfirmation> ResetPrompt = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiConfirmation> CancelPrompt = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiConfirmation> ElementResetPrompt = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiConfirmation> ElementHidePrompt = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTabStrip> GridStrip = nullptr;
	/** The element the menu shows, and what its Reset goes back to: Reset element's question names both. */
	FText ElementMenuName;
	bool bElementResetsToAccount = false;
	bool bElementAsksBeforeHide = false;
	bool bElementShowsWhileTyping = false;
	FDelegateHandle PresentationRefreshHandle;
	bool bBlockerRegistered = false;
	/** #8836: where PlaceClearOf put the plate last (invalid before it placed it). */
	FBox2D PlacedRect{ForceInit};
};
