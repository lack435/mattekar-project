// ============================================================================
// Winter resting snow caps (ADR 0062, #7914): each outdoor static placement's
// zero-default winter affinity, sampled once at stream-in from its terrain and
// its sky exposure at its own top, and written to its custom primitive data.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcAheadAllowance.h"
#include "AcBakedTerrainReader.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcDungeonDressing.h"
#include "AcPresentationFrameDomain.h"
#include "AcSeasonDomain.h"
#include "AcSetupLightService.h"
#include "AcTeleportGate.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "AcGroundWindow.h"
#include "AcHoltburgDetailStreamer.h"
#include "AcPrimitiveDataSlots.h"
#include "AcRoadPavingStreamer.h"
#include "AcTeleportGate.h"
#include "AcWinterRoofSnow.h"
#include "AcSeasonDrifts.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcFrameMath.h"
#include "Util/AcWinterCap.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Writes the affinity of the landblock point under Mesh's centre, with its sky exposure tested at Mesh's top,
// into custom primitive data slot AcPrimitiveDataSlots::WinterAffinity. Placements call it before they register (the
// presentation owners then copy it onto their authored pieces); a shop sign, a mirrored object, calls it once
// its parts are drawn. It writes nothing -- the zero default every reader sees -- when the coverage world is
// invalid, the terrain control is missing, an expected coverage record cannot be read or the affinity is zero.
float UAcWorldStreamer::BindWinterCapAffinity(UStaticMeshComponent& Mesh, float ShoreLoad)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (!Asset) { return 0.0f; }
	// Placements are posed before they register, so their component bounds are not built yet: take the asset's.
	FBox Box = Asset->GetBounds().GetBox().TransformBy(Mesh.GetComponentTransform());
	if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		Box = Box.ShiftBy(FVector(World->OriginLocation));
	}
	const FVector CenterCm = Box.GetCenter();
	const double AcX = CenterCm.X / AcUtil::AcToUe;
	const double AcY = -CenterCm.Y / AcUtil::AcToUe;
	const int32 BlockX = FMath::FloorToInt32(AcX / AcUtil::AcLandblockMeters);
	const int32 BlockY = FMath::FloorToInt32(AcY / AcUtil::AcLandblockMeters);
	const int32 ControlResolution = BakedTerrain->GetControlResolution();
	if (BlockX < 0 || BlockX > 0xff || BlockY < 0 || BlockY > 0xff ||
		!BakedTerrain->IsCoverageWorldValid() || ControlResolution <= 0)
	{
		return 0.0f;
	}
	const uint32 LandblockWord = (static_cast<uint32>(BlockX) << 8) | static_cast<uint32>(BlockY);
	const FAcEnvironmentSurfaceSemanticTile* Tile = ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid) { return 0.0f; }
	const float U = FMath::Clamp(static_cast<float>(AcX / AcUtil::AcLandblockMeters - BlockX), 0.0f, 1.0f - KINDA_SMALL_NUMBER);
	const float V = FMath::Clamp(static_cast<float>(AcY / AcUtil::AcLandblockMeters - BlockY), 0.0f, 1.0f - KINDA_SMALL_NUMBER);
	const int32 X = FMath::Clamp(FMath::FloorToInt(U * ControlResolution), 0, ControlResolution - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(V * ControlResolution), 0, ControlResolution - 1);
	const int64 Source = (static_cast<int64>(Y) * ControlResolution + X) * BakedTerrain->GetControlBytesPerTexel();
	if (!Tile->IndexPlane.IsValidIndex(Source + 1)) { return 0.0f; }
	// Copy what the tile holds before the blurred weight below, which can rehash the tile cache.
	const uint8 BaseType = Tile->IndexPlane[Source];
	const uint8 OverlayType = Tile->IndexPlane[Source + 1];
	const bool bCoverageRecord = Tile->bCoverageRecordPresent;
	uint8 Texel[4] = {0, 0, 0, 0};
	if (bCoverageRecord)
	{
		const int32 CoverageResolution = BakedTerrain->GetCoverageResolution();
		const int32 Cx = FMath::Clamp(FMath::FloorToInt(U * CoverageResolution), 0, CoverageResolution - 1);
		const int32 Cy = FMath::Clamp(FMath::FloorToInt(V * CoverageResolution), 0, CoverageResolution - 1);
		const int64 Index = (static_cast<int64>(Cy) * CoverageResolution + Cx) * 4;
		if (CoverageResolution <= 0 || !Tile->CoveragePlane.IsValidIndex(Index + 3)) { return 0.0f; }
		for (int32 Channel = 0; Channel < 4; ++Channel) { Texel[Channel] = Tile->CoveragePlane[Index + Channel]; }
	}
	// The overlay weight only: roads are a ground decision, and a roof beside a lane is still a winter roof.
	const float OverlayWeight = SampleBlurredSnowControlWeight(LandblockWord,
		U * ControlResolution - 0.5f, V * ControlResolution - 0.5f, 0);
	float Exposure = 1.0f;
	if (bCoverageRecord)
	{
		const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(LandblockWord);
		if (!Entry) { return 0.0f; }
		Exposure = AcWinterCap::CoverageExposure(Texel, Entry->RoofBaseM, Entry->RoofRangeM, Entry->bHasHeight,
			static_cast<float>(Box.Max.Z / AcUtil::AcToUe));
	}
	const float Shelter = SampleWinterShelter(AcX, AcY);
	if (Shelter >= AcWinterShelter::ShelteredAt)
	{
		return 0.0f;
	}
	// Average the terrain winter cover across a 3x3 (+/-24 m) street neighborhood around the placement so
	// neighbouring buildings on the same street (e.g. Dryreach's smithy beside dirt-cell shops) read as one
	// snowfall instead of flipping between 0.26 and 0.52 on a single 24 m terrain cell (#9688).
	auto SampleTerrainCoverAt = [&](double SampleAcX, double SampleAcY, float& OutCover) -> bool
	{
		const int32 SBlockX = FMath::FloorToInt32(SampleAcX / AcUtil::AcLandblockMeters);
		const int32 SBlockY = FMath::FloorToInt32(SampleAcY / AcUtil::AcLandblockMeters);
		if (SBlockX < 0 || SBlockX > 0xff || SBlockY < 0 || SBlockY > 0xff) { return false; }
		const uint32 SWord = (static_cast<uint32>(SBlockX) << 8) | static_cast<uint32>(SBlockY);
		const FAcEnvironmentSurfaceSemanticTile* STile = ResolveEnvironmentSurfaceSemanticTile(SWord);
		if (!STile || !STile->bValid) { return false; }
		const float SU = FMath::Clamp(static_cast<float>(SampleAcX / AcUtil::AcLandblockMeters - SBlockX), 0.0f, 1.0f - KINDA_SMALL_NUMBER);
		const float SV = FMath::Clamp(static_cast<float>(SampleAcY / AcUtil::AcLandblockMeters - SBlockY), 0.0f, 1.0f - KINDA_SMALL_NUMBER);
		const int32 SX = FMath::Clamp(FMath::FloorToInt(SU * ControlResolution), 0, ControlResolution - 1);
		const int32 SY = FMath::Clamp(FMath::FloorToInt(SV * ControlResolution), 0, ControlResolution - 1);
		const int64 SSource = (static_cast<int64>(SY) * ControlResolution + SX) * BakedTerrain->GetControlBytesPerTexel();
		if (!STile->IndexPlane.IsValidIndex(SSource + 1)) { return false; }
		const uint8 SBase = STile->IndexPlane[SSource];
		const uint8 SOverlay = STile->IndexPlane[SSource + 1];
		const float SWeight = SampleBlurredSnowControlWeight(SWord,
			SU * ControlResolution - 0.5f, SV * ControlResolution - 0.5f, 0);
		OutCover = AcWinterCap::TerrainAffinity(SBase, SOverlay, SWeight);
		return true;
	};
	// Smooth mild-band buildings across snowy-ground street neighbors (3x3, +/-24 m) so a packed-dirt town square
	// (e.g. Dryreach's smithy beside dirt-cell shops) reads as one consistent snowfall, while bare roofs, full-winter
	// roofs (>= 0.60), and snowy roofs beside water/cliffs (< 0.45) stay unchanged (#9688).
	const float PointCover = AcWinterCap::TerrainAffinity(BaseType, OverlayType, OverlayWeight);
	const float PointAffinity = AcWinterCap::ResolveAffinity(
		FMath::Max(WinterPlacementLoad(PointCover, AcX, AcY), ShoreLoad), Exposure, Shelter);
	float StreetCover = PointCover;
	float Affinity = PointAffinity;
	const FVector BoxSpan = Box.GetSize();
	if (PointAffinity >= AcWinterCap::MinRoofAffinity && PointAffinity < 0.60f &&
		FMath::Max(BoxSpan.X, BoxSpan.Y) >= 300.0)
	{
		TArray<float, TInlineAllocator<8>> NeighborCovers;
		constexpr double StreetStepM = 24.0;
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				if (Dx == 0 && Dy == 0) { continue; }
				float SampleCover = 0.0f;
				if (SampleTerrainCoverAt(AcX + Dx * StreetStepM, AcY + Dy * StreetStepM, SampleCover))
				{
					NeighborCovers.Add(SampleCover);
				}
			}
		}
		StreetCover = AcWinterCap::ResolveStreetCover(PointCover, PointAffinity, NeighborCovers);
		if (StreetCover < PointCover)
		{
			const float Candidate = AcWinterCap::ResolveAffinity(
				FMath::Max(WinterPlacementLoad(StreetCover, AcX, AcY), ShoreLoad), Exposure, Shelter);
			if (Candidate >= AcWinterCap::MinRoofAffinity)
			{
				Affinity = Candidate;
			}
		}
	}
	if (FMath::Max(BoxSpan.X, BoxSpan.Y) >= 300.0)
	{
		UE_LOG(LogAcWorldStream, Verbose, TEXT("WinterCapBind 0x%04X (%.1f,%.1f): pt=%.3f street=%.3f aff=%.3f"),
			LandblockWord, AcX - BlockX * AcUtil::AcLandblockMeters, AcY - BlockY * AcUtil::AcLandblockMeters,
			PointCover, StreetCover, Affinity);
	}
	// Zero is the default every reader already sees: only a snowy placement grows its primitive data.
	if (Affinity > 0.0f)
	{
		Mesh.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, Affinity);
	}
	return Affinity;
}

void UAcWorldStreamer::RegisterWinterFixture(UStaticMeshComponent& Part)
{
	AActor* Owner = Part.GetOwner();
	if (!Owner || Owner->GetClass() == AActor::StaticClass() || !UAcSetupLightService::IsOutdoorPlacement(*Owner)) { return; }
	UAcBridgeSubsystem* Bridge = Owner->GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer || !Streamer->WinterRoofSnow) { return; }
	const float Affinity = Streamer->BindWinterCapAffinity(Part);
	if (Affinity > 0.0f)
	{
		Streamer->WinterRoofSnow->Register(*Owner, Affinity, GetTypeHash(Part.GetStaticMesh()->GetFName()));
		if (Streamer->SeasonDrifts)
		{
			Streamer->SeasonDrifts->RegisterFixture(*Owner);
		}
	}
}

void UAcWorldStreamer::FindSceneActors(uint32 LandblockWord, uint32 ModelId, TArray<AActor*>& OutActors) const
{
	OutActors.Reset();
	const uint32 SourceRevision = AcWorldStreamerPrivate::GetSourceModelRevision();
	if (State().SceneActorsByModelResidency != State().ResidencyRevision ||
		State().SceneActorsByModelSource != SourceRevision)
	{
		State().SceneActorsByModel.Reset();
		State().SceneActorsByModelResidency = State().ResidencyRevision;
		State().SceneActorsByModelSource = SourceRevision;
	}
	const uint64 Key = (static_cast<uint64>(LandblockWord) << 32) | ModelId;
	const TArray<TWeakObjectPtr<AActor>>* Stamped = State().SceneActorsByModel.Find(Key);
	if (!Stamped)
	{
		TArray<TWeakObjectPtr<AActor>>& Found = State().SceneActorsByModel.Add(Key);
		if (const TArray<TWeakObjectPtr<AActor>>* Actors = State().SceneActors.Find(LandblockWord))
		{
			for (const TWeakObjectPtr<AActor>& Weak : *Actors)
			{
				const AActor* Actor = Weak.Get();
				if (Actor && AcWorldStreamerPrivate::HasSourceModel(*Actor, ModelId)) { Found.Add(Weak); }
			}
		}
		Stamped = &Found;
	}
	for (const TWeakObjectPtr<AActor>& Weak : *Stamped)
	{
		// A stamped component can go without a residency change.
		AActor* Actor = Weak.Get();
		if (Actor && AcWorldStreamerPrivate::HasSourceModel(*Actor, ModelId))
		{
			OutActors.Add(Actor);
		}
	}
}

void UAcWorldStreamer::TickPlacementDressing(const FVector& PlayerLocation)
{
	if (!FAcAheadAllowance::HasRoomForStep())
	{
		return;
	}
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcDressing_Detail); TickHoltburgDetail(); }
	if (DungeonDressing) { TRACE_CPUPROFILER_EVENT_SCOPE(AcDressing_Dungeon); DungeonDressing->FinishBuilt(PlayerLocation, TeleportGate && TeleportGate->IsHolding()); }
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	// Every place of a character scene but the one shown, where the player stands.
	TArray<FVector, TInlineAllocator<4>> OtherScenes;
	if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		const TConstArrayView<AcGroundWindow::FScenePlace> Places = AcGroundWindow::GetScenePlaces();
		for (int32 Index = 1; Index < Places.Num(); ++Index)
		{
			OtherScenes.Add(Places[Index].FigureCm - FVector(World->OriginLocation));
		}
	}
	if (SeasonDrifts)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcDressing_Drifts);
		SeasonDrifts->Tick(*this, PlayerLocation, Season ? Season->GetEffectiveSeason() : EAcSeason::Default, OtherScenes);
	}
	// Behind character select the snow is asked for early (Register): not before the roofs have all their shingles.
	if (WinterRoofSnow && !(AcGroundWindow::IsScene() && HoltburgDetail && !HoltburgDetail->IsSettled()))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(AcDressing_RoofSnow);
		UAcWinterRoofSnow::FInteriorExclusion Interior;
		if (WinterRoofSnow->NeedsInterior())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(AcDressing_Interior);
			FVector CameraLocation = PlayerLocation;
			if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
			{
				if (const APlayerController* Controller = World->GetFirstPlayerController())
				{
					if (const APlayerCameraManager* Camera = Controller->PlayerCameraManager)
					{
						CameraLocation = Camera->GetCameraLocation();
					}
				}
			}
			bool bPlayerInEnvCell = false;
			uint32 PlayerCellId = 0;
			if (PresentationFrame)
			{
				if (const TSharedPtr<const FWorldPresentationContextV1> Context =
					PresentationFrame->GetWorldPresentationContext())
				{
					bPlayerInEnvCell = Context->bInEnvCell;
					PlayerCellId = Context->PlayerCellId;
				}
			}
			TArray<TPair<FTransform, FBox>> Rooms;
			Interior.bActive = FindBuildingInteriorAt(CameraLocation, bPlayerInEnvCell, PlayerCellId,
				Interior.BuildingOrigin, Rooms);
			Interior.Rooms.Reserve(Rooms.Num());
			for (const TPair<FTransform, FBox>& Room : Rooms)
			{
				Interior.Rooms.Add(UAcWinterRoofSnow::FInteriorRoom::FromLocalBox(Room.Key, Room.Value));
			}
		}
		const UAcTeleportGate* Gate = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
		WinterRoofSnow->Tick(Season ? Season->GetWinterWeight() : 0.0f, FPlatformTime::Seconds(),
			PlayerLocation, Interior, OtherScenes, Gate && Gate->HidesWorld());
	}
}

const TCHAR* UAcWorldStreamer::FindUnsettledDressing() const
{
	return HoltburgDetail && !HoltburgDetail->IsSettled() ? TEXT("detail")
		: RoadPaving && !RoadPaving->IsSettled() ? TEXT("paving")
		: SeasonDrifts && !SeasonDrifts->IsSettled() ? TEXT("drifts")
		: WinterRoofSnow && !WinterRoofSnow->IsSettled() ? TEXT("roof snow") : nullptr;
}

bool UAcWorldStreamer::IsInBuildingCell(const FVector& UeLocation) const
{
	// A retail cell's shell is the room's inside faces, so its mesh box in the shell's own frame is
	// the room (the depth nudge only shrinks it by a fraction of a millimetre).
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		const FAcEnvCell* Cell = State().EnvCellsByCell.Find(P.Key);
		bool bSeenOutside = false;
		if (!Cell || !Cell->TryGetSeenOutside(bSeenOutside) || !bSeenOutside)
		{
			continue;
		}
		const AActor* Shell = FindEnvCellShellActor(P.Key);
		const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		if (MeshAsset && MeshAsset->GetBoundingBox().IsInsideOrOn(
			Mesh->GetComponentTransform().InverseTransformPosition(UeLocation)))
		{
			return true;
		}
	}
	return false;
}

bool UAcWorldStreamer::IsInAnyEnvCell(const FVector& UeLocation) const
{
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		const AActor* Shell = FindEnvCellShellActor(P.Key);
		const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		if (MeshAsset && MeshAsset->GetBoundingBox().IsInsideOrOn(
			Mesh->GetComponentTransform().InverseTransformPosition(UeLocation)))
		{
			return true;
		}
	}
	return false;
}

bool UAcWorldStreamer::DoesSegmentIntersectAnyEnvCell(const FVector& StartUe, const FVector& EndUe) const
{
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		const AActor* Shell = FindEnvCellShellActor(P.Key);
		const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		if (!MeshAsset) { continue; }
		const FTransform& Transform = Mesh->GetComponentTransform();
		const FBox LocalBox = MeshAsset->GetBoundingBox();
		const FVector LocalStart = Transform.InverseTransformPosition(StartUe);
		const FVector LocalEnd = Transform.InverseTransformPosition(EndUe);
		if (LocalBox.IsInsideOrOn(LocalStart) || LocalBox.IsInsideOrOn(LocalEnd) ||
			FMath::LineBoxIntersection(LocalBox, LocalStart, LocalEnd, LocalEnd - LocalStart))
		{
			return true;
		}
	}
	return false;
}

bool UAcWorldStreamer::FindBuildingInteriorAt(const FVector& CameraLocation, bool bPlayerInEnvCell,
	uint32 PlayerCellId, FVector& OutBuildingOrigin, TArray<TPair<FTransform, FBox>>& OutRooms) const
{
	OutBuildingOrigin = FVector::ZeroVector;
	OutRooms.Reset();
	constexpr double SameBuildingOriginCm = 5.0;
	constexpr double WallMarginCm = 50.0;

	bool bFoundOrigin = false;
	FVector MatchedOrigin = FVector::ZeroVector;
	// Pass 1: camera strictly inside any realized EnvCell (surface buildings, alcoves, dungeons).
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		AActor* Shell = FindEnvCellShellActor(P.Key);
		const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		if (!MeshAsset)
		{
			continue;
		}
		if (MeshAsset->GetBoundingBox().IsInsideOrOn(
			Mesh->GetComponentTransform().InverseTransformPosition(CameraLocation)))
		{
			FTransform SpawnTransform = Mesh->GetComponentTransform();
			FindShellSpawnTransform(*Shell, SpawnTransform);
			MatchedOrigin = SpawnTransform.GetLocation();
			bFoundOrigin = true;
			break;
		}
	}
	// Pass 2: while the player is inside an EnvCell, allow a world-space wall-thickness margin so a
	// third-person camera pressed into an interior wall or ceiling still excludes the occupied
	// building's roof slab without hiding it when the camera sits outdoors looking into a doorway.
	if (!bFoundOrigin && bPlayerInEnvCell && PlayerCellId != 0)
	{
		if (AActor* PlayerShell = FindEnvCellShellActor(PlayerCellId))
		{
			FTransform PlayerSpawn = PlayerShell->GetActorTransform();
			FindShellSpawnTransform(*PlayerShell, PlayerSpawn);
			const FVector CandidateOrigin = PlayerSpawn.GetLocation();
			for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
			{
				AActor* Shell = FindEnvCellShellActor(P.Key);
				const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
				const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
				if (!MeshAsset)
				{
					continue;
				}
				const FTransform& Transform = Mesh->GetComponentTransform();
				FTransform SpawnTransform = Transform;
				FindShellSpawnTransform(*Shell, SpawnTransform);
				if (!SpawnTransform.GetLocation().Equals(CandidateOrigin, SameBuildingOriginCm))
				{
					continue;
				}
				const FVector AbsScale = Transform.GetScale3D().GetAbs();
				const FVector LocalMargin(
					AbsScale.X > KINDA_SMALL_NUMBER ? WallMarginCm / AbsScale.X : WallMarginCm,
					AbsScale.Y > KINDA_SMALL_NUMBER ? WallMarginCm / AbsScale.Y : WallMarginCm,
					AbsScale.Z > KINDA_SMALL_NUMBER ? WallMarginCm / AbsScale.Z : WallMarginCm);
				if (MeshAsset->GetBoundingBox().ExpandBy(LocalMargin).IsInsideOrOn(
					Transform.InverseTransformPosition(CameraLocation)))
				{
					MatchedOrigin = CandidateOrigin;
					bFoundOrigin = true;
					break;
				}
			}
		}
	}
	if (!bFoundOrigin)
	{
		return false;
	}
	// Collect each realized room's oriented box sharing this building's origin (no AABB union bloat).
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		AActor* Shell = FindEnvCellShellActor(P.Key);
		const UStaticMeshComponent* Mesh = Shell ? Cast<UStaticMeshComponent>(Shell->GetRootComponent()) : nullptr;
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		if (!MeshAsset)
		{
			continue;
		}
		const FTransform& Transform = Mesh->GetComponentTransform();
		FTransform SpawnTransform = Transform;
		FindShellSpawnTransform(*Shell, SpawnTransform);
		if (SpawnTransform.GetLocation().Equals(MatchedOrigin, SameBuildingOriginCm))
		{
			OutRooms.Emplace(Transform, MeshAsset->GetBoundingBox());
		}
	}
	OutBuildingOrigin = MatchedOrigin;
	return !OutRooms.IsEmpty();
}

void UAcWorldStreamer::WakeAnimatedScenery()
{
	const float WinterWeight = UAcDefaultAnimatedSceneryComponent::ResolveWinterWeight(
		Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr);
	// Smooth eases update inside the bounded slice below; only a snap (Original View, Classic,
	// EaseSeconds 0, or the final frame reaching 0.0) sweeps every resident rig on that frame.
	const bool bSnapped = State().LastAnimatedSceneryWinterWeight >= 0.0f &&
		((WinterWeight == 0.0f && State().LastAnimatedSceneryWinterWeight > 0.0f) ||
		 FMath::Abs(WinterWeight - State().LastAnimatedSceneryWinterWeight) >= 0.5f);
	State().LastAnimatedSceneryWinterWeight = WinterWeight;

	// Slices: each sleeping rig is looked at about every this many ticks (about a quarter second),
	// the same wake latency as the tick interval it replaces (#3816).
	constexpr int32 WakeSlices = 8;
	const int32 Budget = bSnapped
		? State().AnimatedScenery.Num()
		: FMath::DivideAndRoundUp(State().AnimatedScenery.Num(), WakeSlices);
	for (int32 Checked = 0; Checked < Budget && State().AnimatedScenery.Num() > 0; )
	{
		if (State().AnimatedSceneryWakeCursor >= State().AnimatedScenery.Num())
		{
			State().AnimatedSceneryWakeCursor = 0;
		}
		UAcDefaultAnimatedSceneryComponent* Rig = State().AnimatedScenery[State().AnimatedSceneryWakeCursor].Get();
		if (!Rig)
		{
			State().AnimatedScenery.RemoveAtSwap(State().AnimatedSceneryWakeCursor);  // destroyed with its block
			if (!bSnapped)
			{
				++Checked;
			}
			continue;
		}
		Rig->ApplyWinterWeight(WinterWeight);
		if (!Rig->IsWinterHidden() && !Rig->IsComponentTickEnabled() &&
			Rig->IsRegistered() && Rig->WasDrawnRecently())
		{
			Rig->SetComponentTickEnabled(true);
		}
		++State().AnimatedSceneryWakeCursor;
		++Checked;
	}
}
