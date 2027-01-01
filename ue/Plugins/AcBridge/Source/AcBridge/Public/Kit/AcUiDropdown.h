#pragma once

#include "Components/ComboBoxString.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiDropdown.generated.h"

class UAcUiDropdown;

/** One choice of a kit dropdown: the key the window acts on, and the words the player reads. */
USTRUCT(BlueprintType)
struct FAcUiDropdownOption
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FName Key;

	/** Sentence case, unique within the dropdown ("Physical order"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Label;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnDropdownKeyChanged, UAcUiDropdown*, Dropdown, FName, Key);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiDropdownKeyEvent, UAcUiDropdown&, FName);

/**
 * ADR 0046 P3 kit: the dropdown, a choice of one option from a short list (a sort order, a
 * filter). Options are keyed (SetOptions): the window reads and sets the key, never the label, so
 * relabelling a choice changes nothing it acts on. The closed box paints as a Secondary kit
 * button with its arrow; the open list's chosen row sits on the selection plate. In a window it never
 * takes keyboard focus, so in-world the keyboard stays with the game; a click opens it.
 *
 * Its accessible label (SetAccessibleLabel, "Sort items") is also its tooltip. Repaints itself,
 * the shown choice included, on a High Contrast, Text Scale or theme change. Name it
 * `<Window><Control>` (InventorySort). ac_ui opens no list: `ac_ui choose` picks an option as the
 * open list does (SelectKey; #2403), and so may a test.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Dropdown (Mattekar)"))
class ACBRIDGE_API UAcUiDropdown : public UComboBoxString
{
	GENERATED_BODY()

public:
	UAcUiDropdown(const FObjectInitializer& ObjectInitializer);

	/**
	 * The choices, in order. The selected key stays selected while it is still offered; otherwise
	 * the first choice is shown. Setting options never fires OnKeyChanged.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Dropdown")
	void SetOptions(const TArray<FAcUiDropdownOption>& InOptions);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Dropdown")
	TArray<FAcUiDropdownOption> GetDropdownOptions() const { return DropdownOptions; }

	/** Show the choice with this key without firing OnKeyChanged (the window set it). False if it is not offered. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Dropdown")
	bool SetSelectedKey(FName Key);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Dropdown")
	FName GetSelectedKey() const { return SelectedKey; }

	/** Choose as the player does from the open list: OnKeyChanged fires when the key changed. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Dropdown")
	bool SelectKey(FName Key);

	/** Choose the option Delta places on, as SelectKey; false at the end of the list. C++ only. */
	bool Step(int32 Delta);

	/**
	 * The box takes the keyboard while a gamepad may play (ac.Gamepad), on a shell surface only: it draws the shell focus
	 * edge, left and right choose, and A or Enter opens the list. Build time only. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable);
	bool IsShellFocusable() const { return bShellFocusable; }

	/** The choices' text size on a shell surface, before the player's Text Scale; 0, a window's own. Build time only. C++ only. */
	void SetTextSize(int32 InTextSize) { TextSize = InTextSize; }

	/** What a screen reader says for the dropdown ("Sort items"), also shown as its tooltip. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Dropdown")
	void SetAccessibleLabel(const FText& InAccessibleLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Dropdown")
	FText GetAccessibleLabel() const { return AccessibleLabel; }

	/** The player chose another option (not fired by SetSelectedKey or SetOptions). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Dropdown")
	FAcUiOnDropdownKeyChanged OnKeyChanged;

	/** OnKeyChanged for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiDropdownKeyEvent& OnDropdownKeyChanged() { return KeyChanged; }

	/** True while a kit dropdown's list is open (the kit tooltip shows nothing then, #2467). */
	static bool IsAnyListOpen();
	/**
	 * Marks the option Rows on in the open list, for a gamepad; nothing is chosen until Enter. False when none is open.
	 * bRound: past one end is the other.
	 */
	static bool MoveInOpenList(int32 Rows, bool bRound = false);

	/** Item, one of the list's own, is the option marked in the list: the shown choice until something moves in it. */
	bool IsMarkedInList(const TSharedPtr<FString>& Item) const;

	/** True when the open list's scroll bar carries an active skin painter (tests). */
	bool IsListScrollBarFitted() const;

	/** True when the open list's frame is painted from the skin at density with glow (tests). */
	bool IsListFrameSkinPainted() const;

	/** True when every SListPanel inside the open list clips rows to its bounds (tests). */
	bool AreListItemsClipped() const;

	/** Layout-unit gap between the dropdown face and its open list (3 under ACUI, 0 otherwise; tests). */
	float GetPopupGapForTesting() const;

	/** Pure placement helpers shared with Tick (tests: verify gap below, flipped above, and idempotent created-window ticks). */
	static FVector2D ComputeGappedPopupPosition(const FSlateRect& AnchorLocalSpace, const FVector2D& PopupOffset,
		const FVector2D& PopupSize, EOrientation Orientation, float Gap, bool bFitInWindow,
		const FSlateRect& WindowRectLocalSpace);
	static FVector2D ComputeGappedCreatedWindowPosition(double AnchorTopY, double AnchorBottomY,
		const FVector2D& UnshiftedPosition, const FVector2D& PopupSize, float GapPx);

	/**
	 * #8689: alternate skin families for the dropdown face, open list frame, and list rows (e.g. ACUI's
	 * drop_green / drop_green_list / drop_green_row for Vendor's category filter). None keeps the default
	 * dropdown families. Under a theme without those pieces the dropdown keeps its normal look. C++ only.
	 */
	void SetSkinFamilies(FName InFaceFamily, FName InListFamily, FName InRowFamily);

	FName GetSkinFaceFamily() const;
	FName GetSkinListFamily() const;
	FName GetSkinRowFamily() const;

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual TSharedRef<SWidget> HandleGenerateWidget(TSharedPtr<FString> Item) const override;
	virtual void HandleSelectionChanged(TSharedPtr<FString> Item, ESelectInfo::Type SelectionType) override;
private:
	/** Paint the box, the arrow, the list and the shown choice from the theme and contrast setting. */
	void ApplyTheme();
	/** The option whose label reads Label, or null. */
	const FAcUiDropdownOption* FindByLabel(const FString& Label) const;
	const FAcUiDropdownOption* FindByKey(FName Key) const;
	/** Show SelectedKey's label in the box (no broadcast). */
	void ShowSelected();
	/** With nothing chosen: an empty shown widget under a skin, which paints the skin's face; none otherwise. */
	void ShowEmptyFace();
	/** Give the built box the accessible label. */
	void ApplyAccessibleLabel();

	UPROPERTY(EditAnywhere, Category = "Dropdown", meta = (AllowPrivateAccess = "true"))
	TArray<FAcUiDropdownOption> DropdownOptions;

	UPROPERTY(EditAnywhere, Category = "Dropdown", meta = (AllowPrivateAccess = "true"))
	FName SelectedKey;

	UPROPERTY(EditAnywhere, Category = "Dropdown", meta = (AllowPrivateAccess = "true"))
	FText AccessibleLabel;

	FAcUiDropdownKeyEvent KeyChanged;
	FDelegateHandle PresentationRefreshHandle;
	/** Set while the dropdown changes its own selection, so the base class's broadcast is not the player's. */
	bool bSettingSelection = false;
	bool bShellFocusable = false;
	/** SetTextSize. */
	int32 TextSize = 0;
	/** Optional skin family overrides (SetSkinFamilies); None uses AcUiKitStyle's default drop families. */
	FName SkinFaceFamily;
	FName SkinListFamily;
	FName SkinRowFamily;
};
