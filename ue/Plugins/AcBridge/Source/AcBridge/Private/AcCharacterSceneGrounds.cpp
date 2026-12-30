#include "AcCharacterSceneGrounds.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneCamera.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterSceneState.h"
#include "AcDryGround.h"
#include "AcGroundCards.h"
#include "AcLobbyDomain.h"
#include "AcNativeDatDirectory.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcQuietVolcanicGround.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamer.h"
#include "Algo/StableSort.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Math/IntPoint.h"
#include "Misc/Paths.h"
#include "PipelineStateCache.h"
#include "Util/AcPlacePipelines.h"

TArray<FAcCharacterSceneGrounds::FArea> FAcCharacterSceneGrounds::PlanAreas(const FPlanInput& Input)
{
	TArray<FArea> Areas;
	if (Input.bUsesOtherDats)
	{
		return Areas;
	}
	const auto AddPlace = [&Areas, &Input](const FAcCharacterSceneSpot* Place)
	{
		if (Place)
		{
			Areas.AddUnique({Place->Landblock, AcGroundWindow::LimitRadius(Input.SceneRadius, Place->SceneryRadius),
				AcCharacterSceneSpots::FindScenePlace(*Place, Input.AspectRatio), Place->bGroundWorn});
		}
	};
	if (Input.AwaitedPlace)
	{
		AddPlace(Input.AwaitedPlace);
		return Areas;
	}
	if (Input.EntryLandblock != 0u)
	{
		Areas.Add({Input.EntryLandblock, Input.EntryRadius});
	}
	AddPlace(Input.PointedPlace);
	for (const FAcCharacterSceneSpot* Place : Input.WantedPlaces)
	{
		AddPlace(Place);
	}
	for (const FAcCharacterSceneSpot* Place : Input.OtherPlaces)
	{
		AddPlace(Place);
	}
	return Areas;
}

bool FAcCharacterSceneGrounds::UsesOtherDatDirectory(const FString& SceneDatDirectory, const FString& TargetDatDirectory)
{
	if (SceneDatDirectory.IsEmpty() || TargetDatDirectory.IsEmpty())
	{
		return true;
	}
	FString ScenePath = SceneDatDirectory;
	FString TargetPath = TargetDatDirectory;
	FPaths::NormalizeDirectoryName(ScenePath);
	FPaths::NormalizeDirectoryName(TargetPath);
	return !FPaths::IsSamePath(ScenePath, TargetPath);
}

TArray<FAcCharacterSceneGrounds::FGround> FAcCharacterSceneGrounds::FindGrounds(const UAcWorldStreamer& Streamer,
	const UAcRegionalScenerySubsystem& Scenery, const FArea& Area)
{
	const int32 East = static_cast<int32>(Area.Landblock >> 8);
	const int32 North = static_cast<int32>(Area.Landblock & 0xFFu);
	const auto Distance = [East, North](const FIntPoint& Block)
	{
		return FMath::Max(FMath::Abs(Block.X - East), FMath::Abs(Block.Y - North));
	};
	TArray<FIntPoint> Blocks;
	for (int32 X = FMath::Max(East - Area.Radius, 0); X <= FMath::Min(East + Area.Radius, 0xFF); ++X)
	{
		for (int32 Y = FMath::Max(North - Area.Radius, 0); Y <= FMath::Min(North + Area.Radius, 0xFF); ++Y)
		{
			if (Area.View && !AcGroundWindow::MaySeeBlocks(*Area.View, X, Y, X, Y))
			{
				continue;
			}
			Blocks.Emplace(X, Y);
		}
	}
	Algo::StableSortBy(Blocks, Distance);
	TArray<FGround> Grounds;
	const bool bDryGrounds = FAcDryGround::IsEnabled();
	TSet<FSoftObjectPath> NeedWater;
	const auto AddOne = [&Grounds](const FSoftObjectPath& Path, bool bNear, bool bKept)
	{
		FGround* Ground = Grounds.FindByPredicate([&Path](const FGround& Other) { return Other.Path == Path; });
		FGround& Found = Ground ? *Ground : Grounds.Add_GetRef({Path});
		Found.bNear |= bNear;
		Found.bKept |= bKept;
	};
	const auto Add = [&AddOne, &Grounds](const FSoftObjectPath& Ground, bool bNear, bool bKept)
	{
		AddOne(Ground, bNear, bKept);
		// Part of a volcanic block may wear the quiet variant.
		if (const FSoftObjectPath Quiet = AcQuietVolcanicGround::FindVariantPath(Ground); Quiet.IsValid())
		{
			AddOne(Quiet, bNear, bKept);
			Grounds.FindByPredicate([&Quiet](const FGround& Other) { return Other.Path == Quiet; })->bQuiet = true;
		}
	};
	for (const FIntPoint& Block : Blocks)
	{
		const uint32 Word = static_cast<uint32>(Block.X << 8 | Block.Y);
		if (const UMaterialInterface* Native = Streamer.FindNativeGround(Word))
		{
			// A block of a region stands with the native ground until the region's own page is in.
			const FSoftObjectPath Ground = Scenery.FindGround(Word, FSoftObjectPath(Native));
			// Lumen reaches about one landblock (FAcGroundCards::RangeCm).
			const bool bNear = !FAcGroundCards::IsNearOnly() || Distance(Block) <= 1;
			Add(FSoftObjectPath(Native), bNear && !Ground.IsValid(), !Ground.IsValid());
			if (bDryGrounds && Streamer.HasGroundWater(Word))
			{
				NeedWater.Add(Ground.IsValid() ? Ground : FSoftObjectPath(Native));
			}
			if (Ground.IsValid())
			{
				Add(Ground, bNear, true);
			}
		}
	}
	// The dry version alone where no block needs the other, as FAcDryGround chooses.
	for (FGround& Ground : Grounds)
	{
		const FSoftObjectPath Dry = bDryGrounds && !NeedWater.Contains(Ground.Path) ? FAcDryGround::FindVariantPath(Ground.Path) : FSoftObjectPath();
		if (Dry.IsValid())
		{
			Ground.Water = Ground.Path;
			Ground.Path = Dry;
		}
	}
	return Grounds;
}

void FAcCharacterSceneGrounds::Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
	const UStaticMeshComponent* Surface, TConstArrayView<FArea> Areas, EPace Pace)
{
	CancelLoads(Areas);
	if (Areas.IsEmpty() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	Jobs.RemoveAll([Surface](FJob& Job) { return !Advance(Job, Surface); });
	if (!HasRoom(Pace))
	{
		return;
	}
	const UMaterialInstance* Drawn = Surface ? Cast<UMaterialInstance>(Surface->GetMaterial(0)) : nullptr;
	const TWeakObjectPtr<const UMaterialInterface> Ground = Surface ? (Drawn ? Drawn->Parent.Get() : nullptr)
		: Streamer.FindNativeGround(Areas[0].Landblock);
	const uint64 Terrain = Streamer.GetTerrainSourceRevision();
	const bool bAwaited = Pace == EPace::Awaited;
	if (Ground == DoneGround && Terrain == DoneTerrain && bDoneAwaited == bAwaited && DoneAreas == Areas)
	{
		return;
	}
	// The water versions that no place here draws come after all else: the first shore in the world would wait for them.
	// Not while the player waits: every compile beside those of the place slows them down.
	const bool bWaterVersionsToo = FAcDryGround::IsEnabled() && !bAwaited;
	for (int32 Pass = 0; Pass < (bWaterVersionsToo ? 2 : 1); ++Pass)
	{
		for (const FArea& Area : Areas)
		{
			for (FGround& Next : FindGrounds(Streamer, Scenery, Area))
			{
				if (Pass == 1)
				{
					Next.Path = Next.Water;
				}
				// Each ground's cards for Lumen are one more compile of up to 20 s, which slows down those a place waits for.
				Next.bNear &= !bAwaited || (Area.bGroundWorn && !Next.bQuiet);
				const FAsked* Before = Asked.Find(Next.Path);
				if (!Next.Path.IsValid() || (Before && (Before->bNear || !Next.bNear)) || (bAwaited && !Next.bKept))
				{
					continue;
				}
				if (!HasRoom(Pace))
				{
					return;
				}
				Begin(Next, Area, Pace);
			}
		}
	}
	DoneAreas = Areas;
	DoneGround = Ground;
	DoneTerrain = Terrain;
	bDoneAwaited = bAwaited;
}

void FAcCharacterSceneGrounds::Begin(const FGround& Ground, const FArea& Area, EPace Pace)
{
	FJob& Job = Jobs.AddDefaulted_GetRef();
	Job.Ground = Ground;
	Job.Area = Area;
	Job.Pace = Pace;
	Job.Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(Ground.Path, FStreamableDelegate(),
		Pace == EPace::Awaited ? FStreamableManager::AsyncLoadHighPriority : FStreamableManager::DefaultAsyncLoadPriority);
	Asked.Add(Ground.Path, {Job.Load, Ground.bNear});
}

bool FAcCharacterSceneGrounds::Advance(FJob& Job, const UStaticMeshComponent* Surface)
{
	if (Job.Load)
	{
		if (Job.Load->IsLoadingInProgress())
		{
			return true;
		}
		// A missing one is reported by what draws it.
		UMaterialInterface* Loaded = Cast<UMaterialInterface>(Job.Load->GetLoadedAsset());
		Job.Load.Reset();
		if (!Loaded)
		{
			return false;
		}
		UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: ground %s asked for ahead"), *Loaded->GetName());
		Job.Material = Loaded;
		Job.Seconds = FPlatformTime::Seconds();
		Request(Job, *Loaded, Surface);
	}
	if (AcUtil::CountCompiling(Job.Compiling) > 0)
	{
		return true;
	}
	UMaterialInterface* Material = Job.Material.Get();
	if (!Material)
	{
		return false;
	}
	if (!UAcRegionalScenerySubsystem::HasGroundShaders(*Material))
	{
		return true;
	}
	// Asked again until nothing compiles: the first answer may name only the gathering of the pipelines, or in the editor
	// none, for shaders still to compile.
	Request(Job, *Material, Surface);
	if (AcUtil::CountCompiling(Job.Compiling) > 0)
	{
		return true;
	}
	UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: ground %s ready after %.0f ms"), *Material->GetName(),
		(FPlatformTime::Seconds() - Job.Seconds) * 1000.0);
	return false;
}

void FAcCharacterSceneGrounds::Request(FJob& Job, UMaterialInterface& Material, const UStaticMeshComponent* Surface)
{
	// Medium would wait behind thousands the engine asks for. What the player waits for is raised above both
	// (AcUtil::BoostScenePipelines) as soon as it stands.
	Job.Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(
		Material, Surface, Job.Pace == EPace::Awaited ? EPSOPrecachePriority::Highest : EPSOPrecachePriority::High, Job.Ground.bNear);
}

bool FAcCharacterSceneGrounds::HasRoom(EPace Pace) const
{
	if (Pace != EPace::SideBySide)
	{
		return Pace == EPace::Awaited || Jobs.IsEmpty();
	}
	// Half of the threads the engine compiles on (three quarters of all).
	const int32 Threads = FMath::Max(FPlatformMisc::NumberOfCoresIncludingHyperthreads() * 3 / 8, 1);
	int32 Taken = 0;
	for (const FJob& Job : Jobs)
	{
		Taken += FMath::Max(Job.Compiling.Num(), 1);
	}
	return Taken < Threads;
}

void FAcCharacterSceneGrounds::CancelLoads(TConstArrayView<FArea> Kept)
{
	Jobs.RemoveAll([this, Kept](const FJob& Job)
	{
		if (!Job.Load || Kept.Contains(Job.Area))
		{
			return false;
		}
		Job.Load->CancelHandle();
		Asked.Remove(Job.Ground.Path);
		DoneAreas.Reset();
		return true;
	});
}

void FAcCharacterSceneGrounds::Reset()
{
	CancelLoads();
	*this = FAcCharacterSceneGrounds();
}

bool UAcCharacterSceneDomain::IsPlaceAwaited() const
{
	if (!State || State->bLeaving)
	{
		return false;
	}
	if (!bShown || !State->bPlaceWhole)
	{
		// Before the first is asked for, too: the game still starts.
		return bShown || !State->Spot;
	}
	return State->Wanted != State->Spot && !State->Places.IsStanding(State->Wanted);
}

void UAcCharacterSceneDomain::CompileOwnGrounds()
{
	// The driver takes longest for a region's ground, and a landblock only asks for it once it stands: asked for as soon as
	// the place is known, it compiles beside everything else instead of after it (#9989).
	FAcCharacterSceneState& Scene = *State;
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const UAcRegionalScenerySubsystem* Scenery = World ? World->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
	uint8 TerrainType = 0;
	if (!Streamer || !Scenery || !Scene.Spot || Scene.bLeaving ||
		!Streamer->SampleTerrainType(Scene.Spot->Landblock, FVector::ZeroVector, TerrainType))
	{
		// Which ground it is follows from its terrain, which is still being read.
		return;
	}
	FAcCharacterSceneGrounds::FPlanInput Plan;
	Plan.SceneRadius = AcGroundWindow::FindSceneRadius();
	Plan.AspectRatio = AcCharacterSceneCamera::FindAspectRatio(*World);
	// Whatever DATs the server chosen uses (bUsesOtherDats): this place is drawn from the scene's own until a session with
	// others starts, and is let go then (FollowSelection).
	Plan.AwaitedPlace = Scene.Spot;
	Scene.Grounds.Update(*Streamer, *Scenery, /*Surface=*/nullptr, FAcCharacterSceneGrounds::PlanAreas(Plan),
		FAcCharacterSceneGrounds::EPace::Awaited);
}

void UAcCharacterSceneDomain::CompileGroundsAhead()
{
	FAcCharacterSceneState& Scene = *State;
	if (!Scene.bPlaceWhole)
	{
		CompileOwnGrounds();
		return;
	}
	const bool bAwaited = IsPlaceAwaited();
	if (Scene.bLeaving || (Scene.Wanted != Scene.Spot && !bAwaited))
	{
		return;
	}
	const AActor* Terrain = Streamer ? Streamer->GetTerrainActorForBiome(Scene.Spot->Landblock) : nullptr;
	const UStaticMeshComponent* Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	UAcRegionalScenerySubsystem* Scenery = Subsystem->GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>();
	if (!Surface || !Scenery)
	{
		return;
	}
	const UAcPreWorldDomain* PreWorld = Subsystem ? Subsystem->GetDomain<UAcPreWorldDomain>() : nullptr;
	const UAcPreWorldModel* Model = PreWorld ? PreWorld->GetModel() : nullptr;
	const EAcPreWorldPresentationMode Mode = Model ? Model->GetMode() : EAcPreWorldPresentationMode::Disconnected;
	const bool bBeforeList = Mode != EAcPreWorldPresentationMode::CharacterList &&
		Mode != EAcPreWorldPresentationMode::Creating && Mode != EAcPreWorldPresentationMode::Entering;
	if (bBeforeList && !Scene.LastPlayed.IsCurrent())
	{
		Scene.Grounds.CancelLoads();
		return;
	}
	FAcCharacterSceneGrounds::FPlanInput Plan;
	Plan.EntryLandblock = FollowedGid > 0 ? Scene.EntryLandblock : 0u;
	Plan.EntryRadius = AcGroundWindow::GetPlayerRadius();
	Plan.SceneRadius = AcGroundWindow::FindSceneRadius();
	Plan.AspectRatio = AcCharacterSceneCamera::FindAspectRatio(*Subsystem->GetWorld());
	Plan.AwaitedPlace = bAwaited ? Scene.Wanted : nullptr;
	Plan.PointedPlace = Scene.Places.GetPointed();
	const FString DatDirectory = AcResolveSessionDatDirectory(Subsystem);
	TArray<const FAcCharacterSceneSpot*, TInlineAllocator<16>> Others;
	if (!Scene.bRestCompiles)
	{
		// What stands round the place shown goes before those nobody asked for (#9989).
		Plan.WantedPlaces = Scene.Places.GetWanted();
		for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(Scene.Spot->Heritage, /*bTownsFirst=*/true))
		{
			Others.Add(&Scene.Landmarks.Find(Heritage, DatDirectory));
		}
	}
	Plan.OtherPlaces = Others;
	Plan.bUsesOtherDats = UsesOtherDats();
	if (!bAwaited)
	{
		Scenery->RequestReliefPipelines();
	}
	constexpr uint32 HoltburgLandblock = 0xA9B4u;
	if (!Plan.bUsesOtherDats && (Plan.EntryLandblock == HoltburgLandblock || Scene.Spot->Landblock == HoltburgLandblock))
	{
		if (UAcAssetLibrary* Assets = Subsystem->GetDomain<UAcAssetLibrary>())
		{
			Assets->RequestTownInteriorPipelines();
		}
	}
	// A compile that began runs to its end, up to 20 s with others beside it. Someone may enter the world any moment, and
	// where to is not known before a character's first time in it on this machine: its own grounds would wait (#9989).
	const bool bMayEnterUnknown = !bAwaited && Mode == EAcPreWorldPresentationMode::CharacterList && Plan.EntryLandblock == 0u;
	Scene.Grounds.Update(*Streamer, *Scenery, Surface, FAcCharacterSceneGrounds::PlanAreas(Plan),
		bMayEnterUnknown ? FAcCharacterSceneGrounds::EPace::OneAtATime : FAcCharacterSceneGrounds::EPace::SideBySide);
}

bool UAcCharacterSceneDomain::IsPicking() const
{
	// Not IsBeforeList: a native session's lobby is Ready until the world, through these screens too.
	const UAcPreWorldDomain* PreWorld = Subsystem ? Subsystem->GetDomain<UAcPreWorldDomain>() : nullptr;
	const UAcPreWorldModel* Model = PreWorld ? PreWorld->GetModel() : nullptr;
	return Model && !PreWorld->IsEntering() && (Model->GetMode() == EAcPreWorldPresentationMode::CharacterList ||
		Model->GetMode() == EAcPreWorldPresentationMode::Creating);
}

bool UAcCharacterSceneDomain::GoesDark() const
{
	return IsPicking() && State && State->Step != ESceneStep::Empty && !State->bLeaving &&
		State->Places.GoesDarkFor(State->Wanted, State->Veil);
}

bool UAcCharacterSceneDomain::IsBuildingCovered() const
{
	return bDrawn && State && State->Context.bStreamsCovered;
}

bool UAcCharacterSceneDomain::UsesOtherDats() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Lobby)
	{
		return false;
	}
	if (const FString* SessionDats = Lobby->FindNativeSessionDatDirectory())
	{
		return FAcCharacterSceneGrounds::UsesOtherDatDirectory(State->DatDirectory, *SessionDats);
	}
	if (!IsBeforeList())
	{
		return false;
	}
	const FAcLobbyState& LobbyState = Lobby->GetState();
	const FAcLobbyServer* Server = LobbyState.FindServer(LobbyState.LastServerId);
	// An empty DatFolderId means the default DAT folder; still resolve and compare it so a scene
	// left over from a custom-DAT session never prewarms grounds for a default-folder server.
	const FString FolderId = Server ? Server->DatFolderId : FString();
	if (!State->bCheckedServerDats || State->CheckedServerDatFolderId != FolderId ||
		State->CheckedServerDatDirectory != State->DatDirectory)
	{
		State->bCheckedServerDats = true;
		State->CheckedServerDatFolderId = FolderId;
		State->CheckedServerDatDirectory = State->DatDirectory;
		const FString ServerDats = AcResolveNativeDatDirectory(FolderId);
		State->bServerUsesOtherDats = FAcCharacterSceneGrounds::UsesOtherDatDirectory(State->DatDirectory, ServerDats);
	}
	return State->bServerUsesOtherDats;
}

void UAcCharacterSceneDomain::AdvanceClearing()
{
	FAcCharacterSceneState& Scene = *State;
	if (Scene.bClearing && Streamer && !Streamer->IsRetiring() && FPlatformTime::Seconds() - Scene.PlaceSeconds > 0.1)
	{
		Scene.bClearing = false;
		if (GEngine)
		{
			GEngine->ForceGarbageCollection(true);
		}
	}
}
