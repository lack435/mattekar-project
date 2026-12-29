#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcAssetLibrary.h"
#include "AcCore/AcDatLandScenery.h"
#include "AcDatMesh.h"
#include "AcDatRoomSurface.h"
#include "Algo/AnyOf.h"
#include "GameFramework/Actor.h"

// The trees, rocks and plants that grow by themselves on land the server changed (#10075). Player collision always
// grows them from the server's current DATs; so does this, wherever the prepared ones may stand elsewhere.

bool UAcWorldStreamer::GrowsFromDats(uint32 Word) const
{
	return State().DatScenery.Contains(Word);
}

bool UAcWorldStreamer::HaveScenesChanged() const
{
	// Every landblock may use a changed scene, and the Region says which scenes grow on which ground.
	return Algo::AnyOf(State().ChangedPortalRecords, [](uint32 Id) { return (Id >> 24) == 0x12 || Id == 0x13000000u; });
}

void UAcWorldStreamer::GrowDatScenery(uint32 Word, const AcCore::FDatLandBlock* Land, const AcCore::FDatLandBlockInfo& Info)
{
	const FString* Directory = FindWorldDatDirectory();
	TArray<FAcScenePlacement> Grown;
	if (!State().DatSceneryGenerator && Directory && !Directory->IsEmpty())
	{
		State().DatSceneryGenerator = MakeShared<AcCore::FDatLandScenery>(
			[Portal = std::filesystem::path(*(*Directory / TEXT("client_portal.dat")))](uint32_t Id, std::vector<uint8_t>& OutBytes)
			{ return AcDatRoom::ReadPortalRecord(Portal, Id, OutBytes); });
	}
	if (Land && State().DatSceneryGenerator)
	{
		constexpr uint32 GeneratedKind = 2u << 30; // as datpipe's PlacementBin numbers them
		for (const AcCore::FDatGrownObject& Object : State().DatSceneryGenerator->Grow(*Land, Info.Buildings))
		{
			const AcCore::FDatFrame& Frame = Object.Object.Position;
			const FQuat Rotation(Frame.X, Frame.Y, Frame.Z, Frame.W);
			if (Object.Object.Id && !Rotation.ContainsNaN() && Rotation.SizeSquared() > UE_SMALL_NUMBER)
			{
				Grown.Add({GeneratedKind | static_cast<uint32>(Grown.Num() + 1), Object.Object.Id,
					FVector(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z), Rotation.GetNormalized(), Object.Scale});
			}
		}
	}
	RetireScenery(Word);
	State().DatScenery.Add(Word, MoveTemp(Grown));
}

void UAcWorldStreamer::RetireDatScenery(uint32 Word)
{
	if (State().DatScenery.Remove(Word))
	{
		RetireScenery(Word);
	}
}

void UAcWorldStreamer::RetireScenery(uint32 Word)
{
	CancelPendingScenery(Word);
	State().SceneryDistinctModels.Remove(Word);
	TWeakObjectPtr<AActor> Actor;
	if (State().SceneryActors.RemoveAndCopyValue(Word, Actor))
	{
		RemoveStaticSnowBindings(Word, EAcStaticSnowSpatialKindV1::HismGroup);
		if (AActor* Existing = Actor.Get())
		{
			RetireActor(*Existing);
		}
		State().ScenerySetupMeshGenerations.Remove(Word);
	}
	MarkResidencyChanged(); // whether the landblock has scenery to wait for may differ now, built or not
	State().StreamSteadyKey = {};
}

void UAcWorldStreamer::RetireSceneryOf(TFunctionRef<bool(uint32 ModelId)> IsAffected)
{
	TSet<uint32> Built;
	State().SceneryActors.GetKeys(Built);
	for (const TPair<uint32, FAcPendingSceneryBuild>& Pending : State().PendingSceneryBuilds)
	{
		Built.Add(Pending.Key);
	}
	for (const uint32 Word : Built)
	{
		const TArray<FAcScenePlacement>* Placements = ResolveScenery(Word);
		if (Placements && Placements->ContainsByPredicate(
			[&IsAffected](const FAcScenePlacement& Placement) { return IsAffected(Placement.ModelId); }))
		{
			RetireScenery(Word);
		}
	}
}

const TArray<FAcScenePlacement>* UAcWorldStreamer::ResolveScenery(uint32 Word)
{
	if (const TArray<FAcScenePlacement>* Grown = State().DatScenery.Find(Word))
	{
		return Grown;
	}
	return UsesDatOutdoorTerrain(Word) ? nullptr :
		ResolvePlacementBlock(Word, State().SceneryBin, State().LandblockScenery);
}

UStaticMesh* UAcWorldStreamer::ResolveSceneryMesh(uint32 ModelId, bool* bOutPending)
{
	return ResolveSceneryMesh(ModelId, {}, bOutPending);
}

UStaticMesh* UAcWorldStreamer::ResolveSceneryMesh(
	uint32 ModelId, TOptional<uint32> PlacementVariant, bool* bOutPending)
{
	bool bPending = false;
	UStaticMesh* Mesh = ResolvePlacedMesh(ModelId, PlacementVariant, &bPending);
	if (bOutPending)
	{
		*bOutPending = bPending;
	}
	if (Mesh || bPending || !State().WorldDatOverlayGeneration ||
		Assets->IsSetupMeshEmptyByDesign(ModelId, PlacementVariant))
	{
		return Mesh;
	}
	// A model the server added has no prepared mesh at all.
	const FAcDatMesh* DatMesh = ResolveDatOutdoorMesh(ModelId);
	return DatMesh ? DatMesh->GetMesh() : nullptr;
}

bool UAcWorldStreamer::IsDatMesh(uint32 ModelId, const UStaticMesh& Mesh) const
{
	const TSharedPtr<FAcDatMesh>* DatMesh = State().DatOutdoorMeshes.Find(ModelId);
	return DatMesh && DatMesh->IsValid() && (*DatMesh)->GetMesh() == &Mesh;
}
