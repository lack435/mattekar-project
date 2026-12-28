// ============================================================================
// World-wide road paving window: the authored stone prototypes are instanced along every retail
// road within a few landblocks of the player. Placement runs on a worker thread from copied
// inputs; components are built a few per tick, so a region crossing never pays a whole block's
// placement or instancing on one frame. Layouts are cached by input digest, so a block that
// streams back in reuses its layout.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "AcGroundWindow.h"
#include "AcHoldPacing.h"
#include "AcQuietVolcanicGround.h"
#include "AcRoadPavingStreamer.h"
#include "AcAssetLibrary.h"
#include "AcWorldStreamerHelpers.h"
#include "AcRoadPaving.h"
#include "AcRoadPavingPlacement.h"
#include "AcBridgeLog.h"
#include "Util/AcFrameMath.h"
#include "Async/Async.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	// Stones are 30-50 cm; beyond about 150 m they are sub-pixel at the canonical view, so the
	// paved window stays small and the instances fade well inside it.
	TAutoConsoleVariable<int32> CVarPavingRadius(TEXT("ac.paving.RadiusBlocks"), 2,
		TEXT("Landblock radius around the player that carries physical road paving (0 = off)."));
	TAutoConsoleVariable<float> CVarPavingBudgetMs(TEXT("ac.paving.BudgetMs"), 1.5f,
		TEXT("Per-tick game-thread budget (ms) for building paving components."));
	TAutoConsoleVariable<int32> CVarPavingCullStartCm(TEXT("ac.paving.CullStartCm"), 12000,
		TEXT("Distance (cm) at which paving stones start fading out."));
	TAutoConsoleVariable<int32> CVarPavingCullEndCm(TEXT("ac.paving.CullEndCm"), 16000,
		TEXT("Distance (cm) beyond which paving stones are culled."));
	constexpr int32 PavingCacheEntries = 24;
	constexpr int32 PavingInputCacheEntries = 64;
	constexpr int32 RoadPresenceThreshold = 25; // control byte above which the road channel supports paving

	template <typename TValue>
	void TouchBounded(TMap<uint32, TValue>& Map, TArray<uint32>& Order, uint32 Word, int32 Limit)
	{
		Order.Remove(Word);
		Order.Add(Word);
		while (Order.Num() > Limit)
		{
			Map.Remove(Order[0]);
			Order.RemoveAt(0);
		}
	}
}

bool AcWorldStreamerPrivate::ControlPlaneHasRoad(const TArray<uint8>& WeightPlane, int32 BytesPerTexel)
{
	if (BytesPerTexel < 2) { return false; }
	for (int64 Offset = 1; Offset < WeightPlane.Num(); Offset += BytesPerTexel)
	{
		if (WeightPlane[Offset] > RoadPresenceThreshold) { return true; }
	}
	return false;
}

bool UAcWorldStreamer::GetTerrainGridPositions(uint32 Word, TArray<FVector>& OutGrid) const
{
	if (State().WorldVertexDim != AcRoadPaving::GridDim)
	{
		return false;
	}
	// The heights the terrain mesh renders: a DAT outdoor overlay's own grid, and its patched height on
	// the vertices a baked neighbour shares with it, so stones and their pooling sit on the drawn ground.
	const int32 VD = State().WorldVertexDim;
	const float CS = State().WorldCellSizeM * AcUtil::AcToUe;
	OutGrid.SetNumUninitialized(VD * VD);
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			float Z = 0.0f;
			uint8 Type = 0;
			if (!GetTerrainVertex(Word, X, Y, Z, Type))
			{
				// An absent block is ordinary streaming; a present block with unreadable heights loses
				// its paving (and its neighbours' context), which must not go unnoticed.
				bool bAlreadyWarned = false;
				if (FindRenderTerrain(Word))
				{
					State().UnreadableTerrainGridWarned.Add(Word, &bAlreadyWarned);
					if (!bAlreadyWarned)
					{
						UE_LOG(LogAcWorldStream, Warning,
							TEXT("Road paving: landblock 0x%04X has terrain but vertex (%d, %d) has no readable height; "
								"the block draws no paving stones."), Word, X, Y);
					}
				}
				OutGrid.Reset();
				return false;
			}
			OutGrid[X * VD + Y] = FVector(X * CS, -Y * CS, Z);
		}
	}
	return true;
}

UMeshComponent* UAcWorldStreamer::FindTerrainSplatSurface(uint32 Word) const
{
	if (UsesDatOutdoorTerrain(Word))
	{
		return nullptr;
	}
	const TWeakObjectPtr<AActor>* Actor = State().TerrainActors.Find(Word);
	if (!Actor || !Actor->IsValid()) { return nullptr; }
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->Get()->GetRootComponent());
	return Mesh && Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(AcQuietVolcanicGround::FullSlot)) ? Mesh : nullptr;
}

void UAcWorldStreamer::TickRoadPaving(bool bHavePlayerLandblock, uint32 PlayerLandblock, bool bIndoors, bool bDeferUnseen)
{
	if (RoadPaving)
	{
		RoadPaving->TickRoadPaving(*this, bHavePlayerLandblock, PlayerLandblock, bIndoors, bDeferUnseen);
	}
}

bool UAcWorldStreamer::FindRoadPavingRise(uint32 Landblock, const FVector& WorldPoint, double& OutRiseCm,
	double& OutGroundZ) const
{
	return RoadPaving && RoadPaving->FindRoadPavingRise(Landblock, WorldPoint, OutRiseCm, OutGroundZ);
}

static void SetPhysicalRoads(UMeshComponent& Terrain, float Value)
{
	AcQuietVolcanicGround::Write(Terrain, [Value](UMaterialInstanceDynamic& Material)
	{
		Material.SetScalarParameterValue(TEXT("HoltburgPhysicalRoads"), Value);
	});
}

void UAcRoadPavingStreamer::RemoveRoadPaving(UAcWorldStreamer& Streamer, uint32 Word)
{
	FAcRoadPavingBlock* Block = RoadPavingBlocks.Find(Word);
	if (!Block) { return; }
	for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Weak : Block->Components)
	{
		if (UInstancedStaticMeshComponent* Component = Weak.Get())
		{
			Component->DestroyComponent();
		}
	}
	if (UMeshComponent* Terrain = Streamer.FindTerrainSplatSurface(Word))
	{
		SetPhysicalRoads(*Terrain, 0.0f);
	}
	// A placement still running on a worker finishes on its own copy and is dropped.
	RoadPavingBlocks.Remove(Word);
}

void UAcRoadPavingStreamer::RememberRoadPavingLayout(uint32 Word, const TSharedPtr<AcRoadPaving::FLayout>& Layout)
{
	RoadPavingCache.Add(Word, Layout);
	TouchBounded(RoadPavingCache, RoadPavingCacheOrder, Word, PavingCacheEntries);
}

bool UAcRoadPavingStreamer::EnsureRoadPavingAssets()
{
	if (bRoadPavingAssetsResolved) { return bRoadPavingAssetsValid; }
	if (!bRoadPavingAssetsRequested)
	{
		// The 64 prototypes and their material stream in off the game thread; paving starts
		// once they are resident, so the first road never pays a synchronous package load.
		bRoadPavingAssetsRequested = true;
		TArray<FSoftObjectPath> Paths;
		AcRoadPaving::PrototypePaths(Paths);
		RoadPavingLoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
		if (!RoadPavingLoadHandle.IsValid())
		{
			bRoadPavingAssetsResolved = true;
			bRoadPavingAssetsValid = false;
			UE_LOG(LogAcWorldStream, Warning, TEXT("road paving prototypes could not be requested; terrain keeps its textured road"));
		}
		return false;
	}
	if (!RoadPavingLoadHandle.IsValid() || !RoadPavingLoadHandle->HasLoadCompleted()) { return false; }
	bRoadPavingAssetsResolved = true;
	bRoadPavingAssetsValid = AcRoadPaving::LoadPrototypes(
		RoadPavingMeshes, RoadPavingSizes, RoadPavingTops, RoadPavingMaterial);
	RoadPavingLoadHandle.Reset(); // the UPROPERTY arrays keep the assets alive from here
	return bRoadPavingAssetsValid;
}

bool UAcRoadPavingStreamer::PrepareRoadPaving(UAcWorldStreamer& Streamer, uint32 Word)
{
	if (!EnsureRoadPavingAssets()) { return false; }
	const TWeakObjectPtr<AActor>* Owner = Streamer.State().TerrainActors.Find(Word);
	if (!Owner || !Owner->IsValid() || !Streamer.FindTerrainSplatSurface(Word)) { return false; }

	const double Start = FPlatformTime::Seconds();
	AcRoadPaving::FNeighborhood N;
	N.CenterWord = Word;
	Streamer.GetTerrainControlDimensions(N.Resolution, N.Stride);
	const int32 LbX = static_cast<int32>((Word >> 8) & 0xFF), LbY = static_cast<int32>(Word & 0xFF);
	for (int32 DX = -1; DX <= 1; ++DX)
	{
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			const int32 NX = LbX + DX, NY = LbY + DY;
			if (NX < 0 || NX > 0xFF || NY < 0 || NY > 0xFF) { continue; }
			const uint32 NeighborWord = static_cast<uint32>((NX << 8) | NY);
			if (!Streamer.GetTerrainGridPositions(NeighborWord, N.Grids[DX + 1][DY + 1]))
			{
				N.Grids[DX + 1][DY + 1].Reset();
				continue;
			}
			// The control blob and terrain cut are seeked on the game thread; adjacent blocks share
			// their neighbours' inputs, so decoded inputs are kept in a small bounded cache.
			TSharedPtr<const AcRoadPaving::FBlockInputs> Inputs = RoadPavingInputCache.FindRef(NeighborWord);
			if (!Inputs.IsValid())
			{
				if (!ControlReadScratch)
				{
					ControlReadScratch = MakeShared<FAcControlReadScratch>();
				}
				TArray<uint8> Wt;
				if (!Streamer.ReadControlPlanes(NeighborWord, ControlIdxScratch, Wt, *ControlReadScratch))
				{
					N.Grids[DX + 1][DY + 1].Reset();
					continue;
				}
				TSharedRef<AcRoadPaving::FBlockInputs> Read = MakeShared<AcRoadPaving::FBlockInputs>();
				Read->Weights = MoveTemp(Wt);
				// Paving follows the open ground, so no stone stands inside a building floor.
				Read->Ground = Streamer.FindOpenGround(NeighborWord);
				Inputs = Read;
				RoadPavingInputCache.Add(NeighborWord, Inputs);
			}
			TouchBounded(RoadPavingInputCache, RoadPavingInputCacheOrder, NeighborWord, PavingInputCacheEntries);
			N.Weights[DX + 1][DY + 1] = Inputs->Weights;
			N.Ground.Blocks[DX + 1][DY + 1] = Inputs->Ground;
		}
	}
	const uint64 Digest = AcRoadPaving::InputDigest(Word, N, RoadPavingSizes);
	const TSharedPtr<AcRoadPaving::FLayout>* Cached = RoadPavingCache.Find(Word);
	const bool bCached = Cached != nullptr && (*Cached)->Digest == Digest;
	FAcRoadPavingBlock& Block = RoadPavingBlocks.Add(Word);
	Block.Owner = *Owner;
	Block.NextPrototype = 0;
	Block.bCached = bCached;
	if (bCached)
	{
		Block.Pending = *Cached;
		TouchBounded(RoadPavingCache, RoadPavingCacheOrder, Word, PavingCacheEntries);
	}
	else
	{
		// Placement is pure over the copied neighbourhood, so it runs off the game thread.
		Block.Placing = Async(EAsyncExecution::ThreadPool,
			[Word, Neighborhood = MoveTemp(N), Sizes = RoadPavingSizes]()
			{
				TSharedPtr<AcRoadPaving::FLayout> Layout = MakeShared<AcRoadPaving::FLayout>();
				AcRoadPaving::Place(Word, Neighborhood, Sizes, *Layout);
				return Layout;
			});
	}
	Block.PrepareMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	return true;
}

void UAcRoadPavingStreamer::AdvanceRoadPaving(UAcWorldStreamer& Streamer, uint32 Word, FAcRoadPavingBlock& Block, double Deadline)
{
	if (!Block.Pending.IsValid())
	{
		if (!Block.Placing.IsValid() || !Block.Placing.IsReady()) { return; }
		Block.Pending = Block.Placing.Get();
		Block.Placing = TFuture<TSharedPtr<AcRoadPaving::FLayout>>();
		if (Block.Pending.IsValid()) { RememberRoadPavingLayout(Word, Block.Pending); }
	}
	AActor* Owner = Block.Owner.Get();
	UMeshComponent* Terrain = Streamer.FindTerrainSplatSurface(Word);
	if (!Owner || !Terrain || !Block.Pending.IsValid())
	{
		Block.Pending.Reset();
		return;
	}
	const int32 CullStart = CVarPavingCullStartCm.GetValueOnGameThread();
	const int32 CullEnd = FMath::Max(CullStart + 1, CVarPavingCullEndCm.GetValueOnGameThread());
	const double Start = FPlatformTime::Seconds();
	// The stone master's tier MIC; RefreshResidentSurfaceShaderMaterials rebases resident groups.
	UMaterialInterface* StoneMaterial = Streamer.Assets && RoadPavingMaterial
		? Streamer.Assets->ResolveSurfaceShaderVariant(RoadPavingMaterial) : RoadPavingMaterial.Get();
	while (Block.NextPrototype < RoadPavingMeshes.Num())
	{
		if (Block.NextPrototype > 0 && FPlatformTime::Seconds() >= Deadline)
		{
			Block.RealizeMs += (FPlatformTime::Seconds() - Start) * 1000.0;
			return;
		}
		const int32 Prototype = Block.NextPrototype++;
		if (UInstancedStaticMeshComponent* Component = AcRoadPaving::Realize(
				Owner, Cast<UMaterialInstanceDynamic>(Terrain->GetMaterial(AcQuietVolcanicGround::FullSlot)), RoadPavingMeshes[Prototype], StoneMaterial, *Block.Pending, Prototype, CullStart, CullEnd))
		{
			Block.Components.Add(Component);
		}
	}
	Block.RealizeMs += (FPlatformTime::Seconds() - Start) * 1000.0;
	SetPhysicalRoads(*Terrain, Block.Pending->Count > 0 ? 1.0f : 0.0f);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("road paving %04X: %d stones in %d groups, prepare %.2f ms (%s), realize %.2f ms over %d ticks, no collision"),
		Word, Block.Pending->Count, Block.Components.Num(), Block.PrepareMs, Block.bCached ? TEXT("cached") : TEXT("placed async"),
		Block.RealizeMs, Block.RealizeTicks + 1);
	Block.Realized = MoveTemp(Block.Pending);
}

bool UAcRoadPavingStreamer::FindRoadPavingRise(uint32 Landblock, const FVector& WorldPoint, double& OutRiseCm,
	double& OutGroundZ) const
{
	// How far from a stone a point still counts as on it: a point that falls in a joint reads the
	// stones either side.
	constexpr double ReachCm = 10.0;
	const int32 LbX = static_cast<int32>((Landblock >> 8) & 0xFF), LbY = static_cast<int32>(Landblock & 0xFF);
	bool bFound = false;
	// Every stone belongs to the block holding its centre, so a point near an edge also reads the
	// neighbouring blocks' stones.
	for (int32 DX = -1; DX <= 1; ++DX)
	{
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			const int32 X = LbX + DX, Y = LbY + DY;
			if (X < 0 || X > 0xFF || Y < 0 || Y > 0xFF) { continue; }
			const FAcRoadPavingBlock* Block = RoadPavingBlocks.Find(static_cast<uint32>((X << 8) | Y));
			if (!Block || !Block->Realized.IsValid()) { continue; }
			const UInstancedStaticMeshComponent* Stones = nullptr;
			for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Weak : Block->Components)
			{
				if (const UInstancedStaticMeshComponent* Component = Weak.Get())
				{
					Stones = Component;
					break;
				}
			}
			// Stones are hidden outside Remastered World Art; nothing then stands above the terrain.
			if (!Stones || !Stones->IsVisible()) { continue; }
			const FTransform& Frame = Stones->GetComponentTransform();
			const FVector Local = Frame.InverseTransformPosition(WorldPoint);
			double Rise = 0.0, LocalGround = 0.0;
			if (!AcRoadPaving::StoneRise(*Block->Realized, RoadPavingSizes, RoadPavingTops,
				Local.X, Local.Y, ReachCm, Rise, LocalGround))
			{
				continue;
			}
			if (!bFound || Rise > OutRiseCm)
			{
				OutRiseCm = Rise;
				OutGroundZ = Frame.TransformPosition(FVector(Local.X, Local.Y, LocalGround)).Z;
				bFound = true;
			}
		}
	}
	return bFound;
}

void UAcRoadPavingStreamer::TickRoadPaving(UAcWorldStreamer& Streamer, bool bHavePlayerLandblock, uint32 PlayerLandblock, bool bIndoors,
	bool bDeferUnseen)
{
	const int32 Radius = CVarPavingRadius.GetValueOnGameThread();
	bSettled = false;
	// Drop bookkeeping for terrain that retired; its components went with the actor.
	for (auto It = RoadPavingBlocks.CreateIterator(); It; ++It)
	{
		if (!It.Value().Owner.IsValid() || !Streamer.State().TerrainActors.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	if (!bHavePlayerLandblock || bIndoors || Radius <= 0)
	{
		TArray<uint32> Words;
		RoadPavingBlocks.GetKeys(Words);
		for (const uint32 Word : Words) { RemoveRoadPaving(Streamer, Word); }
		bSettled = true;
		TrimReadScratch();
		return;
	}
	// Retire paving that fell outside the window plus one block of hysteresis.
	TArray<uint32> Outside;
	for (const TPair<uint32, FAcRoadPavingBlock>& Pair : RoadPavingBlocks)
	{
		if (AcGroundWindow::DistanceTo(Pair.Key, PlayerLandblock) > Radius + 1) { Outside.Add(Pair.Key); }
	}
	for (const uint32 Word : Outside) { RemoveRoadPaving(Streamer, Word); }

	// Blocks whose nearest ground lies past the stones' cull distance can wait (#9385).
	const auto CanWait = [bDeferUnseen](int32 Distance)
	{
		return bDeferUnseen && (Distance - 1) * AcUtil::AcLandblockMeters * AcUtil::AcToUe > CVarPavingCullEndCm.GetValueOnGameThread();
	};
	const double Deadline = FPlatformTime::Seconds() +
		AcHoldPacing::ScaleSeconds(FMath::Max(0.1f, CVarPavingBudgetMs.GetValueOnGameThread()) / 1000.0,
			AcGroundWindow::IsScene() ? Streamer.State().HoldBudgetScale : 1.0);
	// Continue builds already in flight, nearest first.
	TArray<uint32> InFlight;
	for (const TPair<uint32, FAcRoadPavingBlock>& Pair : RoadPavingBlocks)
	{
		if ((Pair.Value.Pending.IsValid() || Pair.Value.Placing.IsValid()) &&
			!CanWait(AcGroundWindow::DistanceTo(Pair.Key, PlayerLandblock))) { InFlight.Add(Pair.Key); }
	}
	InFlight.Sort([PlayerLandblock](uint32 A, uint32 B)
	{
		const int32 DA = AcGroundWindow::DistanceTo(A, PlayerLandblock), DB = AcGroundWindow::DistanceTo(B, PlayerLandblock);
		return DA == DB ? A < B : DA < DB;
	});
	for (const uint32 Word : InFlight)
	{
		if (FPlatformTime::Seconds() >= Deadline) { return; }
		FAcRoadPavingBlock& Block = RoadPavingBlocks[Word];
		++Block.RealizeTicks;
		AdvanceRoadPaving(Streamer, Word, Block, Deadline);
	}
	if (FPlatformTime::Seconds() >= Deadline) { return; }
	// Nothing to start until the prototypes are resident (or known to be unavailable).
	if (!EnsureRoadPavingAssets())
	{
		bSettled = bRoadPavingAssetsResolved;
		return;
	}
	// Start the nearest unpaved road block in the window, or in that of a town that stands ready behind character
	// select (#9476); one per tick keeps the frame bounded.
	uint32 Best = 0;
	int32 BestDistance = INT32_MAX;
	const auto FindNearest = [&](uint32 Center)
	{
		const int32 CenterX = static_cast<int32>((Center >> 8) & 0xFF);
		const int32 CenterY = static_cast<int32>(Center & 0xFF);
		for (int32 DX = -Radius; DX <= Radius; ++DX)
		{
			for (int32 DY = -Radius; DY <= Radius; ++DY)
			{
				const int32 X = CenterX + DX, Y = CenterY + DY;
				if (X < 0 || X > 0xFF || Y < 0 || Y > 0xFF) { continue; }
				const uint32 Word = static_cast<uint32>((X << 8) | Y);
				const int32 Distance = FMath::Max(FMath::Abs(DX), FMath::Abs(DY));
				if (Distance >= BestDistance || CanWait(Distance) || RoadPavingBlocks.Contains(Word) ||
					!Streamer.State().TerrainRoadPresence.FindRef(Word) || !Streamer.State().TerrainActors.Contains(Word))
				{
					continue;
				}
				Best = Word;
				BestDistance = Distance;
			}
		}
	};
	FindNearest(PlayerLandblock);
	for (const AcGroundWindow::FScenePlace& Place : AcGroundWindow::GetScenePlaces())
	{
		FindNearest(Place.Landblock);
	}
	if (BestDistance == INT32_MAX)
	{
		bSettled = InFlight.IsEmpty();
		if (bSettled)
		{
			TrimReadScratch();
		}
		return;
	}
	if (PrepareRoadPaving(Streamer, Best))
	{
		AdvanceRoadPaving(Streamer, Best, RoadPavingBlocks[Best], Deadline);
	}
	else
	{
		// Terrain data unavailable for this block: remember it so it is not retried every tick.
		RoadPavingBlocks.Add(Best).Owner = Streamer.State().TerrainActors.FindRef(Best);
	}
}

void UAcRoadPavingStreamer::TrimReadScratch()
{
	ControlReadScratch.Reset();
	ControlIdxScratch.Empty();
}

void UAcRoadPavingStreamer::ResetForHibernation()
{
	TrimReadScratch();
	RoadPavingBlocks.Reset();
	RoadPavingLoadHandle.Reset();
	RoadPavingMeshes.Reset();
	RoadPavingSizes.Reset();
	RoadPavingTops.Reset();
	RoadPavingMaterial = nullptr;
	bRoadPavingAssetsRequested = false;
	bRoadPavingAssetsResolved = false;
	bRoadPavingAssetsValid = false;
}
