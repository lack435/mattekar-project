#pragma once

#include "Components/ContentWidget.h"

#include "AcUiLabelFit.generated.h"

class SAcUiLabelFit;

/**
 * ADR 0046 P3 kit: a kit button's label box (UAcUiButton's content). It asks for its label's own
 * size, and given less room than that it scales the label down uniformly to fit, in the same frame
 * (no scale remembered from an earlier paint, unlike UScaleBox), never up. The kit's label-fit rule.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcUiLabelFit final : public UContentWidget
{
	GENERATED_BODY()

public:
	//~ UVisual
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	TSharedPtr<SAcUiLabelFit> MyFit;
};
