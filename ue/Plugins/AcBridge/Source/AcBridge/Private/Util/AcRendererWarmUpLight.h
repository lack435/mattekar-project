#pragma once

#include "Components/PrimitiveComponent.h"

#include "AcRendererWarmUpLight.generated.h"

/** One black light of the kind particles give off, for AcRendererPipelines::DrawOffscreenOnce. */
UCLASS(NotBlueprintable, Transient)
class UAcRendererWarmUpLight final : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	FPrimitiveSceneProxy* CreateSceneProxy() override;
	FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
};
