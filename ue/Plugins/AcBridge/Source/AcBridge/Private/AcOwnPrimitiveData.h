#pragma once

#include "AcParticlePresentation.h"
#include "Components/PrimitiveComponent.h"
#include "UObject/NameTypes.h"

/**
 * Meshes whose custom primitive data is their own material's layout: a particle primitive, the lying
 * snow on a roof (slot 0 its weight), and the volumes the effects draw on the engine sphere (the glow sphere, the darkness volume, the haze
 * lens), whose slots carry colour, radius, seed and the like. The passes that write one shared slot
 * onto every mesh of an actor -- the interior ambient (slot 1) and the fixture glow (slot 0) -- leave
 * them alone. Written onto a glow sphere in a building, the ambient was its green and the glow card
 * stand-ins burned saturated green (MATTEKAR-11, MATTEKAR-7).
 */
namespace AcOwnPrimitiveData
{
	inline const FName Tag(TEXT("MattekarOwnPrimitiveData"));

	/** Marks Mesh as one whose custom data its own owner writes. */
	inline void Mark(UPrimitiveComponent& Mesh)
	{
		Mesh.ComponentTags.AddUnique(Tag);
	}

	/** Whether Mesh's custom data is its own layout, which no shared pass may write. */
	inline bool IsOwned(const UPrimitiveComponent& Mesh)
	{
		return Mesh.IsA<UAcParticlePrimitive>() || Mesh.ComponentHasTag(Tag);
	}
}
