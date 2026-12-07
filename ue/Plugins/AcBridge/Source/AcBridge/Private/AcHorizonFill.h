#pragma once

#include "UObject/Object.h"

#include "AcHorizonFill.generated.h"

class AActor;
class UMaterialInterface;
class UProceduralMeshComponent;
class UWorld;

/**
 * Fills the view below the horizon past the streamed ground. The ground window (AcGroundWindow,
 * the Landscape quality) ends ~1.7-2.4 km out at its corners; looking down a valley, the sliver between that edge and the true horizon showed the
 * SkyAtmosphere's own planet ground, near-black in every weather and outside the fog cutoff. An
 * open ring follows the view just past the window, sized to it, from eye level down; M_AcHorizonFill draws the
 * atmosphere's luminance just above the horizon in each direction, and the ring sits inside the
 * weather fog cutoff, so fog and haze cover it exactly like the distant ground in front of it.
 * Presentation only: no collision, shadow or indirect lighting.
 */
UCLASS()
class UAcHorizonFill final : public UObject
{
	GENERATED_BODY()

public:
	/** One frame: centre the ring on the render viewpoint; hidden when !bOutdoors, ac.weather.HorizonFill 0,
	 *  or the view is too far from the player (whose landblock centres the streamed ground) for the
	 *  ring to stay behind it. */
	void Update(UWorld& World, bool bOutdoors, const FVector& PlayerLocation);
	void Hide();
	/** The ring's geometry at RadiusCm around the view, wound to face it (#4730). */
	static void BuildRing(double RadiusCm, TArray<FVector>& OutVerts, TArray<int32>& OutTris, TArray<FVector>& OutNormals);

private:
	bool EnsureRig(UWorld& World);

	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Ring = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> RingMaterial = nullptr;
	/** The radius the ring's vertices were built for; -1 = none yet. */
	double BuiltRadiusCm = -1.0;
	bool bRigFailed = false;
};
