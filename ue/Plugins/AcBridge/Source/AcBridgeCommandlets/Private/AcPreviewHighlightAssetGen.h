#pragma once

#include "Commandlets/Commandlet.h"

#include "AcPreviewHighlightAssetGen.generated.h"

/**
 * Generates the character preview's part highlight, /Game/Mattekar/UI/M_PreviewHighlight: an unlit additive surface
 * material (skeletal and static meshes) that lights a figure's parts under the paper doll's pointer and flashes the
 * parts a selected item covers, as retail's part selection lighting does (gmPaperDollUI ApplyPartSelectionLighting).
 * It glows warm, brightest at the silhouette, by its Intensity parameter, and sits a hair off the surface it lights
 * (a posed copy of the figure, or an armour piece's overlay) so it never fights it for depth. /Game/Mattekar/UI is
 * always cooked (DefaultGame.ini), so the runtime load finds it in a packaged build.
 *
 * Run: run_commandlet AcBridgeCommandlets.AcPreviewHighlightAssetGen
 */
UCLASS()
class UAcPreviewHighlightAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
