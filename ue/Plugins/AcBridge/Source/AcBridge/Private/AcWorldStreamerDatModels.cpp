#include "AcWorldStreamer.h"

#include "AcDatMesh.h"
#include "AcDatStaticModel.h"
#include "AcRuntimeStaticMesh.h"
#include "Misc/App.h"

const FAcDatMesh* UAcWorldStreamer::ResolveDatOutdoorMesh(uint32 ModelId)
{
	if (const TSharedPtr<FAcDatMesh>* Cached = DatOutdoorMeshes.Find(ModelId))
	{
		return Cached->Get();
	}
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty() || !FApp::CanEverRender())
	{
		return nullptr;
	}
	TSharedPtr<FAcDatMesh>& Cached = DatOutdoorMeshes.Add(ModelId);
	const std::filesystem::path Portal(*(*Directory / TEXT("client_portal.dat")));
	FAcRuntimeStaticMeshData Geometry;
	if (AcDatStaticModel::ReadGeometry(Portal, ModelId, Geometry))
	{
		TSharedPtr<FAcDatMesh> Mesh = MakeShared<FAcDatMesh>();
		Mesh->Build(*this, Portal, Geometry, ModelId);
		if (Mesh->GetMesh())
		{
			Cached = MoveTemp(Mesh);
		}
	}
	return Cached.Get();
}

void UAcWorldStreamer::InvalidateDatOutdoorMeshes()
{
	if (DatOutdoorMeshes.IsEmpty())
	{
		return;
	}
	for (const TPair<uint32, FDatOutdoorBlock>& Block : DatOutdoorBlocks)
	{
		if (Block.Value.Placements.ContainsByPredicate([this](const FAcScenePlacement& Placement)
			{ return DatOutdoorMeshes.Contains(Placement.ModelId); }))
		{
			RetireDatOutdoorPlacements(Block.Key);
		}
	}
	DatOutdoorMeshes.Reset();
}
