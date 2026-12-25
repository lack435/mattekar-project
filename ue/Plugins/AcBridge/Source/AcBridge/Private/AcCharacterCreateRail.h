#pragma once

#include "Components/Widget.h"

#include "AcCharacterCreateRail.generated.h"

class UAcUiTabStrip;

/** The creator's step line (#9476): a gold line under the step names with a dot under each, filled for one done and large for the current one. */
UCLASS(NotBlueprintable)
class UAcCharacterCreateRail final : public UWidget
{
	GENERATED_BODY()

public:
	/** The strip whose tabs it marks. It is laid out before this line, so the dots are where this frame's tabs are. */
	void Follow(UAcUiTabStrip& InSteps);
	/** The steps the player has been to, a bit each. */
	void SetSeen(uint32 InSeen);

	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	TWeakObjectPtr<UAcUiTabStrip> Steps;
	uint32 Seen = 0;
	TSharedPtr<class SAcCharacterCreateRail> Rail;
};
