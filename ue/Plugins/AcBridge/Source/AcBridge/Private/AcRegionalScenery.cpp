#include "AcRegionalScenery.h"
#include "AcBiomeDressingArtifact.h"
#include "AcCanyonStream.h"
#include "AcTundraStream.h"
#include "AcObsidianStream.h"
#include "AcWetlandStream.h"
#include "AcDesertCoastStream.h"
#include "AcBarrenMountainStream.h"
#include "AcBiomeDressingMaterial.h"
#include "AcCanyonRelief.h"
#include "AcDungeonAmbientChannels.h"
#include "AcDryGround.h"
#include "AcGroundCards.h"
#include "AcQuietVolcanicGround.h"
#include "AcRegionalSceneryData.h"
#include "AcSeasonCollisionGuard.h"
#include "AcTerrainGroundCoverage.h"
#include "AcInstancedLod.h"
#include "AcPlacedContent.h"
#include "AcWorldStreamer.h"
#include "AcGroundWindow.h"
#include "AcBridgeSubsystem.h"
#include "AcPrimitiveDataSlots.h"
#include "AcVegetationWindDomain.h"
#include "AcWaterDomain.h"
#include "UObject/Package.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcMeshPipelines.h"
#include "Util/AcPlacePipelines.h"
#include "Util/AcSeasonVegetation.h"
#include "Util/AcWinterShelter.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "PSOPrecache.h"
#include "PSOPrecacheComponent.h"
#include "PipelineStateCache.h"

static FLinearColor RegionFrameOffset(const FIntVector& WorldOrigin, const FVector& RegionOrigin)
{
	const FVector Offset = FVector(WorldOrigin) - RegionOrigin;
	return FLinearColor(Offset.X, Offset.Y, Offset.Z, 1.0f);
}

/**
 * #8123: the water surface lays no winter frost sheet where river flow runs (AcShoreIceBand's Speed gate). The flow
 * field covers the running-water vertices (0x10, 0x16) and reaches two vertices onto their banks
 * (AcWorldStreamerWaterFlow::SampleFlowPlanes). Flags each vertex of Landblock, with that reach, as near running
 * water: (Cells + 1) squared flags indexed [X * (Cells + 1) + Y].
 */
static TArray<bool> RunningWaterReach(const UAcWorldStreamer& Streamer, uint32 Landblock)
{
	constexpr int32 Cells = 8;
	constexpr int32 Reach = 2;
	constexpr float CellM = 24.0f;
	constexpr int32 Side = Cells + 1 + 2 * Reach;
	const int32 BaseX = static_cast<int32>(Landblock >> 8) * Cells - Reach;
	const int32 BaseY = static_cast<int32>(Landblock & 0xffu) * Cells - Reach;
	// A vertex on a seam is shared: when the positive-side block has no terrain, read the previous block's edge, as
	// the flow sampler does (AcWorldStreamerWaterFlow.cpp).
	const auto SampleVertex = [&Streamer](int32 BlockX, int32 BlockY, int32 VertexX, int32 VertexY, uint16& OutWord)
	{
		return BlockX >= 0 && BlockX <= 255 && BlockY >= 0 && BlockY <= 255 &&
			Streamer.SampleTerrainWord(static_cast<uint32>(BlockX << 8 | BlockY),
				FVector(VertexX * CellM, VertexY * CellM, 0.0), OutWord);
	};
	TArray<bool> Running;
	Running.Init(false, Side * Side);
	for (int32 X = 0; X < Side; ++X)
	{
		for (int32 Y = 0; Y < Side; ++Y)
		{
			const int32 GlobalX = BaseX + X;
			const int32 GlobalY = BaseY + Y;
			if (GlobalX < 0 || GlobalY < 0)
			{
				continue;
			}
			const int32 BlockX = GlobalX / Cells;
			const int32 BlockY = GlobalY / Cells;
			const int32 VertexX = GlobalX % Cells;
			const int32 VertexY = GlobalY % Cells;
			uint16 Word = 0;
			const bool bFound = SampleVertex(BlockX, BlockY, VertexX, VertexY, Word)
				|| (VertexX == 0 && SampleVertex(BlockX - 1, BlockY, Cells, VertexY, Word))
				|| (VertexY == 0 && SampleVertex(BlockX, BlockY - 1, VertexX, Cells, Word))
				|| (VertexX == 0 && VertexY == 0 && SampleVertex(BlockX - 1, BlockY - 1, Cells, Cells, Word));
			if (bFound)
			{
				const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1f);
				Running[X * Side + Y] = Type == 0x10 || Type == 0x16;
			}
		}
	}
	TArray<bool> Near;
	Near.Init(false, (Cells + 1) * (Cells + 1));
	for (int32 X = 0; X <= Cells; ++X)
	{
		for (int32 Y = 0; Y <= Cells; ++Y)
		{
			for (int32 DX = 0; DX <= 2 * Reach && !Near[X * (Cells + 1) + Y]; ++DX)
			{
				for (int32 DY = 0; DY <= 2 * Reach; ++DY)
				{
					if (Running[(X + DX) * Side + Y + DY])
					{
						Near[X * (Cells + 1) + Y] = true;
						break;
					}
				}
			}
		}
	}
	return Near;
}

void UAcRegionalScenerySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (GetWorld()->IsGameWorld())
	{
		RequestFirstViewPipelines();
		Obsidian = MakeShared<FAcObsidianStream>();
		BarrenMountains = MakeShared<FAcBarrenMountainStream>();
		if (!BarrenMountains->Open())
		{
			BarrenMountains.Reset();
		}
		if (!Obsidian->Open())
		{
			Obsidian.Reset();
		}
		Tundra = MakeShared<FAcTundraStream>();
		DesertCoast = MakeShared<FAcDesertCoastStream>();
		if (!DesertCoast->Open())
		{
			DesertCoast.Reset();
		}
		Wetland = MakeShared<FAcWetlandStream>();
		if (!Wetland->Open())
		{
			Wetland.Reset();
		}
		if (!Tundra->Open())
		{
			Tundra.Reset();
		}
	}
	Canyon = MakeShared<FAcCanyonStream>();
	if (!Canyon->Open())
	{
		Canyon.Reset();
	}
}

void UAcRegionalScenerySubsystem::Deinitialize()
{
	SetRegions({});
	Super::Deinitialize();
}

void UAcRegionalScenerySubsystem::SetRegions(const TArray<UAcRegionalSceneryData*>& InRegions)
{
	ClearVisible();
	Canyon.Reset();
	Tundra.Reset();
	Obsidian.Reset();
	Wetland.Reset();
	DesertCoast.Reset();
	ObsidianSurface = nullptr;
	BarrenMountains.Reset();
	Cells.Reset();
	RegionByWord.Reset();
	MountainByWord.Reset();
	Regions.Reset();
	for (UAcRegionalSceneryData* Region : InRegions)
	{
		if (!Region || Regions.Contains(Region))
		{
			continue;
		}
		AddRegion(*Region);
	}
}

int32 UAcRegionalScenerySubsystem::GroundRegionPriority(const UAcRegionalSceneryData& Region)
{
	if (!Region.CanyonFields.IsEmpty()) { return 60; }
	if (Region.WetlandBank) { return 50; }
	if (!Region.CoastFields.IsEmpty()) { return 40; }
	if (Region.TundraContactMask || Region.TundraSlatePaint) { return 30; }
	if (Region.MountainContext) { return 20; }
	return 10;
}

void UAcRegionalScenerySubsystem::AddRegion(UAcRegionalSceneryData& Region)
{
	Regions.Add(&Region);
	const int32 Priority = GroundRegionPriority(Region);
	for (const FAcRegionalSceneryCell& Cell : Region.Cells)
	{
		FCellState& State = Cells.AddDefaulted_GetRef();
		State.Source = &Cell;
		State.Region = &Region;
		// Atmosphere and mesh-only regions can overlap an existing terrain region.
		if (Region.TerrainVariants.IsEmpty() && Region.GrassMasks.IsEmpty())
		{
			continue;
		}
		for (const int32 Word : Cell.Landblocks)
		{
			if (Region.MountainContext)
			{
				MountainByWord.Add(Word, &Region);
			}
			const UAcRegionalSceneryData* Existing = RegionByWord.FindRef(Word);
			if (!Existing || Priority >= GroundRegionPriority(*Existing))
			{
				RegionByWord.Add(Word, &Region);
			}
		}
	}
}

void UAcRegionalScenerySubsystem::RemoveRegion(UAcRegionalSceneryData& Region)
{
	TSet<uint32> VacatedWords;
	Cells.RemoveAll([&](const FCellState& Cell)
	{
		if (Cell.Region != &Region)
		{
			return false;
		}
		if (AActor* Actor = Cell.Actor.Get())
		{
			Actor->Destroy();
		}
		for (int32 Word : Cell.Source->Landblocks)
		{
			if (MountainByWord.FindRef(Word) == &Region)
			{
				MountainByWord.Remove(Word);
			}
			if (RegionByWord.FindRef(Word) == &Region)
			{
				RegionByWord.Remove(Word);
				VacatedWords.Add(Word);
			}
		}
		return true;
	});
	Regions.RemoveSingleSwap(&Region);
	if (!VacatedWords.IsEmpty())
	{
		for (const FCellState& Cell : Cells)
		{
			UAcRegionalSceneryData* Candidate = Cell.Region;
			if (!Candidate || (Candidate->TerrainVariants.IsEmpty() && Candidate->GrassMasks.IsEmpty()))
			{
				continue;
			}
			const int32 Priority = GroundRegionPriority(*Candidate);
			for (const int32 Word : Cell.Source->Landblocks)
			{
				if (!VacatedWords.Contains(Word))
				{
					continue;
				}
				const UAcRegionalSceneryData* Existing = RegionByWord.FindRef(Word);
				if (!Existing || Priority > GroundRegionPriority(*Existing))
				{
					RegionByWord.Add(Word, Candidate);
				}
			}
		}
	}
}

bool UAcRegionalScenerySubsystem::IsPagePending(uint32 Landblock) const
{
	return (Canyon && Canyon->IsPending(Landblock)) || (Wetland && Wetland->IsPending(Landblock)) ||
		(DesertCoast && DesertCoast->IsPending(Landblock)) || (BarrenMountains && BarrenMountains->IsPending(Landblock));
}

bool UAcRegionalScenerySubsystem::IsAnyGroundStreamPending(uint32 Landblock) const
{
	return IsPagePending(Landblock) || (Tundra && Tundra->IsPending(Landblock));
}

bool UAcRegionalScenerySubsystem::IsGroundBindingPending(uint32 Landblock) const
{
	if (IsAnyGroundStreamPending(Landblock))
	{
		return true;
	}
	UAcRegionalSceneryData* Region = RegionByWord.FindRef(Landblock);
	if (!Region)
	{
		return false;
	}
	const bool bIsTundra = Region->TundraContactMask || Region->TundraSlatePaint;
	const bool bIsCoast = !Region->CoastFields.IsEmpty();
	UAcRegionalSceneryData* Secondary = (bIsTundra || bIsCoast) ? MountainByWord.FindRef(Landblock) : nullptr;
	if (Secondary == Region)
	{
		Secondary = nullptr;
	}
	const bool bHasGroundVariant = !Region->TerrainVariants.IsEmpty() ||
		(Secondary && (bIsTundra ? !Secondary->TundraTerrainVariants.IsEmpty() : !Region->MountainTerrainVariants.IsEmpty()));
	if (!bHasGroundVariant)
	{
		return false;
	}
	const FGroundBinding* Existing = Ground.Find(Landblock);
	return !Existing || Existing->Region.Get() != Region || Existing->SecondaryRegion.Get() != Secondary;
}

bool UAcRegionalScenerySubsystem::DeferTerrainVisibilityIfPending(uint32 Landblock, AActor& TerrainActor)
{
	if (!IsGroundBindingPending(Landblock))
	{
		return false;
	}
	UStaticMeshComponent* Surface = TerrainActor.FindComponentByClass<UStaticMeshComponent>();
	if (!Surface)
	{
		return false;
	}
	Surface->SetVisibility(false);
	DeferredTerrainVisibility.Add(Landblock, {Surface, FPlatformTime::Seconds()});
	++GroundVisibilityRevision;
	return true;
}

bool UAcRegionalScenerySubsystem::DeferOuterTerrainVisibilityIfPending(
	uint32 Landblock, AActor& TerrainActor, uint32 PlayerLandblock)
{
	const int32 DeferMinDist = FMath::Max(AcGroundWindow::GetRadius() - 1, 2);
	const int32 Dx = FMath::Abs(static_cast<int32>((Landblock >> 8) & 0xFFu) - static_cast<int32>((PlayerLandblock >> 8) & 0xFFu));
	const int32 Dy = FMath::Abs(static_cast<int32>(Landblock & 0xFFu) - static_cast<int32>(PlayerLandblock & 0xFFu));
	if (FMath::Max(Dx, Dy) < DeferMinDist)
	{
		return false;
	}
	return DeferTerrainVisibilityIfPending(Landblock, TerrainActor);
}

void UAcRegionalScenerySubsystem::FlushDeferredTerrainVisibility(const UAcWorldStreamer& Streamer,
	const TSet<uint32>& Resident, uint32 PlayerWord, int32 RevealBelowDistance)
{
	if (DeferredTerrainVisibility.IsEmpty())
	{
		return;
	}
	const double NowSeconds = FPlatformTime::Seconds();
	const int32 PlayerX = static_cast<int32>((PlayerWord >> 8) & 0xFFu);
	const int32 PlayerY = static_cast<int32>(PlayerWord & 0xFFu);
	constexpr double MaxDeferSeconds = 4.0;
	for (auto It = DeferredTerrainVisibility.CreateIterator(); It; ++It)
	{
		const uint32 Word = It.Key();
		UStaticMeshComponent* Surface = It.Value().Component.Get();
		if (!Surface || !Streamer.HasRealizedTerrainBlock(Word))
		{
			It.RemoveCurrent();
			++GroundVisibilityRevision;
			continue;
		}
		const int32 BlockX = static_cast<int32>((Word >> 8) & 0xFFu);
		const int32 BlockY = static_cast<int32>(Word & 0xFFu);
		const int32 Dist = FMath::Max(FMath::Abs(BlockX - PlayerX), FMath::Abs(BlockY - PlayerY));
		// Wait until the block enters Resident (scene/scenery realized), every regional ground stream
		// covering it finishes, and UpdateGround has bound its regional material on this frame.
		const bool bReady = Resident.Contains(Word) && !IsAnyGroundStreamPending(Word);
		const bool bSafetyReveal = Dist < RevealBelowDistance || (NowSeconds - It.Value().DeferredAtSeconds) > MaxDeferSeconds;
		if (bReady || bSafetyReveal)
		{
			Surface->SetVisibility(true);
			It.RemoveCurrent();
			++GroundVisibilityRevision;
		}
	}
}

void UAcRegionalScenerySubsystem::RevealAllDeferredTerrain()
{
	if (DeferredTerrainVisibility.IsEmpty())
	{
		return;
	}
	for (const TPair<uint32, FDeferredTerrainVisibility>& Pair : DeferredTerrainVisibility)
	{
		if (UStaticMeshComponent* Surface = Pair.Value.Component.Get())
		{
			Surface->SetVisibility(true);
		}
	}
	DeferredTerrainVisibility.Reset();
	++GroundVisibilityRevision;
}

TArray<uint8> UAcRegionalScenerySubsystem::CopyGrassExclusion(uint32 Landblock) const
{
	TArray<uint8> Combined;
	if (const UAcRegionalSceneryData* Region = RegionByWord.FindRef(Landblock))
	{
		if (const FAcRegionalGrassMask* Mask = Region->GrassMasks.Find(Landblock))
		{
			Combined = Mask->Exclusion;
		}
		if ((Region->TundraContactMask || Region->TundraSlatePaint || !Region->CoastFields.IsEmpty()))
		{
			if (const UAcRegionalSceneryData* Mountain = MountainByWord.FindRef(Landblock))
			{
				if (const FAcRegionalGrassMask* MountainMask = Mountain->GrassMasks.Find(Landblock))
				{
					if (Combined.IsEmpty())
					{
						Combined = MountainMask->Exclusion;
					}
					else if (Combined.Num() == MountainMask->Exclusion.Num())
					{
						for (int32 Index = 0; Index < Combined.Num(); ++Index)
						{
							Combined[Index] = FMath::Max(Combined[Index], MountainMask->Exclusion[Index]);
						}
					}
				}
			}
		}
	}
	return Combined;
}

TArray<uint8> UAcRegionalScenerySubsystem::CopyMountainGroundMask(uint32 Landblock) const
{
	if (const UAcRegionalSceneryData* Mountain = MountainByWord.FindRef(Landblock))
	{
		if (const FAcRegionalGrassMask* Mask = Mountain->MountainGroundMasks.Find(Landblock))
		{
			return Mask->Exclusion;
		}
	}
	return {};
}

void UAcRegionalScenerySubsystem::RestoreGround(uint32 Landblock, const FGroundBinding& Binding)
{
	UStaticMeshComponent* Surface = Binding.Component.Get();
	if (Surface && Binding.bSetRigidShadows && Surface->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid)
	{
		Surface->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Auto;
		Surface->MarkRenderStateDirty();
	}
	UMaterialInstanceDynamic* Applied = Binding.Applied.Get();
	UMaterialInstanceDynamic* Original = OriginalGround.FindRef(Landblock);
	if (Surface && Applied && Original && Surface->GetMaterial(0) == Applied)
	{
		const UTexture* SlatePaint = Applied->K2_GetTextureParameterValue(TEXT("SlatePaintMask"));
		const float OriginalBedrock = Original->K2_GetScalarParameterValue(TEXT("TundraBedrockStrength"));
		// Keep live water, road and rendition changes, but none of the region's textures. The retiring MID stays
		// whole: rock outcrops still draw with it (AcVolcanicWall::BindTerrain), and while they do, only its own
		// parameters keep those textures from being collected under its render proxy (#10248).
		static const TSet<FName> RegionTextures{
			TEXT("CanyonPaint"), TEXT("CanyonBanks"), TEXT("CanyonWeight"), TEXT("TundraContactMask"),
			TEXT("SlatePaintMask"), TEXT("BankField"), TEXT("WoodedField"), TEXT("FloodField"),
			TEXT("CoastField"), TEXT("BluffSite"), TEXT("UpperBeach"), TEXT("DuneContact"), TEXT("RidgeBank"), TEXT("RidgeContext")};
		for (const FScalarParameterValue& Parameter : Applied->ScalarParameterValues)
		{
			Original->SetScalarParameterValueByInfo(Parameter.ParameterInfo, Parameter.ParameterValue);
		}
		for (const FVectorParameterValue& Parameter : Applied->VectorParameterValues)
		{
			Original->SetVectorParameterValueByInfo(Parameter.ParameterInfo, Parameter.ParameterValue);
		}
		for (const FTextureParameterValue& Parameter : Applied->TextureParameterValues)
		{
			if (!RegionTextures.Contains(Parameter.ParameterInfo.Name))
			{
				Original->SetTextureParameterValueByInfo(Parameter.ParameterInfo, Parameter.ParameterValue);
			}
		}
		if (SlatePaint)
		{
			Original->SetScalarParameterValue(TEXT("TundraBedrockStrength"), OriginalBedrock);
		}
		AcQuietVolcanicGround::SetMaterial(*Surface, *Original);
	}
}

void UAcRegionalScenerySubsystem::BindObsidianSurface(UMaterialInstanceDynamic& Material)
{
	if (!ObsidianSurface && Obsidian)
	{
		ObsidianSurface = Obsidian->MakeSurface();
		if (!ObsidianSurface)
		{
			Obsidian->Clear(*this);
			Obsidian.Reset();
			UE_LOG(LogTemp, Warning, TEXT("Could not decode the Obsidian Plains surface"));
		}
	}
	if (ObsidianSurface)
	{
		Material.SetTextureParameterValue(TEXT("ObsidianFragments"), ObsidianSurface);
	}
}

void UAcRegionalScenerySubsystem::ClearVisible()
{
	if (BarrenMountains)
	{
		BarrenMountains->Update(*this, {});
	}
	if (Wetland)
	{
		Wetland->Update(*this, {});
	}
	if (DesertCoast)
	{
		DesertCoast->Update(*this, {});
	}
	if (Obsidian)
	{
		Obsidian->Clear(*this);
	}
	if (Tundra)
	{
		Tundra->Clear(*this);
	}
	if (Canyon)
	{
		Canyon->Clear(*this);
	}
	for (FCellState& Cell : Cells)
	{
		if (AActor* Actor = Cell.Actor.Get())
		{
			Actor->Destroy();
		}
		Cell.Actor.Reset();
		Cell.NextGroup = 0;
		Cell.CoveredGroups.Reset();
	}
	for (const auto& Pair : Ground)
	{
		RestoreGround(Pair.Key, Pair.Value);
	}
	Ground.Reset();
	OriginalGround.Reset();
	RevealAllDeferredTerrain();
}

FSoftObjectPath UAcRegionalScenerySubsystem::FindGround(uint32 Landblock, const FSoftObjectPath& Native) const
{
	// In the order of GroundRegionPriority, with the pairs UpdateGround makes of a coast or tundra and a mountain.
	const bool bMountain = BarrenMountains && BarrenMountains->Covers(Landblock);
	if (Canyon && Canyon->Covers(Landblock))
	{
		return Canyon->FindGround(Landblock, Native);
	}
	if (Wetland && Wetland->Covers(Landblock))
	{
		return Wetland->FindGround(Landblock, Native);
	}
	if (DesertCoast && DesertCoast->Covers(Landblock))
	{
		return DesertCoast->FindGround(Landblock, Native, bMountain);
	}
	if (Tundra && Tundra->Covers(Landblock))
	{
		const FSoftObjectPath Overlap = bMountain ? BarrenMountains->FindGround(Landblock, Native, true) : FSoftObjectPath();
		return Overlap.IsValid() ? Overlap : Tundra->FindGround(Landblock, Native);
	}
	return bMountain ? BarrenMountains->FindGround(Landblock, Native, false) : FSoftObjectPath();
}

FGraphEventArray UAcRegionalScenerySubsystem::RequestGroundPipelines(UMaterialInterface& Material,
	const UStaticMeshComponent* Surface, EPSOPrecachePriority Priority, bool bLumenCards)
{
	FPSOPrecacheParams Params;
	Params.bCastShadow = !Surface || Surface->CastShadow;
	Params.bCastShadowAsTwoSided = !Surface || Surface->bCastShadowAsTwoSided;
	Params.bAffectDynamicIndirectLighting = bLumenCards;
	Params.SetMobility(Surface ? Surface->Mobility.GetValue() : EComponentMobility::Static);
	return AcUtil::RequestMeshPipelines(Material, Params, Priority);
}

FAcGroundCards& UAcRegionalScenerySubsystem::GetGroundCards()
{
	if (!GroundCards)
	{
		GroundCards = MakeShared<FAcGroundCards>();
	}
	return *GroundCards;
}

FAcDryGround& UAcRegionalScenerySubsystem::GetDryGround()
{
	if (!DryGround)
	{
		DryGround = MakeShared<FAcDryGround>(*this);
	}
	return *DryGround;
}

bool UAcRegionalScenerySubsystem::HasGroundShaders(const UMaterialInterface& Material)
{
#if WITH_EDITOR
	const FMaterialResource* Resource = Material.GetMaterialResource(GMaxRHIShaderPlatform);
	return !Resource || Resource->IsCompilationFinished();
#else
	return true;
#endif
}

// A region's terrain pipeline can take seconds to compile the first time. In the editor a block keeps the ground it
// already shows until the region's own is ready, so it neither stops the frame nor leaves a hole.
static bool IsGroundMaterialReady(UMaterialInterface& Material, const UStaticMeshComponent& Surface)
{
#if WITH_EDITOR
	if (!PipelineStateCache::IsPSOPrecachingEnabled() ||
		GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::AlwaysCreate)
	{
		return true;
	}
	const FGraphEventArray Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(Material, &Surface, EPSOPrecachePriority::High,
		/*bLumenCards=*/!FAcGroundCards::IsNearOnly());
	return Compiling.IsEmpty() && UAcRegionalScenerySubsystem::HasGroundShaders(Material);
#else
	return true;
#endif
}

void UAcRegionalScenerySubsystem::RequestFirstViewPipelines()
{
	if (!FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	const auto Request = [this](TArray<FSoftObjectPath> Paths, FPSOPrecacheParams Params)
	{
		++FirstViewLoads;
		UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate::CreateWeakLambda(this, [this, Paths, Params]()
		{
			--FirstViewLoads;
			for (const FSoftObjectPath& Path : Paths)
			{
				// A missing material is reported by what draws it.
				if (UMaterialInterface* Material = Cast<UMaterialInterface>(Path.ResolveObject()))
				{
					FirstViewPipelines.Append(AcUtil::RequestMeshPipelines(*Material, Params, EPSOPrecachePriority::High));
					FirstViewMaterials.Emplace(Material, Params);
					EarlySurfaces.Add(Material);
				}
			}
		}));
	};
	// Each as its component draws it. Water, far terrain and the horizon fill are procedural meshes (no Lumen cards).
	// The water's components are static, but the far water still draws velocity, which only a movable mesh's request covers.
	FPSOPrecacheParams Procedural;
	Procedural.bCastShadow = false;
	Procedural.bAffectDynamicIndirectLighting = false;
	Procedural.SetMobility(EComponentMobility::Movable);
	Request({
		FSoftObjectPath(TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface")),
		FSoftObjectPath(TEXT("/Game/Mattekar/RuntimeContent/Water/MI_AcWaterSurface_Far.MI_AcWaterSurface_Far")),
		FSoftObjectPath(TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcBreakerSpray.M_AcBreakerSpray"))},
		Procedural);
	Request({
		FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Sky/M_AcFarTerrain.M_AcFarTerrain")),
		FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Sky/M_AcFarForestCards.M_AcFarForestCards")),
		FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Sky/M_AcHorizonFill.M_AcHorizonFill"))},
		Procedural);
}

uint32 UAcRegionalScenerySubsystem::CountFirstViewPipelines()
{
	if (AcUtil::CountCompiling(FirstViewPipelines) > 0)
	{
		// Asked for again until they are ready. The engine forgets every request when a console variable makes it recreate
		// the render state, as FSR's do on the first frame: one it was still collecting then stays at the lowest priority,
		// where FAcOtherPipelinesHold holds it back, and the first place waited 90 s for it. Asking again raises it.
		FirstViewPipelines.Reset();
		for (const TPair<TWeakObjectPtr<UMaterialInterface>, FPSOPrecacheParams>& Asked : FirstViewMaterials)
		{
			if (UMaterialInterface* Material = Asked.Key.Get())
			{
				FirstViewPipelines.Append(AcUtil::RequestMeshPipelines(*Material, Asked.Value, EPSOPrecachePriority::High));
			}
		}
	}
	return FirstViewLoads + FirstViewPipelines.Num();
}

#if WITH_EDITOR
void UAcRegionalScenerySubsystem::RequestGroundEarly(const UAcWorldStreamer& Streamer, const TSet<uint32>& Resident)
{
	if (!PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	const UStaticMeshComponent* Surface = nullptr;
	FString Tier;
	for (const uint32 Word : Resident)
	{
		const AActor* Terrain = Streamer.GetTerrainActorForBiome(Word);
		Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
		const UMaterialInstanceDynamic* Material = Surface ? Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(0)) : nullptr;
		// The variant's name ends in its quality tier (MI_AcSurfaceTerrain_Common_High).
		if (Material && Material->Parent && Material->Parent->GetName().Split(TEXT("_"), nullptr, &Tier, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			break;
		}
	}
	if (Tier.IsEmpty() || Tier == EarlyGroundTier)
	{
		return;
	}
	EarlyGroundTier = Tier;
	// No volcanic variants: few blocks use them, and a block whose pipeline was not asked for early only keeps the common ground longer.
	// The native NoVolcanic ground is what a block near obsidian plains spawns with, so it has nothing to show until that is ready (#9352).
	static const TCHAR* const Families[] = {
		TEXT("RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_NoVolcanic"),
		TEXT("Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_Common"),
		TEXT("Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_Tundra"),
		TEXT("Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_NoVolcanic"),
		TEXT("Rendition/WorldArt/DesertCoast/Shared/MI_DesertCoast_Common"), TEXT("Rendition/WorldArt/DesertCoast/Shared/MI_DesertCoast_NoVolcanic"),
		TEXT("Rendition/WorldArt/DesertCoast/Shared/MI_DesertCoastBarren_Common"), TEXT("Rendition/WorldArt/DesertCoast/Shared/MI_DesertCoastBarren_NoVolcanic"),
		TEXT("Rendition/WorldArt/Wetland/Shared/MI_WetlandMarsh_Common"), TEXT("Rendition/WorldArt/Wetland/Shared/MI_WetlandMarsh_NoVolcanic"),
		TEXT("Rendition/WorldArt/Wetland/Shared/MI_WetlandGrass_Common"), TEXT("Rendition/WorldArt/Wetland/Shared/MI_WetlandGrass_NoVolcanic"),
		TEXT("Rendition/WorldArt/Tundra/Shared/MI_TundraTerrain_Common"), TEXT("Rendition/WorldArt/Tundra/Shared/MI_TundraTerrain_NoVolcanic"),
		TEXT("Rendition/WorldArt/Tundra/Shared/MI_TundraPaint_Common"), TEXT("Rendition/WorldArt/Tundra/Shared/MI_TundraPaint_NoVolcanic"),
		TEXT("Rendition/WorldArt/NorthernDirelands/Shared/MI_Terrain"), TEXT("Rendition/WorldArt/NorthernDirelands/Shared/MI_Terrain_NoVolcanic")};
	TArray<FSoftObjectPath> Paths;
	for (const TCHAR* Family : Families)
	{
		const FString Package = FString::Printf(TEXT("/Game/Mattekar/%s_%s"), Family, *Tier);
		Paths.Emplace(Package + TEXT(".") + FPackageName::GetShortName(Package));
	}
	UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate::CreateWeakLambda(this,
		[this, Paths, WeakSurface = TWeakObjectPtr<const UStaticMeshComponent>(Surface)]()
	{
		EarlyGround.Reset();
		for (const FSoftObjectPath& Path : Paths)
		{
			UMaterialInterface* Material = Cast<UMaterialInterface>(Path.ResolveObject());
			if (Material && WeakSurface.IsValid())
			{
				RequestGroundPipelines(*Material, WeakSurface.Get(), EPSOPrecachePriority::Medium, /*bLumenCards=*/!FAcGroundCards::IsNearOnly());
				EarlyGround.Add(Material);
			}
		}
		if (EarlyGround.IsEmpty())
		{
			EarlyGroundTier.Reset(); // The block left before the load finished: ask again with another.
		}
	}));
}
#endif

void UAcRegionalScenerySubsystem::UpdateGround(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident)
{
#if WITH_EDITOR
	RequestGroundEarly(Streamer, Resident);
#endif
	if (!QuietGround)
	{
		QuietGround = MakeShared<FAcQuietGroundLoads>();
	}
	const FIntVector Origin = GetWorld()->OriginLocation;
	const bool bRebased = Origin != LastOrigin;
	for (auto It = Ground.CreateIterator(); It; ++It)
	{
		if (!Resident.Contains(It.Key()) || !RegionByWord.Contains(It.Key()) || !It.Value().Component.IsValid())
		{
			RestoreGround(It.Key(), It.Value());
			OriginalGround.Remove(It.Key());
			It.RemoveCurrent();
		}
	}
	for (const uint32 Word : Resident)
	{
		UAcRegionalSceneryData* Region = RegionByWord.FindRef(Word);
		if (!Region)
		{
			continue;
		}
		AActor* Terrain = Streamer.GetTerrainActorForBiome(Word);
		UStaticMeshComponent* Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
		UMaterialInstanceDynamic* Current = Surface ? Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(0)) : nullptr;
		if (!Current)
		{
			continue;
		}
		const bool bIsTundra = Region->TundraContactMask || Region->TundraSlatePaint;
		const bool bIsCoast = !Region->CoastFields.IsEmpty();
		UAcRegionalSceneryData* Secondary = (bIsTundra || bIsCoast) ? MountainByWord.FindRef(Word) : nullptr;
		if (Secondary == Region)
		{
			Secondary = nullptr;
		}
		FGroundBinding* Existing = Ground.Find(Word);
		if (Existing && Existing->Region.Get() == Region && Existing->SecondaryRegion.Get() == Secondary &&
			Existing->Applied.Get() == Current)
		{
			if (bRebased)
			{
				AcQuietVolcanicGround::Write(*Surface, [Offset = RegionFrameOffset(Origin, Region->MaterialOriginCm)](UMaterialInstanceDynamic& Material)
				{
					Material.SetVectorParameterValue(TEXT("FrameOffset"), Offset);
				});
			}
			continue;
		}
		if (Existing)
		{
			RestoreGround(Word, *Existing);
			Ground.Remove(Word);
			OriginalGround.Remove(Word);
			Current = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(0));
			if (!Current)
			{
				continue;
			}
		}
		UMaterialInterface* Parent = nullptr;
		if (Secondary)
		{
			Parent = bIsTundra ? Secondary->TundraTerrainVariants.FindRef(Current->Parent)
				: Region->MountainTerrainVariants.FindRef(Current->Parent);
		}
		const bool bHasOverlapMountain = Parent != nullptr;
		if (!Parent)
		{
			Parent = Region->TerrainVariants.FindRef(Current->Parent);
		}
		UMaterialInterface* Quiet = nullptr;
		if (Parent && FAcDryGround::DrawsSlot(*Surface, AcQuietVolcanicGround::QuietSlot) && !QuietGround->IsLoaded(*Parent, Quiet))
		{
			continue;
		}
		if (Parent && (!FAcDryGround::DrawsSlot(*Surface, AcQuietVolcanicGround::FullSlot) || IsGroundMaterialReady(*Parent, *Surface)) && (!Quiet || IsGroundMaterialReady(*Quiet, *Surface)))
		{
			UMaterialInstanceDynamic* Applied = UMaterialInstanceDynamic::Create(Parent, Surface);
			Applied->CopyInterpParameters(Current);
			FAcCanyonStream::ApplyFields(*Applied, *Region);
			FAcDesertCoastStream::ApplyFields(*Applied, *Region, Word);
			UAcRegionalSceneryData* MountainSource = bHasOverlapMountain ? Secondary : (Region->MountainContext ? Region : nullptr);
			if (MountainSource && MountainSource->MountainContext)
			{
				Applied->SetTextureParameterValue(TEXT("RidgeContext"), MountainSource->MountainContext);
				Applied->SetTextureParameterValue(TEXT("RidgeBank"), MountainSource->MountainSurface);
			}
			if (Region->WetlandBank)
			{
				Applied->SetTextureParameterValue(TEXT("BankField"), Region->WetlandBank);
				Applied->SetVectorParameterValue(TEXT("WetlandPage"), Region->WetlandPage);
				Applied->SetVectorParameterValue(TEXT("WetlandChartOrigin"), Region->WetlandChartOrigin);
				if (Region->WetlandFloor)
				{
					Applied->SetTextureParameterValue(TEXT("WoodedField"), Region->WetlandFloor);
					Applied->SetTextureParameterValue(TEXT("FloodField"), Region->WetlandFlood);
				}
			}
			if (Region->TundraContactMask)
			{
				Applied->SetTextureParameterValue(TEXT("TundraContactMask"), Region->TundraContactMask);
				Applied->SetVectorParameterValue(TEXT("TundraAtlasBounds"), FLinearColor(Word >> 8, Word & 255, 1, 1));
			}
			if (Region->TundraSlatePaint)
			{
				// The tile includes a 1.5 m gutter for filtering across landblocks.
				Applied->SetVectorParameterValue(TEXT("SlatePaintRect"), FLinearColor(
					(Word >> 8) * 19200.0f - 150.0f, -(int32(Word & 255) * 19200.0f) + 150.0f,
					1.0f / 19500.0f, -1.0f / 19500.0f));
				Applied->SetTextureParameterValue(TEXT("SlatePaintMask"), Region->TundraSlatePaint);
				Applied->SetScalarParameterValue(TEXT("TundraBedrockStrength"), 0.88f);
			}
			if (bHasOverlapMountain && bIsTundra)
			{
				Applied->SetScalarParameterValue(TEXT("TundraContactDetailUvScale"), 1.0f / 145.0f);
			}
			Applied->SetVectorParameterValue(TEXT("FrameOffset"), RegionFrameOffset(Origin, Region->MaterialOriginCm));
			// The mountain material offsets only the shadow caster, by a fixed
			// amount. Its shadow pages can stay cached like the native terrain.
			const bool bSetRigidShadows = MountainSource != nullptr &&
				Surface->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Auto;
			if (bSetRigidShadows)
			{
				Surface->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
			}
			AcQuietVolcanicGround::SetMaterial(*Surface, *Applied);
			Ground.Add(Word, {Region, Secondary, Surface, Applied, bSetRigidShadows});
			OriginalGround.Add(Word, Current);
		}
	}
	if (bRebased)
	{
		for (UAcRegionalSceneryData* Region : Regions)
		{
			for (UMaterialInstanceDynamic* Material : Region->DetailFrameMaterials)
			{
				if (Material)
				{
					Material->SetVectorParameterValue(TEXT("FrameOffset"), RegionFrameOffset(Origin, Region->MaterialOriginCm));
				}
			}
		}
		LastOrigin = Origin;
	}
}

bool UAcRegionalScenerySubsystem::EnsureCellActor(FCellState& Cell, UWorld& World)
{
	AActor* Actor = Cell.Actor.Get();
	if (!Actor)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Actor = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!Actor)
		{
			return false;
		}
		Actor->Tags.Add(TEXT("AcRegionalScenery"));
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetMobility(EComponentMobility::Static);
		Root->SetWorldLocation(Cell.Source->OriginCm - FVector(World.OriginLocation));
		Root->RegisterComponent();
		Cell.Actor = Actor;
		if (UMaterialInterface* Grade = Cell.Source->LandscapeGrade)
		{
			UPostProcessComponent* Effect = NewObject<UPostProcessComponent>(Actor);
			Effect->SetupAttachment(Root);
			Effect->bUnbound = true;
			Effect->Priority = 20001.0f;
			Effect->Settings.WeightedBlendables.Array.Emplace(1.0f, Grade);
			Effect->RegisterComponent();
		}
	}
	return true;
}

static FGraphEventArray RequestReliefMaterial(UMaterialInterface& Material)
{
	// As FAcCanyonRelief::Attach draws it. A procedural mesh has no Lumen cards.
	FPSOPrecacheParams Params;
	Params.bAffectDynamicIndirectLighting = false;
	Params.SetMobility(EComponentMobility::Static);
	return AcUtil::RequestMeshPipelines(Material, Params, EPSOPrecachePriority::High);
}

void UAcRegionalScenerySubsystem::RequestReliefPipelines()
{
	if (bReliefAsked || !FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	bReliefAsked = true;
	const TArray<FSoftObjectPath> Paths = FAcCanyonStream::ListReliefMaterials();
	UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate::CreateWeakLambda(this, [this, Paths]()
	{
		for (const FSoftObjectPath& Path : Paths)
		{
			// A missing one is reported by the landblock that needs it. IsReliefReady waits for what this starts.
			if (UMaterialInterface* Material = Cast<UMaterialInterface>(Path.ResolveObject()))
			{
				RequestReliefMaterial(*Material);
				EarlySurfaces.Add(Material);
			}
		}
	}));
}

bool UAcRegionalScenerySubsystem::IsReliefReady(const UAcRegionalSceneryData& Region)
{
	FGraphEventArray Compiling;
	for (UMaterialInstanceDynamic* Material : {Region.CanyonPlateMaterial.Get(), Region.CanyonCliffMaterial.Get()})
	{
		Compiling.Append(RequestReliefMaterial(*Material));
	}
	// Asked for again every frame until they are ready.
	for (const FGraphEventRef& Pipeline : Compiling)
	{
		ReliefPipelines.AddUnique(Pipeline);
	}
	return Compiling.IsEmpty();
}

uint32 UAcRegionalScenerySubsystem::CountReliefPipelines()
{
	return AcUtil::CountCompiling(ReliefPipelines);
}

// A page's pieces without those rooted under a building floor, whether it is level with the ground or stands
// just above it (#9369).
static TArray<FTransform> InstancesOnOpenGround(const FVector& OriginCm, const TArray<FTransform>& Instances,
	UAcWorldStreamer& Streamer)
{
	constexpr double BlockCm = FAcTerrainGroundCoverage::BlockCm;
	TMap<uint32, TSharedPtr<const FAcTerrainGroundCoverage>> Grounds; // a page has one block, or a few
	TArray<FTransform> Open = Instances;
	Open.RemoveAll([&OriginCm, &Streamer, &Grounds](const FTransform& Instance)
	{
		const FVector Root = OriginCm + Instance.GetLocation();
		const int32 BlockX = FMath::FloorToInt32(Root.X / BlockCm);
		const int32 BlockY = FMath::FloorToInt32(-Root.Y / BlockCm);
		if (BlockX < 0 || BlockX > 0xFF || BlockY < 0 || BlockY > 0xFF)
		{
			return false;
		}
		const uint32 Word = static_cast<uint32>((BlockX << 8) | BlockY);
		const TSharedPtr<const FAcTerrainGroundCoverage>* Ground = Grounds.Find(Word);
		if (!Ground)
		{
			Ground = &Grounds.Add(Word, Streamer.FindOpenGround(Word));
		}
		return Ground->IsValid() && !(*Ground)->Contains(Root.X - BlockX * BlockCm, -Root.Y - BlockY * BlockCm);
	});
	return Open;
}

void UAcRegionalScenerySubsystem::BuildGroup(FCellState& Cell, AActor& Actor, UAcWorldStreamer& Streamer)
{
	const FAcRegionalMeshGroup& Group = Cell.Source->Groups[Cell.NextGroup++];
	if (!Group.Mesh || Group.Instances.IsEmpty())
	{
		return;
	}
	const TArray<FTransform> Instances = InstancesOnOpenGround(Cell.Source->OriginCm, Group.Instances, Streamer);
	if (Instances.IsEmpty())
	{
		Cell.CoveredGroups.Add(Cell.NextGroup - 1);
		return;
	}
	UInstancedStaticMeshComponent* Component = AcInstancedLod::NewComponent(Actor);
	Component->SetupAttachment(Actor.GetRootComponent());
	Component->SetMobility(EComponentMobility::Static);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->bVisibleInRayTracing = false;
	Component->bAffectDistanceFieldLighting = false;
	Component->bAffectDynamicIndirectLighting = false;
	Component->SetCastShadow(Group.bCastShadow);
	Component->SetCastContactShadow(Group.bCastContactShadow);
	Component->SetStaticMesh(Group.Mesh);
	AcDungeonAmbientChannels::SelectPropIfAuthored(*Component, *Group.Mesh);
	if (Group.bPinnedToGround)
	{
		Component->SetEvaluateWorldPositionOffset(false);
	}
	if (Group.bRootedWind)
	{
		Component->SetEvaluateWorldPositionOffset(true);
		Component->SetWorldPositionOffsetDisableDistance(10000);
		Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeGrassSurface, Group.bGrassFiber ? 1.0f : 0.0f);
		Component->SetBoundsScale(1.65f);
	}
	for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
	{
		Component->SetMaterial(Slot, Group.Materials[Slot]);
	}
	Component->SetCullDistances(FMath::RoundToInt(Group.CullDistanceCm * .84f), Group.CullDistanceCm);
	const bool bMountainGrass = Group.bGrassFiber && Cell.Region->MountainContext;
	const bool bWetlandGrass = Cell.Region->WetlandBank && Group.bRootedWind && !Group.bLowGroundCover;
	const bool bWinterGrass = bMountainGrass || (bWetlandGrass && Group.bGrassFiber);
	const bool bWinterRunner = Group.bLowGroundCover && Group.bRootedWind;
	if (bWinterGrass)
	{
		ConfigureBiomeWinterRole(*Component, TEXT("species/short-grass"));
	}
	else if (bWetlandGrass || bWinterRunner)
	{
		// Upright sedge dries even beside open water. Leave its unbound load at one.
		const EAcBiomeWinterRole Role = bWetlandGrass ? EAcBiomeWinterRole::Sedge : EAcBiomeWinterRole::CreepingHerb;
		Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeWinterRole, static_cast<float>(Role));
		AcSeasonCollisionGuard::BindVanishPermission(*Component, /*bMayVanish=*/true); // generated, no collision
	}
	const bool bSampleWinterLoad = bMountainGrass || Group.bLowGroundCover;
	if (bSampleWinterLoad)
	{
		Component->SetNumCustomDataFloats(bMountainGrass ? GrassCustomDataFloats : DressingCustomDataFloats);
	}
	Component->AddInstances(Instances, false, false, false);
	if (bSampleWinterLoad)
	{
		// #8123: the frost sheet follows the terrain vertices only where the dedicated water is terrain-derived.
		const UAcBridgeSubsystem* Bridge = Streamer.GetTypedOuter<UAcBridgeSubsystem>();
		const UAcWaterDomain* Water = Bridge ? Bridge->GetDomain<UAcWaterDomain>() : nullptr;
		const bool bDerivedWater = Water && Cell.Region->WetlandBank && Group.bLowGroundCover &&
			Water->UsesTerrainDerivedWater(Cell.Source->Landblocks[0]);
		const TArray<bool> RiverBank = bDerivedWater ? RunningWaterReach(Streamer, Cell.Source->Landblocks[0]) : TArray<bool>();
		const AcAutumnGround::FGrassField Autumn(Cell.Source->Landblocks[0], bMountainGrass ? &Streamer : nullptr);
		for (int32 Index = 0; Index < Instances.Num(); ++Index)
		{
			const FVector Position = Instances[Index].GetLocation();
			const uint32 East = FMath::RoundToInt(Position.X);
			const uint32 North = FMath::RoundToInt(-Position.Y);
			const uint32 Variation = (East * 73856093u) ^ (North * 19349663u);
			Component->SetCustomDataValue(Index, SurfaceSnowHistoryModeCustomData, 1.0f, false);
			// Wetland plants previously used the unbound material's neutral variation.
			Component->SetCustomDataValue(Index, VariationCustomData, bMountainGrass ? (Variation & 255u) / 255.0f : 0.5f, false);
			const FVector LocalMeters(Position.X * 0.01, -Position.Y * 0.01, 0.0);
			if (bMountainGrass)
			{
				Component->SetCustomDataValue(Index, AutumnExposureCustomData,
					Autumn.Exposure(LocalMeters.X, LocalMeters.Y), false);
				Component->SetCustomDataValue(Index, AutumnWoodlandCustomData,
					Streamer.SampleAutumnWoodland(Cell.Source->Landblocks[0], LocalMeters), false);
			}
			float Load = Streamer.SampleWinterLoad(Cell.Source->Landblocks[0], LocalMeters);
			if (Cell.Region->WetlandBank && Group.bLowGroundCover)
			{
				// #8123: under the water surface's winter frost sheet, the sheet decides the burial.
				const FVector Root = Cell.Source->OriginCm + Position;
				float LandShare = 1.0f;
				float TypeWeight = 0.0f;
				const int32 VertexX = FMath::Clamp(FMath::RoundToInt32(LocalMeters.X / 24.0), 0, 8);
				const int32 VertexY = FMath::Clamp(FMath::RoundToInt32(LocalMeters.Y / 24.0), 0, 8);
				if (bDerivedWater && !RiverBank[VertexX * 9 + VertexY])
				{
					Streamer.SampleTerrainDerivedWater(Root.X, -Root.Y, LandShare, TypeWeight);
				}
				// #8155: the sheet thins with the Winter shelter, as the water surface's ice does.
				Load = AcSeasonVegetation::WetlandLitterLoad(Load, Root, AcWinterShelter::Apply(
					AcSeasonVegetation::BankFrostSnow(1.0f - LandShare, TypeWeight),
					Streamer.SampleWinterShelter(Root.X * 0.01, -Root.Y * 0.01)));
			}
			Component->SetCustomDataValue(Index, WinterCoverCustomData, Load, false);
		}
	}
	AcInstancedLod::MatchComponentSwaps(*Component);
	Component->RegisterComponent();
	if (Group.bRootedWind)
	{
		// Each regional page owns one landblock. Keep the kit's wind tuning on its weather tier.
		if (UMaterialInterface* Foliage = Component->GetMaterial(0))
		{
			float MotionStrength = 0.0f;
			float MotionArchetype = 0.0f;
			Foliage->GetScalarParameterValue(TEXT("BiomeMotionStrength"), MotionStrength);
			Foliage->GetScalarParameterValue(TEXT("BiomeMotionArchetype"), MotionArchetype);
			const FString ShortGrass = TEXT("species/short-grass");
			const FAcBiomeAuthoredMotion GrassMotion = FAcBiomeAuthoredMotion::ForSpecies(ShortGrass);
			if (bMountainGrass)
			{
				MotionStrength = GrassMotion.Strength;
				MotionArchetype = GrassMotion.Archetype;
			}
			Streamer.ApplySurfaceWeatherMaterials(Component, Cell.Source->Landblocks[0],
				0.95f, /*SnowBindingClass=*/1, 0, 0, 0, 0, MotionStrength, MotionArchetype);
			FLinearColor Tint = FLinearColor::White;
			if (UMaterialInstanceDynamic* Weather = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)))
			{
				if (bMountainGrass)
				{
					ApplyBiomeDressingMaterial(*Weather, GrassMotion, ShortGrass);
				}
				else if (Foliage->GetVectorParameterValue(TEXT("BiomeColorTint"), Tint))
				{
					Weather->SetVectorParameterValue(TEXT("BiomeColorTint"), Tint);
				}
			}
			if (bWinterGrass || bWinterRunner)
			{
				const UAcBridgeSubsystem* Bridge = Streamer.GetTypedOuter<UAcBridgeSubsystem>();
				if (UAcVegetationWindDomain* Wind = Bridge ? Bridge->GetDomain<UAcVegetationWindDomain>() : nullptr)
				{
					Wind->AddRegionalGroundCover(*Component);
				}
			}
		}
	}
}

void UAcRegionalScenerySubsystem::RefreshSurfaceShaderMaterials(UAcWorldStreamer& Streamer) const
{
	for (const FCellState& Cell : Cells)
	{
		if ((Cell.Region->WetlandBank || Cell.Region->MountainContext || !Cell.Region->CoastFields.IsEmpty()) && Cell.Actor.IsValid())
		{
			TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Cell.Actor.Get());
			for (UInstancedStaticMeshComponent* Component : Components)
			{
				Streamer.RefreshSurfaceWeatherMaterialsForTier(Component);
			}
		}
	}
}

void UAcRegionalScenerySubsystem::CountPlaced(uint32 Landblock, FAcPlacedContentCount& OutCount) const
{
	for (const FCellState& Cell : Cells)
	{
		// A cell over several blocks counts once, for the first.
		if (!Cell.Source || Cell.Source->Landblocks.IsEmpty() || static_cast<uint32>(Cell.Source->Landblocks[0]) != Landblock)
		{
			continue;
		}
		for (int32 Index = 0; Index < Cell.Source->Groups.Num(); ++Index)
		{
			const FAcRegionalMeshGroup& Group = Cell.Source->Groups[Index];
			if (Group.Instances.IsEmpty())
			{
				continue;
			}
			if (!Cell.bWanted)
			{
				OutCount.AddLeftOut(TEXT("out of range"));
			}
			else if (Cell.CoveredGroups.Contains(Index))
			{
				OutCount.AddLeftOut(TEXT("under a building"));
			}
			else if (Group.Mesh && Cell.Actor.IsValid() && Index < Cell.NextGroup)
			{
				OutCount.AddStanding();
			}
			else
			{
				OutCount.AddMissing([&Cell, &Group, Index]()
				{
					return FString::Printf(TEXT("%s group %d %s"), *GetNameSafe(Cell.Region), Index,
						Group.Mesh ? TEXT("is not built") : TEXT("has no mesh"));
				});
			}
		}
	}
}

void UAcRegionalScenerySubsystem::Update(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident,
	uint32 PlayerWord, int32 Radius)
{
	if (Canyon)
	{
		Canyon->Update(*this, Streamer, Resident, PlayerWord);
	}
	if (Tundra)
	{
		Tundra->Update(*this, Resident);
	}
	if (Obsidian)
	{
		Obsidian->Update(*this, Resident);
	}
	if (Wetland)
	{
		Wetland->Update(*this, Resident);
	}
	if (DesertCoast)
	{
		DesertCoast->Update(*this, Resident);
	}
	if (BarrenMountains)
	{
		BarrenMountains->Update(*this, Resident);
	}
	const int32 RevealBelowDistance = FMath::Max(AcGroundWindow::GetRadius() - 1, 2);
	if (Regions.IsEmpty() && Ground.IsEmpty())
	{
		FlushDeferredTerrainVisibility(Streamer, Resident, PlayerWord, RevealBelowDistance);
		return;
	}
	UpdateGround(Streamer, Resident);
	FlushDeferredTerrainVisibility(Streamer, Resident, PlayerWord, RevealBelowDistance);
	int32 Budget = 6;
	for (FCellState& Cell : Cells)
	{
		const bool bWanted = Cell.Source->Landblocks.ContainsByPredicate([&](int32 Word)
		{
			return Resident.Contains(Word) && AcGroundWindow::IsNear(Word, PlayerWord, Radius);
		});
		Cell.bWanted = bWanted;
		if (!bWanted)
		{
			if (AActor* Actor = Cell.Actor.Get())
			{
				Actor->Destroy();
			}
			Cell.Actor.Reset();
			Cell.bReliefAttached = false;
			Cell.NextGroup = 0;
			Cell.CoveredGroups.Reset();
			continue;
		}
		if (Budget > 0 && !Cell.Actor.IsValid() &&
			(Cell.Region->CanyonRelief || Cell.Source->LandscapeGrade || !Cell.Source->Groups.IsEmpty()))
		{
			if (!EnsureCellActor(Cell, *GetWorld()))
			{
				continue;
			}
			--Budget;
		}
		if (Cell.Region->CanyonRelief && !Cell.bReliefAttached && Cell.Actor.IsValid() && IsReliefReady(*Cell.Region))
		{
			Cell.bReliefAttached = true;
			Cell.Region->CanyonRelief->Attach(*Cell.Actor, *Cell.Region->CanyonPlateMaterial, *Cell.Region->CanyonCliffMaterial);
		}
		while (Budget > 0 && Cell.Actor.IsValid() && Cell.NextGroup < Cell.Source->Groups.Num())
		{
			BuildGroup(Cell, *Cell.Actor.Get(), Streamer);
			--Budget;
		}
	}
}

#if WITH_EDITOR
UMaterialInterface* UAcRegionalScenerySubsystem::DuplicateStudyMaterial(UMaterialInterface* Source)
{
	if (!Source)
	{
		return nullptr;
	}
	const FName Name = MakeUniqueObjectName(GetTransientPackage(), Source->GetClass(), TEXT("CanyonStudy"));
	return DuplicateObject<UMaterialInterface>(Source, GetTransientPackage(), Name);
}
#endif
