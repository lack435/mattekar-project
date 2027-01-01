#include "AcWinterRoofSnow.h"
#include "AcWinterRoofSnowMild.h"

#include "AcAheadAllowance.h"
#include "AcAuthoredPropPolicy.h"
#include "AcCragstoneStructures.h"
#include "AcHoltburgFixtureComponent.h"
#include "AcPalisadeComponent.h"
#include "AcSeasonAssets.h"
#include "AcTownWearArtifact.h"
#include "AcBridgeLog.h"
#include "AcGroundWindow.h"
#include "AcOwnPrimitiveData.h"
#include "AcHoltburgDetailMesh.h"
#include "AcPrimitiveDataSlots.h"
#include "AcVegetationWind.h"
#include "AcWinterRoofSnowMesh.h"
#include "AcWinterStone.h"
#include "AcWinterSpindrift.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerRecords.h"
#include "AcWorldStreamerTurfDials.h"
#include "AcWorldTeardownHelpers.h"
#include "Async/Async.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Math/Interval.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcWinterCap.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcSetupLightService.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

struct FAcWinterRoofSnowResult
{
	AcHoltburgDetailMesh::FRenderData RenderData;
	AcWinterRoofSnowMesh::FStats Stats;
	/** Zero with no coarse mesh. */
	int32 FarTriangles = 0;
	TOptional<AcSpindrift::FRoofRun> Ridge;
	double Milliseconds = 0.0;
};

static const TCHAR* const RoofSnowSlabMaterialPath = AcSeasonAssets::WinterRoofSnowMaterial;
static TAutoConsoleVariable<int32> CVarMildRoofSnowBreakup(
	TEXT("ac.Seasons.MildRoofSnowBreakup"), 1,
	TEXT("Break up mild-winter roof snow slabs (affinity < 0.60) on capped remastered roofs using the ")
	TEXT("painted cap's world-space patch pattern and per-material WinterCap* parameters (0 = off, 1 = on)."),
	ECVF_Default);

static bool IsRoofSnowDrawnMesh(const UStaticMeshComponent& Component);

static bool FindPrimaryRoofCapParams(const AActor& Actor, AcWinterSnow::FCapProfile& OutProfile)
{
	bool bFound = false;
	TInlineComponentArray<UStaticMeshComponent*> Meshes;
	Actor.GetComponents(Meshes);
	for (const UStaticMeshComponent* Component : Meshes)
	{
		if (!Component || !IsRoofSnowDrawnMesh(*Component)) { continue; }
		for (int32 Slot = 0, Count = Component->GetNumMaterials(); Slot < Count; ++Slot)
		{
			const UMaterialInterface* Finish = Component->GetMaterial(Slot);
			float MinDepth = 0.0f;
			AcWinterSnow::FCapProfile Candidate;
			if (Finish && UAcWinterRoofSnow::HoldsSlab(*Finish) &&
				Finish->GetScalarParameterValue(TEXT("WinterRoofMinDepth"), MinDepth) &&
				AcWinterSnow::ReadWinterCapParams(*Finish, Candidate) &&
				(!bFound || Candidate.Edge < OutProfile.Edge))
			{
				OutProfile = Candidate;
				bFound = true;
			}
		}
	}
	return bFound;
}
// The prevailing winter wind blows from the north-west: AC north is UE -Y.
static const FVector RoofSnowWindFromWorld = FVector(-1.0, -1.0, 0.0).GetSafeNormal();
// A placement's dressing attaches over several ticks; allow time for the detail to arrive.
static constexpr double RoofSnowSettleSeconds = 1.5;
static constexpr double RoofSnowSceneSettleSeconds = 0.3;
static constexpr int32 RoofSnowMaxInFlight = 2;
/** Behind character select nothing else is going on, and the scene waits for its snow (#9476). */
static constexpr int32 RoofSnowSceneMaxInFlight = 6;
static constexpr int32 RoofSnowMaxCapturedTriangles = 600000;

static int32 ActiveRoofTriangleBudget(bool bLowDetail)
{
	return bLowDetail ? 160000 : 280000;
}

static bool IsRoofSnowDrawnMesh(const UStaticMeshComponent& Component)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if (!Mesh) { return false; }
	// The mirrored forge has no shell. Only the plinth and the shielding bowl
	// participate in its cap. Leave the fittings and liquid out of both capture
	// and tint suppression, even when their bounds overlap the plinth.
	if (Component.ComponentHasTag(TEXT("MattekarAuthoredProp")) && Mesh->GetName().StartsWith(TEXT("SM_alchemy_forge_")))
	{
		const FName Name = Mesh->GetFName();
		if (Name != TEXT("SM_alchemy_forge_stone") && Name != TEXT("SM_alchemy_forge_wood") &&
			Name != TEXT("SM_alchemy_forge_crucible")) { return false; }
	}
	// Plain and instanced meshes only: the fire kits, smoke cards and particle primitives subclass it.
	const UClass* Class = Component.GetClass();
	return (Class == UStaticMeshComponent::StaticClass() || Class == UInstancedStaticMeshComponent::StaticClass() ||
			Class == UHierarchicalInstancedStaticMeshComponent::StaticClass()) &&
		Component.IsRegistered() && Component.IsVisible() && !Component.bHiddenInGame &&
		!Component.ComponentHasTag(UAcWinterRoofSnow::SlabTag);
}

bool UAcWinterRoofSnow::WearsNoSlab(uint32 ModelId, uint32 FullCellId)
{
	// A candle replaced by a lantern has no matching shell. Its wax tray crosses the new panes and its
	// tip floats above the hood. Decide before registering, even if the fixture streams in after the
	// slab would have settled. A fungus keeps its material snow cap (#8937), and so does a hooded
	// guardian, whose slab hung like a tent from the hood to the shoulders (#9276), and a street lamp,
	// whose slab floated beside the lantern and the arm (#9204). A palisade's points are too steep for one.
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(ModelId);
	return UAcHoltburgFixtureComponent::ReplacesCandle(ModelId, FullCellId) ||
		AcAuthoredProp::IsFungus(Role) || Role == AcAuthoredProp::ERole::ViamontianStreetLamp ||
		AcCragstoneStructures::FamilyFor(ModelId) == AcCragstoneStructures::EFamily::Guardian ||
		UAcPalisadeComponent::IsPalisade(ModelId);
}

void UAcWinterRoofSnow::Register(AActor& Placement, float Affinity, uint32 Seed, float DockDistanceM, bool bBridge,
	bool bBuilding)
{
	// A mirrored fixture can reattach its presentation, and a placed one already registered.
	if (Placement.GetClass() != AActor::StaticClass())
	{
		for (const TPair<uint32, FPlacement>& Pair : Placements)
		{
			if (Pair.Value.Actor == &Placement) { return; }
		}
	}
	FPlacement& Entry = Placements.Add(NextKey++);
	Entry.Actor = &Placement;
	const USceneComponent* Root = Placement.GetRootComponent();
	const double Radius = Root ? Root->Bounds.SphereRadius : 0.0;
	// Long walls and beams need their top strip only in the foreground.
	const bool bBroad = Root && FMath::Min(Root->Bounds.BoxExtent.X, Root->Bounds.BoxExtent.Y) > 260.0;
	Entry.RangeCm = Radius > 700.0 && bBroad ? 13000.0f : Radius > 100.0 ? 6500.0f : 4000.0f;
	Entry.Affinity = Affinity;
	Entry.Seed = Seed;
	Entry.DockDistanceM = DockDistanceM;
	Entry.bBridge = bBridge;
	Entry.bBuilding = bBuilding;
	Entry.ReadyAt = FPlatformTime::Seconds() +
		(AcGroundWindow::IsScene() ? RoofSnowSceneSettleSeconds : RoofSnowSettleSeconds);
}

namespace
{
	struct FRoofSection
	{
		FInt32Interval Range;
		bool bStone = false;
		float CapEdge = 0.55f;
		float CapAmount = 0.0f;
		FVector2f CapSlope{0.80f, 0.95f};
	};

	struct FRoofPart
	{
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		TArray<FTransform3f> Instances;
		TArray<FRoofSection> Sections;
		bool bTakesSnow = true;
	};
}

bool UAcWinterRoofSnow::HoldsSlab(const UMaterialInterface& Finish)
{
	const UMaterial* Base = Finish.GetMaterial_Concurrent();
	if (!Base) { return false; }
	const EBlendMode Blend = Finish.GetBlendMode();
	const FMaterialShadingModelField Shading = Finish.GetShadingModels();
	const bool bLeafCard = Shading.HasShadingModel(MSM_TwoSidedFoliage) && (Finish.IsTwoSided() || Blend != BLEND_Opaque);
	return (Blend == BLEND_Opaque || (Blend == BLEND_Masked && !Finish.IsTwoSided())) && !bLeafCard &&
		!Shading.HasShadingModel(MSM_Subsurface) && !Base->GetName().Contains(TEXT("Hidden")) &&
		!Base->GetName().Contains(TEXT("Surround"));
}

// Only the game thread touches the component and render buffers. Bulk-copy the indexed data
// once per component. Transform, expand instances and rasterise on the worker.
static bool CaptureRoofPart(const UStaticMeshComponent& Component, const FTransform& Placement,
	bool bProxy, bool bStoneSheds, TArray<FRoofPart>& OutParts, int32& InOutTriangles,
	const AcWinterSnow::FCapProfile& ProxyProfile = {})
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	// Enforce cooked access in PIE and -game too. Editor data must not hide a missing surface.
	if (!Mesh || !Mesh->bAllowCPUAccess) { return false; }
	const FStaticMeshRenderData* Render = Mesh->GetRenderData();
	if (!Render || Render->LODResources.IsEmpty() || Render->CurrentFirstLODIdx != 0) { return false; }
	const FStaticMeshLODResources& Lod = Render->LODResources[0];
	const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	if (!Positions.GetAllowCPUAccess() || !Positions.GetVertexData() || !Lod.IndexBuffer.GetAllowCPUAccess() ||
		Positions.GetStride() != sizeof(FVector3f) || Lod.IndexBuffer.GetNumIndices() == 0) { return false; }

	FRoofPart Part;
	// The hot bowl shields the centre of the forge. Only its stone and timber plinth collects snow.
	Part.bTakesSnow = Mesh->GetFName() != TEXT("SM_alchemy_forge_crucible") &&
		!Component.ComponentHasTag(UAcWinterRoofSnow::ShedsSnowTag);
	int32 Triangles = 0;
	for (const FStaticMeshSection& Section : Lod.Sections)
	{
		AcWinterSnow::FCapProfile Cap;
		if (!bProxy)
		{
			const UMaterialInterface* Finish = Component.GetMaterial(Section.MaterialIndex);
			if (!Finish || !UAcWinterRoofSnow::HoldsSlab(*Finish)) { continue; }
			// Read the painted cap's own thresholds straight from winter_cap_graph.py's scalar parameters (#9688).
			AcWinterSnow::ReadWinterCapParams(*Finish, Cap);
		}
		else
		{
			Cap = ProxyProfile;
		}
		const bool bStone = bStoneSheds && Mesh->GetStaticMaterials().IsValidIndex(Section.MaterialIndex) &&
			AcWinterStone::IsStoneSlot(Mesh->GetStaticMaterials()[Section.MaterialIndex].MaterialSlotName.ToString());
		Part.Sections.Add({FInt32Interval(Section.FirstIndex, Section.FirstIndex + 3 * Section.NumTriangles),
			bStone, Cap.Edge, Cap.Amount, Cap.Slope});
		Triangles += Section.NumTriangles;
	}
	if (!Triangles) { return true; }
	if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(&Component))
	{
		for (int32 Index = 0; Index < Instanced->GetInstanceCount(); ++Index)
		{
			FTransform Instance = FTransform::Identity;
			if (Instanced->GetInstanceTransform(Index, Instance, true))
			{
				Part.Instances.Emplace(Instance.GetRelativeTransform(Placement));
			}
		}
	}
	else
	{
		Part.Instances.Emplace(Component.GetComponentTransform().GetRelativeTransform(Placement));
	}
	if (Part.Instances.IsEmpty()) { return true; }
	if (Triangles > (RoofSnowMaxCapturedTriangles - InOutTriangles) / Part.Instances.Num()) { return false; }
	InOutTriangles += Triangles * Part.Instances.Num();
	Part.Positions.SetNumUninitialized(Positions.GetNumVertices());
	FMemory::Memcpy(Part.Positions.GetData(), Positions.GetVertexData(), Part.Positions.Num() * sizeof(FVector3f));
	Lod.IndexBuffer.GetCopy(Part.Indices);
	OutParts.Add(MoveTemp(Part));
	return true;
}

// A partial slab would suppress material snow even on overlapping pieces we
// couldn't read. A successful but empty capture cannot fill those gaps either.
static void AddRoofShellOrDiscard(const UStaticMeshComponent* Source, const FTransform& Transform, bool bStoneSheds,
	TArray<FRoofPart>& InOutParts, int32& InOutTriangles, const AcWinterSnow::FCapProfile& ProxyProfile = {})
{
	const int32 Before = InOutTriangles;
	if (!Source || !CaptureRoofPart(*Source, Transform, true, bStoneSheds, InOutParts, InOutTriangles, ProxyProfile) ||
		InOutTriangles == Before)
	{
		InOutParts.Reset();
		InOutTriangles = 0;
	}
}

static void ExpandRoofParts(const TArray<FRoofPart>& Parts, TArray<AcWinterRoofSnowMesh::FTriangle>& OutTriangles)
{
	for (const FRoofPart& Part : Parts)
	{
		for (const FTransform3f& Instance : Part.Instances)
		{
			for (const FRoofSection& Section : Part.Sections)
			{
				for (int32 Index = Section.Range.Min; Index + 2 < Section.Range.Max; Index += 3)
				{
					OutTriangles.Add({Instance.TransformPosition(Part.Positions[Part.Indices[Index]]),
						Instance.TransformPosition(Part.Positions[Part.Indices[Index + 1]]),
						Instance.TransformPosition(Part.Positions[Part.Indices[Index + 2]]), Part.bTakesSnow, Section.bStone,
						Section.CapEdge, Section.CapAmount, Section.CapSlope});
				}
			}
		}
	}
}

UMaterialInterface* UAcWinterRoofSnow::ResolveMaterial()
{
	if (!bMaterialResolved)
	{
		bMaterialResolved = true;
		Material = LoadObject<UMaterialInterface>(nullptr, RoofSnowSlabMaterialPath);
		if (!Material)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Winter roof snow: %s is missing; roofs keep only their material cap"),
				RoofSnowSlabMaterialPath);
		}
	}
	return Material;
}

// Generate at the outer limit, then dissolve over the cap as the player
// approaches. Use the same player distance as streaming, including on exit.
static float RoofCoverWeight(double DistanceSquared, float RangeCm)
{
	if (DistanceSquared >= FMath::Square(RangeCm)) { return 0.0f; }
	const float FullCm = RangeCm * 0.80f;
	if (DistanceSquared <= FMath::Square(FullCm)) { return 1.0f; }
	return 1.0f - FMath::SmoothStep(FullCm, RangeCm, static_cast<float>(FMath::Sqrt(DistanceSquared)));
}

void UAcWinterRoofSnow::FPlacement::FCoveredPart::SetPaint(bool bUnderSlab) const
{
	if (UStaticMeshComponent* Mesh = Component.Get())
	{
		Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, bUnderSlab ? 0.0f : Affinity);
		Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterSteepAffinity, bUnderSlab ? Affinity : 0.0f);
	}
}

void UAcWinterRoofSnow::FPlacement::SetCoverWeight(float Weight)
{
	if (Weight == CoverWeight)
	{
		// The presentation copies the shell's data over its pieces again when either changes, the paint with it.
		if (!bBuiltMildBreakup)
		{
			for (const FCoveredPart& Part : CoveredParts) { Part.SetPaint(true); }
		}
		return;
	}
	if (UStaticMeshComponent* Cover = Slab.Get())
	{
		Cover->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::RoofSnowWeight, Weight);
		const bool bVisible = Weight > 0.0f && !bInteriorHidden;
		if (Cover->IsVisible() != bVisible) { Cover->SetVisibility(bVisible); }
	}
	// Keep the underlying cap intact wherever the slab still lets it through (including mild-winter breakup gaps).
	if ((Weight == 1.0f) != (CoverWeight == 1.0f)) { SuppressCaps(Weight == 1.0f && !bBuiltMildBreakup); }
	CoverWeight = Weight;
}

void UAcWinterRoofSnow::FPlacement::SetInteriorHidden(bool bHidden)
{
	if (bHidden == bInteriorHidden) { return; }
	bInteriorHidden = bHidden;
	if (UStaticMeshComponent* Cover = Slab.Get())
	{
		const bool bVisible = CoverWeight > 0.0f && !bInteriorHidden;
		if (Cover->IsVisible() != bVisible) { Cover->SetVisibility(bVisible); }
	}
}

void UAcWinterRoofSnow::FPlacement::SuppressCaps(bool bSuppress)
{
	// The material is the distant substitute for the slab. Leaving both on paints
	// wind-scoured shingles white. Restore each part's own value on hide or eviction.
	constexpr int32 Slot = AcPrimitiveDataSlots::WinterAffinity;
	if (!bSuppress)
	{
		for (const FCoveredPart& Part : CoveredParts) { Part.SetPaint(false); }
		CoveredParts.Reset();
		return;
	}
	UStaticMeshComponent* Cover = Slab.Get();
	if (!Cover) { return; }
	// A slab cut from the underlying shell does not follow an authored roof it could not read: the roof stands through
	// it in places. Such a roof keeps its painted cap, so it stays white from near to far (#8227, #9590). So does the
	// shell itself, whose data the presentation copies onto that roof.
	TInlineComponentArray<UStaticMeshComponent*> Components(Cover->GetOwner());
	const FBox Bounds = Cover->Bounds.GetBox();
	for (UStaticMeshComponent* Component : Components)
	{
		if (!Component || !IsRoofSnowDrawnMesh(*Component) || !Bounds.Intersect(Component->Bounds.GetBox())) { continue; }
		if (bUsedShellFallback && (!CapturedComponents.Contains(Component) || Component == Component->GetOwner()->GetRootComponent()))
		{
			continue;
		}
		const FCustomPrimitiveData& Data = Component->GetCustomPrimitiveData();
		if (Data.Data.IsValidIndex(Slot) && Data.Data[Slot] > 0.0f)
		{
			CoveredParts.Add({Component, Data.Data[Slot]});
			CoveredParts.Last().SetPaint(true);
		}
	}
}

UAcWinterRoofSnow::FInteriorRoom UAcWinterRoofSnow::FInteriorRoom::FromLocalBox(
	const FTransform& Transform, const FBox& LocalBox)
{
	FInteriorRoom Room;
	if (!LocalBox.IsValid) { return Room; }
	const FQuat Rotation = Transform.GetRotation();
	Room.Axes[0] = Rotation.GetAxisX().GetSafeNormal();
	Room.Axes[1] = Rotation.GetAxisY().GetSafeNormal();
	Room.Axes[2] = Rotation.GetAxisZ().GetSafeNormal();
	Room.Center = Transform.TransformPosition(LocalBox.GetCenter());
	Room.HalfExtents = LocalBox.GetExtent() * Transform.GetScale3D().GetAbs();
	const FVector WorldExtent(
		FMath::Abs(Room.Axes[0].X) * Room.HalfExtents.X + FMath::Abs(Room.Axes[1].X) * Room.HalfExtents.Y +
			FMath::Abs(Room.Axes[2].X) * Room.HalfExtents.Z,
		FMath::Abs(Room.Axes[0].Y) * Room.HalfExtents.X + FMath::Abs(Room.Axes[1].Y) * Room.HalfExtents.Y +
			FMath::Abs(Room.Axes[2].Y) * Room.HalfExtents.Z,
		FMath::Abs(Room.Axes[0].Z) * Room.HalfExtents.X + FMath::Abs(Room.Axes[1].Z) * Room.HalfExtents.Y +
			FMath::Abs(Room.Axes[2].Z) * Room.HalfExtents.Z);
	Room.WorldBounds = FBox::BuildAABB(Room.Center, WorldExtent);
	return Room;
}

// Exact AABB-vs-OBB separating-axis test (with an inward margin on the room so a neighboring
// building's slab whose outer wall merely touches this room is not hidden).
static bool IntersectsInteriorRoom(const FBox& SlabBox, const UAcWinterRoofSnow::FInteriorRoom& Room,
	double MarginCm = 5.0)
{
	if (!SlabBox.IsValid || !Room.WorldBounds.IsValid || !SlabBox.Intersect(Room.WorldBounds)) { return false; }
	const FVector HalfB = Room.HalfExtents - FVector(MarginCm);
	if (HalfB.X <= 0.0 || HalfB.Y <= 0.0 || HalfB.Z <= 0.0) { return false; }
	const FVector CenterA = SlabBox.GetCenter();
	const FVector HalfA = SlabBox.GetExtent();
	const FVector T = Room.Center - CenterA;
	double R[3][3];
	double AbsR[3][3];
	for (int32 i = 0; i < 3; ++i)
	{
		for (int32 j = 0; j < 3; ++j)
		{
			R[i][j] = Room.Axes[j][i];
			AbsR[i][j] = FMath::Abs(R[i][j]) + 1e-6;
		}
	}
	for (int32 i = 0; i < 3; ++i)
	{
		const double Rb = HalfB.X * AbsR[i][0] + HalfB.Y * AbsR[i][1] + HalfB.Z * AbsR[i][2];
		if (FMath::Abs(T[i]) > HalfA[i] + Rb) { return false; }
	}
	for (int32 j = 0; j < 3; ++j)
	{
		const double Ra = HalfA.X * AbsR[0][j] + HalfA.Y * AbsR[1][j] + HalfA.Z * AbsR[2][j];
		if (FMath::Abs(FVector::DotProduct(T, Room.Axes[j])) > Ra + HalfB[j]) { return false; }
	}
	for (int32 i = 0; i < 3; ++i)
	{
		const int32 i1 = (i + 1) % 3;
		const int32 i2 = (i + 2) % 3;
		for (int32 j = 0; j < 3; ++j)
		{
			const int32 j1 = (j + 1) % 3;
			const int32 j2 = (j + 2) % 3;
			const double Ra = HalfA[i1] * AbsR[i2][j] + HalfA[i2] * AbsR[i1][j];
			const double Rb = HalfB[j1] * AbsR[i][j2] + HalfB[j2] * AbsR[i][j1];
			if (FMath::Abs(T[i2] * R[i1][j] - T[i1] * R[i2][j]) > Ra + Rb) { return false; }
		}
	}
	return true;
}

bool UAcWinterRoofSnow::FPlacement::IsRedressed() const
{
	const AActor* Owner = Actor.Get();
	const UStaticMeshComponent* Original = Owner ? Cast<UStaticMeshComponent>(Owner->GetRootComponent()) : nullptr;
	// Only the original counts: a building's own parts hide and show as the camera goes in and out.
	const bool bDraws = Original && IsRoofSnowDrawnMesh(*Original);
	if (!Original || bDraws == bDrewOriginal) { return false; }
	if (bDraws) { return true; }
	TInlineComponentArray<UStaticMeshComponent*> Components(Owner);
	return Components.ContainsByPredicate([this](const UStaticMeshComponent* Component)
	{
		return Component && IsRoofSnowDrawnMesh(*Component) && !CapturedComponents.Contains(Component);
	});
}

/** The camera behind character select stands still: a roof out of its sight is never seen, and must not use up the budget. */
static bool IsInSceneView(const AActor& Actor)
{
	const USceneComponent* Root = Actor.GetRootComponent();
	const UWorld* World = Actor.GetWorld();
	if (!Root || !World || !AcGroundWindow::IsScene()) { return true; }
	const FBox Bounds = Root->Bounds.GetBox().ShiftBy(FVector(World->OriginLocation));
	return AcGroundWindow::MaySee(FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max)));
}

void UAcWinterRoofSnow::Tick(float WinterWeight, double NowSeconds, const FVector& Viewer,
	const FInteriorExclusion& Interior, TConstArrayView<FVector> OtherViewers, bool bWorldHidden)
{
	const bool bWinter = WinterWeight > 0.0f;
	const float SkyFill = GetSnowSkyFill();
	// At Low view distance (r.ViewDistanceScale = 0.4), mesh slabs on a coarser grid while
	// keeping the same placement range so visible roofs stay snow-capped.
	const bool bPrevLowDetail = bLowDetail;
	bLowDetail = AcVegetationWind::EngineDistanceScale() < 0.5f;
	const bool bDetailChanged = bLowDetail != bPrevLowDetail;
	const int32 TriangleBudget = ActiveRoofTriangleBudget(bLowDetail);
	const bool bScene = AcGroundWindow::IsScene();
	bUnseen = bScene || bWorldHidden;
	const float FadeStep = bUnseen ? 1.0f : static_cast<float>(FMath::Clamp(NowSeconds - LastTickSeconds, 0.0, 0.1) / FadeSeconds);
	LastTickSeconds = NowSeconds;
	// Outside Winter there is nothing to do for the thousands around, until one registers.
	if (!bWinter && !bDetailChanged && RestingKey == NextKey)
	{
		bPending = false;
		return;
	}
	MeasureViews(Viewer, OtherViewers);
	FinishBuilds();
	const FResidents Residents = FindResidents();
	bool bWaiting = false;
	bool bAtRest = !bWinter;
	bHoldsSlabs = false;
	const bool bMildCVar = CVarMildRoofSnowBreakup.GetValueOnGameThread() != 0;
	// Material caps carry the distant view. Retain a wider ring so riding back and forth
	// near the limit does not keep rebuilding the same roofs.
	double Nearest = MAX_dbl;
	uint32 Key = 0;
	for (auto It = Placements.CreateIterator(); It; ++It)
	{
		FPlacement& Placement = It.Value();
		if (bDetailChanged)
		{
			Placement.MaxRetryTriangles = MAX_int32;
		}
		const AActor* Actor = Placement.Actor.Get();
		const double Distance = Placement.DistanceSquared;
		if (Actor && NowSeconds >= Placement.ReadyAt)
		{
			Placement.SetRoofLighting(bWinter, SkyFill);
		}
		// A replacement that loads after its placement settled hides the model the slab was cut from (#9290).
		bool bRedressed = false;
		if ((Placement.HasSlab() || Placement.State == EState::Bare) && NowSeconds >= Placement.NextDressCheckAt &&
			Distance <= FMath::Square(Placement.RangeCm))
		{
			Placement.NextDressCheckAt = NowSeconds + 1.0;
			bRedressed = Placement.IsRedressed();
		}
		const bool bMildChanged = Placement.Affinity > 0.0f && Placement.Affinity < 0.60f &&
			Placement.bBuiltMildCVar != bMildCVar;
		if (Placement.State == EState::Bare && (bRedressed || bMildChanged))
		{
			// The cover its finish wore in place of a slab, if any. Reading it again decides afresh.
			const UMeshComponent* Placed = Cast<UMeshComponent>(Actor->GetRootComponent());
			if (UAcWorldStreamer* Streamer = GetTypedOuter<UAcWorldStreamer>(); Streamer && Placed)
			{
				Streamer->SetStaticSurfaceSnowRestingFloor(*Placed, 0.0f);
			}
			Placement.State = EState::Settling;
		}
		else if (Placement.HasSlab() &&
			(bRedressed || Distance > FMath::Square(Placement.RangeCm + 2000.0f) ||
				Placement.bBuiltLowDetail != bLowDetail || bMildChanged))
		{
			DropSlab(It.Key(), Placement);
		}
		else if (Placement.State == EState::Leaving && Placement.Fade <= FadeStep)
		{
			DropSlab(It.Key(), Placement);
			Placement.MaxRetryTriangles = FMath::Max(0, TriangleBudget - Placement.Triangles);
		}
		else if (Placement.HasSlab())
		{
			Placement.Fade = FMath::Clamp(Placement.Fade + (Placement.State == EState::Leaving ? -FadeStep : FadeStep), 0.0f, 1.0f);
			bool bHideForInterior = false;
			if (Interior.bActive && Actor)
			{
				bHideForInterior = Actor->GetActorLocation().Equals(Interior.BuildingOrigin, 15.0);
				if (!bHideForInterior)
				{
					if (const UStaticMeshComponent* Cover = Placement.Slab.Get())
					{
						const FBox SlabBox = Cover->Bounds.GetBox();
						for (const FInteriorRoom& Room : Interior.Rooms)
						{
							if (IntersectsInteriorRoom(SlabBox, Room))
							{
								bHideForInterior = true;
								break;
							}
						}
					}
				}
			}
			if (Placement.State == EState::Built) { UpdateDetail(Placement, TriangleBudget); }
			Placement.SetInteriorHidden(bHideForInterior);
			Placement.SetCoverWeight(SeasonCover(WinterWeight) * RoofCoverWeight(Distance, Placement.RangeCm) * Placement.Fade);
		}
		if (!Actor)
		{
			It.RemoveCurrent();
			continue;
		}
		bHoldsSlabs |= Placement.HasSlab();
		bAtRest &= Placement.State == EState::Settling && !Placement.bWinterLighting;
		if (!bWinter || Placement.State != EState::Settling || Actor->IsHidden() ||
			Distance > FMath::Square(Placement.RangeCm) || !IsInSceneView(*Actor)) { continue; }
		// What gives way to it (MakeRoom) holds nothing back.
		const FViewUse Taken = GetUseBefore(Placement, Residents);
		if (Taken.Triangles > Placement.MaxRetryTriangles || Taken.Slabs >= MaxSlabs ||
			Taken.Triangles >= TriangleBudget) { continue; }
		bWaiting = true;
		if (NowSeconds < Placement.ReadyAt || Distance >= Nearest) { continue; }
		Key = It.Key();
		Nearest = Distance;
	}
	const int32 MaxInFlight = bScene ? RoofSnowSceneMaxInFlight : RoofSnowMaxInFlight;
	if (Key && InFlight < MaxInFlight && ResolveMaterial())
	{
		Start(Key, Placements.FindChecked(Key));
	}
	bPending = InFlight > 0 || (bWaiting && Material);
	RestingKey = bAtRest && InFlight == 0 ? NextKey : 0;
}

static void ConfigureRoofSnowProfile(const USceneComponent& Root, AcWinterRoofSnowMesh::FSettings& Settings)
{
	Settings.bSweptEaves = Root.ComponentHasTag(TEXT("ShoTowerBound")) ||
		Root.ComponentHasTag(TEXT("ShoGatewayBound"));
	// Local to the authored shells. Leave the deck, doors and lantern string clear.
	if (Root.ComponentHasTag(TEXT("AcSource_0x01000C17")))
	{
		static const AcWinterRoofSnowMesh::FDripSite Tavern[] = {
			{{515, 581, 360}}, {{515, 740, 360}}, {{515, 987, 360}}, {{515, 1040, 360}},
			{{635, 515, 360}, 0.6f}, {{-822, 515, 360}}, {{-1015, 515, 360}},
			{{-515, 635, 360}}, {{-515, 941, 360}}};
		Settings.DripSites = Tavern;
	}
	else if (Root.ComponentHasTag(TEXT("ShoTowerBound")))
	{
		static const AcWinterRoofSnowMesh::FDripSite Tower[] = {
			{{-317, 1215, 790}}, {{-86, 1215, 790}}, {{135, 1215, 790}}, {{315, 1215, 790}},
			{{461, 1135, 790}}, {{697, 900, 790}}, {{-615, 985, 790}}, {{-1215, 185, 790}},
			{{1215, -240, 790}}, {{-305, -1215, 790}}, {{198, -1215, 790}}};
		Settings.DripSites = Tower;
	}
	if (Root.ComponentHasTag(TEXT("StretchedHideBound")))
	{
		// The taut, oiled wings shed snow above about 35 degrees. The
		// flatter centre catches a low drift, inset from the lashings.
		Settings.bStretchedHide = true;
		Settings.BareSlope = 0.82f;
		Settings.FullSlope = 0.987f;
		Settings.ThicknessCm = 10.0f;
		Settings.MaxBuildupCm = 3.0f;
		Settings.MeshStep = FMath::Min(Settings.MeshStep, 2);
	}
	if (Root.ComponentHasTag(TEXT("RecessedGardenBed")))
	{
		Settings.FitRecessedBed();
	}
	if (Root.ComponentHasTag(TEXT("BronzeMonumentAttached")))
	{
		// Smooth bronze sheds snow much sooner than shingles. The flared skirt
		// is 53-58 degrees. Keep just a dusting on the near-level ledges.
		Settings.BareSlope = 0.87f;
		Settings.FullSlope = 0.97f;
		Settings.ThicknessCm = 6.0f;
		Settings.MaxBuildupCm = 2.0f;
	}
}

// Take terrain samples on the game thread. The mesher can then recognise a
// landing at grade without touching the world or a rebasing actor on the worker.
static void CaptureDeckApproaches(const UAcWorldStreamer& Streamer, const UStaticMeshComponent& Root,
	AcWinterRoofSnowMesh::FSettings& Settings)
{
	const UStaticMesh* Shell = Root.GetStaticMesh();
	if (!Shell) { return; }
	const FBox Bounds = Shell->GetBoundingBox();
	const FVector Span = Bounds.GetSize();
	if (FMath::Min(Span.X, Span.Y) < 100.0 || FMath::Max(Span.X, Span.Y) < 160.0) { return; }
	FTransform Absolute = Root.GetComponentTransform();
	Absolute.AddToTranslation(FVector(Root.GetWorld()->OriginLocation));
	for (int32 Y = 0; Y <= 4; ++Y)
	{
		for (int32 X = 0; X <= 4; ++X)
		{
			const FVector Local = Bounds.Min + FVector(Span.X * X / 4.0, Span.Y * Y / 4.0, 0.0);
			FVector Point = Absolute.TransformPosition(Local);
			float Ground = 0.0f;
			if (Streamer.GetTerrainHeightAtAcCm(Point.X, -Point.Y, Ground))
			{
				Point.Z = Ground;
				Settings.Approaches.Emplace(Absolute.InverseTransformPosition(Point));
			}
		}
	}
	const float Strength = AcWorldStreamerTurf::TrafficWear();
	if (Streamer.GetTownWear() && Strength > 0.0f)
	{
		Settings.TownWear = [Absolute, Strength, Wear = Streamer.GetTownWear()](const FVector3f& Vertex)
		{
			const FVector Point = Absolute.TransformPosition(FVector(Vertex));
			constexpr double Block = FAcTownWearArtifact::Side * FAcTownWearArtifact::TexelCm;
			const int32 X = FMath::FloorToInt32(Point.X / Block);
			const int32 Y = FMath::FloorToInt32(-Point.Y / Block);
			if (X < 0 || Y < 0 || X > 255 || Y > 255) { return 0.0f; }
			return Strength * Wear->Sample((X << 8) | Y, Point.X - Block * X, -Point.Y - Block * Y);
		};
	}
}

// A balcony's posts and rails can be placements of their own (#8156). Hand the mesher every thin, railing-height
// placement over the host's footprint; it keeps those standing on a top.
static void CaptureStandingBorders(const AActor& Host, const FTransform& Transform, AcWinterRoofSnowMesh::FSettings& Settings)
{
	const USceneComponent* Root = Host.GetRootComponent();
	UWorld* World = Host.GetWorld();
	if (!Root || !World) { return; }
	const FBox HostBox = Root->Bounds.GetBox();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Other = *It;
		if (Other == &Host || Other->GetClass() != AActor::StaticClass() || Other->IsHidden()) { continue; }
		const UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Other->GetRootComponent());
		const UStaticMesh* Mesh = Piece ? Piece->GetStaticMesh() : nullptr;
		if (!Mesh) { continue; }
		const FBox PieceBox = Piece->Bounds.GetBox();
		if (!HostBox.IsInsideXY(PieceBox.GetCenter()) || PieceBox.Min.Z < HostBox.Min.Z || PieceBox.Min.Z > HostBox.Max.Z)
		{
			continue;
		}
		const FBox Local = Mesh->GetBoundingBox();
		const FTransform ToHost = Piece->GetComponentTransform().GetRelativeTransform(Transform);
		const FVector Extent = Local.GetExtent();
		const FVector Center = ToHost.TransformPosition(Local.GetCenter());
		FVector2f AlongX(FVector2D(ToHost.TransformVector(FVector(Extent.X, 0.0, 0.0))));
		FVector2f AlongY(FVector2D(ToHost.TransformVector(FVector(0.0, Extent.Y, 0.0))));
		if (AlongX.SizeSquared() < AlongY.SizeSquared()) { Swap(AlongX, AlongY); }
		const FBox Upright = Local.TransformBy(ToHost);
		// Posts, rail cards and balusters: thin, and no taller than a railing.
		if (AlongX.IsNearlyZero() || AlongY.Size() > 20.0f || Upright.GetSize().Z > 160.0) { continue; }
		AcWinterRoofSnowMesh::FBorder& Border = Settings.Borders.AddDefaulted_GetRef();
		Border.Center = FVector2f(Center.X, Center.Y);
		Border.Axis = AlongX.GetSafeNormal();
		Border.HalfExtent = FVector2f(AlongX.Size(), AlongY.Size());
		Border.BottomZ = static_cast<float>(Upright.Min.Z);
		Border.TopZ = static_cast<float>(Upright.Max.Z);
	}
}

// Whether a finish draws the settled snow it is given: an authored one does only when it says so (#9199).
static bool ShowsSettledSnow(const UMaterialInterface& Finish)
{
	float Value = 0.0f;
	return !Finish.GetScalarParameterValue(TEXT("AuthoredExterior"), Value) ||
		(Finish.GetScalarParameterValue(TEXT("SurfaceSnowShown"), Value) && Value > 0.0f);
}

// Whether the component draws the placement's own snow. A finish outside the placement's binding follows the
// player's snow, so it is bare on snowy ground and needs the slab. The binding is asked, not the finish's
// history mode, which stays on the player's snow until the placement's first sample arrives.
static bool WearsPlacementSnow(const UAcWorldStreamer& Streamer, const UMeshComponent& Placed,
	const UStaticMeshComponent& Component)
{
	for (const UMaterialInterface* Finish : Component.GetMaterials())
	{
		if (Finish && ShowsSettledSnow(*Finish) && Streamer.FollowsPlacementSnow(Placed, *Finish)) { return true; }
	}
	return false;
}

// Whether every finish that could hold a slab is an authored one drawing the placement's own snow. Such a part
// rests under the season's cover in its own shape, which a slab cut from the model it replaced would not fit (#9199).
static bool CoversItself(const UAcWorldStreamer& Streamer, const UMeshComponent& Placed,
	const UStaticMeshComponent& Component)
{
	bool bCovers = false;
	for (const UMaterialInterface* Finish : Component.GetMaterials())
	{
		if (!Finish || !UAcWinterRoofSnow::HoldsSlab(*Finish)) { continue; }
		float Shown = 0.0f;
		if (!Finish->GetScalarParameterValue(TEXT("SurfaceSnowShown"), Shown) || Shown <= 0.0f ||
			!Streamer.FollowsPlacementSnow(Placed, *Finish)) { return false; }
		bCovers = true;
	}
	return bCovers;
}

void UAcWinterRoofSnow::Start(uint32 Key, FPlacement& Placement)
{
	const double BeginCapture = FPlatformTime::Seconds();
	const AActor& Actor = *Placement.Actor.Get();
	const FTransform Transform = Actor.GetActorTransform();
	TInlineComponentArray<UStaticMeshComponent*> Components(&Actor);
	TArray<FRoofPart> Parts;
	int32 InputTriangles = 0;
	bool bMissing = false;
	bool bMissingCoversItself = true;
	bool bFinishWearsSnow = false;
	UAcWorldStreamer* Streamer = GetTypedOuter<UAcWorldStreamer>();
	const UMeshComponent* Placed = Cast<UMeshComponent>(Actor.GetRootComponent());
	Placement.CapturedComponents.Reset();
	Placement.bUsedShellFallback = false;
	const bool bMildCVar = CVarMildRoofSnowBreakup.GetValueOnGameThread() != 0;
	Placement.bBuiltMildCVar = bMildCVar;
	AcWinterSnow::FCapProfile ProxyProfile;
	const bool bInMildBand = Placement.Affinity > 0.0f && Placement.Affinity < 0.60f;
	const bool bHasCappedRoof = bMildCVar && bInMildBand && FindPrimaryRoofCapParams(Actor, ProxyProfile);
	const bool bMildBreakup = bHasCappedRoof;
	Placement.bBuiltMildBreakup = bMildBreakup;
	const bool bStoneSheds = Placement.bBuilding && !Placement.bBridge && Placement.DockDistanceM < 0.0f;
	const UStaticMeshComponent* Original = Cast<UStaticMeshComponent>(Actor.GetRootComponent());
	Placement.bDrewOriginal = Original && IsRoofSnowDrawnMesh(*Original);
	bool bCapturedDetail = false;
	for (const UStaticMeshComponent* Component : Components)
	{
		if (Component && IsRoofSnowDrawnMesh(*Component))
		{
			bFinishWearsSnow |= Streamer && Placed && WearsPlacementSnow(*Streamer, *Placed, *Component);
			if (CaptureRoofPart(*Component, Transform, false, bStoneSheds, Parts, InputTriangles))
			{
				Placement.CapturedComponents.Add(Component);
				bCapturedDetail |= Component != Original;
			}
			else
			{
				bMissing = true;
				bMissingCoversItself &= Streamer && Placed && CoversItself(*Streamer, *Placed, *Component);
			}
		}
	}
	// Authored kits can lose their CPU buffers during cook. Use the underlying DAT shell
	// (including slots hidden by the replacement) when its generated geometry is available.
	if (bMissing && bMissingCoversItself)
	{
		Streamer->SetStaticSurfaceSnowRestingFloor(*Placed, Placement.Affinity);
	}
	else if (bMissing)
	{
		Placement.bUsedShellFallback = true;
		// When sculpted roof parts (e.g. SM_Thatch_east/west) were already captured, recess the flat
		// DAT proxy shell slightly below them so sculpted straw hollows win over the flat proxy (#9688).
		FTransform ProxyPlacement = Transform;
		if (bCapturedDetail && bMildBreakup)
		{
			ProxyPlacement.AddToTranslation(FVector(0.0, 0.0, 3.0));
		}
		AddRoofShellOrDiscard(Cast<UStaticMeshComponent>(Actor.GetRootComponent()), ProxyPlacement, bStoneSheds, Parts,
			InputTriangles, ProxyProfile);
	}
	if (Parts.IsEmpty())
	{
		// No geometry to build a slab from: an authored replacement cooked without CPU buffers that covers itself,
		// or one over a shell that draws nothing else. Its material snow carries the season instead (#8931).
		if (Placed && Streamer && bMissing)
		{
			Streamer->SetStaticSurfaceSnowRestingFloor(*Placed, Placement.Affinity);
		}
		Placement.State = EState::Bare;
		return;
	}
	AcWinterRoofSnowMesh::FSettings Settings;
	// The shell-only path has broad, simple faces. Spend the close grid on detailed
	// shingle courses and thatch (coarser at Low view distance). The mesher tightens either grid to fit narrow tops.
	Settings.MeshStep = InputTriangles < 2500 ? 10 : (bLowDetail ? 8 : 4);
	Placement.bBuiltLowDetail = bLowDetail;
	if (const USceneComponent* Root = Actor.GetRootComponent())
	{
		ConfigureRoofSnowProfile(*Root, Settings);
		// The bed's soil is close to grade but never a traversed landing.
		if (const UStaticMeshComponent* Shell = Cast<UStaticMeshComponent>(Root);
			Shell && Streamer && !Root->ComponentHasTag(TEXT("RecessedGardenBed")))
		{
			CaptureDeckApproaches(*Streamer, *Shell, Settings);
		}
	}
	CaptureStandingBorders(Actor, Transform, Settings);
	Settings.bFinishWearsSnow = bFinishWearsSnow;
	Settings.bBuilding = Placement.bBuilding;
	Settings.bShellOnly = Placement.bUsedShellFallback && !bCapturedDetail;
	Settings.Affinity = Placement.Affinity;
	Settings.bMildBreakup = bMildBreakup;
	Settings.PlacementToWorld = Transform;
	if (const UWorld* World = Actor.GetWorld())
	{
		Settings.PlacementToWorld.AddToTranslation(FVector(World->OriginLocation));
	}
	Settings.DockDistanceM = Placement.DockDistanceM;
	Settings.bBridge = Placement.bBridge;
	Settings.SetWorldWind(Transform, RoofSnowWindFromWorld);
	Settings.Seed = Placement.Seed;
	Placement.State = EState::Building;
	++InFlight;
	TWeakObjectPtr<UAcWinterRoofSnow> WeakThis(this);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("Winter roof capture %s: %d triangles proxy=%d %.3f ms"),
		*Actor.GetName(), InputTriangles, bMissing, (FPlatformTime::Seconds() - BeginCapture) * 1000.0);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Settings, InputTriangles, Parts = MoveTemp(Parts)]()
	{
		const double Begin = FPlatformTime::Seconds();
		TArray<AcWinterRoofSnowMesh::FTriangle> Triangles;
		Triangles.Reserve(InputTriangles);
		ExpandRoofParts(Parts, Triangles);
		TSharedRef<FAcWinterRoofSnowResult> Result = MakeShared<FAcWinterRoofSnowResult>();

		FProcMeshSection Section;
		FMeshDescription Description;
		if (AcWinterRoofSnowMesh::Build(Triangles, Settings, Section, &Result->Stats) &&
			Result->Stats.Triangles <= 120000 &&
			AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section, 1), Description))
		{
			FProcMeshSection FarSection;
			FMeshDescription FarDescription;
			AcWinterRoofSnowMesh::FSettings FarSettings = Settings;
			FarSettings.Coarseness = 2;
			AcWinterRoofSnowMesh::FStats FarStats;
			if (Result->Stats.Triangles >= MinCoarsenedTriangles &&
				AcWinterRoofSnowMesh::Build(Triangles, FarSettings, FarSection, &FarStats) &&
				FarStats.Triangles < Result->Stats.Triangles &&
				AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&FarSection, 1), FarDescription))
			{
				const FMeshDescription* Descriptions[] = {&Description, &FarDescription};
				Result->RenderData = AcHoltburgDetailMesh::BuildRenderData(MakeArrayView(Descriptions), 1);
				Result->FarTriangles = FarStats.Triangles;
			}
			else
			{
				Result->RenderData = AcHoltburgDetailMesh::BuildRenderData(Description, 1);
			}
			Result->Ridge = AcSpindrift::FindRidge(Section);
		}
		Result->Milliseconds = (FPlatformTime::Seconds() - Begin) * 1000.0;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Result]()
		{
			UAcWinterRoofSnow* This = WeakThis.Get();
			if (This && FAcAheadAllowance::IsOn()) { This->Finished.Emplace(Key, Result); }
			else if (This) { This->Finish(Key, *Result); }
		});
	});
}

void UAcWinterRoofSnow::FinishBuilds()
{
	int32 Done = 0;
	while (Done < Finished.Num() && !FAcAheadAllowance::IsSpent())
	{
		const TPair<uint32, TSharedPtr<FAcWinterRoofSnowResult>> Build = Finished[Done++];
		Finish(Build.Key, *Build.Value);
	}
	Finished.RemoveAt(0, Done);
}

void UAcWinterRoofSnow::Finish(uint32 Key, FAcWinterRoofSnowResult& Result)
{
	--InFlight;
	FPlacement* Placement = Placements.Find(Key);
	AActor* Actor = Placement ? Placement->Actor.Get() : nullptr;
	// The worker can also end after the world closed: its actors stand until the next garbage collection (#10197).
	if (!Actor || AcWorldTeardown::IsWorldTearingDown(Actor->GetWorld()))
	{
		Placements.Remove(Key);
		return;
	}
	if (Placement->bBuiltLowDetail != bLowDetail ||
		(Placement->Affinity > 0.0f && Placement->Affinity < 0.60f &&
			Placement->bBuiltMildCVar != (CVarMildRoofSnowBreakup.GetValueOnGameThread() != 0)))
	{
		// Quality or mild-breakup mode changed while the worker ran; retry at the active setting.
		Placement->State = EState::Settling;
		Placement->MaxRetryTriangles = MAX_int32;
		return;
	}
	const int32 TriangleBudget = ActiveRoofTriangleBudget(bLowDetail);
	const bool bFar = Result.FarTriangles > 0 && Placement->DistanceSquared > FMath::Square(FineWithinCm);
	const int32 Triangles = bFar ? Result.FarTriangles : Result.Stats.Triangles;
	if (Result.RenderData.IsValid() && !MakeRoom(*Placement, Triangles, TriangleBudget))
	{
		// Concurrent builds can overshoot the budget; defer until resident triangles drop enough to fit.
		Placement->State = EState::Settling;
		Placement->MaxRetryTriangles = FMath::Max(0, TriangleBudget - Triangles);
		return;
	}
	const double BeginAttach = FPlatformTime::Seconds();
	UStaticMesh* Mesh = Result.RenderData.IsValid() && Material
		? AcHoltburgDetailMesh::Create(this, MoveTemp(Result.RenderData), {Material.Get()}, false) : nullptr;
	USceneComponent* Root = Actor->GetRootComponent();
	if (!Mesh || !Root)
	{
		Placement->State = EState::Bare;
		return;
	}
	UStaticMeshComponent* Slab = NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
	Slab->SetupAttachment(Root);
	Slab->SetMobility(Root->Mobility);
	Slab->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Slab->SetGenerateOverlapEvents(false);
	// The host roof underneath already casts the shadow; rasterising masked slab triangles adds VSM cost.
	Slab->SetCastShadow(false);
	Slab->bVisibleInRayTracing = false;
	Slab->bWorldPositionOffsetWritesVelocity = false;
	Slab->SetCanEverAffectNavigation(false);
	Slab->bAffectDistanceFieldLighting = false;
	Slab->bAffectDynamicIndirectLighting = false;
	Slab->ComponentTags.Add(SlabTag);
	// Slot zero is its snow weight. A lamp's glow written there took the cap off a lamp gone dark at dawn.
	AcOwnPrimitiveData::Mark(*Slab);
	AcUtil::OptOutOfCameraCollision(*Slab);
	Slab->SetStaticMesh(Mesh);
	// Forced levels count from one. By distance and not by size on screen, so that the budget knows what is drawn.
	Slab->SetForcedLodModel(bFar ? 2 : 1);
	// A worker may finish after the player moved away. The next tick uses
	// the current distance before the first visible frame.
	Slab->SetVisibility(false);
	Slab->RegisterComponent();
	Placement->Slab = Slab;
	if (Result.Ridge) { PowderSites.Add(Key, *Result.Ridge); }
	Placement->State = EState::Built;
	Placement->Fade = bUnseen ? 1.0f : 0.0f;
	Placement->MaxRetryTriangles = MAX_int32;
	Placement->Triangles = Triangles;
	Placement->FullTriangles = Result.Stats.Triangles;
	Placement->FarTriangles = Result.FarTriangles;
	ResidentTriangles += Placement->Triangles;
	++ResidentSlabs;
	UE_LOG(LogAcWorldStream, Verbose, TEXT("Winter roof attach %s at %.1f m: %d triangles %.1f ms worker %.3f ms attach, %d slabs %d triangles resident"),
		*Actor->GetName(), FMath::Sqrt(Placement->DistanceSquared) / 100.0, Placement->Triangles, Result.Milliseconds, (FPlatformTime::Seconds() - BeginAttach) * 1000.0,
		ResidentSlabs, ResidentTriangles);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterMonumentSnowTest, "Mattekar.Seasons.WinterRoofSnow.Monument",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterMonumentSnowTest::RunTest(const FString&)
{
	// A 53 degree skirt beneath a flat ledge, in centimetres.
	const TArray<AcWinterRoofSnowMesh::FTriangle> Faces = {
		{{-200, 0, 0}, {200, 0, 0}, {200, 150, 200}},
		{{-200, 0, 0}, {200, 150, 200}, {-200, 150, 200}},
		{{-200, 150, 680}, {200, 150, 680}, {200, 450, 680}},
		{{-200, 150, 680}, {200, 450, 680}, {-200, 450, 680}}};
	UStaticMeshComponent* Root = NewObject<UStaticMeshComponent>();
	for (const bool bMonument : {false, true})
	{
		if (bMonument) { Root->ComponentTags.Add(TEXT("BronzeMonumentAttached")); }
		AcWinterRoofSnowMesh::FSettings Settings;
		ConfigureRoofSnowProfile(*Root, Settings);
		FProcMeshSection Section;
		if (!TestTrue(TEXT("flat top retains snow"), AcWinterRoofSnowMesh::Build(Faces, Settings, Section))) { return false; }
		TestEqual(TEXT("only shingles hold this pitch"), Section.SectionLocalBox.Min.Z < 250.0, !bMonument);
		TestEqual(TEXT("only the monument has a thin ledge cap"), Section.SectionLocalBox.Max.Z < 690.0, bMonument);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRoofSnowRangeTest, "Mattekar.Seasons.WinterRoofSnow.Range",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRoofSnowRangeTest::RunTest(const FString&)
{
	for (const float Range : {4000.0f, 6500.0f, 13000.0f})
	{
		TestEqual(TEXT("retained outside range"), RoofCoverWeight(FMath::Square(Range + 500.0f), Range), 0.0f);
		TestEqual(TEXT("no jump at attach"), RoofCoverWeight(FMath::Square(Range), Range), 0.0f);
		TestEqual(TEXT("halfway"), RoofCoverWeight(FMath::Square(Range * 0.9f), Range), 0.5f);
		TestEqual(TEXT("fully covered nearby"), RoofCoverWeight(FMath::Square(Range * 0.7f), Range), 1.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofMissingShellTest,
	"Mattekar.Seasons.WinterRoofSnow.MissingShell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofMissingShellTest::RunTest(const FString&)
{
	// One readable part, a missing sibling and a shell without cooked CPU buffers.
	TArray<FRoofPart> Parts;
	Parts.AddDefaulted();
	int32 Triangles = 1;
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>();
	Shell->SetStaticMesh(NewObject<UStaticMesh>());
	AddRoofShellOrDiscard(Shell, FTransform::Identity, false, Parts, Triangles);
	TestTrue(TEXT("a failed shell capture leaves no partial slab to replace material snow"), Parts.IsEmpty());
	TestEqual(TEXT("no triangles queued"), Triangles, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFinishSnowTest, "Mattekar.Seasons.WinterRoofSnow.FinishSnow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterFinishSnowTest::RunTest(const FString&)
{
	UMaterialInterface* Authored = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_lantern_fuel.M_lantern_fuel"));
	UMaterialInterface* Original = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_AcSurfaceOpaque.M_AcSurfaceOpaque"));
	if (!TestNotNull(TEXT("an original's finish"), Original) ||
		!TestNotNull(TEXT("a finish composed without settled snow"), Authored)) { return false; }
	TestTrue(TEXT("an original's finish shows its snow"), ShowsSettledSnow(*Original));
	UMaterialInstanceDynamic* Worn = UMaterialInstanceDynamic::Create(Authored, GetTransientPackage());
	TestFalse(TEXT("an authored finish that shows no snow"), ShowsSettledSnow(*Worn));
	Worn->SetScalarParameterValue(TEXT("SurfaceSnowShown"), 1.0f);
	TestTrue(TEXT("an authored finish that says it shows snow"), ShowsSettledSnow(*Worn));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFinishCoverTest, "Mattekar.Seasons.WinterRoofSnow.FinishCover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9199: a prop whose own finish draws its snow takes no slab cut from the model it replaced, and keeps
// snow between storms.
bool FAcWinterFinishCoverTest::RunTest(const FString&)
{
	UMaterialInterface* Finish = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_baked_closed_barrel.M_baked_closed_barrel"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("a prop's finish"), Finish) || !TestNotNull(TEXT("cube mesh"), Cube) ||
		!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	for (const bool bShows : {false, true})
	{
		UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
		UAcWinterRoofSnow* RoofSnow = NewObject<UAcWinterRoofSnow>(Streamer);
		AActor* Actor = World->SpawnActor<AActor>();
		UMaterialInstanceDynamic* Worn = UMaterialInstanceDynamic::Create(Finish, GetTransientPackage());
		Worn->SetScalarParameterValue(TEXT("SurfaceSnowShown"), bShows ? 1.0f : 0.0f);
		// A mesh without CPU access, like most authored props.
		UStaticMesh* Mesh = DuplicateObject(Cube, GetTransientPackage());
		Mesh->bAllowCPUAccess = false;
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Part);
		Part->SetStaticMesh(Mesh);
		Part->SetMaterial(0, Worn);
		Part->RegisterComponent();
		FAcStaticSnowBinding Binding;
		Binding.Component = Part;
		Binding.MaterialInstances.Add(Worn);
		Streamer->AddStaticSnowBinding(0x3333, 5, MoveTemp(Binding));

		UAcWinterRoofSnow::FPlacement& Placement = RoofSnow->Placements.Add(1);
		Placement.Actor = Actor;
		Placement.Affinity = 0.7f;
		RoofSnow->Start(1, Placement);
		TestEqual(TEXT("only a finish that draws no snow needs the original's shape"), Placement.bUsedShellFallback, !bShows);
		if (!bShows) { continue; }
		TestEqual(TEXT("no slab is built"), Placement.State, UAcWinterRoofSnow::EState::Bare);
		uint64 Revision = 0;
		bool bFull = false;
		TArray<FAcStaticSnowPlacementSample> Upserts;
		TArray<uint64> Removed;
		Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed);
		TestTrue(TEXT("the finish rests under the winter's cover"),
			Upserts.Num() == 1 && Upserts[0].WinterRestingFloor == 0.7f);

		// A replacement drawn in its place starts without that cover.
		Part->SetHiddenInGame(true);
		UStaticMeshComponent* Late = NewObject<UStaticMeshComponent>(Actor);
		Late->SetupAttachment(Part);
		Late->SetStaticMesh(Cube);
		Late->RegisterComponent();
		RoofSnow->InFlight = 2; // too busy to start a slab
		RoofSnow->Tick(1.0f, 10.0, Actor->GetActorLocation());
		Streamer->GetStaticSurfaceSnowPlacementChanges(Revision, bFull, Upserts, Removed);
		TestTrue(TEXT("the old cover does not stay under its replacement"),
			Upserts.Num() == 1 && Upserts[0].WinterRestingFloor == 0.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofShedsSnowTest,
	"Mattekar.Seasons.WinterRoofSnow.ShedsSnow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The smithy's front sign, tagged as the building picture tags it, over a smaller untagged copy that stands in for
// the original card behind it. A third copy beside them is the rest of the roof.
bool FAcWinterRoofShedsSnowTest::RunTest(const FString&)
{
	UStaticMesh* Sign = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/SmithySigns/smithy-front-sign/StaticMeshes/smithy-front-sign.smithy-front-sign"));
	if (!TestNotNull(TEXT("the smithy sign loads"), Sign)) { return false; }
	TArray<FRoofPart> Parts;
	int32 InputTriangles = 0;
	auto Hang = [&](const FVector& Location, double Scale, bool bShedsSnow)
	{
		UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>();
		Piece->SetStaticMesh(Sign);
		Piece->SetRelativeTransform(FTransform(FQuat::Identity, Location, FVector(Scale)));
		Piece->UpdateComponentToWorld();
		if (bShedsSnow) { Piece->ComponentTags.Add(UAcWinterRoofSnow::ShedsSnowTag); }
		TestTrue(TEXT("the piece can be read"),
			CaptureRoofPart(*Piece, FTransform::Identity, false, false, Parts, InputTriangles));
	};
	auto HasSnow = [&Parts](bool bNeighbour)
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Triangles;
		ExpandRoofParts(Parts, Triangles);
		AcWinterRoofSnowMesh::FSettings Settings;
		Settings.Variation = 0.0f;
		FProcMeshSection Section;
		return AcWinterRoofSnowMesh::Build(Triangles, Settings, Section) &&
			Section.ProcVertexBuffer.ContainsByPredicate([bNeighbour](const FProcMeshVertex& Vertex)
			{
				return (Vertex.Position.Y > 0.0) == bNeighbour;
			});
	};
	Hang(FVector(0.0, 300.0, 0.0), 1.0, false);
	Hang(FVector(8.5, -300.0, -5.2), 0.8, false);
	TestTrue(TEXT("the bare card holds snow"), HasSnow(false));
	Hang(FVector(0.0, -300.0, 0.0), 1.0, true);
	TestFalse(TEXT("no snow lies on the sign or on the card behind it"), HasSnow(false));
	TestTrue(TEXT("the roof beside it keeps its snow"), HasSnow(true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofRedressedTest, "Mattekar.Seasons.WinterRoofSnow.Redressed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9290: a replacement can finish loading after the slab was cut from the model it hides.
bool FAcWinterRoofRedressedTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("cube mesh"), Cube) || !TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	auto AddPart = [&]()
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
		if (USceneComponent* Root = Actor->GetRootComponent()) { Part->SetupAttachment(Root); }
		else { Actor->SetRootComponent(Part); }
		Part->SetStaticMesh(Cube);
		Part->RegisterComponent();
		return Part;
	};
	UStaticMeshComponent* Original = AddPart();
	UStaticMeshComponent* Trim = AddPart();
	UStaticMeshComponent* Slab = AddPart();
	Slab->ComponentTags.Add(UAcWinterRoofSnow::SlabTag);

	UAcWinterRoofSnow* RoofSnow = NewObject<UAcWinterRoofSnow>();
	RoofSnow->ResidentSlabs = 1;
	UAcWinterRoofSnow::FPlacement& Placement = RoofSnow->Placements.Add(1);
	Placement.Actor = Actor;
	Placement.Slab = Slab;
	Placement.RangeCm = 6500.0f;
	Placement.State = UAcWinterRoofSnow::EState::Built;
	Placement.CapturedComponents = {Original, Trim};
	Placement.bDrewOriginal = true;
	// Too busy to start another slab, so the state shows what the check decided.
	RoofSnow->InFlight = 2;

	RoofSnow->Tick(1.0f, 10.0, FVector::ZeroVector);
	TestEqual(TEXT("an unchanged placement keeps its slab"), Placement.State, UAcWinterRoofSnow::EState::Built);
	Trim->SetHiddenInGame(true);
	AddPart();
	RoofSnow->Tick(1.0f, 12.0, FVector::ZeroVector);
	TestEqual(TEXT("parts that come and go around the original keep the slab"), Placement.State, UAcWinterRoofSnow::EState::Built);
	Original->SetHiddenInGame(true);
	RoofSnow->Tick(1.0f, 14.0, FVector::ZeroVector);
	TestEqual(TEXT("a replacement that arrives late gets its own slab"), Placement.State, UAcWinterRoofSnow::EState::Settling);
	TestFalse(TEXT("the slab cut from the original is gone"), Placement.Slab.IsValid());
	TestEqual(TEXT("and no longer counted"), RoofSnow->ResidentSlabs, 0);

	// An original that could not be read was never captured.
	Placement.State = UAcWinterRoofSnow::EState::Bare;
	RoofSnow->Tick(1.0f, 16.0, FVector::ZeroVector);
	TestEqual(TEXT("a bare original's replacement is read too"), Placement.State, UAcWinterRoofSnow::EState::Settling);

	Placement.State = UAcWinterRoofSnow::EState::Bare;
	Placement.bDrewOriginal = false;
	RoofSnow->Tick(1.0f, 18.0, FVector::ZeroVector);
	TestEqual(TEXT("a replacement that stays is read once"), Placement.State, UAcWinterRoofSnow::EState::Bare);
	Original->SetHiddenInGame(false);
	RoofSnow->Tick(1.0f, 20.0, FVector::ZeroVector);
	TestEqual(TEXT("an original that comes back is read again"), Placement.State, UAcWinterRoofSnow::EState::Settling);

	// Replaced while its slab was fading to make room for a nearer one.
	Placement.State = UAcWinterRoofSnow::EState::Leaving;
	Placement.CapturedComponents = {Original};
	Placement.bDrewOriginal = true;
	Original->SetHiddenInGame(true);
	RoofSnow->Tick(1.0f, 22.0, FVector::ZeroVector);
	TestEqual(TEXT("a slab on its way out does not lie on the replacement"), Placement.State, UAcWinterRoofSnow::EState::Settling);
	TestEqual(TEXT("and is not taken off the totals twice"), RoofSnow->ResidentSlabs, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofInteriorAndFallbackTest,
	"Mattekar.Seasons.WinterRoofSnow.InteriorAndFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofInteriorAndFallbackTest::RunTest(const FString&)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("cube mesh"), Cube) || !TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	auto MakeBuilding = [&](const FVector& Location, UStaticMeshComponent*& OutSlab, UStaticMeshComponent*& OutAuthoredRoof) -> AActor*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Root = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Root);
		Actor->AddInstanceComponent(Root);
		Actor->SetActorLocation(Location);
		Root->SetStaticMesh(Cube);
		Root->SetVisibility(false);
		Root->RegisterComponent();

		OutAuthoredRoof = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(OutAuthoredRoof);
		OutAuthoredRoof->SetupAttachment(Root);
		OutAuthoredRoof->SetStaticMesh(Cube);
		// An authored roof about as high as the fallback shell slab, so it stands through it in places (#8227, #9590).
		OutAuthoredRoof->SetRelativeScale3D(FVector(4.0, 4.0, 1.0));
		OutAuthoredRoof->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 0.85f);
		OutAuthoredRoof->RegisterComponent();

		OutSlab = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(OutSlab);
		OutSlab->SetupAttachment(Root);
		OutSlab->SetStaticMesh(Cube);
		OutSlab->SetRelativeScale3D(FVector(3.0, 3.0, 1.0));
		OutSlab->ComponentTags.Add(UAcWinterRoofSnow::SlabTag);
		OutSlab->SetVisibility(false);
		OutSlab->RegisterComponent();
		return Actor;
	};

	UStaticMeshComponent* OccupiedSlab = nullptr;
	UStaticMeshComponent* OccupiedRoof = nullptr;
	AActor* OccupiedActor = MakeBuilding(FVector(1000.0, 0.0, 0.0), OccupiedSlab, OccupiedRoof);

	UStaticMeshComponent* NeighborSlab = nullptr;
	UStaticMeshComponent* NeighborRoof = nullptr;
	AActor* NeighborActor = MakeBuilding(FVector(3000.0, 0.0, 0.0), NeighborSlab, NeighborRoof);

	UAcWinterRoofSnow* RoofSnow = NewObject<UAcWinterRoofSnow>();
	UAcWinterRoofSnow::FPlacement& Occupied = RoofSnow->Placements.Add(1);
	Occupied.Actor = OccupiedActor;
	Occupied.Slab = OccupiedSlab;
	Occupied.RangeCm = 6500.0f;
	Occupied.State = UAcWinterRoofSnow::EState::Built;
	Occupied.bUsedShellFallback = true; // OccupiedRoof was not captured
	// The shell still draws the slots its replacement leaves, and was read.
	UStaticMeshComponent* OccupiedShell = CastChecked<UStaticMeshComponent>(OccupiedActor->GetRootComponent());
	OccupiedShell->SetVisibility(true);
	OccupiedShell->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 0.85f);
	Occupied.CapturedComponents.Add(OccupiedShell);
	Occupied.bDrewOriginal = true;

	UAcWinterRoofSnow::FPlacement& Neighbor = RoofSnow->Placements.Add(2);
	Neighbor.Actor = NeighborActor;
	Neighbor.Slab = NeighborSlab;
	Neighbor.RangeCm = 6500.0f;
	Neighbor.State = UAcWinterRoofSnow::EState::Built;
	Neighbor.CapturedComponents.Add(NeighborRoof);

	// Outdoors within FullCm: both slabs draw; captured roof suppresses its material cap,
	// while the uncaptured authored roof keeps its material cap (#8227, #9590).
	RoofSnow->Tick(1.0f, 10.0, FVector(1200.0, 0.0, 0.0));
	TestTrue(TEXT("occupied slab draws outdoors"), OccupiedSlab->IsVisible());
	TestTrue(TEXT("neighbour slab draws outdoors"), NeighborSlab->IsVisible());
	TestEqual(TEXT("uncaptured authored roof keeps its winter cap"),
		OccupiedRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterAffinity], 0.85f);
	TestEqual(TEXT("the shell keeps the value its roof copies"),
		OccupiedShell->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterAffinity], 0.85f);
	TestEqual(TEXT("captured roof suppresses its material cap at full slab weight"),
		NeighborRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterAffinity], 0.0f);
	TestEqual(TEXT("but keeps it for the pitches too steep for the slab (#9645)"),
		NeighborRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterSteepAffinity], 0.85f);

	// Camera enters a 45-deg rotated occupied building: its slab hides, while a neighbouring slab
	// sitting in the empty corner of the rotated room's world AABB (outside the room OBB) stays visible (#8228).
	UStaticMeshComponent* CornerSlab = nullptr;
	UStaticMeshComponent* CornerRoof = nullptr;
	AActor* CornerActor = MakeBuilding(FVector(800.0, 200.0, 0.0), CornerSlab, CornerRoof);
	CornerSlab->SetRelativeScale3D(FVector(1.0, 1.0, 1.0));
	CornerSlab->UpdateBounds();
	UAcWinterRoofSnow::FPlacement& Corner = RoofSnow->Placements.Add(3);
	Corner.Actor = CornerActor;
	Corner.Slab = CornerSlab;
	Corner.RangeCm = 6500.0f;
	Corner.State = UAcWinterRoofSnow::EState::Built;
	Corner.CapturedComponents.Add(CornerRoof);

	// Standalone roof slab overlapping the rotated room OBB (different origin) must still hide.
	UStaticMeshComponent* OverlapSlab = nullptr;
	UStaticMeshComponent* OverlapRoof = nullptr;
	AActor* OverlapActor = MakeBuilding(FVector(1150.0, 150.0, 0.0), OverlapSlab, OverlapRoof);
	OverlapSlab->SetRelativeScale3D(FVector(1.0, 1.0, 1.0));
	OverlapSlab->UpdateBounds();
	UAcWinterRoofSnow::FPlacement& Overlap = RoofSnow->Placements.Add(4);
	Overlap.Actor = OverlapActor;
	Overlap.Slab = OverlapSlab;
	Overlap.RangeCm = 6500.0f;
	Overlap.State = UAcWinterRoofSnow::EState::Built;
	Overlap.CapturedComponents.Add(OverlapRoof);

	UAcWinterRoofSnow::FInteriorExclusion Interior;
	Interior.bActive = true;
	Interior.BuildingOrigin = FVector(1000.0, 0.0, 0.0);
	Interior.Rooms.Add(UAcWinterRoofSnow::FInteriorRoom::FromLocalBox(
		FTransform(FRotator(0.0, 45.0, 0.0), FVector(1000.0, 0.0, 0.0), FVector(7.0, 1.6, 3.0)),
		FBox(FVector(-50.0, -50.0, -50.0), FVector(50.0, 50.0, 50.0))));
	RoofSnow->Tick(1.0f, 11.0, FVector(1000.0, 0.0, 0.0), Interior);
	TestFalse(TEXT("occupied building slab hides when camera is indoors"), OccupiedSlab->IsVisible());
	TestFalse(TEXT("standalone slab overlapping rotated room OBB hides"), OverlapSlab->IsVisible());
	TestTrue(TEXT("neighbouring building slab stays visible through windows"), NeighborSlab->IsVisible());
	TestTrue(TEXT("slab in rotated room AABB nook outside its OBB stays visible"), CornerSlab->IsVisible());

	// Leaving the building restores visibility immediately without losing CoverWeight.
	RoofSnow->Tick(1.0f, 12.0, FVector(1200.0, 0.0, 0.0));
	TestTrue(TEXT("occupied building slab reappears outdoors"), OccupiedSlab->IsVisible());

	NeighborRoof->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, 0.85f);
	RoofSnow->Tick(1.0f, 13.0, FVector(1200.0, 0.0, 0.0));
	TestEqual(TEXT("paint copied back under a full slab goes again"),
		NeighborRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterAffinity], 0.0f);
	RoofSnow->Tick(1.0f, 14.0, FVector(8800.0, 0.0, 0.0));
	TestEqual(TEXT("and comes back as the slab fades"),
		NeighborRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterAffinity], 0.85f);
	TestEqual(TEXT("for the whole roof"),
		NeighborRoof->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::WinterSteepAffinity], 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofFinishAllowanceTest, "Mattekar.Seasons.WinterRoofSnow.FinishAllowance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofFinishAllowanceTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT { FAcAheadAllowance::StartFrame(false); };
	UAcWinterRoofSnow* RoofSnow = NewObject<UAcWinterRoofSnow>();
	RoofSnow->InFlight = 2;
	RoofSnow->Finished.Emplace(1u, MakeShared<FAcWinterRoofSnowResult>());
	RoofSnow->Finished.Emplace(2u, MakeShared<FAcWinterRoofSnowResult>());
	FAcAheadAllowance::StartFrame(true, 0.0);
	RoofSnow->Tick(1.0f, 10.0, FVector::ZeroVector);
	TestEqual(TEXT("a spent frame attaches none"), RoofSnow->InFlight, 2);
	TestFalse(TEXT("and they are still to come"), RoofSnow->IsSettled());
	FAcAheadAllowance::StartFrame(false);
	RoofSnow->Tick(1.0f, 11.0, FVector::ZeroVector);
	TestTrue(TEXT("with no limit all are done"), RoofSnow->InFlight == 0 && RoofSnow->Finished.IsEmpty() && RoofSnow->IsSettled());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofOnLampTest, "Mattekar.Seasons.WinterRoofSnow.OnLamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWinterRoofOnLampTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Lamp = World->SpawnActor<AActor>();
	UStaticMeshComponent* Housing = NewObject<UStaticMeshComponent>(Lamp);
	Lamp->SetRootComponent(Housing);
	Housing->SetRelativeScale3D(FVector(0.3)); // As small as a lamp: larger meshes never take its glow.
	Housing->RegisterComponent();
	const TArray<AcWinterRoofSnowMesh::FTriangle> Roof = {{{-200, -200, 300}, {200, -200, 300}, {200, 200, 300}}, {{-200, -200, 300}, {200, 200, 300}, {-200, 200, 300}}};
	FProcMeshSection Section;
	FMeshDescription Description;
	FAcWinterRoofSnowResult Built;
	TestTrue(TEXT("its roof holds snow"), AcWinterRoofSnowMesh::Build(Roof, AcWinterRoofSnowMesh::FSettings(), Section, &Built.Stats) &&
		AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section, 1), Description));
	Built.RenderData = AcHoltburgDetailMesh::BuildRenderData(Description, 1);
	UAcWinterRoofSnow* RoofSnow = NewObject<UAcWinterRoofSnow>();
	RoofSnow->Material = UMaterial::GetDefaultMaterial(MD_Surface);
	UAcWinterRoofSnow::FPlacement& Placement = RoofSnow->Placements.Add(1);
	Placement.Actor = Lamp;
	RoofSnow->Finish(1, Built);
	const UStaticMeshComponent* Slab = Placement.Slab.Get();
	if (!TestTrue(TEXT("the lamp has its cap, small enough to glow"), Slab && Slab->Bounds.SphereRadius < 150.0f)) { return false; }
	Placement.SetCoverWeight(1.0f);
	UAcSetupLightService* Lights = NewObject<UAcSetupLightService>();
	Lights->ApplyFixtureHousingTreatment(Lamp, true);
	TestTrue(TEXT("the lit housing glows"), Housing->GetCustomPrimitiveData().Data.IsValidIndex(AcPrimitiveDataSlots::FixtureGlow) && Housing->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::FixtureGlow] > 0.0f);
	TestEqual(TEXT("and leaves the cap as it was"), Slab->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::RoofSnowWeight], 1.0f);
	Lights->ApplyFixtureHousingTreatment(Lamp, false);
	TestTrue(TEXT("dark, only its glow is gone"), Housing->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::FixtureGlow] == 0.0f && Slab->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::RoofSnowWeight] == 1.0f);

	// A second build ends while the world closes (#10197).
	Built.RenderData = AcHoltburgDetailMesh::BuildRenderData(Description, 1);
	World->BeginTearingDown();
	const int32 Parts = Lamp->GetComponents().Num();
	RoofSnow->Finish(1, Built);
	TestTrue(TEXT("a closing world takes no slab"), Lamp->GetComponents().Num() == Parts && RoofSnow->Placements.IsEmpty());
	return true;
}
#endif
