#include "AcArchitectureLightingLibrary.h"
#include "AcArchitectureLighting.h"

#include "Engine/StaticMesh.h"

FString UAcArchitectureLightingLibrary::CheckDungeonMeshWinding(const UStaticMesh* Mesh)
{
	if (!Mesh) { return TEXT("Missing mesh"); }
	return AcArchitectureLighting::ShouldValidateWinding(*Mesh)
		? AcArchitectureLighting::CheckWinding(*Mesh) : FString();
}
