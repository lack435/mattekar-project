#pragma once

#include "EditorValidatorBase.h"
#include "AcAuthoredMeshCollisionValidator.generated.h"

/**
 * Data validation for issue #2804: flags a saved authored mesh whose body setup would leave the
 * camera-traceable triangles out of the cook (see AcAuthoredMeshCollision). The engine runs
 * save-time validation after the save and reports to the Data Validation log; Validate Assets on
 * /Game/Mattekar/Rendition audits anything saved around it.
 */
UCLASS()
class UAcAuthoredMeshCollisionValidator final : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;
	EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData,
		UObject* InAsset, FDataValidationContext& Context) override;
};
