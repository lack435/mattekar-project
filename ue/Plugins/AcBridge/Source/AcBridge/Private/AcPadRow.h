#pragma once

#include "Components/ContentWidget.h"

#include "AcPadRow.generated.h"

class SAcPadRow;

/**
 * A row of controls that a gamepad takes as one (#10354): while the pad leads, the row itself holds the focus, and is lit
 * whole, instead of an arrow or a color in it. For the mouse and the keyboard it is only the box its controls stand in.
 * What left and right do to it is its owner's.
 */
UCLASS()
class UAcPadRow final : public UContentWidget
{
	GENERATED_BODY()

public:
	UAcPadRow(const FObjectInitializer& ObjectInitializer);

	//~ UWidget
	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void OnSlotAdded(UPanelSlot* InSlot) override;
	void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	TSharedPtr<SAcPadRow> Row;
};
