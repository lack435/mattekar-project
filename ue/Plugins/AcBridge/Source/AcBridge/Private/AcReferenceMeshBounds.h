#pragma once

#include "Engine/AssetUserData.h"
#include "Math/BoxSphereBounds.h"
#include "AcReferenceMeshBounds.generated.h"

/** The reference box saved before a runtime mesh's culling bounds first grow. */
UCLASS(Transient)
class UAcReferenceMeshBounds final : public UAssetUserData
{
	GENERATED_BODY()

public:
	void Initialize(const FBoxSphereBounds& InBounds) { Bounds = InBounds; }
	const FBoxSphereBounds& GetBounds() const { return Bounds; }

private:
	FBoxSphereBounds Bounds{ForceInit};
};
