#pragma once

#include "Commandlets/Commandlet.h"

#include "AcStarSkyAssetGen.generated.h"

/**
 * Generates the night-sky materials (issue #1832), all additive unlit with Apply Fogging +
 * per-pixel Apply Cloud Fogging like the moon parents, so aerial perspective dims low layers and
 * the volumetric clouds cover them:
 *  - M_AcStars: the retail star tile on the half-box (Classic / Restored; AcSkyStars.cpp);
 *  - M_AcSkyStarsRemastered: the authored catalogue as screen-constant twinkling points;
 *  - M_AcSkyDust: the authored galactic band on the sky sphere;
 *  - M_AcSkyMeteor: a shooting star's streak (the last three: AcRemasteredSky.cpp);
 * plus one translucent unlit parent at full opacity, fogged like any surface:
 *  - M_AcHorizonFill: the horizon sky on the ring past the streamed ground (AcHorizonFill.cpp).
 * The four night-sky layers draw after depth of field, sharp like the moons (see
 * AcDepthOfField::ApplySkyTranslucency); the horizon fill stays before it, blurred with the far
 * ground it meets.
 *
 * Run: run_commandlet name="AcBridgeCommandlets.AcStarSkyAssetGen". Deterministic and
 * idempotent; re-run after editing the graph here and commit the .uasset.
 */
UCLASS()
class UAcStarSkyAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
