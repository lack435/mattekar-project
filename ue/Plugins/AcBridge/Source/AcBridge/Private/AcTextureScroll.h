#pragma once

#include "Math/Vector2D.h"

class AActor;
class UPrimitiveComponent;

/**
 * Retail texture scrolling (the TextureVelocity hook a setup's DefaultScript fires: CPhysicsObj::SetTextureVelocity
 * 0x5106F0, advanced every tick by CPhysics::UpdateTexVelocity 0x50A2F0). The Mag-Ma! lava floor, the acid sheets
 * and a few placed lava floors slide their texture this way. The runtime content masters offset retail's UVs by
 * frac(Time x rate), the rate read from two custom primitive data slots, so a scrolling object never changes the
 * material instances other meshes share; a primitive with no rate set reads zero and stays still.
 */
namespace AcTextureScroll
{
	/** The custom primitive data slots the runtime content masters read the U and V rates from. */
	inline constexpr int32 URateIndex = 8;
	inline constexpr int32 VRateIndex = 9;

	/** Scroll Component's texture at Rate (UV repeats per second); zero stops it. Writes only on a change. */
	void Apply(UPrimitiveComponent& Component, const FVector2f& Rate);
	/** The same for every static mesh Actor draws its setup with (its particles excepted). */
	void ApplyToActor(AActor& Actor, const FVector2f& Rate);
	/** The rate Component scrolls at now. */
	FVector2f Get(const UPrimitiveComponent& Component);
}
