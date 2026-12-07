#pragma once

#include "CoreMinimal.h"
#include "AcCharacterSheetTypes.generated.h"

UENUM(BlueprintType)
enum class EAcCharacterSheetTab : uint8
{
	Summary = 0,
	Attributes = 1,
	Skills = 2,
	Augmentations = 3,
	Titles = 4,
	Property = 5,
};

UENUM()
enum class EAcCharacterSheetRowKind : uint8
{
	None = 0,
	Primary = 1,
	Vital = 2,
	Skill = 3,
	Augmentation = 4,
	Title = 8,
};
