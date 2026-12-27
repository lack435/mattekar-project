#pragma once

#include "UObject/Object.h"
#include "AcCharacterSceneLights.generated.h"

class AActor;
class ULocalFogVolumeComponent;
class UPointLightComponent;
class USpotLightComponent;
class UWorld;
struct FAcCharacterSceneSpot;
struct FAcComposedLook;

/**
 * The portrait light of a character scene (#9476): a warm key, soft fills for the body and the boots, and a
 * warm and a cool rim from behind. Only the figure takes those (a lighting channel the ground lacks, a reach that ends just past it, no
 * bounce). Two more fall on the place: a faint pool where the figure stands, and the spot's own glow where it has one.
 */
UCLASS()
class UAcCharacterSceneLights final : public UObject
{
	GENERATED_BODY()

public:
	/** Once a frame. Feet: where the figure stands. KeySide: 1 for the key at the camera's right, -1 for its left, between
	 *  them on its way. Metering: MeterFigure's, for the lights on the figure's front. bShadowed: the light behind the
	 *  figure alone.
	 *  ExposureScale: the lighting controller's, so it reads alike by day and night. */
	void Update(
		UWorld& World, const FVector& Feet, const FAcCharacterSceneSpot& Spot, double KeySide, float Metering,
		bool bShadowed, float ExposureScale);
	/** How much more of the front light Look takes than a fair-skinned person: a photographer lights a dark face longer.
	 *  CloseUp: how far the camera is in on the face, where only the palest skin is still made up for. */
	static float MeterFigure(const FAcComposedLook& Look, float CloseUp);
	/** Has Actor's meshes take this light alone, none of the place's lamps, so that the figure looks the same whether its
	 *  place stands yet or not; writes custom depth while the veil hides the place. */
	static void Receive(AActor& Actor, bool bCustomDepth = true);
	/** Updates custom-depth writes on Actor's primitives only when the state changes (#9738). */
	static void SetCustomDepth(AActor& Actor, bool bEnabled);
	/** The transient actor owning the scene's figure lights, glows and haze; null before first Update or after Clear. */
	const AActor* GetRig() const { return Rig; }
	void Clear();

private:
	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig;
	UPROPERTY(Transient)
	TArray<TObjectPtr<USpotLightComponent>> Lights;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> Glows;
	UPROPERTY(Transient)
	TObjectPtr<ULocalFogVolumeComponent> Haze;
};
