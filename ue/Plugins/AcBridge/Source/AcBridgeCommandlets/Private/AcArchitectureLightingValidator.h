#pragma once

#include "EditorValidatorBase.h"
#include "AcArchitectureLightingValidator.generated.h"

/** Save-time diagnostics also cover meshes saved outside the shared Python importer. */
UCLASS()
class UAcArchitectureLightingValidator final : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;
	EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData,
		UObject* InAsset, FDataValidationContext& Context) override;
};
