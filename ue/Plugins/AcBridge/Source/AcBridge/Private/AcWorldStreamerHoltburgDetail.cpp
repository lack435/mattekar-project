// ============================================================================
// Holtburg building detail: the generated visual mesh over each large A9B4 building shell.
// Building it synchronously at spawn cost 17-119 ms per shell on the game thread (about 600 ms
// per Holtburg stream-in). The shell is now captured at spawn; its geometry and render data are
// built on a worker thread from that copy, and the mesh is created and attached one model per
// tick. Shells of a model still building wait on its job, and the built mesh is kept per model
// so a block that streams back in pays only the attach.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcPlacedContent.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerState.h"
#include "AcSurfaceWeatherService.h"
#include "AcWorldSet.h"
#include "AcDatRoomSurface.h"
#include "AcRetailBuildingShells.h"
#include "AcCandethMarket.h"
#include "AcCandethWaylights.h"
#include "AcGharundimCave.h"
#include "AcSandEntrance.h"
#include "AcHoltburgBuildings.h"
#include "AcHoltburgDetailStreamer.h"
#include "AcGeneralStore.h"
#include "AcAncientSanctuary.h"
#include "AcTowerHouse.h"
#include "AcArcanum.h"
#include "AcCottageInterior.h"
#include "AcHoltburgBronze.h"
#include "AcTraderShack.h"
#include "AcDryreachCottage.h"
#include "AcLogCottage.h"
#include "AcCanvasPavilion.h"
#include "AcSharedFortifications.h"
#include "AcCastleFortifications.h"
#include "AcRiverBridge.h"
#include "AcHoltburgInteriors.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHoltburgSurrounds.h"
#include "AcTownDecorationAssets.h"
#include "AcCragstoneStructures.h"
#include "AcGharundimBazaar.h"
#include "AcGharundimTerrace.h"
#include "AcGharundimSmith.h"
#include "AcGharundimF38.h"
#include "AcGharundimArcanum.h"
#include "AcGharundimTowerHouse.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoInn.h"
#include "AcShoBlackSwan.h"
#include "AcShoTower.h"
#include "AcShoGrocer.h"
#include "AcShoArcanum.h"
#include "AcShoArcanumB.h"
#include "AcShoArcanumC.h"
#include "AcShoJeweler.h"
#include "AcShoFletcher.h"
#include "AcShoScribe.h"
#include "AcShoGate.h"
#include "AcShoFences.h"
#include "AcGharundimTent.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"

void UAcWorldStreamer::FinishHoltburgBuilding(UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock)
{
	if (UAcCandethWaylights::Supports(Landblock, ModelId))
	{
		UAcCandethWaylights::Attach(Source, ModelId);
		return;
	}
	if (AcCandethMarket::Supports(Landblock, ModelId))
	{
		AcCandethMarket::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcSandEntrance::ExteriorId)
	{
		// This same exterior is also used above other finishes. Pair the source
		// anchor with its own funnel before installing the desert sand artwork.
		EnsureEnvCellBlockLoaded(Landblock);
		const FVector Absolute = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		for (const TPair<uint32, FAcEnvCell>& Pair : State().EnvCellsByCell)
		{
			if ((Pair.Key >> 16) != Landblock || Pair.Value.ShapeKey != 0x05470001) { continue; }
			const FVector Expected((Landblock >> 8) * 19200.0 + Pair.Value.AcPos.X * 100,
				-((Landblock & 255) * 19200.0 + Pair.Value.AcPos.Y * 100), Pair.Value.AcPos.Z * 100);
			if (Absolute.Equals(Expected, 1.0))
			{
				// The first copy's dressing is fitted on a worker; the copies after it reuse the cached fit.
				if (!AcSandEntrance::StartFit(*this, Source, Pair.Value.Surfaces))
				{
					AcSandEntrance::Attach(Source, ModelId, &Pair.Value.Surfaces);
				}
				break;
			}
		}
		return;
	}
	if (ModelId == AcShoArcanum::ExteriorId || ModelId == AcShoArcanumB::ExteriorId || ModelId == AcShoArcanumC::ExteriorId)
	{
		AcShoArcanum::AttachExterior(Source, ModelId);
		AcShoArcanumB::AttachExterior(Source, ModelId);
		AcShoArcanumC::AttachExterior(Source, ModelId);
		return;
	}
	if (AcShoGrocer::IsExterior(ModelId))
	{
		AcShoGrocer::AttachExterior(Source, ModelId);
		return;
	}
	if (AcShoTower::IsExterior(ModelId))
	{
		AcShoTower::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoJeweler::ExteriorId)
	{
		AcShoJeweler::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoBlackSwan::ExteriorId)
	{
		AcShoBlackSwan::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoInn::ExteriorId)
	{
		AcShoInn::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoArchmage::ExteriorId)
	{
		AcShoArchmage::AttachExterior(Source, ModelId);
		return;
	}
	if (AcShoFences::IsSupported(ModelId))
	{
		AcShoFences::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcShoGate::Identity)
	{
		AcShoGate::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcShoScribe::ExteriorId)
	{
		AcShoScribe::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoFletcher::ExteriorId)
	{
		AcShoFletcher::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcShoTrader::ExteriorId)
	{
		AcShoTrader::AttachExterior(Source, ModelId);
		return;
	}
	if (Source.ComponentHasTag(TEXT("ShoTraderCorner")))
	{
		return;
	}
	if (ModelId == AcShoSmith::ExteriorId)
	{
		AcShoSmith::AttachExterior(Source, ModelId);
		return;
	}
	if (Source.ComponentHasTag(TEXT("ShoSmithCorner")))
	{
		return; // Fitted corners bind through their exact building-local placement.
	}
	if (ModelId == AcGharundimCave::ExteriorId || ModelId == AcGharundimCave::BoulderId)
	{
		AcGharundimCave::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcGharundimArcanum::ExteriorId)
	{
		AcGharundimArcanum::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcGharundimTowerHouse::ExteriorId)
	{
		AcGharundimTowerHouse::AttachExterior(Source, ModelId);
		return;
	}
	if (AcGharundimTent::IsExterior(ModelId))
	{
		UMaterialInterface* NativeWeather = Source.GetMaterial(0);
		if (UStaticMeshComponent* Visual = AcGharundimTent::Attach(Source, ModelId))
		{
			if (UMaterialInstanceDynamic* Weather = SurfaceWeather->BindAuthoredSurfaceWeather(
				*Visual, 0, NativeWeather, TEXT("GharundimTentExterior")))
			{
				Weather->SetScalarParameterValue(TEXT("CanvasExterior"), 1.0f);
			}
		}
		return;
	}
	if (ModelId == AcGharundimF38::ExteriorId)
	{
		AcGharundimF38::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcGharundimSmith::ExteriorId)
	{
		AcGharundimSmith::AttachExterior(Source, ModelId);
		return;
	}
	if (ModelId == AcGharundimTerrace::ExteriorId)
	{
		AcGharundimTerrace::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcGharundimBazaar::ExteriorId)
	{
		AcGharundimBazaar::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcCragstoneStructures::FloatingTowerExterior)
	{
		// Dressed once, so it waits for the rooms that decide its scroll rather than guess.
		TArray<FVector> Furniture;
		if (FindRoomFurniture(Source, Landblock, AcCragstoneStructures::FloatingTowerChamber, Furniture))
		{
			FinishCragstoneStructure(Source, ModelId, nullptr, 0, Furniture);
		}
		else
		{
			State().WaitingTowers.Add({&Source, Landblock});
		}
		return;
	}
	if (AcCragstoneStructures::IsExterior(ModelId))
	{
		FinishCragstoneStructure(Source, ModelId);
		return;
	}
	if (AcCastleFortifications::IsSupported(ModelId))
	{
		AcCastleFortifications::Attach(Source, ModelId);
		return;
	}
	if (AcRiverBridge::IsSupported(ModelId))
	{
		AcRiverBridge::Attach(Source, ModelId);
		return;
	}
	if (AcSharedFortifications::IsSupported(ModelId))
	{
		AcSharedFortifications::Attach(Source, ModelId);
		return;
	}
	// The authored shells' added parts take the native shell's weather as they are added (#2770).
	if (AcAncientSanctuary::AttachExterior(Source, ModelId)) { return; }
	if (AcTowerHouse::AttachExterior(Source, ModelId)) { return; }
	if (AcArcanum::AttachExterior(Source, ModelId)) { return; }
	if (ModelId == AcCanvasPavilion::ExteriorId || ModelId == AcCanvasPavilion::WeddingExteriorId)
	{
		UMaterialInterface* NativeWeather = Source.GetMaterial(0);
		UStaticMeshComponent* Visual = AcCanvasPavilion::Attach(Source, ModelId);
		if (Visual && ModelId == AcCanvasPavilion::WeddingExteriorId)
		{
			// The outer canvas keeps its authored cloth targets and exterior-only mask; the native
			// shell's wrapper supplies its coverage and response gate (no wrapper: stays dry).
			if (UMaterialInstanceDynamic* Weather = SurfaceWeather->BindAuthoredSurfaceWeather(
				*Visual, 0, NativeWeather, AcCanvasPavilion::WeddingExteriorWeather))
			{
				Weather->SetScalarParameterValue(TEXT("CanvasExterior"), 1.0f);
			}
			else
			{
				UE_LOG(LogAcWorldStream, Warning, TEXT("wedding canvas %04X stays dry: native slot wears %s, not a weather wrapper"),
					Landblock, NativeWeather ? *NativeWeather->GetName() : TEXT("nothing"));
			}
		}
		return;
	}
	if (ModelId == AcTraderShack::ExteriorId)
	{
		AcTraderShack::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcDryreachCottage::ExteriorId)
	{
		AcDryreachCottage::Attach(Source, ModelId);
		return;
	}
	if (ModelId == AcLogCottage::ExteriorId)
	{
		AcLogCottage::Attach(Source, ModelId);
		return;
	}
	// The shared finishes below are keyed by model wherever it stands; a custom world keeps them for
	// a record identical to retail (#7845).
	if (!CanDressSharedBuilding(ModelId))
	{
		return;
	}
	AcCottageInterior::AttachStructure(Source, ModelId);
	if (AcCottageInterior::AttachExterior(Source, ModelId)) { return; }
	if (AcGeneralStore::AttachExterior(Source, ModelId)) { return; }
	UAcHoltburgPresentationComponent::Attach(Source, ModelId, true);
	// Complete per-building bundles claim their slots before shared finishes.
	// AddSurface keeps the first owner so generic joinery cannot expose the old
	// framing underneath a fitted replacement.
	UAcHoltburgSurrounds::Attach(Source, ModelId);
	AcHoltburgInteriors::AttachStructure(Source, ModelId);
	AcHoltburgInteriors::AttachExterior(Source, ModelId);
	AcHoltburgBronze::Attach(Source, ModelId);
}

UMaterialInterface* UAcWorldStreamer::ResolveHoltburgDetailMaterial() const
{
	UMaterialInterface* Master =
		AcTownDecorationAssets::Resolve<UMaterialInterface>(AcTownDecorationAssets::BuildingMasterPath);
	return Master && Assets ? Assets->ResolveSurfaceShaderVariant(Master) : Master;
}

bool UAcWorldStreamer::RequestHoltburgDetail(UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock)
{
	return CanDressSharedBuilding(ModelId) && HoltburgDetail && HoltburgDetail->Request(*this, Source, ModelId, Landblock);
}

bool UAcWorldStreamer::CanDressSharedBuilding(uint32 RecordId)
{
	if (AcWorldSet::IsRetailWorld())
	{
		return true;
	}
	if (const bool* Known = State().SharedBuildingChecks.Find(RecordId))
	{
		return *Known;
	}
	const FString* Directory = FindWorldDatDirectory();
	const bool bDress = AcRetailBuildingShells::ShouldDress(false, RecordId, [this, Directory, RecordId](TArray<uint8>& OutRecord)
	{
		std::vector<uint8> Bytes;
		if (!Directory || Directory->IsEmpty() ||
			!AcDatRoom::ReadPortalRecord(std::filesystem::path(*(*Directory / TEXT("client_portal.dat"))), RecordId, Bytes))
		{
			return false;
		}
		OutRecord.Append(Bytes.data(), static_cast<int32>(Bytes.size()));
		return true;
	});
	if (AcRetailBuildingShells::RetailDigests().Contains(RecordId))
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("shared building finishes for record 0x%08X: %s"), RecordId,
			bDress ? TEXT("matches retail") : TEXT("differs from retail or is unreadable; keeping the server's own"));
	}
	State().SharedBuildingChecks.Add(RecordId, bDress);
	return bDress;
}

bool UAcWorldStreamer::CanDressSharedRoom(uint32 ShapeKey)
{
	return CanDressSharedBuilding(AcRetailBuildingShells::RoomEnvironment(ShapeKey));
}

bool UAcHoltburgDetailStreamer::HasWholeReplacement(const UStaticMeshComponent& Source, uint32 ModelId)
{
	// The saved global replacement already contains its complete shell and trim.
	return ModelId == AcShoSmith::ExteriorId || Source.ComponentHasTag(TEXT("ShoSmithCorner")) || AcGharundimTent::IsExterior(ModelId) || ModelId == AcGharundimBazaar::ExteriorId || AcCragstoneStructures::IsExterior(ModelId) || ModelId == AcTowerHouse::ExteriorId || ModelId == AcTraderShack::ExteriorId ||
		ModelId == AcDryreachCottage::ExteriorId || ModelId == AcLogCottage::ExteriorId ||
		ModelId == AcCanvasPavilion::ExteriorId || ModelId == AcCanvasPavilion::WeddingExteriorId || AcArcanum::IsExterior(ModelId) ||
		AcSharedFortifications::IsSupported(ModelId) || AcRiverBridge::IsSupported(ModelId) ||
		AcCastleFortifications::IsSupported(ModelId);
}

void UAcHoltburgDetailStreamer::CountPlaced(UAcWorldStreamer& Streamer, const UStaticMeshComponent& Source, uint32 ModelId,
	FAcPlacedContentCount& OutCount) const
{
	const UStaticMesh* Shell = Source.GetStaticMesh();
	if (!Shell || !AcRetailBuildingShells::IsSharedBuilding(ModelId) || HasWholeReplacement(Source, ModelId))
	{
		return;
	}
	const FAcHoltburgDetailCacheEntry* Cached = HoltburgDetailCache.Find(ModelId);
	const AcHoltburgBuildings::FDetail* Detail = Cached && Cached->Shell.Get() == Shell ? Cached->Detail.Get() : nullptr;
	const AActor* Owner = Source.GetOwner();
	if (Source.ComponentHasTag(TEXT("HoltburgBuildingShell")))
	{
		OutCount.AddStanding();
	}
	else if (!Streamer.Assets || Streamer.Assets->GetRequestedWorldArtTerrainRendition() != 2)
	{
		OutCount.AddLeftOut(TEXT("World Art is not Remastered"));
	}
	else if (!Owner || Owner->IsHidden())
	{
		OutCount.AddLeftOut(TEXT("not shown here"));
	}
	else if (!Streamer.CanDressSharedBuilding(ModelId))
	{
		OutCount.AddLeftOut(TEXT("the server's own building"));
	}
	else if (!AcHoltburgBuildings::IsLargeEnough(*Shell) ||
		(Detail && !Detail->SkipReason.IsEmpty() && !Detail->bSkipIsWarning))
	{
		OutCount.AddLeftOut(TEXT("no detail to add"));
	}
	else
	{
		OutCount.AddMissing([Shell, Detail, ModelId]()
		{
			const FString Reason = !Shell->bAllowCPUAccess ? FString(TEXT("its mesh cannot be read"))
				: Detail && !Detail->SkipReason.IsEmpty() ? Detail->SkipReason : FString(TEXT("its detail is not built"));
			return FString::Printf(TEXT("building 0x%08X (%s): %s"), ModelId, *Shell->GetName(), *Reason);
		});
	}
}

void UAcWorldStreamer::CountBuildingDetails(uint32 LandblockWord, FAcPlacedContentCount& OutCount)
{
	const TArray<TWeakObjectPtr<AActor>>* Actors = State().SceneActors.Find(LandblockWord);
	if (!Actors || !HoltburgDetail)
	{
		return;
	}
	for (const TWeakObjectPtr<AActor>& Weak : *Actors)
	{
		const AActor* Actor = Weak.Get();
		const UStaticMeshComponent* Source = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
		if (const uint32 ModelId = Source ? AcWorldStreamerPrivate::FindSourceModel(*Source) : 0)
		{
			HoltburgDetail->CountPlaced(*this, *Source, ModelId, OutCount);
		}
	}
}

bool UAcHoltburgDetailStreamer::Request(UAcWorldStreamer& Streamer, UStaticMeshComponent& Source,
	uint32 ModelId, uint32 Landblock)
{
	if (HasWholeReplacement(Source, ModelId))
	{
		return false;
	}
	const uint8 Rendition = Streamer.Assets ? Streamer.Assets->GetRequestedWorldArtTerrainRendition() : 0;
	const UStaticMesh* Shell = Source.GetStaticMesh();
	// The detail depends only on the shell asset, so a later shell of the same model and asset
	// shares the built one, or the job still building it.
	const bool bShareable = Shell && Rendition == 2 && !Source.ComponentHasTag(TEXT("HoltburgBuildingShell")) &&
		AcRetailBuildingShells::IsSharedBuilding(ModelId);
	if (const FAcHoltburgDetailCacheEntry* Cached = HoltburgDetailCache.Find(ModelId);
		bShareable && Cached && Cached->Shell.Get() == Shell && Cached->Detail.IsValid())
	{
		if (!Cached->Detail->SkipReason.IsEmpty()) { return false; }
		UStaticMesh* Mesh = HoltburgDetailMeshes.FindRef(ModelId);
		if (!Mesh) { return false; }
		const double Start = FPlatformTime::Seconds();
		UMaterialInterface* DetailMaterial = Streamer.ResolveHoltburgDetailMaterial();
		if (DetailMaterial && AcHoltburgBuildings::Install(Source, *Mesh, Cached->Detail->Recipes, *DetailMaterial, Cached->Detail->OpenChimney))
		{
			UE_LOG(LogAcWorldStream, Verbose, TEXT("Holtburg building detail model 0x%08X: %d triangles reused, attach %.2f ms"),
				ModelId, Cached->Detail->Triangles, (FPlatformTime::Seconds() - Start) * 1000.0);
		}
		return false;
	}
	FAcHoltburgDetailJob* Running = bShareable ? HoltburgDetailJobs.FindByPredicate(
		[ModelId, Shell](const FAcHoltburgDetailJob& Job) { return Job.ModelId == ModelId && Job.Shell.Get() == Shell; }) : nullptr;
	if (Running)
	{
		if (!Running->Targets.ContainsByPredicate([&Source](const FAcHoltburgDetailTarget& Target) { return Target.Source.Get() == &Source; }))
		{
			Running->Targets.Add({&Source, Landblock});
		}
		return true;
	}
	TSharedPtr<AcHoltburgBuildings::FShell> Snapshot = AcHoltburgBuildings::Capture(Source, Rendition, ModelId);
	if (!Snapshot.IsValid()) { return false; }
	FAcHoltburgDetailJob& Job = HoltburgDetailJobs.AddDefaulted_GetRef();
	Job.Targets.Add({&Source, Landblock});
	Job.Shell = Shell;
	Job.ModelId = ModelId;
	Job.StartSeconds = FPlatformTime::Seconds();
	// Generation and the render data fill are pure over the copied shell, so both run off the
	// game thread; the game thread only creates the mesh and attaches it.
	Job.Generating = Async(EAsyncExecution::ThreadPool, [Snapshot]()
	{
		TSharedPtr<AcHoltburgBuildings::FDetail> Detail = AcHoltburgBuildings::Generate(*Snapshot);
		AcHoltburgBuildings::PrepareMesh(*Detail);
		return Detail;
	});
	return true;
}

// The shell has not retired (hidden, queued for destruction) or been re-resolved since it asked.
static bool IsHoltburgDetailTargetLive(const UStaticMeshComponent* Source, const UStaticMesh* Shell)
{
	const AActor* Owner = Source ? Source->GetOwner() : nullptr;
	return Source && Shell && Source->IsRegistered() && IsValid(Owner) && !Owner->IsActorBeingDestroyed() &&
		!Owner->IsHidden() && Source->GetStaticMesh() == Shell;
}

void UAcWorldStreamer::TickHoltburgDetail()
{
	AcSandEntrance::TickFit(*this);
	TickWaitingTowers();
	if (HoltburgDetail)
	{
		HoltburgDetail->Tick(*this);
	}
}

void UAcWorldStreamer::TickWaitingTowers()
{
	constexpr int32 RetryTicks = 30;
	constexpr int32 LastTick = 600; // The rooms are unreadable for good: the tower keeps its scroll.
	TArray<FAcWorldStreamerState::FWaitingTower>& Waiting = State().WaitingTowers;
	for (int32 Index = Waiting.Num() - 1; Index >= 0; --Index)
	{
		FAcWorldStreamerState::FWaitingTower& Tower = Waiting[Index];
		UStaticMeshComponent* Source = Tower.Source.Get();
		const AActor* Owner = Source ? Source->GetOwner() : nullptr;
		if (!Source || !Source->IsRegistered() || !IsValid(Owner) || Owner->IsActorBeingDestroyed())
		{
			Waiting.RemoveAtSwap(Index);
			continue;
		}
		if (++Tower.Ticks % RetryTicks != 0) { continue; }
		TArray<FVector> Furniture;
		if (FindRoomFurniture(*Source, Tower.Landblock, AcCragstoneStructures::FloatingTowerChamber, Furniture) ||
			Tower.Ticks >= LastTick)
		{
			Waiting.RemoveAtSwap(Index);
			FinishCragstoneStructure(*Source, AcCragstoneStructures::FloatingTowerExterior, nullptr, 0, Furniture);
		}
	}
}

void UAcHoltburgDetailStreamer::Tick(UAcWorldStreamer& Streamer)
{
	for (int32 Index = 0; Index < HoltburgDetailJobs.Num();)
	{
		if (!HoltburgDetailJobs[Index].Generating.IsReady()) { ++Index; continue; }
		FAcHoltburgDetailJob Job = MoveTemp(HoltburgDetailJobs[Index]);
		HoltburgDetailJobs.RemoveAtSwap(Index);
		TSharedPtr<AcHoltburgBuildings::FDetail> Detail = Job.Generating.Get();
		TArray<FAcHoltburgDetailTarget> Live;
		for (const FAcHoltburgDetailTarget& Target : Job.Targets)
		{
			if (IsHoltburgDetailTargetLive(Target.Source.Get(), Job.Shell.Get())) { Live.Add(Target); }
		}
		// Every shell that asked retired while the worker ran: nothing to dress, nothing cached.
		if (Live.IsEmpty() || !Detail.IsValid()) { continue; }
		FAcHoltburgDetailCacheEntry& Entry = HoltburgDetailCache.FindOrAdd(Job.ModelId);
		Entry.Shell = Job.Shell;
		Entry.Detail = Detail;
		UStaticMeshComponent& First = *Live[0].Source.Get();
		if (!Detail->SkipReason.IsEmpty())
		{
			if (Detail->bSkipIsWarning)
			{
				UE_LOG(LogAcWorldStream, Warning, TEXT("Holtburg detail skipped for %s: %s"), *First.GetPathName(), *Detail->SkipReason);
			}
			for (const FAcHoltburgDetailTarget& Target : Live)
			{
				Streamer.FinishHoltburgBuilding(*Target.Source.Get(), Job.ModelId, Target.Landblock);
			}
			continue;
		}
		const double Start = FPlatformTime::Seconds();
		UStaticMesh* Mesh = AcHoltburgBuildings::BuildMesh(Streamer, *Detail);
		const double CreateMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		UMaterialInterface* DetailMaterial = Streamer.ResolveHoltburgDetailMaterial();
		if (Mesh && DetailMaterial && AcHoltburgBuildings::Install(First, *Mesh, Detail->Recipes, *DetailMaterial, Detail->OpenChimney))
		{
			HoltburgDetailMeshes.Add(Job.ModelId, Mesh);
			for (int32 Other = 1; Other < Live.Num(); ++Other)
			{
				AcHoltburgBuildings::Install(*Live[Other].Source.Get(), *Mesh, Detail->Recipes, *DetailMaterial, Detail->OpenChimney);
			}
			UE_LOG(LogAcWorldStream, Verbose,
				TEXT("Holtburg building detail model 0x%08X: %d triangles, generate %.2f ms + render data %.2f ms (worker), create %.2f ms + attach %.2f ms for %d shell(s), %.0f ms after spawn, collision unchanged"),
				Job.ModelId, Detail->Triangles, Detail->GenerateMs, Detail->PrepareMs, CreateMs,
				(FPlatformTime::Seconds() - Start) * 1000.0 - CreateMs, Live.Num(), (FPlatformTime::Seconds() - Job.StartSeconds) * 1000.0);
		}
		else
		{
			Detail->SkipReason = TEXT("static mesh build failed");
			UE_LOG(LogAcWorldStream, Warning, TEXT("Holtburg static detail build failed for %s"), *First.GetPathName());
		}
		for (const FAcHoltburgDetailTarget& Target : Live)
		{
			Streamer.FinishHoltburgBuilding(*Target.Source.Get(), Job.ModelId, Target.Landblock);
		}
		return; // one mesh per tick keeps the frame bounded
	}
}

void UAcWorldStreamer::ResetHoltburgDetail(bool bKeepCache)
{
	State().WaitingTowers.Reset();
	if (HoltburgDetail)
	{
		HoltburgDetail->CancelPending();
	}
	if (!bKeepCache)
	{
		State().SharedBuildingChecks.Reset();
		ResetTownDecorationAssets();
		if (HoltburgDetail)
		{
			HoltburgDetail->ResetCache();
		}
	}
}

void UAcHoltburgDetailStreamer::CancelPending()
{
	// A generation still running on a worker finishes on its own copy and is dropped.
	HoltburgDetailJobs.Reset();
}

void UAcHoltburgDetailStreamer::ResetCache()
{
	HoltburgDetailCache.Reset();
	HoltburgDetailMeshes.Reset();
}

bool UAcWorldStreamer::FindRoomFurniture(const UMeshComponent& Source, uint32 Landblock, uint32 ShapeKey,
	TArray<FVector>& OutFurniture)
{
	OutFurniture.Reset();
	EnsureEnvCellBlockLoaded(Landblock);
	if (State().EnvCellsBin.IsBacked() && !State().LoadedEnvCellBlocks.Contains(Landblock)) { return false; }
	const FVector WorldOrigin(Source.GetWorld()->OriginLocation);
	for (const TPair<uint32, FAcEnvCell>& Pair : State().EnvCellsByCell)
	{
		if ((Pair.Key >> 16) != Landblock || Pair.Value.ShapeKey != ShapeKey) { continue; }
		for (const FAcScenePlacement& Static : Pair.Value.Statics)
		{
			const FVector Absolute((Landblock >> 8) * 19200.0 + Static.AcPos.X * 100,
				-((Landblock & 255) * 19200.0 + Static.AcPos.Y * 100), Static.AcPos.Z * 100);
			OutFurniture.Add(Source.GetComponentTransform().InverseTransformPosition(Absolute - WorldOrigin));
		}
	}
	return true;
}

void UAcWorldStreamer::FinishCragstoneStructure(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces, uint32 FullCellId, TConstArrayView<FVector> Furniture)
{
	UMaterialInterface* NativeWeather = Source.GetMaterial(0);
	const TArray<UStaticMeshComponent*> Visuals = AcCragstoneStructures::Attach(Source, Identity, CellSurfaces, FullCellId, Furniture);
	if (AcCragstoneStructures::HasWeather(Identity))
	{
		for (UStaticMeshComponent* Visual : Visuals)
		{
			SurfaceWeather->BindAuthoredSurfaceWeather(*Visual, 0, NativeWeather, TEXT("CragstoneStructure"));
			// That is the landblock's shared wrapper: a placed post or stair keeps its own placement's snow (#9199).
			JoinPlacementSnow(Source, *Visual, true);
		}
	}
}
