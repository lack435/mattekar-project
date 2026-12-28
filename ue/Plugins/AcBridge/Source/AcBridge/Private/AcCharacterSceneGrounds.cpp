#include "AcCharacterSceneGrounds.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterSceneState.h"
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
#include "Engine/StreamableManager.h"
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
	if (Input.EntryLandblock != 0u)
	{
		// On the server list every request stays one compile at a time at medium priority behind the hold;
		// at character select the chosen character's destination steps up to high priority.
		const EPSOPrecachePriority EntryPriority = Input.bBeforeList ? EPSOPrecachePriority::Medium : EPSOPrecachePriority::High;
		Areas.Add({Input.EntryLandblock, Input.EntryRadius, EntryPriority});
	}
	for (const FAcCharacterSceneSpot* Place : Input.WantedPlaces)
	{
		if (Place)
		{
			Areas.AddUnique({Place->Landblock, AcGroundWindow::LimitRadius(Input.SceneRadius, Place->SceneryRadius), EPSOPrecachePriority::Medium,
				AcCharacterSceneSpots::FindScenePlace(*Place, Input.AspectRatio)});
		}
	}
	if (Input.WantedPlaces.IsEmpty())
	{
		for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(Input.ShownHeritage, /*bTownsFirst=*/true))
		{
			const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(Heritage);
			Areas.AddUnique({Spot.Landblock, AcGroundWindow::LimitRadius(Input.SceneRadius, Spot.SceneryRadius), EPSOPrecachePriority::Medium,
				AcCharacterSceneSpots::FindScenePlace(Spot, Input.AspectRatio)});
		}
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
	const auto AddOne = [&Grounds](const FSoftObjectPath& Path, bool bNear)
	{
		FGround* Ground = Grounds.FindByPredicate([&Path](const FGround& Other) { return Other.Path == Path; });
		(Ground ? *Ground : Grounds.Add_GetRef({Path})).bNear |= bNear;
	};
	const auto Add = [&AddOne](const FSoftObjectPath& Ground, bool bNear)
	{
		AddOne(Ground, bNear);
		// Part of a volcanic block may wear the quiet variant.
		if (const FSoftObjectPath Quiet = AcQuietVolcanicGround::FindVariantPath(Ground); Quiet.IsValid())
		{
			AddOne(Quiet, bNear);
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
			Add(FSoftObjectPath(Native), bNear && !Ground.IsValid());
			if (Ground.IsValid())
			{
				Add(Ground, bNear);
			}
		}
	}
	return Grounds;
}

void FAcCharacterSceneGrounds::Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
	const UStaticMeshComponent& Surface, TConstArrayView<FArea> Areas)
{
	if (Areas.IsEmpty())
	{
		CancelPendingLoad();
		return;
	}
	if (Loading && LoadingAreas != Areas)
	{
		CancelPendingLoad();
	}
	if (!PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	if (Loading)
	{
		if (Loading->IsLoadingInProgress())
		{
			return;
		}
		// A missing one is reported by what draws it.
		if (UMaterialInterface* Ground = Cast<UMaterialInterface>(Loading->GetLoadedAsset()))
		{
			UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: ground %s asked for ahead"), *Ground->GetName());
			Current = Ground;
			CurrentSeconds = FPlatformTime::Seconds();
			const FAsked* Wanted = Asked.Find(LoadingPath);
			bNear = Wanted && Wanted->bNear;
			Request(*Ground, Surface, bNear && Priority != EPSOPrecachePriority::Medium);
		}
		Loading.Reset();
		LoadingPath.Reset();
		LoadingAreas.Reset();
	}
	if (AcUtil::CountCompiling(Compiling) > 0)
	{
		return;
	}
	Compiling.Reset();
	if (UMaterialInterface* Ground = Current.Get())
	{
		if (!UAcRegionalScenerySubsystem::HasGroundShaders(*Ground))
		{
			return;
		}
		if (bShadersMissing || (bNear && !bCardsRequested))
		{
			Request(*Ground, Surface, bNear && (!bShadersMissing || bCardsRequested));
			return;
		}
		UE_LOG(LogAcBridge, Verbose, TEXT("Character scene: ground %s ready after %.0f ms"), *Ground->GetName(),
			(FPlatformTime::Seconds() - CurrentSeconds) * 1000.0);
		Current.Reset();
	}
	const UMaterialInstance* Drawn = Cast<UMaterialInstance>(Surface.GetMaterial(0));
	const TWeakObjectPtr<const UMaterialInterface> Ground = Drawn ? Drawn->Parent.Get() : nullptr;
	const uint64 Terrain = Streamer.GetTerrainSourceRevision();
	if (Ground == DoneGround && Terrain == DoneTerrain && DoneAreas == Areas)
	{
		return;
	}
	for (const FArea& Area : Areas)
	{
		for (const FGround& Next : FindGrounds(Streamer, Scenery, Area))
		{
			const FAsked* Before = Asked.Find(Next.Path);
			if (!Before || (Next.bNear && !Before->bNear))
			{
				BeginLoad(Next, Area.Priority, Areas);
				return;
			}
		}
	}
	DoneAreas = Areas;
	DoneGround = Ground;
	DoneTerrain = Terrain;
}

void FAcCharacterSceneGrounds::BeginLoad(const FGround& Ground, EPSOPrecachePriority InPriority, TConstArrayView<FArea> InAreas)
{
	Loading = UAssetManager::GetStreamableManager().RequestAsyncLoad(Ground.Path);
	LoadingPath = Ground.Path;
	LoadingAreas = InAreas;
	Priority = InPriority;
	Asked.Add(Ground.Path, {Loading, Ground.bNear});
}

void FAcCharacterSceneGrounds::CancelPendingLoad()
{
	if (Loading)
	{
		Loading->CancelHandle();
		Loading.Reset();
	}
	if (LoadingPath.IsValid())
	{
		Asked.Remove(LoadingPath);
		LoadingPath.Reset();
	}
	LoadingAreas.Reset();
}

void FAcCharacterSceneGrounds::Request(UMaterialInterface& Ground, const UStaticMeshComponent& Surface, bool bCards)
{
	Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(Ground, Surface, Priority, bCards);
	bCardsRequested = bCards;
	bShadersMissing = !UAcRegionalScenerySubsystem::HasGroundShaders(Ground);
}

void FAcCharacterSceneGrounds::Reset()
{
	CancelPendingLoad();
	*this = FAcCharacterSceneGrounds();
}

bool UAcCharacterSceneDomain::IsPicking() const
{
	// Not IsBeforeList: a native session's lobby is Ready until the world, through these screens too.
	const UAcPreWorldDomain* PreWorld = Subsystem ? Subsystem->GetDomain<UAcPreWorldDomain>() : nullptr;
	const UAcPreWorldModel* Model = PreWorld ? PreWorld->GetModel() : nullptr;
	return Model && (Model->GetMode() == EAcPreWorldPresentationMode::CharacterList ||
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
