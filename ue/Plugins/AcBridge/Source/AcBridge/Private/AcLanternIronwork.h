#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;
enum class EAcLanternFixing : uint8;

/** The ironwork that holds a house's wall lantern (#10175): the light slots' lanterns and retail's own share it. */
namespace AcLanternIronwork
{
	struct FPart
	{
		FSoftObjectPath Mesh;
		/** Above the lantern's own origin. */
		double OffsetCm = 0.0;
	};

	/** The pieces of one fixing; none for EAcLanternFixing::None. */
	TArray<FPart> Parts(EAcLanternFixing Fixing);
	/** Adds one piece to Lantern's actor, unregistered, for the caller to place, tag and register. */
	UStaticMeshComponent* Create(USceneComponent& Lantern, UStaticMesh& Mesh);
}
