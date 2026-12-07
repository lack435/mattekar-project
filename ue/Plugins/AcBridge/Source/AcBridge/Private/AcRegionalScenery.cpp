#include "AcRegionalScenery.h"
#include "AcCanyonStream.h"
#include "AcTundraStream.h"
#include "AcObsidianStream.h"
#include "AcWetlandStream.h"
#include "AcDesertCoastStream.h"
#include "AcBarrenMountainStream.h"
#include "AcBiomeDressingMaterial.h"
#include "AcCanyonRelief.h"
#include "AcRegionalSceneryData.h"
#include "AcInstancedLod.h"
#include "AcWorldStreamer.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"

static FLinearColor RegionFrameOffset(const FIntVector& WorldOrigin, const FVector& RegionOrigin)
{
	const FVector Offset = FVector(WorldOrigin) - RegionOrigin;
	return FLinearColor(Offset.X, Offset.Y, Offset.Z, 1.0f);
}

void UAcRegionalScenerySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (GetWorld()->IsGameWorld())
	{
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
		// Keep live water, road and rendition changes. Drop the region's textures
		// from the retiring MID before copying: setting a null texture is a no-op.
		static const TSet<FName> RegionTextures{
			TEXT("CanyonPaint"), TEXT("CanyonBanks"), TEXT("CanyonWeight"), TEXT("TundraContactMask"),
			TEXT("SlatePaintMask"), TEXT("BankField"), TEXT("WoodedField"), TEXT("FloodField"),
			TEXT("CoastField"), TEXT("BluffSite"), TEXT("UpperBeach"), TEXT("DuneContact"), TEXT("RidgeBank"), TEXT("RidgeContext")};
		Applied->TextureParameterValues.RemoveAll([](const FTextureParameterValue& Parameter)
		{
			return RegionTextures.Contains(Parameter.ParameterInfo.Name);
		});
		Original->CopyParameterOverrides(Applied);
		if (SlatePaint)
		{
			Original->SetScalarParameterValue(TEXT("TundraBedrockStrength"), OriginalBedrock);
		}
		Surface->SetMaterial(0, Original);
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
	}
	for (const auto& Pair : Ground)
	{
		RestoreGround(Pair.Key, Pair.Value);
	}
	Ground.Reset();
	OriginalGround.Reset();
}

void UAcRegionalScenerySubsystem::UpdateGround(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident)
{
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
				Current->SetVectorParameterValue(TEXT("FrameOffset"), RegionFrameOffset(Origin, Region->MaterialOriginCm));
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
		if (Parent)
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
			if (bHasOverlapMountain && bIsTundra && Current->Parent)
			{
				const bool bCommonParent = Current->Parent->GetName().Contains(TEXT("_Common_"));
				Applied->SetScalarParameterValue(TEXT("TundraContactDetailUvScale"), bCommonParent ? (1.0f / 145.0f) : 0.0f);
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
			Surface->SetMaterial(0, Applied);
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
		if (Cell.Region->CanyonRelief)
		{
			Cell.Region->CanyonRelief->Attach(*Actor, *Cell.Region->CanyonPlateMaterial, *Cell.Region->CanyonCliffMaterial);
		}
	}
	return true;
}

void UAcRegionalScenerySubsystem::BuildGroup(FCellState& Cell, AActor& Actor, UAcWorldStreamer& Streamer)
{
	const FAcRegionalMeshGroup& Group = Cell.Source->Groups[Cell.NextGroup++];
	if (!Group.Mesh || Group.Instances.IsEmpty())
	{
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
	if (Group.bPinnedToGround)
	{
		Component->SetEvaluateWorldPositionOffset(false);
	}
	if (Group.bRootedWind)
	{
		Component->SetEvaluateWorldPositionOffset(true);
		Component->SetWorldPositionOffsetDisableDistance(10000);
		Component->SetCustomPrimitiveDataFloat(0, Group.bGrassFiber ? 1.0f : 0.0f);
		Component->SetBoundsScale(1.65f);
	}
	for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
	{
		Component->SetMaterial(Slot, Group.Materials[Slot]);
	}
	Component->SetCullDistances(FMath::RoundToInt(Group.CullDistanceCm * .84f), Group.CullDistanceCm);
	const bool bMountainGrass = Group.bGrassFiber && Cell.Region->MountainContext;
	if (bMountainGrass)
	{
		Component->SetNumCustomDataFloats(4);
	}
	Component->AddInstances(Group.Instances, false, false, false);
	if (bMountainGrass)
	{
		for (int32 Index = 0; Index < Group.Instances.Num(); ++Index)
		{
			const FVector Position = Group.Instances[Index].GetLocation();
			const uint32 East = FMath::RoundToInt(Position.X);
			const uint32 North = FMath::RoundToInt(-Position.Y);
			const uint32 Variation = (East * 73856093u) ^ (North * 19349663u);
			Component->SetCustomDataValue(Index, 1, 1.0f, false);
			Component->SetCustomDataValue(Index, 2, (Variation & 255u) / 255.0f, false);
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
	if (Regions.IsEmpty() && Ground.IsEmpty())
	{
		return;
	}
	UpdateGround(Streamer, Resident);
	int32 Budget = 6;
	for (FCellState& Cell : Cells)
	{
		const bool bWanted = Cell.Source->Landblocks.ContainsByPredicate([&](int32 Word)
		{
			return Resident.Contains(Word) && FMath::Abs((Word >> 8) - int32(PlayerWord >> 8)) <= Radius
				&& FMath::Abs((Word & 255) - int32(PlayerWord & 255)) <= Radius;
		});
		if (!bWanted)
		{
			if (AActor* Actor = Cell.Actor.Get())
			{
				Actor->Destroy();
			}
			Cell.Actor.Reset();
			Cell.NextGroup = 0;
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
