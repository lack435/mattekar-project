#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;

namespace AcBiomeP2AssetGenPrivate
{
	UStaticMesh* BuildAuthoredMesh(
		const TCHAR* AssetName, UMaterialInterface* Material,
		const TCHAR* SourceDirectory, const TCHAR* SourceFile,
		const TCHAR* ExpectedAssetId, double ExpectedAuthoredRevision,
		const FVector3f& ImportScale = FVector3f(1.0f), bool bPreserveLinearShaderColors = false);
}
