#pragma once

#include "Components/Widget.h"

#include "AcCharacterCreateSkillMarks.generated.h"

/**
 * How far a skill is taken (#9476): two small diamonds, none, one or both of them filled, for untrained, trained and
 * specialized. The words are always beside them.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcCharacterCreateSkillMarks final : public UWidget
{
	GENERATED_BODY()

public:
	/** The proposal's level: 1 untrained, 2 trained, 3 specialized. */
	void SetLevel(uint32 InLevel);

	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	TSharedPtr<class SAcCharacterCreateSkillMarks> Marks;
	uint32 Level = 1u;
};
