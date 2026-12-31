#include "AcSeasonDrifts.h"

#include "AcAssetLibrary.h"
#include "AcAutumnLeafMesh.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTerrainGroundCoverage.h"
#include "AcTownWearArtifact.h"
#include "AcWinterSpindrift.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/RandomStream.h"
#include "Util/AcSeasonVegetation.h"
#include "Util/AcWinterShelter.h"

// The 20 m source window is narrower than a 24 m cell. Even at a
// block corner only four blocks can contribute.
static TArray<uint32, TInlineAllocator<4>> LeafSourceBlocks(FIntPoint Key)
{
	TArray<uint32, TInlineAllocator<4>> Blocks;
	for (int32 X = (Key.X - 1) / 8; X <= FMath::Min((Key.X + 1) / 8, 254); ++X)
	{
		for (int32 Y = (Key.Y - 1) / 8; Y <= FMath::Min((Key.Y + 1) / 8, 254); ++Y)
		{
			Blocks.Add((X << 8) | Y);
		}
	}
	return Blocks;
}

// A neighbour can finish streaming after the ground patch was built.
// Track its standalone and instanced trees independently.
uint8 UAcSeasonDrifts::LeafSourceMask(const UAcWorldStreamer& Streamer, FIntPoint Key)
{
	uint8 Mask = 0;
	for (uint32 Block : LeafSourceBlocks(Key))
	{
		Mask = (Mask << 2) | (Streamer.State().SceneActors.Contains(Block) ? 1 : 0) |
			(Streamer.State().SceneryActors.Contains(Block) ? 2 : 0);
	}
	return Mask;
}

static bool HasAutumnCrown(const UStaticMeshComponent& Mesh)
{
	constexpr int32 Index = AcPrimitiveDataSlots::AutumnCrown;
	const FCustomPrimitiveData& Data = Mesh.GetCustomPrimitiveData();
	return Data.Data.IsValidIndex(Index) && Data.Data[Index] > 0.0f && Mesh.GetStaticMesh();
}

static bool IsLeafyMoundMesh(const UStaticMesh* Mesh)
{
	return Mesh && AcSeasonVegetation::IsLeafyMoundMeshName(Mesh->GetFName());
}

void UAcWorldStreamer::VisitLeafyMounds(uint32 Word, const FBox& Search,
	TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32, float, float)> Visit) const
{
	const bool bClimateProtected = IsWinterClimateProtected(Word);
	constexpr int32 CoverSlot = AcSeasonVegetation::SceneryWinterCoverCustomData;
	if (const TArray<TWeakObjectPtr<AActor>>* Actors = State().SceneActors.Find(Word))
	{
		for (const TWeakObjectPtr<AActor>& Weak : *Actors)
		{
			const AActor* Owner = Weak.Get();
			const UStaticMeshComponent* Mesh = Owner && !Owner->IsHidden()
				? Cast<UStaticMeshComponent>(Owner->GetRootComponent()) : nullptr;
			if (!Mesh || !Mesh->IsVisible() || Mesh->bHiddenInGame || !IsLeafyMoundMesh(Mesh->GetStaticMesh()))
			{
				continue;
			}
			if (Search.Intersect(Mesh->Bounds.GetBox()))
			{
				const float SnowCover = bClimateProtected ? 0.0f : 1.0f;
				float FrostCover = 0.0f;
				const FCustomPrimitiveData& Data = Mesh->GetCustomPrimitiveData();
				if (!bClimateProtected && Data.Data.IsValidIndex(AcPrimitiveDataSlots::WinterAffinity))
				{
					FrostCover = FMath::Clamp(Data.Data[AcPrimitiveDataSlots::WinterAffinity], 0.0f, 1.0f);
				}
				Visit(*Mesh, Mesh->GetComponentTransform(), INDEX_NONE, SnowCover, FrostCover);
			}
		}
	}
	if (const AActor* Scenery = State().SceneryActors.FindRef(Word).Get(); Scenery && !Scenery->IsHidden())
	{
		Scenery->ForEachComponent<UInstancedStaticMeshComponent>(false,
			[&](const UInstancedStaticMeshComponent* Instances)
			{
				if (!Instances || !Instances->IsVisible() || Instances->bHiddenInGame ||
					!IsLeafyMoundMesh(Instances->GetStaticMesh()))
				{
					return;
				}
				const int32 Stride = Instances->NumCustomDataFloats;
				const bool bHasCover = !bClimateProtected && Stride > CoverSlot;
				for (const int32 Index : Instances->GetInstancesOverlappingBox(Search, true))
				{
					FTransform Transform = FTransform::Identity;
					if (!Instances->GetInstanceTransform(Index, Transform, true))
					{
						continue;
					}
					float Cover = 0.0f;
					if (bHasCover && Instances->PerInstanceSMCustomData.IsValidIndex(Index * Stride + CoverSlot))
					{
						Cover = FMath::Clamp(Instances->PerInstanceSMCustomData[Index * Stride + CoverSlot], 0.0f, 1.0f);
					}
					Visit(*Instances, Transform, Index, Cover, Cover);
				}
			});
	}
}

bool UAcWorldStreamer::EmitMoundSnowPuff(UWorld& World, const FVector& AbsoluteCm, const FVector& VelocityCmPerSec,
	float Cover, float BodyRadiusCm)
{
	if (!WinterSpindrift || !Assets || Assets->GetSurfaceShaderTier() < 1)
	{
		return false;
	}
	return WinterSpindrift->EmitMoundPuff(World, AbsoluteCm, VelocityCmPerSec, Cover, BodyRadiusCm);
}

void UAcWorldStreamer::VisitSeasonCrowns(uint32 Word, const FBox& Search, bool bOasisOrchard,
	TFunctionRef<void(UStaticMeshComponent&, const FTransform&, int32)> Visit) const
{
	const auto Eligible = [bOasisOrchard](const UStaticMeshComponent& Trees)
	{
		return bOasisOrchard ? Trees.GetStaticMesh() && Trees.GetStaticMesh()->GetFName() == TEXT("yaraq-apple-tree")
			: HasAutumnCrown(Trees);
	};
	const auto Consider = [&](UStaticMeshComponent& Trees, const FTransform& Transform, int32 Index)
	{
		if (bOasisOrchard)
		{
			const FVector Absolute = Transform.GetLocation() + FVector(Trees.GetWorld()->OriginLocation);
			const FVector Root(Absolute.X * 0.01 - (Word >> 8) * 192.0, -Absolute.Y * 0.01 - (Word & 255) * 192.0, 0.0);
			if (!Trees.IsVisible() || Trees.GetOwner()->IsHidden() || !IsOasisRoot(Word, Root))
			{
				return;
			}
		}
		Visit(Trees, Transform, Index);
	};
	if (const TArray<TWeakObjectPtr<AActor>>* Actors = State().SceneActors.Find(Word))
	{
		for (const TWeakObjectPtr<AActor>& Weak : *Actors)
		{
			const AActor* Owner = Weak.Get();
			UStaticMeshComponent* Mesh = Owner ? Cast<UStaticMeshComponent>(Owner->GetRootComponent()) : nullptr;
			if (Mesh && Eligible(*Mesh) && Search.IsInside(Mesh->GetComponentLocation()))
			{
				Consider(*Mesh, Mesh->GetComponentTransform(), INDEX_NONE);
			}
		}
	}
	if (AActor* Scenery = State().SceneryActors.FindRef(Word).Get())
	{
		Scenery->ForEachComponent<UInstancedStaticMeshComponent>(false,
			[&](UInstancedStaticMeshComponent* Trees)
			{
				if (!Eligible(*Trees))
				{
					return;
				}
				for (int32 Index : Trees->GetInstancesOverlappingBox(Search, true))
				{
					FTransform Transform = FTransform::Identity;
					if (Trees->GetInstanceTransform(Index, Transform, true))
					{
						Consider(*Trees, Transform, Index);
					}
				}
			});
	}
}

void UAcWorldStreamer::VisitOrchardBlossomHosts(uint32 Word,
	TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32)> Visit) const
{
	static const FName AppleTreeMeshName(TEXT("yaraq-apple-tree"));
	const int32 BlockX = static_cast<int32>(Word >> 8);
	const int32 BlockY = static_cast<int32>(Word & 0xFFu);
	const bool bProtected = IsWinterClimateProtected(Word);
	const auto PassesOasis = [this, Word, BlockX, BlockY, bProtected](const UWorld* World, const FVector& Location)
	{
		if (!bProtected)
		{
			return true;
		}
		const FVector Origin = World ? FVector(World->OriginLocation) : FVector::ZeroVector;
		const FVector Absolute = Location + Origin;
		const FVector Root(Absolute.X * 0.01 - BlockX * 192.0, -Absolute.Y * 0.01 - BlockY * 192.0, 0.0);
		return IsOasisRoot(Word, Root);
	};

	if (const AActor* Scenery = State().SceneryActors.FindRef(Word).Get(); Scenery && !Scenery->IsHidden())
	{
		Scenery->ForEachComponent<UInstancedStaticMeshComponent>(false,
			[&](const UInstancedStaticMeshComponent* Trees)
			{
				if (!Trees || !Trees->IsRegistered() || !Trees->IsVisible() || Trees->bHiddenInGame ||
					!Trees->GetStaticMesh() || Trees->GetStaticMesh()->GetFName() != AppleTreeMeshName)
				{
					return;
				}
				const UWorld* World = Trees->GetWorld();
				const int32 Count = Trees->GetInstanceCount();
				for (int32 Index = 0; Index < Count; ++Index)
				{
					FTransform Transform = FTransform::Identity;
					if (Trees->GetInstanceTransform(Index, Transform, true) &&
						PassesOasis(World, Transform.GetLocation()))
					{
						Visit(*Trees, Transform, Index);
					}
				}
			});
	}

	TArray<AActor*> Actors;
	FindSceneActors(Word, 0x02000322, Actors);
	for (const AActor* Actor : Actors)
	{
		if (!Actor || Actor->IsHidden())
		{
			continue;
		}
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (const UStaticMeshComponent* Host : Meshes)
		{
			if (!Host || !Host->ComponentHasTag(TEXT("AcSource_0x02000322")) || !Host->IsRegistered() ||
				!Host->IsVisible() || Host->bHiddenInGame || !Host->GetStaticMesh() ||
				Host->IsA<UInstancedStaticMeshComponent>() ||
				Host->GetStaticMesh()->GetFName() != AppleTreeMeshName)
			{
				continue;
			}
			const FTransform Transform = Host->GetComponentTransform();
			if (PassesOasis(Host->GetWorld(), Transform.GetLocation()))
			{
				Visit(*Host, Transform, INDEX_NONE);
			}
		}
	}
}

// Compare heights at the root in absolute AC space. Neighbouring cells
// must agree on the fall line even when they have different diagonals.
static FVector2f LeafDownhill(const UAcWorldStreamer& Streamer, FVector2f Root)
{
	float West = 0.0f;
	float East = 0.0f;
	float South = 0.0f;
	float North = 0.0f;
	if (Streamer.GetTerrainHeightAtAcCm(Root.X - 100.0f, Root.Y, West) &&
		Streamer.GetTerrainHeightAtAcCm(Root.X + 100.0f, Root.Y, East) &&
		Streamer.GetTerrainHeightAtAcCm(Root.X, Root.Y - 100.0f, South) &&
		Streamer.GetTerrainHeightAtAcCm(Root.X, Root.Y + 100.0f, North))
	{
		return FVector2f(West - East, South - North) / 200.0f;
	}
	return FVector2f::ZeroVector;
}

// Match PerInstanceRandom in the crown material. VisitSeasonCrowns visits
// one component at a time, but the overlap indices can arrive in any order.
static void GatherCrownVariation(const UInstancedStaticMeshComponent& Trees, TArray<float>& OutVariation)
{
	FRandomStream Random(Trees.InstancingRandomSeed);
	int32 NextSeed = 0;
	OutVariation.Reset(Trees.GetInstanceCount());
	for (int32 Index = 0; Index < Trees.GetInstanceCount(); ++Index)
	{
		if (Trees.AdditionalRandomSeeds.IsValidIndex(NextSeed) &&
			Trees.AdditionalRandomSeeds[NextSeed].StartInstanceIndex == Index)
		{
			Random.Initialize(Trees.AdditionalRandomSeeds[NextSeed++].RandomSeed);
		}
		OutVariation.Add(Random.GetFraction());
	}
}

void UAcSeasonDrifts::StartLeaves(UAcWorldStreamer& Streamer, FIntPoint Key, uint32 Word,
	const FVector& Origin, const FAcDriftGround& Ground)
{
	using namespace AcAutumnLeafMesh;
	FPatch Patch;
	static_cast<FAcDriftGround&>(Patch) = Ground;
	Patch.Word = Word;
	const bool bMarae = AcWinterShelter::RegionAt(Word) == EAcMusicNamedRegion::MaraeLassel;
	Patch.bOrchard = !bMarae && Streamer.IsWinterClimateProtected(Word);
	constexpr float Size = FPatch::CellCm;
	// Include roots across the cell and block borders. The eligibility flag
	// belongs to the actual outdoor tree, including standalone orchard trees.
	const FBox Search(Origin + FVector(-2000, -Size - 2000, -100000), Origin + FVector(Size + 2000, 2000, 100000));
	const UStaticMeshComponent* VariationSource = nullptr;
	TArray<float> Variation;
	auto Add = [&](const UStaticMeshComponent& Mesh, const FTransform& Transform, int32 Instance)
	{
		const UStaticMesh& Tree = *Mesh.GetStaticMesh();
		const FCrownSeason Season = FCrownSeason::ForTree(Tree.GetFName());
		float InstanceVariation = 0.0f;
		if (Instance != INDEX_NONE && Season.UsesInstanceVariation())
		{
			if (VariationSource != &Mesh)
			{
				GatherCrownVariation(*CastChecked<UInstancedStaticMeshComponent>(&Mesh), Variation);
				VariationSource = &Mesh;
			}
			InstanceVariation = Variation[Instance];
		}
		const FVector Local = Transform.GetTranslation() - Origin;
		const FVector2f Root(Local.X, -Local.Y);
		if (Patch.bOrchard)
		{
			FTransform LocalTree = Transform;
			LocalTree.SetTranslation(Local);
			Patch.OrchardTrees.Add(LocalTree);
		}
		const FVector2f Absolute = Patch.Origin + Root;
		const float Supply = Patch.bOrchard ? 0.035f : Season.LeafSupply(Absolute, static_cast<float>(Local.Z), InstanceVariation);
		if (Supply <= 0.0f)
		{
			return;
		}
		// As for falling leaves, strip the wind clearance before sizing the crown.
		// Coarse billboard LODs on small broadleaves inflate XY bounds past LOD0;
		// capping by height keeps short saplings from sizing like tall crowns.
		FBox Bounds = Tree.GetBoundingBox();
		Bounds.Min += Tree.GetNegativeBoundsExtension();
		Bounds.Max -= Tree.GetPositiveBoundsExtension();
		const FVector Extent = Bounds.GetExtent() * Transform.GetScale3D().GetAbs();
		const float Horizontal = static_cast<float>((Extent.X + Extent.Y) * 0.5);
		// A great broadleaf in a stand drops a bed as wide as its crown (#8636). Its furthest litter still lies
		// inside the 20 m root search around the cell (FCrown::CanReachCell).
		const float Radius = FMath::Clamp(FMath::Min(Horizontal, static_cast<float>(Extent.Z * 0.87)), 40.0f, 640.0f);
		FCrown& Crown = Patch.Trees.AddDefaulted_GetRef();
		Crown.Root = Root;
		Crown.Radius = Radius;
		Crown.Supply = Supply;
		if (Crown.CanReachCell())
		{
			Crown.Downhill = LeafDownhill(Streamer, Absolute);
		}
	};
	const int32 X = Key.X % 8;
	const int32 Y = Key.Y % 8;
	for (uint32 Block : LeafSourceBlocks(Key))
	{
		Streamer.VisitSeasonCrowns(Block, Search, Patch.bOrchard, Add);
	}
	if (Patch.Trees.IsEmpty())
	{
		return;
	}
	const FLinearColor Shelter = bMarae ? AcWinterShelter::ShelterCorners(Streamer, Word) : FLinearColor::Transparent;
	constexpr int32 Side = FPatch::ControlSide;
	for (int32 I = 0; I <= Side; ++I)
	{
		for (int32 J = 0; J <= Side; ++J)
		{
			const float U = static_cast<float>(I) / Side;
			const float V = static_cast<float>(J) / Side;
			const FVector Position(FMath::Min((X + U) * 24.0f, 191.99f), FMath::Min((Y + V) * 24.0f, 191.99f),
				Ground.Ground(U, V) * 0.01f);
			float Climate = 0.0f;
			float Snow = 0.0f;
			float Exposure = 1.0f;
			float Road = 0.0f;
			uint8 Type = 0;
			if (Streamer.TrySampleEnvironmentSurface(Word, Position, -1.0f, Climate, Snow, Exposure, Road, Type))
			{
				// A bare verge can be the boundary of grass with mud or
				// marsh, even where there is no painted road.
				FSample& Sample = Patch.Samples[I][J];
				if (bMarae)
				{
					Type = AcWinterShelter::MaraeDressingType(Type, Shelter, (X + U) / 8.0f, (Y + V) / 8.0f);
				}
				Sample.bTurf = Type == 1 || Type == 3 || Type == 9 || Type == 21;
				Sample.bLand = Sample.bTurf || Type == 4 || Type == 5 || Type == 7 || Type == 8;
				if (Patch.bOrchard)
				{
					Sample.bLand = Type == 1 || Type == 3 || Type == 9;
				}
				Sample.Path = Type == 4 || Type == 5 || Type == 7 ? 1.0f : Road;
				Sample.Shelter = 1.0f - Exposure;
			}
		}
	}
	Patch.GroundCuts = Streamer.FindOpenGround(Word);
	Patch.Wear = Streamer.GetTownWear();
	Patch.WearStrength = WearStrength;
	Dispatch(Key, [Patch = MoveTemp(Patch), bBedsOnly = Cells.FindChecked(Key).bBedsOnly]
		(FProcMeshSection& Section, TArray<FContact>& OutContacts)
	{
		OutContacts = AcAutumnLeafMesh::Build(Patch, Section, bBedsOnly);
	});
}

float UAcWorldStreamer::LeafScuffLevel(const FVector& Feet, float Visible) const
{
	return SeasonDrifts ? SeasonDrifts->LeafScuffLevel(Feet, Visible) : 0.0f;
}

float UAcWorldStreamer::LeafLitterLevel(const FVector& GroundUe, float RadiusCm, float Visible,
	float& OutTurn) const
{
	if (!SeasonDrifts)
	{
		OutTurn = 0.5f;
		return 0.0f;
	}
	return SeasonDrifts->LeafLitterLevel(GroundUe, RadiusCm, Visible, OutTurn);
}

float UAcSeasonDrifts::LeafScuffLevel(const FVector& Feet, float Visible) const
{
	if (!bAutumn || Visible <= 0.0f)
	{
		return 0.0f;
	}
	// At most once per stride. A foot can overlap both sides of a cell seam.
	float Level = 0.0f;
	for (const TPair<FIntPoint, FCell>& Pair : Cells)
	{
		const FCell& Cell = Pair.Value;
		const UStaticMeshComponent* Mesh = Cell.Mesh.Get();
		const AActor* Terrain = Cell.Terrain.Get();
		if (!Mesh || !Terrain || Terrain->IsHidden() || !Mesh->IsRegistered() || !Mesh->IsVisible() ||
			Mesh->bHiddenInGame || Mesh->Bounds.GetBox().ComputeSquaredDistanceToPoint(Feet) > FMath::Square(55.0))
		{
			continue;
		}
		const FVector3f Local(Mesh->GetComponentTransform().InverseTransformPosition(Feet));
		Level += AcAutumnLeafMesh::ScuffLevel(Cell.LeafContacts, Local, Visible);
	}
	return FMath::Min(1.0f, Level);
}

float UAcSeasonDrifts::LeafLitterLevel(const FVector& GroundUe, float RadiusCm, float Visible,
	float& OutTurn) const
{
	OutTurn = 0.5f;
	if (!bAutumn || Visible <= 0.0f || RadiusCm <= 0.0f)
	{
		return 0.0f;
	}
	const double PadSquared = FMath::Square(static_cast<double>(RadiusCm) + 55.0);
	float Level = 0.0f;
	float TurnSum = 0.0f;
	for (const TPair<FIntPoint, FCell>& Pair : Cells)
	{
		const FCell& Cell = Pair.Value;
		const UStaticMeshComponent* Mesh = Cell.Mesh.Get();
		const AActor* Terrain = Cell.Terrain.Get();
		if (!Mesh || !Terrain || Terrain->IsHidden() || !Mesh->IsRegistered() || !Mesh->IsVisible() ||
			Mesh->bHiddenInGame || Mesh->Bounds.GetBox().ComputeSquaredDistanceToPoint(GroundUe) > PadSquared)
		{
			continue;
		}
		const FVector3f Local(Mesh->GetComponentTransform().InverseTransformPosition(GroundUe));
		float CellTurn = 0.5f;
		const float CellLevel = AcAutumnLeafMesh::LitterLevel(Cell.LeafContacts, Local, RadiusCm, Visible, CellTurn);
		if (CellLevel > 0.0f)
		{
			Level += CellLevel;
			TurnSum += CellTurn * CellLevel;
			if (Level >= 1.0f)
			{
				break;
			}
		}
	}
	OutTurn = Level > 0.0f ? TurnSum / Level : 0.5f;
	return FMath::Min(1.0f, Level);
}
