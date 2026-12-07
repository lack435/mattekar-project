#pragma once

#include "Commandlets/Commandlet.h"

#include "AcItemDesaturateAssetGen.generated.h"

/**
 * Generates the UI-domain material an item slot draws a desaturated item's art layers with
 * (UAcUiItemSlot::SetDesaturated, #2408: an inactive effect pin reads in greys instead of dimmed
 * under a scrim). Slate has no desaturating draw effect (its disabled effect only fades alpha), so
 * each art layer is drawn through an instance of this material: the layer's texture (Art) mixed toward
 * its luminance by Desaturation and multiplied by Shade, times the brush tint (the slot's fade).
 *
 * Run: MattekarEditor-Cmd ue/Mattekar.uproject -run=AcItemDesaturateAssetGen
 */
UCLASS()
class UAcItemDesaturateAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
