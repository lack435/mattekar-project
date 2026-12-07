#include "AcArchitectureLightingValidator.h"
#include "AcArchitectureLighting.h"

#include "Engine/StaticMesh.h"

bool UAcArchitectureLightingValidator::CanValidateAsset_Implementation(const FAssetData& InAssetData,
	UObject* InObject, FDataValidationContext& InContext) const
{
	const UStaticMesh* Mesh = Cast<UStaticMesh>(InObject);
	return Mesh && AcArchitectureLighting::ShouldValidateWinding(*Mesh);
}

EDataValidationResult UAcArchitectureLightingValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context)
{
	if (const FString Problem = AcArchitectureLighting::CheckWinding(*CastChecked<UStaticMesh>(InAsset)); !Problem.IsEmpty())
	{
		AssetFails(InAsset, FText::FromString(Problem));
		return EDataValidationResult::Invalid;
	}
	AssetPasses(InAsset);
	return EDataValidationResult::Valid;
}
