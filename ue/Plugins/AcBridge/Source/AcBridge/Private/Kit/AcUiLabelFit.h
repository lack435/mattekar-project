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
	/**
	 * #7687: scale the label down only to fit the width, letting its line box reach past a short room (a glyph's
	 * line is much taller than its ink: Classic's square title-bar controls). C++ only.
	 */
	void SetFitsWidthOnly(bool bInFitsWidthOnly);

	//~ UVisual
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	TSharedPtr<SAcUiLabelFit> MyFit;
	bool bFitsWidthOnly = false;
};
