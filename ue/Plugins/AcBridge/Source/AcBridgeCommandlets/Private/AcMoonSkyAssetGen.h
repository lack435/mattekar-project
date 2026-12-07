#pragma once

#include "Commandlets/Commandlet.h"

#include "AcMoonSkyAssetGen.generated.h"

/**
 * Generates the Remastered moon disc material M_AcMoonRemastered (issue #1478,
 * ADR 0027 applied to the sky): the retail disc quad's art shaded as a sphere lit
 * from the client sun's sky direction -- a soft terminator and phases through the
 * night, an earthshine floor on the night side, and Alb'arel's atmosphere limb and
 * drifting haze on the lit limb only. AcLightingControllerMoons.cpp drives every
 * parameter live (SunDirDisc, TerminatorSoftness, Earthshine, DiscRadius,
 * AtmosphereStrength, AtmosphereTint, EmissiveBoost, Opacity, MoonTexture).
 *
 * The material is unlit translucent with Apply Fogging + per-pixel Apply Cloud
 * Fogging, exactly like the flat M_AcMoon parent, so aerial perspective dims a low
 * moon and the volumetric clouds draw over the disc (#1468, #1470).
 *
 * Run: run_commandlet name="AcBridgeCommandlets.AcMoonSkyAssetGen". Deterministic
 * and idempotent; re-run after editing the graph here and commit the .uasset.
 */
UCLASS()
class UAcMoonSkyAssetGenCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
