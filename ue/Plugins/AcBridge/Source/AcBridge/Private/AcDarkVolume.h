#pragma once

#include "HAL/Platform.h"
#include "Math/MathFwd.h"

class AActor;
class USceneComponent;
class UStaticMeshComponent;

/**
 * Darkness drawn as retail's darkness sprite was (M_AcDarkVolume over AcDarkVolume in AcGlow.ush,
 * built by ue/Tools/build_dark_volume.py), for retail's darkness cards (UAcGlowCardLightComponent,
 * #4635): a disc facing the camera's position that multiplies what a view sees through it by the light that gets
 * through, hidden behind nearer geometry and counted only where the card's cell shows, so stacked
 * cards darken together and a card in a shaft's mouth never darkens the room under it. The one owner
 * of its assets, the engine sphere's size, and the material's custom-data layout.
 */
namespace AcDarkVolume
{
	/** A dark volume component on Owner, attached to Parent, movable, without collision or shadow.
	 *  Not registered: the caller places it and calls RegisterComponent. Null when the engine sphere
	 *  or the material cannot load. */
	UStaticMeshComponent* Create(AActor& Owner, USceneComponent& Parent);
	/** The card's radius (its scale and the material's radius agree), the box (world cm) a view
	 *  counts it within, and its opacity in its middle (0 lets everything through, 1 nothing). */
	void SetShape(UStaticMeshComponent& Dark, float RadiusCm, const FBox& Cell, float Opacity);
}
