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
 * button with its arrow; the open list's chosen row sits on the selection plate. It never takes
 * keyboard focus, so in-world the keyboard stays with the game; a click opens it.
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
};
