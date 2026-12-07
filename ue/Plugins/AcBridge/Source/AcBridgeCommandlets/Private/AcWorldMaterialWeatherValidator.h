#pragma once

#include "EditorValidatorBase.h"
#include "AcWorldMaterialWeatherValidator.generated.h"

/**
 * Data validation for issue #2770: flags a lit world UMaterial saved (or validated) without the
 * weather stage, without its tier gates, or with a malformed or stale exemption. The engine runs
 * save-time validation after the save and reports to the Data Validation log; the importers'
 * hard stop is PromoteHoltburgMaterial, and the content sweep test catches anything else.
 */
UCLASS()
class UAcWorldMaterialWeatherValidator final : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;
	EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData,
		UObject* InAsset, FDataValidationContext& Context) override;
};
