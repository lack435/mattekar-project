#pragma once

#include "AcDomain.h"
#include "AcWindDebugDomain.generated.h"

class UAcAssetLibrary;

/**
 * The wind debug overlay (`ac.WindDebug 1`): draws what the vegetation wind shader is fed this
 * frame. Every value is read back from MPC_AcWeather, the collection MF_AcBiomeMotion samples,
 * so the overlay cannot drift from the material.
 *
 * - A grid of arrows around the player shows the gust fronts every plant spring feels
 *   (AcWindField.ush) on the wind heading: a short blue arrow is the steady wind, and a front
 *   lengthens it toward red by its strength. AC_WIND_DEBUG logs the numbers once a second.
 * - Rings about the camera mark each class's distance fade: where it starts (0.55 R), where
 *   motion reaches zero (0.85 R) and the engine's WPO cutoff (R). Green is ground cover, cyan trees.
 * - Circles with arrows are the contact stamps that bend plants (yellow player, orange
 *   creatures); boxes are presses, brighter as they ease in: magenta for a resting object, cyan
 *   for a character parting the grass (its body and trail). The white circle around them all is
 *   what the shader tests first: grass outside it skips the presses.
 *
 * Registered after the weather, vegetation-wind and biome-dressing domains, which write the
 * parameters it reads.
 */
UCLASS()
class ACBRIDGE_API UAcWindDebugDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;

	/** World time of the next AC_WIND_DEBUG status line (once a second while on). */
	double NextStatusLogSeconds = 0.0;
};
