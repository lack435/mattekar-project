#pragma once

#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "UObject/ObjectPtr.h"

class AActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UObject;

/**
 * A spell aura's sheen (#4742 S5; docs/spell-effects.md "Auras"): the look's overlay material on the body the aura
 * plays on, so the spell shows on the one it lands on as well as about them. The material draws the whole of it (a band
 * of light that climbs or sinks along the body, in the spell's colour) from what is set here, and is dark again by
 * AcSpellAuraSheen::Seconds.
 */
namespace AcSpellAuraSheen
{
	/** The overlay comes off once the aura has played this long (seconds): a sheen material is dark before then. */
	inline constexpr double Seconds = 4.0;

	/** An instance of Material owned by Outer, in Tint (linear) at the spell's Level (0..1) for a body HeightCm tall
	 *  (world cm); bLaidOver when the spell's colour is a surface's, laid over the body, and not a light's (a sheen
	 *  that can darken reads it as LaidOver). */
	UMaterialInstanceDynamic* Create(UMaterialInterface& Material, UObject& Outer, const FLinearColor& Tint, float Level,
		float HeightCm, bool bLaidOver);

	/** Where the body's feet are now (world) and how long the aura has played (seconds). */
	void Drive(UMaterialInstanceDynamic& Sheen, const FVector& Feet, float AgeSeconds);

	/** The box round Actor's body (world): the meshes that draw it, and nothing an effect playing on it draws (a
	 *  retail particle's quad, another aura's system), which would size the next spell to the last one's swarm.
	 *  Invalid when it has no body mesh. */
	FBox GetBodyBounds(const AActor& Actor);

	/** How tall Actor's body stands above its feet (its origin), world cm, within what an aura is sized to (60 to
	 *  800); a person's 180 when it has no body mesh. */
	double GetBodyHeightCm(const AActor& Actor);

	/** Sheen onto every mesh of Actor's body that wears no overlay or another aura's sheen (an instance of one of
	 *  Sheens): a body shows one sheen, the caller's, which is the newest spell to land on it. Any other overlay a
	 *  mesh carries (a highlight, a frost) it keeps. Every frame, so a mesh the mirror adds while it plays (a part
	 *  swap) takes it too. */
	void Apply(AActor& Actor, UMaterialInstanceDynamic& Sheen, TConstArrayView<TObjectPtr<UMaterialInterface>> Sheens);

	/** Sheen off every mesh of Actor that wears it. */
	void Clear(AActor& Actor, const UMaterialInstanceDynamic& Sheen);
}
