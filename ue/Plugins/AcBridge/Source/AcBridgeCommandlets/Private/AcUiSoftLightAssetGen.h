#pragma once

#include "Commandlets/Commandlet.h"

#include "AcUiSoftLightAssetGen.generated.h"

/**
 * Generates the UI soft-light and scrim material, /Game/Mattekar/UI/M_UiSoftLight (#9908): a UI-domain
 * translucent material that paints continuous analytical rounded-box falloffs (EaseOut 1.7 and smoothstep) and
 * smooth edge scrims in a single quad with static screen-space triangular dither. /Game/Mattekar/UI is always
 * cooked (DefaultGame.ini), so the runtime load finds it in a packaged build.
 *
 * Run: run_commandlet AcBridgeCommandlets.AcUiSoftLightAssetGen
 */
UCLASS()
class UAcUiSoftLightAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
