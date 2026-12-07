#pragma once

#include "Components/SkeletalMeshComponent.h"

#include "AcDefaultAnimatedSceneryComponent.generated.h"

class UAcCharacterPresentationDomain;
class UStaticMeshComponent;

/**
 * A placed setup's retail Setup.DefaultAnimation loop (windmill rotors, banners, orbiters) on its
 * runtime rig, plus retail's static-object SetOmega world-frame rotation. Every static placement
 * route uses it: instanced scenery, outdoor landblock objects and room statics.
 */
UCLASS()
class UAcDefaultAnimatedSceneryComponent final : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	UAcDefaultAnimatedSceneryComponent();

	/**
	 * Resolves ModelId's default animation on the runtime rig route. False when the setup has
	 * none, the route declines it (the caller keeps the static mesh) or it is still building
	 * (bOutPending; retry next tick).
	 */
	static bool ResolveDefaultAnimation(UAcCharacterPresentationDomain& Presentation, uint32 ModelId,
		FVector3f& OutAngularVelocity, bool& bOutPending);

	/** A new, unregistered component under Owner bound to ModelId's default loop; nullptr if binding fails. */
	static UAcDefaultAnimatedSceneryComponent* CreateBound(UAcCharacterPresentationDomain& Presentation,
		AActor& Owner, uint32 ModelId, const FVector3f& AngularVelocity);

	/**
	 * Presents this component in place of a placed static prop. The static mesh stays the source of
	 * camera/weather collision and placement but stops drawing; this attaches at its origin.
	 */
	void PresentOver(UStaticMeshComponent& Static);

	/**
	 * Procedural scenery only (an ambient orbiter, not a placed windmill): stop drawing, and so
	 * ticking, beyond the distance where it reads. Call once registered, when Bounds is valid.
	 */
	void LimitAmbientDrawDistance();

	/**
	 * Procedural scenery only, before registering: skin in the vertex shader and stay out of ray
	 * tracing, so no GPU skin cache entry is made (#4807). Thousands stream in, and each entry's
	 * buffers round up to 64 KB placed resources: about 192 KB of video memory for a two-quad bird.
	 */
	void OptOutOfSkinCache();

	/** Drawn (itself, or an authored child standing in for it) within the last second: the rig's
	 *  tick is wanted. An offscreen rig turns its own tick off; its owner wakes it on this. */
	bool WasDrawnRecently() const;

	/** A light on a bone can be visible even while this mesh is offscreen. */
	void SetPoseNeededByLights(bool bNeeded);

	void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool WasAttachedChildRecentlyRendered(float Seconds) const;

	FVector StaticAngularVelocity = FVector::ZeroVector;
	bool bPoseNeededByLights = false;
};
