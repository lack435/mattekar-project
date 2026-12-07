#include "AcReducedLodSectionsValidator.h"
#include "AcReducedLodSections.h"

#include "Engine/StaticMesh.h"

bool UAcReducedLodSectionsValidator::CanValidateAsset_Implementation(const FAssetData& InAssetData,
	UObject* InObject, FDataValidationContext& InContext) const
{
	return Cast<UStaticMesh>(InObject) && InAssetData.PackageName.ToString().StartsWith(TEXT("/Game/Mattekar/Rendition/"));
}

EDataValidationResult UAcReducedLodSectionsValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context)
{
	const FString Problem = AcReducedLodSections::Check(*CastChecked<UStaticMesh>(InAsset));
	if (!Problem.IsEmpty())
	{
		AssetFails(InAsset, FText::FromString(Problem));
		return EDataValidationResult::Invalid;
	}
	AssetPasses(InAsset);
	return EDataValidationResult::Valid;
}
