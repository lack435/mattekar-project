#include "AcAuthoredMeshCollisionLibrary.h"
#include "AcAuthoredMeshCollision.h"

#include "Engine/StaticMesh.h"

int32 UAcAuthoredMeshCollisionLibrary::GetWantedCollisionLod(const UStaticMesh* Mesh)
{
	return Mesh ? AcAuthoredMeshCollision::WantedCollisionLod(*Mesh) : 0;
}
