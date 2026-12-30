#include "AcDungeonDressing.h"

#include "AcBridgeLog.h"
#include "AcDrudgeHall.h"
#include "AcDungeonRegionMesh.h"
#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Math/IntVector.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"

static const FName DrudgeHallBoundTag(TEXT("MattekarDrudgeHallBound"));

void UAcDungeonDressing::AttachDrudgeHall(UStaticMeshComponent& Shell, UStaticMesh& Mesh)
{
	// Shallow dressing: the native wall stays drawn behind the panel and stays in Lumen as its proxy.
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, &Mesh,
		EAcPresentationLighting::SourceProxy))
	{
		NoteWorn(Mesh, &Shell);
		// The dungeon's own ambient, as the Drudge kit's linings take it.
		Addition->SetLightingChannels(true, true, Addition->LightingChannels.bChannel2);
		Addition->ComponentTags.Add(TEXT("MattekarDrudgeHall"));
		AcUtil::OptOutOfCameraCollision(*Addition);
	}
}

void UAcDungeonDressing::DressDrudgeHall(UStaticMeshComponent& Shell, const FAcEnvCell& Cell)
{
	const AcDrudgeHall::FCitadelPanels Citadel = AcDrudgeHall::CitadelPanels(Cell);
	uint32 Mask = Citadel.Slots ? Citadel.Slots : AcDrudgeHall::StyledSlots(Cell);
	if (!Mask || Shell.ComponentHasTag(DrudgeHallBoundTag))
	{
		return;
	}
	if (!bDrudgeHallRead)
	{
		// Read once: the streamer holds the cell until the kit's set has loaded (or failed).
		bDrudgeHallRead = true;
		UStaticMesh* Donor = Cast<UStaticMesh>(AcDrudgeHall::DonorPath().ResolveObject());
		AcDrudgeHall::FDonorLods Read;
		if (!Donor || Donor->GetNumLODs() != 4 || Donor->GetStaticMaterials().Num() != 1 || !Donor->GetMaterial(0) ||
			!AcDrudgeHall::ReadDonor(*Donor, Read))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("DrudgeHall: donor %s is missing or unreadable; hall walls stay native"),
				*AcDrudgeHall::DonorPath().ToString());
			return;
		}
		DrudgeHallDonor = Donor;
		DrudgeHallLods = MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>(MoveTemp(Read));
		const UStaticMesh* Floor = Cast<UStaticMesh>(AcDrudgeHall::FloorDonorPath().ResolveObject());
		AcDrudgeHall::FDonorLods ReadFloor;
		if (Floor && Floor->GetNumLODs() == 4 && AcDrudgeHall::ReadDonor(*Floor, ReadFloor))
		{
			DrudgeHallFloorLods = MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>(MoveTemp(ReadFloor));
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("DrudgeHall: floor donor %s is missing or unreadable; hall floors stay native"),
				*AcDrudgeHall::FloorDonorPath().ToString());
		}
		const UStaticMesh* Ceiling = Cast<UStaticMesh>(AcDrudgeHall::CeilingDonorPath().ResolveObject());
		AcDrudgeHall::FDonorLods ReadCeiling;
		if (Ceiling && Ceiling->GetNumLODs() == 4 && AcDrudgeHall::ReadDonor(*Ceiling, ReadCeiling))
		{
			DrudgeHallCeilingLods = MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>(MoveTemp(ReadCeiling));
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("DrudgeHall: ceiling donor %s is missing or unreadable; hall ceilings stay native"),
				*AcDrudgeHall::CeilingDonorPath().ToString());
		}
		const UStaticMesh* Doorway = Cast<UStaticMesh>(AcDrudgeHall::DoorwayDonorPath().ResolveObject());
		AcDrudgeHall::FDonorLods ReadDoorway;
		if (Doorway && Doorway->GetNumLODs() == 4 && AcDrudgeHall::ReadDonor(*Doorway, ReadDoorway))
		{
			DrudgeHallDoorwayLods = MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>(MoveTemp(ReadDoorway));
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("DrudgeHall: doorway donor %s is missing or unreadable; hall doorways keep the cut panel"),
				*AcDrudgeHall::DoorwayDonorPath().ToString());
		}
	}
	if (!DrudgeHallLods || !DrudgeHallDonor || (Citadel.Slots && (!DrudgeHallFloorLods || !DrudgeHallCeilingLods)))
	{
		return;
	}
	const uint32 FloorMask = AcDrudgeHall::FloorSlots(Cell);
	const uint32 CeilingMask = AcDrudgeHall::CeilingSlots(Cell);
	// Without its donor a floor or ceiling stays native; the walls are still dressed.
	Mask &= ~((DrudgeHallFloorLods ? 0u : FloorMask) | (DrudgeHallCeilingLods ? 0u : CeilingMask));
	if (!Mask)
	{
		return;
	}
	const uint32 Upper = AcDrudgeHall::UpperSlots(Cell);
	// A floor or ceiling is laid along the world's axes, so only cells that stand alike share one.
	const int32 Placement = (Citadel.Slots || (Mask & (FloorMask | CeilingMask))) ? AcDrudgeHall::FloorPlacement(Cell) : 0;
	// The two slots masks identify the finishes laid on this geometry. Reserve the low end of the
	// placement word for these meshes, clear of both signed hall grid indices (+/- four million).
	// Cells with a hanging-blocked doorway lintel (#10303) pack their blocked doorway mask into the
	// upper positive half (bit 30 set) so unblocked cells of the same shape keep sharing one cached mesh.
	const uint32 BlockedDoorways = Citadel.Slots ? 0u : AcDrudgeHall::BlockedDoorwayMask(Cell, Mask);
	const bool bTallUpper = AcDrudgeHall::UsesTallUpperPanel(Cell);
	const int32 HallKeyW = BlockedDoorways
		? static_cast<int32>((1u << 30) | ((BlockedDoorways & 0x7Fu) << 23) | (bTallUpper ? (1u << 22) : 0u) |
			(static_cast<uint32>(Placement) & 0x3FFFFFu))
		: (bTallUpper ? -1 - Placement : Placement);
	const FIntVector4 Key = Citadel.Slots
		? FIntVector4(Cell.ShapeKey, Citadel.Flagstones, Citadel.Timber, MIN_int32 + Placement)
		: FIntVector4(Cell.ShapeKey, Mask, Upper, HallKeyW);
	Shell.ComponentTags.Add(DrudgeHallBoundTag);
	if (const TObjectPtr<UStaticMesh>* Mesh = DrudgeHallMeshes.Find(Key))
	{
		// A cached null is a cell the panel could not cover: its walls stay native.
		if (*Mesh)
		{
			AttachDrudgeHall(Shell, **Mesh);
		}
		return;
	}
	const bool bBuilding = PendingDrudgeHall.Contains(Key);
	PendingDrudgeHall.FindOrAdd(Key).Add(&Shell);
	if (bBuilding)
	{
		return;
	}
	TWeakObjectPtr<UAcDungeonDressing> WeakThis(this);
	const TSharedRef<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> FloorSource = DrudgeHallFloorLods
		? DrudgeHallFloorLods.ToSharedRef() : MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>();
	const TSharedRef<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> CeilingSource = DrudgeHallCeilingLods
		? DrudgeHallCeilingLods.ToSharedRef() : MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>();
	const TSharedRef<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> DoorwaySource = DrudgeHallDoorwayLods
		? DrudgeHallDoorwayLods.ToSharedRef() : MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>();
	Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Cell, Mask, Upper, Source = DrudgeHallLods, FloorSource, CeilingSource, DoorwaySource,
		Generation = RegionGeneration]()
	{
		const double Begin = FPlatformTime::Seconds();
		TArray<FMeshDescription> Descriptions;
		Descriptions.SetNum(4);
		TArray<const FMeshDescription*> Lods;
		for (int32 Lod = 0; Lod < 4; ++Lod)
		{
			FProcMeshSection Section;
			if (!AcDrudgeHall::Build(Cell, Mask, Upper, *Source, *FloorSource, *CeilingSource, *DoorwaySource, Lod, Section) ||
				!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section, 1), Descriptions[Lod]))
			{
				break;
			}
			Lods.Add(&Descriptions[Lod]);
		}
		TSharedRef<AcHoltburgDetailMesh::FRenderData> Data = MakeShared<AcHoltburgDetailMesh::FRenderData>();
		if (Lods.Num() == 4)
		{
			*Data = AcHoltburgDetailMesh::BuildRenderData(Lods, 1, AcHoltburgDetailMesh::ECpuCopy::Shape);
		}
		const double Seconds = FPlatformTime::Seconds() - Begin;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Data, Seconds, Generation]()
		{
			if (UAcDungeonDressing* This = WeakThis.Get(); This && This->RegionGeneration == Generation)
			{
				This->FinishDrudgeHall(Key, MoveTemp(*Data), Seconds);
			}
		});
	});
}

void UAcDungeonDressing::FinishDrudgeHall(const FIntVector4& Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds)
{
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Waiting;
	if (!PendingDrudgeHall.RemoveAndCopyValue(Key, Waiting))
	{
		return;
	}
	if (RenderData.IsValid() && DrudgeHallDonor && DrudgeHallDonor->GetRenderData())
	{
		// A threshold is a fraction of the screen, so a cell of another size than the donor
		// needs it rescaled to swap at the donor's distance (docs/dungeon-lods.md).
		const FStaticMeshRenderData& Donor = *DrudgeHallDonor->GetRenderData();
		const float RadiusRatio = static_cast<float>(RenderData.Mesh->Bounds.SphereRadius / DrudgeHallDonor->GetBounds().SphereRadius);
		for (int32 Lod = 0; Lod < RenderData.Mesh->LODResources.Num(); ++Lod)
		{
			const float Threshold = Donor.ScreenSize[Lod].Default;
			RenderData.Mesh->ScreenSize[Lod].Default = Lod == 0 ? Threshold : Threshold * RadiusRatio;
		}
	}
	UMaterialInterface* Material = DrudgeHallDonor ? DrudgeHallDonor->GetMaterial(0) : nullptr;
	UStaticMesh* Mesh = RenderData.IsValid() && Material
		? AcHoltburgDetailMesh::Create(this, MoveTemp(RenderData), MakeArrayView(&Material, 1)) : nullptr;
	DrudgeHallMeshes.Add(Key, Mesh);
	if (!Mesh)
	{
		return;
	}
	NoteWorn(*Mesh, nullptr);
	for (const TWeakObjectPtr<UStaticMeshComponent>& Entry : Waiting)
	{
		if (UStaticMeshComponent* Shell = Entry.Get())
		{
			AttachDrudgeHall(*Shell, *Mesh);
		}
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("DrudgeHall: shape %08X mask %08X upper %08X placement %d, four LODs %d/%d triangles, worker %.1f ms"),
		static_cast<uint32>(Key.X), static_cast<uint32>(Key.Y), static_cast<uint32>(Key.Z), Key.W,
		Mesh->GetRenderData()->LODResources[0].GetNumTriangles(),
		Mesh->GetRenderData()->LODResources.Last().GetNumTriangles(), Seconds * 1000.0);
}
