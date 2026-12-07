#pragma once

#include "Commandlets/Commandlet.h"

#include "AcPreviewFigureAssetGen.generated.h"

/**
 * Generates the character preview's figure material, /Game/Mattekar/UI/M_PreviewFigure: a UI material that sets
 * the figure (UAcCharacterPreviewStage's scene-colour capture, coverage inverted in alpha) straight onto the
 * page under it. It exposes and tonemaps the capture's colour and composites it premultiplied, so the figure
 * has no backdrop or box of its own and the light of its own particles adds over the page. /Game/Mattekar/UI is
 * always cooked (DefaultGame.ini), so the runtime soft load finds it in a packaged build.
 *
 * Run: run_commandlet AcBridgeCommandlets.AcPreviewFigureAssetGen
 */
UCLASS()
class UAcPreviewFigureAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
