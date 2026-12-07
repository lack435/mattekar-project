#pragma once

#include "EditorValidatorBase.h"
#include "AcReducedLodSectionsValidator.generated.h"

/**
 * Data validation for issues #3419 and #3424: flags a saved Rendition mesh whose reduced LODs drop or
 * reorder LOD0's material sections (see AcReducedLodSections). The engine runs it after each save and
 * reports to the Data Validation log; Validate Assets on /Game/Mattekar/Rendition audits anything saved
 * around it. Mattekar.Rendering.Presentation.ReducedLodsKeepSections tests the rule itself.
 */
UCLASS()
class UAcReducedLodSectionsValidator final : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;
	EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData,
		UObject* InAsset, FDataValidationContext& Context) override;
};
