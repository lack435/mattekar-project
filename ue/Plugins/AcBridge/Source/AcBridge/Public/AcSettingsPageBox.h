#pragma once

#include "Components/VerticalBox.h"
#include "Containers/ArrayView.h"
#include "Framework/Text/TextRange.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AcSettingsPageBox.generated.h"

class SAcSettingsPageBox;
class UTextBlock;

/** The parts of a text block to mark, and the text they were found in. */
struct FAcSettingsTextMarks
{
	TWeakObjectPtr<UTextBlock> Text;
	FString Shown;
	TArray<FTextRange> Ranges;
};

/**
 * A vertical box that can lay out some of its children in an order of its own (Settings' search, #9542). The other
 * children take no room and are neither painted nor hit, but keep their place, their Slate and their own visibility,
 * so showing all of them again puts the box back exactly. Its children are only ever added at the end or all removed;
 * removing any shows all again.
 */
UCLASS()
class UAcSettingsPageBox final : public UVerticalBox
{
	GENERATED_BODY()

public:
	/** Lay out only the children at these indices, in this order. */
	void ShowOnly(TConstArrayView<int32> Children);
	void ShowAll();
	bool IsFiltered() const { return bFiltered; }
	/** The box itself may hold the keyboard, for a gamepad on its rows (AcSettingsPadPane.h). */
	void SetTakesKeyboard(bool bInTakesKeyboard);
	/** The children laid out now, in order. */
	TArray<UWidget*> GetShownChildren() const;
	/**
	 * Draw a plate in this color behind these parts of text blocks anywhere under the box, until the next call. (A text
	 * block's own highlight marks one string only.)
	 */
	void SetMarks(TArray<FAcSettingsTextMarks> InMarks, const FLinearColor& Color);
	const TArray<FAcSettingsTextMarks>& GetMarks() const { return Marks; }

protected:
	//~ UPanelWidget
	void OnSlotRemoved(UPanelSlot* InSlot) override;
	//~ UWidget
	TSharedRef<SWidget> RebuildWidget() override;
	void ReleaseSlateResources(bool bReleaseChildren) override;

private:
	TArray<int32> Shown;
	bool bFiltered = false;
	bool bTakesKeyboard = false;
	TArray<FAcSettingsTextMarks> Marks;
	FLinearColor MarkColor = FLinearColor::Transparent;
	TSharedPtr<SAcSettingsPageBox> PageBox;
};
