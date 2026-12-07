#pragma once

#include "HAL/Platform.h"

class AActor;
class USceneComponent;
class UStaticMeshComponent;
struct FLinearColor;

/**
 * Glowing air drawn as an additive volume (M_AcGlowSphere over AcGlow.ush, built by
 * ue/Tools/build_glow_sphere.py): the glow card stand-ins (UAcGlowCardLightComponent) and the
 * lava run (UAcLavaRunComponent) both draw it. The one owner of its assets, the engine sphere's
 * size, and the material's custom-data layout (#4123), so a caller sets a glow's look, never
 * raw indices.
 */
namespace AcGlowSphere
{
	/** A glow sphere component on Owner, attached to Parent, movable, without collision or shadow.
	 *  Not registered: the caller places it and calls RegisterComponent. Null when the engine
	 *  sphere or the material cannot load. */
	UStaticMeshComponent* Create(AActor& Owner, USceneComponent& Parent);
	/** The glow's radius (its scale and the material's radius agree), colour (already multiplied
	 *  by its strength) and noise seed. */
	void SetShape(UStaticMeshComponent& Glow, float RadiusCm, const FLinearColor& Colour, float Seed);
	/** The drift clock the material's noise runs on (seconds times the drift rate). */
	void SetDrift(UStaticMeshComponent& Glow, double Drift);
}
