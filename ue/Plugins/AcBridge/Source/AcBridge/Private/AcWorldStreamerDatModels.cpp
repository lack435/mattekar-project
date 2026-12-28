#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcDatMesh.h"
#include "AcDatStaticModel.h"
#include "AcRuntimeStaticMesh.h"
#include "Misc/App.h"

const FAcDatMesh* UAcWorldStreamer::ResolveDatOutdoorMesh(uint32 ModelId)
{
	if (const TSharedPtr<FAcDatMesh>* Cached = State().DatOutdoorMeshes.Find(ModelId))
	{
		return Cached->Get();
	}
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty() || !FApp::CanEverRender())
	{
		return nullptr;
	}
	TSharedPtr<FAcDatMesh>& Cached = State().DatOutdoorMeshes.Add(ModelId);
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
	if (State().DatOutdoorMeshes.IsEmpty())
	{
		return;
	}
	for (const TPair<uint32, FAcDatOutdoorBlock>& Block : State().DatOutdoorBlocks)
	{
		if (Block.Value.Placements.ContainsByPredicate([this](const FAcScenePlacement& Placement)
			{ return State().DatOutdoorMeshes.Contains(Placement.ModelId); }))
		{
			RetireDatOutdoorPlacements(Block.Key);
		}
	}
	RetireSceneryOf([this](uint32 ModelId) { return State().DatOutdoorMeshes.Contains(ModelId); });
	State().DatOutdoorMeshes.Reset();
}
