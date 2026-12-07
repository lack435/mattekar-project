#include "AcAuthoredMeshTangents.h"

#include "Engine/StaticMesh.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

const FName AcAuthoredMeshTangents::MetadataTag(TEXT("Mattekar.HighPrecisionTangents"));

FString AcAuthoredMeshTangents::Check(UStaticMesh& Mesh)
{
	for (int32 Lod = 0; Lod < Mesh.GetNumSourceModels(); ++Lod)
	{
		if (!Mesh.GetSourceModel(Lod).BuildSettings.bUseHighPrecisionTangentBasis)
		{
			continue;
		}
		if (const FString* Reason = Mesh.GetPackage()->GetMetaData().FindValue(&Mesh, MetadataTag); Reason && !Reason->IsEmpty())
		{
			return FString();
		}
		return FString::Printf(TEXT("%s builds high-precision tangents on LOD %d, twice the tangent memory for a difference "
			"normal maps do not show. Clear use_high_precision_tangent_basis on every LOD, or tag the mesh %s with the "
			"reason it needs them (#4995)."), *Mesh.GetPathName(), Lod, *MetadataTag.ToString());
	}
	return FString();
}
