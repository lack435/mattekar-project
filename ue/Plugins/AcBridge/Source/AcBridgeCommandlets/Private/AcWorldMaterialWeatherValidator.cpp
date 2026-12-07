#include "AcWorldMaterialWeatherValidator.h"
#include "AcWorldMaterialWeather.h"

#include "Materials/Material.h"

bool UAcWorldMaterialWeatherValidator::CanValidateAsset_Implementation(const FAssetData& InAssetData,
	UObject* InObject, FDataValidationContext& InContext) const
{
	const UMaterial* Material = Cast<UMaterial>(InObject);
	return Material && AcWorldMaterialWeather::IsInScope(*Material, InAssetData.PackageName.ToString());
}

EDataValidationResult UAcWorldMaterialWeatherValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context)
{
	const FString Problem = AcWorldMaterialWeather::Check(*CastChecked<UMaterial>(InAsset),
		InAssetData.PackageName.ToString());
	if (!Problem.IsEmpty())
	{
		AssetFails(InAsset, FText::FromString(Problem));
		return EDataValidationResult::Invalid;
	}
	AssetPasses(InAsset);
	return EDataValidationResult::Valid;
}
