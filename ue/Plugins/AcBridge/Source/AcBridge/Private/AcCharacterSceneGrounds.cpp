#include "AcCharacterSceneGrounds.h"

#include "AcBridgeLog.h"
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
#include "PipelineStateCache.h"
#include "Util/AcPlacePipelines.h"

TArray<FSoftObjectPath> FAcCharacterSceneGrounds::FindGrounds(const UAcWorldStreamer& Streamer,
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
			Blocks.Emplace(X, Y);
		}
	}
	Algo::StableSortBy(Blocks, Distance);
	TArray<FSoftObjectPath> Grounds;
	for (const FIntPoint& Block : Blocks)
	{
		const uint32 Word = static_cast<uint32>(Block.X << 8 | Block.Y);
		if (const UMaterialInterface* Native = Streamer.FindNativeGround(Word))
		{
			// A block of a region stands with the native ground until the region's own page is in.
			Grounds.AddUnique(FSoftObjectPath(Native));
			if (const FSoftObjectPath Ground = Scenery.FindGround(Word, FSoftObjectPath(Native)); Ground.IsValid())
			{
				Grounds.AddUnique(Ground);
			}
		}
	}
	return Grounds;
}

void FAcCharacterSceneGrounds::Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
	const UStaticMeshComponent& Surface, TConstArrayView<FArea> Areas)
{
	if (Areas.IsEmpty() || !PipelineStateCache::IsPSOPrecachingEnabled())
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
			Request(*Ground, Surface, Priority != EPSOPrecachePriority::Medium);
		}
		Loading.Reset();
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
		if (bShadersMissing || !bCardsRequested)
		{
			Request(*Ground, Surface, !bShadersMissing || bCardsRequested);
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
		for (const FSoftObjectPath& Next : FindGrounds(Streamer, Scenery, Area))
		{
			if (!Asked.Contains(Next))
			{
				Loading = UAssetManager::GetStreamableManager().RequestAsyncLoad(Next);
				Priority = Area.Priority;
				Asked.Add(Next, Loading);
				return;
			}
		}
	}
	DoneAreas = Areas;
	DoneGround = Ground;
	DoneTerrain = Terrain;
}

void FAcCharacterSceneGrounds::Request(UMaterialInterface& Ground, const UStaticMeshComponent& Surface, bool bCards)
{
	Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(Ground, Surface, Priority, bCards);
	bCardsRequested = bCards;
	bShadersMissing = !UAcRegionalScenerySubsystem::HasGroundShaders(Ground);
}

void FAcCharacterSceneGrounds::Reset()
{
	*this = FAcCharacterSceneGrounds();
}
