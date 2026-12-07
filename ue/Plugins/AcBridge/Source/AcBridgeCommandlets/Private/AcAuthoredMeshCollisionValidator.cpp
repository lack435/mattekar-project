#include "AcAuthoredMeshCollisionValidator.h"
#include "AcAuthoredMeshCollision.h"

#include "Engine/StaticMesh.h"

bool UAcAuthoredMeshCollisionValidator::CanValidateAsset_Implementation(const FAssetData& InAssetData,
	UObject* InObject, FDataValidationContext& InContext) const
{
	return Cast<UStaticMesh>(InObject) && AcAuthoredMeshCollision::IsInScope(InAssetData.PackageName.ToString());
}

EDataValidationResult UAcAuthoredMeshCollisionValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context)
{
	const FString Problem = AcAuthoredMeshCollision::Check(*CastChecked<UStaticMesh>(InAsset));
	if (!Problem.IsEmpty())
	{
		AssetFails(InAsset, FText::FromString(Problem));
		return EDataValidationResult::Invalid;
	}
	AssetPasses(InAsset);
	return EDataValidationResult::Valid;
}
