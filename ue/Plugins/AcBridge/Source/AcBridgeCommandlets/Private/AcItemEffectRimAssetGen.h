#pragma once

#include "Commandlets/Commandlet.h"

#include "AcItemEffectRimAssetGen.generated.h"

/**
 * Generates the UI-domain material that renders the item-icon magical/elemental
 * status as a colored rim traced around the item's own silhouette (ADR 0027 P3).
 *
 * Retail composites the effect as a distinct pre-colored gradient (portal DAT
 * DidMapper 0x25000009) shaped by the item art's alpha contour. Mattekar had been
 * drawing that gradient as a flat full-tile layer (indistinguishable from the
 * underlay), so the silhouette-hugging outline -- critical "which item is on fire"
 * information -- was lost. This material takes the base-art alpha as the shape and
 * the mapped effect gradient as the color, so the outline reads at any icon
 * resolution and needs no re-cook.
 */
UCLASS()
class UAcItemEffectRimAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
