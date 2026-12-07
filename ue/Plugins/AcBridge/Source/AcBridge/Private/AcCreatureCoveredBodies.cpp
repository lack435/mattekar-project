#include "AcCreatureCoveredBodies.h"
#include "AcCharacterLod.h"
#include "AcBridgeLog.h"
#include "AcWornGarments.h"
#include "Engine/SkeletalMesh.h"

USkeletalMesh* FAcCreatureCoveredBodies::Find(const FAcCreaturePilotSplit& Body, USkeletalMesh& BodyMesh,
	const FString& Directory, uint64 WornParts, TConstArrayView<int32> BoneParts, bool& bOutNothingLeft)
{
	bOutNothingLeft = false;
	if (WornParts == 0 || !BodyMesh.GetSkeleton())
	{
		return &BodyMesh;
	}
	if (WhollyCovered.Contains(WornParts))
	{
		bOutNothingLeft = true;
		return nullptr;
	}
	if (const TObjectPtr<USkeletalMesh>* Found = Meshes.Find(WornParts))
	{
		return *Found;
	}
	const FAcRuntimeSkeletalMeshData Covered = AcWornGarments::CoverBody(Body.Render, BoneParts, WornParts);
	TArray<FAcRuntimeSkeletalMeshData> CoveredLevels;
	for (const FAcRuntimeSkeletalMeshData& Level : Body.Coarser)
	{
		// A level the cut leaves empty would end the chain early; the finer levels still draw.
		FAcRuntimeSkeletalMeshData CoveredLevel = AcWornGarments::CoverBody(Level, BoneParts, WornParts);
		if (CoveredLevel.Indices.IsEmpty()) { break; }
		CoveredLevels.Add(MoveTemp(CoveredLevel));
	}
	if (Covered.Indices.IsEmpty())
	{
		WhollyCovered.Add(WornParts);
		bOutNothingLeft = true;
		return nullptr;
	}
	TArray<UMaterialInterface*> Materials;
	for (const FSkeletalMaterial& Material : BodyMesh.GetMaterials())
	{
		Materials.Add(Material.MaterialInterface);
	}
	FString Error;
	USkeletalMesh* Mesh = AcCharacterLod::BuildMesh(Covered, CoveredLevels, Body.Lods, Materials, BodyMesh.GetSkeleton(), Error);
	if (!Mesh)
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT %s draws whole under worn parts 0x%llX: %s"),
			*Directory, WornParts, *Error);
		Mesh = &BodyMesh;
	}
	else
	{
		FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, BodyMesh.GetBounds().GetBox());
	}
	Meshes.Add(WornParts, Mesh);
	return Mesh;
}

void FAcCreatureCoveredBodies::Reset()
{
	Meshes.Reset();
	WhollyCovered.Reset();
}
