#pragma once

#include "Components/Widget.h"

#include "AcUiChevron.generated.h"

/**
 * #9476: a drawn chevron, the content of an Icon-role button that steps to the previous or next thing. It takes the
 * button's foreground, as a label does, so it is quiet at rest and lifts under the pointer; one of many in a list may be
 * marked instead (SetMarksUsable), so that the steps still open stand out from the rest.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcUiChevron final : public UWidget
{
	GENERATED_BODY()

public:
	/** Before it is built. bInPointsRight: ">" rather than "<". Height in layout units. */
	void Configure(bool bInPointsRight, float InHeight);
	/** Before it is built: horn while its button can be used, and nearly gone while it cannot. */
	void SetMarksUsable(bool bInMarksUsable) { bMarksUsable = bInMarksUsable; }

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	bool bPointsRight = false;
	bool bMarksUsable = false;
	float Height = 24.0f;
};
