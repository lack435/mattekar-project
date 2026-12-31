#include "AcVegetationWindDomain.h"
#include "AcAssetLibrary.h"
#include "AcBiomeDressingCustomData.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInstancedLod.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonAssets.h"
#include "AcSeasonCollisionGuard.h"
#include "AcSeasonDomain.h"
#include "AcVegetationWind.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcWindWake.h"
#include "Util/AcSeasonVegetation.h"

static bool FindCameraLocation(const UWorld* World, FVector& OutLocation)
{
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Controller || !Controller->PlayerCameraManager)
	{
		return false;
	}
	OutLocation = Controller->PlayerCameraManager->GetCameraLocation();
	return true;
}

void UAcVegetationWindDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Season = Owner.GetDomain<UAcSeasonDomain>();
}

// Card and bough gates span [0, 1). The ease reaches exactly 1, the only
// weight where every eligible crown has shed its last spray in the material.
static bool ShouldUseBareTree(float WinterWeight)
{
	return WinterWeight >= 1.0f;
}

void UAcVegetationWindDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	FVector Camera{FVector::ZeroVector};
	if (!Ctx.bInWorld || !FindCameraLocation(Ctx.World, Camera))
	{
		return;
	}
	// The wind fade in MF_AcBiomeMotion measures from the main camera in every pass, as the
	// engine's own disable distance does; shadow passes cannot see it otherwise.
	// The spell wakes the plants feel this frame (#4951; the spell wake domain writes them before this ticks).
	AcWindWake::FState Wakes;
	if (Assets && Assets->BiomeMotionMPC)
	{
		if (UMaterialParameterCollectionInstance* Instance =
			Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
		{
			Instance->SetVectorParameterValue(TEXT("WindView"),
				FLinearColor(Camera.X, Camera.Y, Camera.Z, 1.0f));
			AcWindWake::Read(*Instance, Wakes);
		}
	}
	const float GroundCoverRadius = AcVegetationWind::GroundCoverRadiusCm();
	const float TreeRadius = AcVegetationWind::TreeRadiusCm();
	// A still camera re-checks one slice a tick: a component's bounds still grow after it is tracked
	// (staging adds its instances afterwards), so every component is revisited within the slice count.
	const float EngineScale = AcVegetationWind::EngineDistanceScale();
	const float WinterWeight = Season ? Season->GetWinterWeight() : 0.0f;
	const bool bFullPass = FVector::DistSquared(Camera, LastPassCamera) >= FMath::Square(100.0) ||
		GroundCoverRadius != LastPassGroundCoverRadius || TreeRadius != LastPassTreeRadius ||
		EngineScale != LastPassEngineScale;
	const bool bCameraPass = bFullPass && GroundCoverRadius == LastPassGroundCoverRadius &&
		TreeRadius == LastPassTreeRadius && EngineScale == LastPassEngineScale;
	if (bFullPass)
	{
		PassPathCm += FVector::Dist(Camera, LastPassCamera);
		LastPassCamera = Camera;
		LastPassEngineScale = EngineScale;
		LastPassGroundCoverRadius = GroundCoverRadius;
		LastPassTreeRadius = TreeRadius;
	}
	// A passing spell's wake must show wherever the camera stands, so while one reaches a component its radius is
	// raised to take in the wake's stretch (AcVegetationWind::WakeRadiusCm), and dropped back the tick after. Not
	// where wind is off by choice (a zero radius) or already unlimited (the -1 baseline).
	const bool bWakes = !Wakes.Slots.IsEmpty() && GroundCoverRadius > 0.0f;
	constexpr uint32 Slices = AcVegetationWind::ShadowRefreshSlices;
	const uint32 Tick = SliceTick++;
	const uint32 Slice = Tick % Slices;
	// The effective season changes before the first leaf falls on ease-in. Follow the material
	// weight instead. Refresh cached casters -- crowns and seasonal ground cover such as the winter
	// fern's opacity mask -- one slice a tick in sweeps while it eases and for one sweep after it
	// settles (#8049, FSeasonShadowRefresh), since the MPC alone does not invalidate virtual shadow pages.
	// Winter and Spring ease through zero. Opposite signs make a direct snap
	// from one to the other visible even when both are at full strength.
	const float SeasonPhase = Season ? Season->GetWinterWeight() - Season->GetSpringWeight() : 0.0f;
	const bool bSettledWinter = ShouldUseBareTree(SeasonPhase);
	const bool bRefreshShadows = ShadowRefresh.Advance(SeasonPhase);
	if (bSettledWinter && (!bLastPassSettledWinter || bFullPass))
	{
		bGroundCoverBakePending = true;
	}
	else if (!bSettledWinter)
	{
		bGroundCoverBakePending = false;
	}
	bLastPassSettledWinter = bSettledWinter;
	const bool bNeedGroundCoverRestore = !bSettledWinter && !BakedGroundCoverPoses.IsEmpty();
	// Only near shadow-casting ground cover invalidates VSM pages during Winter; cap per-tick
	// instance transform updates so entering or leaving Winter never hitches the game thread.
	constexpr int32 GroundCoverBakeBudgetPerTick = 2048;
	constexpr double GroundCoverBakeMarginCm = 2000.0;
	int32 GroundCoverBudget = GroundCoverBakeBudgetPerTick;
	bool bGroundCoverBudgetExhausted = false;
	const bool bSeasonRests = SeasonPhase == LastSeasonPhase && WinterWeight == LastWinterWeight;
	SeasonRestTicks = bSeasonRests ? FMath::Min(SeasonRestTicks + 1, Slices) : 0;
	LastSeasonPhase = SeasonPhase;
	LastWinterWeight = WinterWeight;
	if (Ctx.World->OriginLocation != RestOrigin)
	{
		RestOrigin = Ctx.World->OriginLocation;
		for (TPair<TWeakObjectPtr<UStaticMeshComponent>, FTracked>& Pair : Tracked) { Pair.Value.bBoundsRest = false; }
	}
	// Returns false for a component that is gone.
	const auto Visit = [&](const TWeakObjectPtr<UStaticMeshComponent>& Key, FTracked& Entry)
	{
		const bool bInSlice = Entry.Slice == Slice;
		// Spread bare-tree swaps over the existing shadow sweep. A snap out of Winter
		// (including Original View) restores all remaining bare trees immediately.
		const bool bRestoreTree = Entry.bBare && SeasonPhase <= 0.0f;
		const bool bWantGroundCoverRestore = bNeedGroundCoverRestore && Entry.bBakedGroundCover;
		const bool bWantGroundCoverBake = bSettledWinter && Entry.bGroundCoverWinterBake &&
			!Entry.bBakedGroundCover && (bGroundCoverBakePending || bInSlice);
		const bool bCheckGroundCover = GroundCoverBudget > 0 && (bWantGroundCoverRestore || bWantGroundCoverBake);
		if (GroundCoverBudget <= 0 && bWantGroundCoverBake)
		{
			bGroundCoverBudgetExhausted = true;
		}
		const bool bPoseDue = IsWinterPoseDue(Entry, WinterWeight, Tick);
		const bool bPassDue = bFullPass && (!bCameraPass || PassPathCm >= Entry.DuePathCm);
		const bool bInPass = bPassDue || bInSlice || bRestoreTree || bPoseDue;
		if (!bInPass && !bCheckGroundCover)
		{
			const bool bWakeMayReach = bWakes && Entry.bVisibleMotion &&
				(!Entry.bBoundsRest || AcVegetationWind::IsNearWakes(Entry.RestBounds, Wakes));
			if (!bWakeMayReach && (WakeRaised.IsEmpty() || !WakeRaised.Contains(Key)))
			{
				return true;
			}
		}
		UStaticMeshComponent* Mesh = Key.Get();
		if (!Mesh)
		{
			WakeRaised.Remove(Key);
			BakedGroundCoverPoses.Remove(Key);
			return false;
		}
		if (!Mesh->IsRegistered() || Mesh->GetWorld() != Ctx.World)
		{
			return true;
		}
		NoteBounds(Entry, Mesh->Bounds.GetBox(), bInSlice);
		if (bPoseDue)
		{
			Entry.bWinterPose = WinterWeight > 0.0f;
		}
		if ((bInSlice || bRestoreTree) && !Entry.LeafyTree.IsNone())
		{
			UpdateTree(*Mesh, Entry, bSettledWinter, false);
		}
		bool bGroundCoverChanged = false;
		if (bCheckGroundCover)
		{
			bool bDeferred = false;
			if (bWantGroundCoverRestore)
			{
				bGroundCoverChanged = UpdateGroundCover(*Mesh, Entry, false,
					GroundCoverBudget, GroundCoverBakeBudgetPerTick, bDeferred);
			}
			else if (bWantGroundCoverBake && Mesh->CastShadow && Mesh->bCastDynamicShadow)
			{
				const float SwayRadiusCm = Entry.RegionalCutoffCm > 0
					? static_cast<float>(Entry.RegionalCutoffCm) * EngineScale
					: (Entry.bVisibleMotion && GroundCoverRadius > 0.0f ? GroundCoverRadius : 0.0f);
				if (SwayRadiusCm > 0.0f)
				{
					const double DistanceSq = Mesh->Bounds.GetBox().ComputeSquaredDistanceToPoint(Camera);
					if (DistanceSq <= FMath::Square(static_cast<double>(SwayRadiusCm) + GroundCoverBakeMarginCm))
					{
						bGroundCoverChanged = UpdateGroundCover(*Mesh, Entry, true,
							GroundCoverBudget, GroundCoverBakeBudgetPerTick, bDeferred);
					}
				}
			}
			if (bDeferred)
			{
				bGroundCoverBudgetExhausted = true;
			}
		}
		if (bRefreshShadows && bInSlice &&
			Mesh->CastShadow && Mesh->bCastDynamicShadow)
		{
			Mesh->MarkRenderStateDirty();
		}
		const float WakeRadius = bWakes && Entry.bVisibleMotion
			? AcVegetationWind::WakeRadiusCm(Mesh->Bounds.GetBox(), Camera, Wakes) : 0.0f;
		const bool bWasRaised = WakeRaised.Contains(Key);
		if (WakeRadius > 0.0f)
		{
			WakeRaised.Add(Key);
		}
		else if (bWasRaised)
		{
			WakeRaised.Remove(Key);
		}
		else if (!bInPass && !bGroundCoverChanged)
		{
			return true;
		}
		Entry.DuePathCm = PassPathCm - FVector::Dist(Camera, LastPassCamera) + Apply(*Mesh, Entry, Camera, FMath::Max(GroundCoverRadius, WakeRadius),
			TreeRadius > 0.0f ? FMath::Max(TreeRadius, WakeRadius) : TreeRadius);
		return true;
	};
	if (bFullPass || bWakes || !WakeRaised.IsEmpty() || bGroundCoverBakePending || bNeedGroundCoverRestore ||
		SeasonRestTicks < Slices)
	{
		for (auto It = Tracked.CreateIterator(); It; ++It)
		{
			if (!Visit(It.Key(), It.Value())) { It.RemoveCurrent(); }
		}
	}
	else
	{
		TArray<TWeakObjectPtr<UStaticMeshComponent>>& Keys = TrackedBySlice[Slice];
		for (int32 Index = Keys.Num() - 1; Index >= 0; --Index)
		{
			const TWeakObjectPtr<UStaticMeshComponent> Key = Keys[Index];
			FTracked* Entry = Tracked.Find(Key);
			if (Entry && Entry->Slice == Slice && Visit(Key, *Entry)) { continue; }
			if (Entry && Entry->Slice == Slice) { Tracked.Remove(Key); }
			Keys.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		}
	}
	if (bGroundCoverBakePending && !bGroundCoverBudgetExhausted)
	{
		bGroundCoverBakePending = false;
	}
}

void UAcVegetationWindDomain::OnBridgeLost()
{
	Tracked.Reset();
	for (TArray<TWeakObjectPtr<UStaticMeshComponent>>& Keys : TrackedBySlice) { Keys.Reset(); }
	BakedGroundCoverPoses.Reset();
	LeafyTrees.Reset();
	WakeRaised.Reset();
	LastPassTreeRadius = -1.0f;
	bLastPassSettledWinter = false;
	bGroundCoverBakePending = false;
}

static TAutoConsoleVariable<float> CVarCeilingIdle(
	TEXT("ac.vegetation.CeilingIdleCm"), 0.5f,
	TEXT("Furthest a web hung from a building's ceiling drifts by itself, in cm at mid-span; the weather never ")
	TEXT("changes it. 0 hangs it still. Read as its landblock streams in."));

static int32 FindWinterWindIndex(const UStaticMeshComponent& Mesh)
{
	// Only masters with the separate sway input can keep a Winter pose beyond the wind radius.
	static const FName WinterWindParameter(TEXT("BiomeWinterWindRadiusCm"));
	return Mesh.GetCustomPrimitiveDataIndexForScalarParameter(WinterWindParameter);
}

static int32 FindWinterBakedIndex(const UStaticMeshComponent& Mesh, bool bTree)
{
	static const FName TreeBakedParameter(TEXT("WinterPoseBaked"));
	static const FName BiomeBakedParameter(TEXT("BiomeWinterPoseBaked"));
	return Mesh.GetCustomPrimitiveDataIndexForScalarParameter(bTree ? TreeBakedParameter : BiomeBakedParameter);
}

// Compute the settled Winter (Season = 1) scale multiplier matching AcBiomeP2MaterialGen's
// Settle shader for roles 1..4 (Grass, DormantLeaf, Flower, Herb). Returns false for roles
// that need per-vertex burial (CreepingHerb/Litter) or no Winter response.
static bool ComputeSettledGroundCoverScale(int32 Role, float Cover, float Variation,
	bool& bOutCull, float& OutScaleZ)
{
	const EAcBiomeWinterRole WinterRole = static_cast<EAcBiomeWinterRole>(Role);
	if (WinterRole != EAcBiomeWinterRole::Grass &&
		WinterRole != EAcBiomeWinterRole::DormantLeaf &&
		WinterRole != EAcBiomeWinterRole::Flower &&
		WinterRole != EAcBiomeWinterRole::Herb)
	{
		return false;
	}
	const float Winter = FMath::Clamp(Cover, 0.0f, 1.0f);
	const float Deep = FMath::SmoothStep(1.0f, 1.22f, Cover);
	const float Keep = WinterRole == EAcBiomeWinterRole::Grass ? FMath::Lerp(0.5f, 0.15f, Deep)
		: WinterRole == EAcBiomeWinterRole::DormantLeaf ? 0.9f
		: WinterRole == EAcBiomeWinterRole::Flower ? 0.6f
		: 0.85f;
	const float Share = WinterRole == EAcBiomeWinterRole::Grass ? 0.78f * Deep
		: WinterRole == EAcBiomeWinterRole::Flower ? 0.82f
		: WinterRole == EAcBiomeWinterRole::Herb ? 0.7f
		: 0.0f;
	bOutCull = Variation < Share && Cover > 0.5f;
	OutScaleZ = bOutCull ? 0.0f : FMath::Max(0.001f, 1.0f - (1.0f - Keep) * Winter);
	return true;
}

void UAcVegetationWindDomain::AddWorldArt(UStaticMeshComponent& Mesh, bool bSheltered)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	const AcVegetationWind::EClass Class = Asset
		? AcVegetationWind::ClassifyWorldArt(*Asset) : AcVegetationWind::EClass::None;
	if (Class == AcVegetationWind::EClass::None)
	{
		return;
	}
	// Enclosed dungeon art passes through shelter first. Clear the override when the breeze takes over.
	static const FName IdleParameter(TEXT("ClothIdleCm"));
	const int32 IdleIndex = Class == AcVegetationWind::EClass::GroundCover && AcVegetationWind::IsHangingCloth(Asset->GetPathName())
		? Mesh.GetCustomPrimitiveDataIndexForScalarParameter(IdleParameter) : INDEX_NONE;
	if (IdleIndex != INDEX_NONE)
	{
		// At most seven centimetres at the free hem, fading to zero at the rod.
		Mesh.SetCustomPrimitiveDataFloat(IdleIndex, bSheltered ? 7.0f : 0.0f);
		Mesh.SetWorldPositionOffsetDisableDistance(bSheltered
			? AcVegetationWind::EngineDisableDistance(4000, AcVegetationWind::EngineDistanceScale()) : 0);
	}
	if (bSheltered)
	{
		Mesh.SetEvaluateWorldPositionOffset(IdleIndex != INDEX_NONE);
		// Art found to hang from a ceiling was tracked as open air first; its budget would wake it.
		Tracked.Remove(&Mesh);
		WakeRaised.Remove(&Mesh);
		return;
	}
	// These two crowns lift the wood itself in Winter, even before the reduced mesh streams in.
	// Keep the apple on the same ground-cover wind budget as its fitted blossom.
	const bool bLiftBranches = Asset->GetFName() == TEXT("temperate-wind-broadleaf") ||
		Asset->GetFName() == TEXT("temperate-wind-broadleaf-west") ||
		Asset->GetFName() == TEXT("yaraq-apple-tree");
	const int32 WinterWindIndex = bLiftBranches ? FindWinterWindIndex(Mesh) : INDEX_NONE;
	const int32 WinterBakedIndex = WinterWindIndex != INDEX_NONE ? FindWinterBakedIndex(Mesh, true) : INDEX_NONE;
	FTracked Entry{Class == AcVegetationWind::EClass::Tree, true, WinterWindIndex, WinterBakedIndex};
	if (AcSeasonVegetation::IsLeafyMoundMeshName(Asset->GetFName()))
	{
		static const FName MoundWindParameter(TEXT("MoundWindRadiusCm"));
		Entry.MoundWindIndex = Mesh.GetCustomPrimitiveDataIndexForScalarParameter(MoundWindParameter);
	}
	Track(Mesh, Entry);
}

void UAcVegetationWindDomain::AddCeilingArt(UStaticMeshComponent& Mesh)
{
	AddWorldArt(Mesh, /*bSheltered=*/true);
	static const FName IdleParameter(TEXT("CeilingIdleCm"));
	const int32 IdleIndex = Mesh.GetCustomPrimitiveDataIndexForScalarParameter(IdleParameter);
	const float IdleCm = CVarCeilingIdle.GetValueOnGameThread();
	if (IdleIndex == INDEX_NONE || IdleCm <= 0.0f)
	{
		return;
	}
	// Past this the drift is far under a pixel, so the web costs nothing there.
	constexpr int32 IdleRadiusCm = 4000;
	Mesh.SetCustomPrimitiveDataFloat(IdleIndex, IdleCm);
	Mesh.SetWorldPositionOffsetDisableDistance(IdleRadiusCm);
	Mesh.SetEvaluateWorldPositionOffset(true);
}

void UAcVegetationWindDomain::AddEnclosedWorldArt(UStaticMeshComponent& Mesh)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (!Asset || !AcVegetationWind::IsWindFamily(Asset->GetPathName()))
	{
		return;
	}
	Mesh.ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	Mesh.SetEvaluateWorldPositionOffset(true);
	AddWorldArt(Mesh, false);
}

void UAcVegetationWindDomain::AddGroundCover(UStaticMeshComponent& Mesh, bool bVisibleMotion, bool bWinterBurial)
{
	const int32 WinterWindIndex = bWinterBurial ? FindWinterWindIndex(Mesh) : INDEX_NONE;
	const int32 WinterBakedIndex = WinterWindIndex != INDEX_NONE ? FindWinterBakedIndex(Mesh, false) : INDEX_NONE;
	FTracked Entry{false, bVisibleMotion, WinterWindIndex, WinterBakedIndex};
	Entry.bGroundCoverWinterBake = WinterBakedIndex != INDEX_NONE;
	Track(Mesh, Entry);
}

void UAcVegetationWindDomain::AddRegionalGroundCover(UStaticMeshComponent& Mesh)
{
	const int32 WinterWindIndex = FindWinterWindIndex(Mesh);
	if (WinterWindIndex != INDEX_NONE && Mesh.WorldPositionOffsetDisableDistance > 0)
	{
		// Regional pages keep their fixed wind budget and do not participate in wake expansion.
		const int32 WinterBakedIndex = FindWinterBakedIndex(Mesh, false);
		FTracked Entry{false, false, WinterWindIndex, WinterBakedIndex, Mesh.WorldPositionOffsetDisableDistance};
		Entry.bGroundCoverWinterBake = WinterBakedIndex != INDEX_NONE;
		Track(Mesh, Entry);
	}
}

// Only substitute wood where TREE_WEIGHT_CODE reaches full leaf loss.
// Mixed batches keep per-root leaf masks at every distance.
static bool HasWinterRoots(const UStaticMeshComponent& Mesh, float StaticAffinity)
{
	constexpr float BareCover = AcSeasonVegetation::BareTreeRootCoverThreshold;
	const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Mesh);
	if (!Instances)
	{
		return StaticAffinity >= BareCover;
	}
	constexpr int32 CoverIndex = AcSeasonVegetation::SceneryWinterCoverCustomData;
	const int32 Stride = Instances->NumCustomDataFloats;
	const int32 Count = Instances->GetInstanceCount();
	if (Count == 0 || Stride <= CoverIndex || Instances->PerInstanceSMCustomData.Num() < Count * Stride)
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Instances->PerInstanceSMCustomData[Index * Stride + CoverIndex] < BareCover)
		{
			return false;
		}
	}
	return true;
}

void UAcVegetationWindDomain::BindWinterTree(UStaticMeshComponent& Mesh, float StaticAffinity)
{
	FTracked* Entry = Tracked.Find(&Mesh);
	UStaticMesh* Tree = Mesh.GetStaticMesh();
	if (!Entry || !Tree || !AcSeasonAssets::BareTrees().Contains(Tree->GetFName()) ||
		!HasWinterRoots(Mesh, StaticAffinity))
	{
		return;
	}
	Entry->LeafyTree = Tree->GetFName();
	LeafyTrees.Add(Entry->LeafyTree, Tree);
	UpdateTree(Mesh, *Entry, Season && ShouldUseBareTree(Season->GetWinterWeight()), true);
	if (Entry->bBare)
	{
		FVector Camera{FVector::ZeroVector};
		if (FindCameraLocation(Mesh.GetWorld(), Camera))
		{
			Apply(Mesh, *Entry, Camera, AcVegetationWind::GroundCoverRadiusCm(), AcVegetationWind::TreeRadiusCm());
		}
	}
}

void UAcVegetationWindDomain::UpdateTree(UStaticMeshComponent& Mesh, FTracked& Entry, bool bBare, bool bStaging)
{
	if (Entry.bBare == bBare)
	{
		return;
	}
	UStaticMesh* Target = bBare
		? Cast<UStaticMesh>(AcSeasonAssets::BareTrees().FindChecked(Entry.LeafyTree).ResolveObject())
		: LeafyTrees.FindRef(Entry.LeafyTree).Get();
	if (!Target || !Target->GetRenderData() || Target->IsCompiling() ||
		!AcSeasonCollisionGuard::IsVisibleReplacement(*Target))
	{
		// Still streaming. Stay on the material path and retry on the next slice. A season never swaps a
		// placement onto a mesh that draws nothing (AcSeasonCollisionGuard, #8621).
		return;
	}
	// Registered static components reject mesh changes. Both meshes share
	// slots, so weather bindings, placement data and palette pins stay put.
	const bool bRegistered = Mesh.IsRegistered();
	if (bRegistered)
	{
		Mesh.UnregisterComponent();
	}
	if (Mesh.SetStaticMesh(Target))
	{
		Entry.bBare = bBare;
		if (Entry.WinterBakedIndex != INDEX_NONE)
		{
			Mesh.SetCustomPrimitiveDataFloat(Entry.WinterBakedIndex, bBare ? 1.0f : 0.0f);
		}
	}
	if (bRegistered)
	{
		Mesh.RegisterComponent();
	}
	if (bStaging)
	{
		// The streamer finishes LOD matching and the cluster build itself.
		return;
	}
	if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Mesh))
	{
		AcInstancedLod::MatchComponentSwaps(*Instances);
		AcInstancedLod::BuildTree(*Instances);
	}
}

bool UAcVegetationWindDomain::ConsumeBakedGroundCover(UStaticMeshComponent& Mesh,
	TArray<FQuat>& OutRotations, TArray<FVector>& OutScales)
{
	OutRotations.Reset();
	OutScales.Reset();
	FTracked* Entry = Tracked.Find(&Mesh);
	if (!Entry || !Entry->bBakedGroundCover)
	{
		return false;
	}
	if (TArray<FGroundCoverInstancePose>* Saved = BakedGroundCoverPoses.Find(&Mesh))
	{
		OutRotations.SetNumUninitialized(Saved->Num());
		OutScales.SetNumUninitialized(Saved->Num());
		for (int32 Index = 0; Index < Saved->Num(); ++Index)
		{
			OutRotations[Index] = FQuat((*Saved)[Index].Rotation);
			OutScales[Index] = FVector((*Saved)[Index].Scale);
		}
		BakedGroundCoverPoses.Remove(&Mesh);
	}
	Entry->bBakedGroundCover = false;
	if (Entry->WinterBakedIndex != INDEX_NONE)
	{
		Mesh.SetCustomPrimitiveDataFloat(Entry->WinterBakedIndex, 0.0f);
	}
	FVector Camera{FVector::ZeroVector};
	if (FindCameraLocation(Mesh.GetWorld(), Camera))
	{
		Apply(Mesh, *Entry, Camera, AcVegetationWind::GroundCoverRadiusCm(), AcVegetationWind::TreeRadiusCm());
	}
	return !OutScales.IsEmpty();
}

bool UAcVegetationWindDomain::UpdateGroundCover(UStaticMeshComponent& Mesh, FTracked& Entry, bool bBaked,
	int32& InOutBudget, int32 MaxBudget, bool& bOutDeferred)
{
	bOutDeferred = false;
	if (Entry.bBakedGroundCover == bBaked)
	{
		return false;
	}
	UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Mesh);
	if (!Instances)
	{
		return false;
	}
	const int32 Count = Instances->GetInstanceCount();
	if (!bBaked)
	{
		TArray<FGroundCoverInstancePose>* Saved = BakedGroundCoverPoses.Find(&Mesh);
		if (!Saved || Saved->Num() != Count || Count <= 0)
		{
			BakedGroundCoverPoses.Remove(&Mesh);
			Entry.bBakedGroundCover = false;
			if (Entry.WinterBakedIndex != INDEX_NONE)
			{
				Mesh.SetCustomPrimitiveDataFloat(Entry.WinterBakedIndex, 0.0f);
			}
			return true;
		}
		// Only components within MaxBudget are ever baked, so each restore fits atomically
		// inside one tick once enough budget remains.
		if (Count > InOutBudget)
		{
			bOutDeferred = true;
			return false;
		}
		TArray<FTransform> Restored;
		Restored.SetNumUninitialized(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FTransform Current;
			Instances->GetInstanceTransform(Index, Current, false);
			const FGroundCoverInstancePose& Pose = (*Saved)[Index];
			Restored[Index] = FTransform(FQuat(Pose.Rotation), Current.GetLocation(), FVector(Pose.Scale));
		}
		Instances->BatchUpdateInstancesTransforms(0, Restored, false, false, true);
		Instances->MarkRenderStateDirty();
		InOutBudget -= Count;
		BakedGroundCoverPoses.Remove(&Mesh);
		Entry.bBakedGroundCover = false;
		if (Entry.WinterBakedIndex != INDEX_NONE)
		{
			Mesh.SetCustomPrimitiveDataFloat(Entry.WinterBakedIndex, 0.0f);
		}
		return true;
	}
	// Wait until async block staging finishes adding instances and reveals the actor.
	// Skip any single HISM larger than MaxBudget so it stays on the shader path rather than
	// exceeding the per-tick cap or partially double-settling across ticks.
	if (Count <= 0 || Count > MaxBudget || !Instances->IsVisible())
	{
		return false;
	}
	if (const AActor* Owner = Instances->GetOwner())
	{
		if (Owner->IsHidden())
		{
			return false;
		}
	}
	const TArray<float>& Cpd = Instances->GetCustomPrimitiveData().Data;
	const int32 Role = Cpd.IsValidIndex(AcPrimitiveDataSlots::BiomeWinterRole)
		? FMath::RoundToInt32(Cpd[AcPrimitiveDataSlots::BiomeWinterRole]) : 0;
	bool bProbeCull = false;
	float ProbeScaleZ = 1.0f;
	if (!ComputeSettledGroundCoverScale(Role, 1.0f, 0.5f, bProbeCull, ProbeScaleZ))
	{
		return false;
	}
	if (Count > InOutBudget)
	{
		bOutDeferred = true;
		return false;
	}
	const int32 Stride = Instances->NumCustomDataFloats;
	const bool bHasCover = Stride > WinterCoverCustomData &&
		Instances->PerInstanceSMCustomData.Num() >= Count * Stride;
	const bool bHasVariation = Stride > VariationCustomData &&
		Instances->PerInstanceSMCustomData.Num() >= Count * Stride;
	TArray<FGroundCoverInstancePose> Saved;
	Saved.SetNumUninitialized(Count);
	TArray<FTransform> Updated;
	Updated.SetNumUninitialized(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FTransform Current;
		Instances->GetInstanceTransform(Index, Current, false);
		Saved[Index] = FGroundCoverInstancePose{
			FQuat4f(Current.GetRotation()), FVector3f(Current.GetScale3D())};
		const float Cover = bHasCover
			? Instances->PerInstanceSMCustomData[Index * Stride + WinterCoverCustomData] : 1.0f;
		const float Variation = bHasVariation
			? Instances->PerInstanceSMCustomData[Index * Stride + VariationCustomData] : 0.5f;
		bool bCull = false;
		float ScaleZ = 1.0f;
		ComputeSettledGroundCoverScale(Role, Cover, Variation, bCull, ScaleZ);
		if (bCull)
		{
			Current.SetScale3D(FVector::ZeroVector);
		}
		else
		{
			FVector Scale = Current.GetScale3D();
			Scale.Z *= ScaleZ;
			Current.SetScale3D(Scale);
		}
		Updated[Index] = Current;
	}
	Instances->BatchUpdateInstancesTransforms(0, Updated, false, false, true);
	Instances->MarkRenderStateDirty();
	InOutBudget -= Count;
	BakedGroundCoverPoses.Add(&Mesh, MoveTemp(Saved));
	Entry.bBakedGroundCover = true;
	if (Entry.WinterBakedIndex != INDEX_NONE)
	{
		Mesh.SetCustomPrimitiveDataFloat(Entry.WinterBakedIndex, 1.0f);
	}
	return true;
}

bool UAcVegetationWindDomain::IsWinterPoseDue(const FTracked& Entry, float WinterWeight, uint32 Tick)
{
	// At weight 0 the pose is the plant's own, so leaving it can wait. A season that snaps, or eases in over few
	// ticks, shows the pose before every slice had its turn: the rest take it at once.
	return Entry.bWinterPose != (WinterWeight > 0.0f) && (WinterWeight >= AcVegetationWind::WinterPoseVisibleWeight ||
		Entry.Slice % AcVegetationWind::WinterPoseSlices == Tick % AcVegetationWind::WinterPoseSlices);
}

void UAcVegetationWindDomain::Track(UStaticMeshComponent& Mesh, const FTracked& Entry)
{
	FTracked& Stored = Tracked.Add(&Mesh, Entry);
	Stored.bKeepRigidShadows = Mesh.ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Rigid;
	// A new proxy already draws the current season, so a caster tracked mid-sweep needs no refresh of its own.
	Stored.Slice = NextSlice++ % AcVegetationWind::ShadowRefreshSlices;
	TrackedBySlice[Stored.Slice].Add(&Mesh);
	Stored.bWinterPose = Season && Season->GetWinterWeight() > 0.0f;
	// Resolve now so a newly streamed block never draws one frame of far-away wind.
	FVector Camera{FVector::ZeroVector};
	if (FindCameraLocation(Mesh.GetWorld(), Camera))
	{
		Stored.DuePathCm = PassPathCm - FVector::Dist(Camera, LastPassCamera) +
			Apply(Mesh, Stored, Camera, AcVegetationWind::GroundCoverRadiusCm(), AcVegetationWind::TreeRadiusCm());
	}
}

void UAcVegetationWindDomain::NoteBounds(FTracked& Entry, const FBox& Bounds, bool bInSlice)
{
	const FBox2D Now(FVector2D(Bounds.Min), FVector2D(Bounds.Max));
	if (!Bounds.IsValid || Now != Entry.RestBounds)
	{
		Entry.RestBounds = Now;
		Entry.bBoundsRest = false;
		Entry.bBoundsMovedThisRound = true;
	}
	if (bInSlice)
	{
		Entry.bBoundsRest = !Entry.bBoundsMovedThisRound;
		Entry.bBoundsMovedThisRound = false;
	}
}

double UAcVegetationWindDomain::CameraSlackCm(double DistanceCm, double RadiusCm)
{
	return FMath::Min(FMath::Abs(DistanceCm - RadiusCm), FMath::Abs(DistanceCm - RadiusCm - AcVegetationWind::HysteresisCm));
}

double UAcVegetationWindDomain::Apply(UStaticMeshComponent& Mesh, const FTracked& Entry,
	const FVector& Camera, float GroundCoverRadius, float TreeRadius) const
{
	// Once a bare tree or ground-cover HISM has its settled Winter pose baked into geometry or
	// instance transforms, WPO carries only wind sway and regains the per-instance disable distance
	// so far VSM clipmap levels cache as static while near shadows keep swaying live (#8514).
	const bool bPoseBaked = (Entry.bBare && Entry.WinterBakedIndex != INDEX_NONE) || Entry.bBakedGroundCover;
	const bool bWinterPose = Entry.WinterWindIndex != INDEX_NONE && !bPoseBaked && Entry.bWinterPose;
	const double DistanceCm = FMath::Sqrt(Mesh.Bounds.GetBox().ComputeSquaredDistanceToPoint(Camera));
	const bool bSwaying = Mesh.bEvaluateWorldPositionOffset && Mesh.bWorldPositionOffsetWritesVelocity;
	const auto ApplyStaticPoseState = [&Mesh, &Entry](const AcVegetationWind::FSetting& Setting)
	{
		const bool bStaticPose = Setting.bEvaluate && !Setting.bWritesVelocity;
		const bool bTargetVelocity = !bStaticPose;
		const EShadowCacheInvalidationBehavior TargetInvalidation = (Entry.bKeepRigidShadows || bStaticPose)
			? EShadowCacheInvalidationBehavior::Rigid
			: EShadowCacheInvalidationBehavior::Auto;
		bool bRenderStateDirty = false;
		if (Mesh.bWorldPositionOffsetWritesVelocity != bTargetVelocity)
		{
			Mesh.bWorldPositionOffsetWritesVelocity = bTargetVelocity;
			bRenderStateDirty = true;
		}
		if (Mesh.ShadowCacheInvalidationBehavior != TargetInvalidation)
		{
			Mesh.ShadowCacheInvalidationBehavior = TargetInvalidation;
			bRenderStateDirty = true;
		}
		if (bRenderStateDirty)
		{
			Mesh.MarkRenderStateDirty();
		}
	};
	if (Entry.RegionalCutoffCm > 0)
	{
		const AcVegetationWind::FSetting Regional = AcVegetationWind::ResolveRegional(
			Entry.RegionalCutoffCm, AcVegetationWind::EngineDistanceScale(), bWinterPose, DistanceCm, bSwaying);
		Mesh.SetCustomPrimitiveDataFloat(Entry.WinterWindIndex, Regional.WinterWindRadiusCm);
		Mesh.SetWorldPositionOffsetDisableDistance(Regional.DisableDistanceCm);
		ApplyStaticPoseState(Regional);
		return CameraSlackCm(DistanceCm, Entry.RegionalCutoffCm * AcVegetationWind::EngineDistanceScale());
	}
	const AcVegetationWind::FSetting Setting = AcVegetationWind::Resolve(
		Entry.bTree ? AcVegetationWind::EClass::Tree : AcVegetationWind::EClass::GroundCover,
		Entry.bVisibleMotion, TreeRadius, GroundCoverRadius, DistanceCm, bSwaying, bWinterPose);
	if (Entry.WinterWindIndex != INDEX_NONE)
	{
		Mesh.SetCustomPrimitiveDataFloat(Entry.WinterWindIndex, Setting.WinterWindRadiusCm);
	}
	if (Entry.MoundWindIndex != INDEX_NONE)
	{
		// A VSM clipmap can disable displacement even beside the camera, leaving the
		// unpressed canopy's shadow on the hollow. Keep the CPU distance switch below.
		Mesh.SetCustomPrimitiveDataFloat(Entry.MoundWindIndex, GroundCoverRadius);
		Mesh.SetWorldPositionOffsetDisableDistance(0);
	}
	else
	{
		// Undo the engine view-distance scale so the edge stays at the wind radius (#4968).
		Mesh.SetWorldPositionOffsetDisableDistance(
			AcVegetationWind::EngineDisableDistance(Setting.DisableDistanceCm, AcVegetationWind::EngineDistanceScale()));
	}
	Mesh.SetEvaluateWorldPositionOffset(Setting.bEvaluate);
	ApplyStaticPoseState(Setting);
	// 150 m: a tree's fixed edge when ground cover is unlimited (AcVegetationWind::Resolve).
	return CameraSlackCm(DistanceCm, !Entry.bTree ? GroundCoverRadius : GroundCoverRadius < 0.0f ? 15000.0 : TreeRadius);
}

bool AcVegetationWind::FSeasonShadowRefresh::Advance(float Weight)
{
	const bool bChanged = Weight != LastWeight;
	LastWeight = Weight;
	// Settling (or snapping) at an endpoint always (re)starts a full sweep. Otherwise a sweep starts once the weight
	// stands a step from where the last one began, checked whenever none runs (a weight that moved during a sweep and
	// then holds still gets its catch-up sweep), never cutting a running sweep short.
	const bool bEndpoint = bChanged && (Weight == 0.0f || FMath::Abs(Weight) == 1.0f);
	if (bEndpoint || (SweepTicksLeft == 0 && FMath::Abs(Weight - SweepWeight) >= ShadowRefreshStep))
	{
		SweepWeight = Weight;
		SweepTicksLeft = ShadowRefreshSlices;
	}
	if (SweepTicksLeft > 0)
	{
		--SweepTicksLeft;
		return true;
	}
	return false;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterTreeRootsTest, "Mattekar.Seasons.WinterTreeRoots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterTreeRootsTest::RunTest(const FString&)
{
	TestFalse(TEXT("Late sprays still fall at the former swap point"), ShouldUseBareTree(0.95f));
	TestFalse(TEXT("Partial Winter needs the card mask in either direction"), ShouldUseBareTree(0.9999f));
	TestTrue(TEXT("Settled Winter can use reduced wood"), ShouldUseBareTree(1.0f));

	UStaticMeshComponent* Single = NewObject<UStaticMeshComponent>();
	TestFalse(TEXT("Dry placement stays leafy"), HasWinterRoots(*Single, 0.0f));
	TestFalse(TEXT("Light frost keeps some leaves"), HasWinterRoots(*Single, 0.15f));
	TestTrue(TEXT("Outdoor placement loses leaves"), HasWinterRoots(*Single, 0.16f));

	UInstancedStaticMeshComponent* Trees = NewObject<UInstancedStaticMeshComponent>();
	Trees->SetNumCustomDataFloats(3);
	TestFalse(TEXT("Wait for the scenery batch"), HasWinterRoots(*Trees, 0.0f));
	Trees->AddInstance(FTransform::Identity);
	Trees->AddInstance(FTransform(FVector(500.0, 0.0, 0.0)));
	Trees->SetCustomDataValue(0, AcSeasonVegetation::SceneryWinterCoverCustomData, 0.65f);
	TestFalse(TEXT("Mixed roots need per-instance leaf masks"), HasWinterRoots(*Trees, 0.0f));
	Trees->SetCustomDataValue(1, AcSeasonVegetation::SceneryWinterCoverCustomData, 0.19f);
	TestTrue(TEXT("Both riverbank trees can use reduced wood"), HasWinterRoots(*Trees, 0.0f));

	// Settled ground-cover Winter pose math (#8514).
	bool bCull = false;
	float ScaleZ = 1.0f;
	TestTrue(TEXT("Grass role bakes settle/cull"),
		ComputeSettledGroundCoverScale(static_cast<int32>(EAcBiomeWinterRole::Grass), 1.0f, 0.5f, bCull, ScaleZ));
	TestFalse(TEXT("Grass at cover 1.0 is not culled (Deep = 0)"), bCull);
	TestTrue(TEXT("Grass at cover 1.0 settles to 0.5 height"), FMath::IsNearlyEqual(ScaleZ, 0.5f, 0.001f));

	TestTrue(TEXT("Deep grass with low variation culls"),
		ComputeSettledGroundCoverScale(static_cast<int32>(EAcBiomeWinterRole::Grass), 1.22f, 0.2f, bCull, ScaleZ));
	TestTrue(TEXT("Deep grass variation < 0.78 is culled"), bCull);
	TestEqual(TEXT("Culled scale Z is zero"), ScaleZ, 0.0f);

	TestTrue(TEXT("Deep grass with high variation stays at 0.15 height"),
		ComputeSettledGroundCoverScale(static_cast<int32>(EAcBiomeWinterRole::Grass), 1.22f, 0.9f, bCull, ScaleZ));
	TestFalse(TEXT("High variation grass survives"), bCull);
	TestTrue(TEXT("Surviving deep grass settles to 0.15 height"), FMath::IsNearlyEqual(ScaleZ, 0.15f, 0.001f));

	TestFalse(TEXT("CreepingHerb keeps per-vertex shader burial"),
		ComputeSettledGroundCoverScale(static_cast<int32>(EAcBiomeWinterRole::CreepingHerb), 1.0f, 0.5f, bCull, ScaleZ));
	TestFalse(TEXT("Sedge has no Winter WPO burial"),
		ComputeSettledGroundCoverScale(static_cast<int32>(EAcBiomeWinterRole::Sedge), 1.0f, 0.5f, bCull, ScaleZ));
	return true;
}

// #9328: a component is left alone while the camera has moved less than the slack it had, so within it no setting may change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindRestTest, "Mattekar.Rendering.VegetationWind.CameraSlack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVegetationWindRestTest::RunTest(const FString&)
{
	constexpr float TreeRadius = 15000.0f;
	constexpr float GroundCoverRadius = 8000.0f;
	const auto Same = [](const AcVegetationWind::FSetting& A, const AcVegetationWind::FSetting& B)
	{
		return A.bEvaluate == B.bEvaluate && A.DisableDistanceCm == B.DisableDistanceCm &&
			A.WinterWindRadiusCm == B.WinterWindRadiusCm && A.bWritesVelocity == B.bWritesVelocity;
	};
	int32 Early = 0;
	bool bChangesPastSlack = false;
	for (const AcVegetationWind::EClass Class : {AcVegetationWind::EClass::Tree, AcVegetationWind::EClass::GroundCover})
	{
		const float Radius = Class == AcVegetationWind::EClass::Tree ? TreeRadius : GroundCoverRadius;
		for (const bool bWinterPose : {false, true})
		{
			for (double DistanceCm = 0.0; DistanceCm < 20000.0; DistanceCm += 70.0)
			{
				for (const bool bWasSwaying : {false, true})
				{
					const auto At = [&](double Distance, bool bSwaying)
					{
						return AcVegetationWind::Resolve(Class, true, TreeRadius, GroundCoverRadius, Distance, bSwaying, bWinterPose);
					};
					const AcVegetationWind::FSetting Now = At(DistanceCm, bWasSwaying);
					const bool bSwaying = Now.bEvaluate && Now.bWritesVelocity;
					const double Slack = UAcVegetationWindDomain::CameraSlackCm(DistanceCm, Radius);
					for (const double Sign : {-1.0, 1.0})
					{
						Early += Same(Now, At(DistanceCm + Sign * Slack * 0.999, bSwaying)) ? 0 : 1;
						bChangesPastSlack |= !Same(Now, At(DistanceCm + Sign * (Slack + 1.0), bSwaying));
					}
				}
			}
		}
	}
	TestEqual(TEXT("no setting changes within the slack"), Early, 0);
	TestTrue(TEXT("and it does once the camera is past it"), bChangesPastSlack);
	return true;
}

// A spell's wake skips a plant by its last bounds only once those have held still for a round of slices.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWakeBoundsTest, "Mattekar.Rendering.VegetationWind.WakeBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVegetationWakeBoundsTest::RunTest(const FString&)
{
	UAcVegetationWindDomain::FTracked Plant;
	const FBox Staged(FVector(0.0), FVector(100.0));
	const FBox Grown(FVector(0.0), FVector(4800.0, 4800.0, 100.0));
	UAcVegetationWindDomain::NoteBounds(Plant, Staged, true);
	TestFalse(TEXT("bounds seen once are not trusted"), Plant.bBoundsRest);
	UAcVegetationWindDomain::NoteBounds(Plant, Grown, false);
	UAcVegetationWindDomain::NoteBounds(Plant, Grown, false);
	TestFalse(TEXT("nor are bounds that grew within the round"), Plant.bBoundsRest);
	UAcVegetationWindDomain::NoteBounds(Plant, Grown, true);
	TestFalse(TEXT("not even at that round's end"), Plant.bBoundsRest);
	UAcVegetationWindDomain::NoteBounds(Plant, Grown, true);
	TestTrue(TEXT("bounds unchanged for a whole round are"), Plant.bBoundsRest);
	UAcVegetationWindDomain::NoteBounds(Plant, FBox(EForceInit::ForceInit), true);
	TestFalse(TEXT("a component with no bounds is always read"), Plant.bBoundsRest);
	return true;
}

// #9433: the plants take on and leave their Winter pose over several ticks, but never later than it shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterPoseSpreadTest, "Mattekar.Seasons.WinterPoseSpread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterPoseSpreadTest::RunTest(const FString&)
{
	TArray<UAcVegetationWindDomain::FTracked> Plants;
	Plants.SetNum(AcVegetationWind::ShadowRefreshSlices);
	for (int32 Index = 0; Index < Plants.Num(); ++Index)
	{
		Plants[Index].Slice = Index;
	}
	const auto CountChanged = [&Plants](float WinterWeight, uint32 Tick)
	{
		int32 Changed = 0;
		for (UAcVegetationWindDomain::FTracked& Plant : Plants)
		{
			if (UAcVegetationWindDomain::IsWinterPoseDue(Plant, WinterWeight, Tick))
			{
				Plant.bWinterPose = WinterWeight > 0.0f;
				++Changed;
			}
		}
		return Changed;
	};
	const int32 PerTick = Plants.Num() / AcVegetationWind::WinterPoseSlices;
	for (const float Weight : {0.001f, 0.0f})
	{
		for (uint32 Tick = 0; Tick < AcVegetationWind::WinterPoseSlices; ++Tick)
		{
			TestEqual(TEXT("an equal share changes each tick, easing in or gone"), CountChanged(Weight, Tick), PerTick);
		}
		TestEqual(TEXT("then none is left"), CountChanged(Weight, 0), 0);
	}
	TestEqual(TEXT("one share as the ease starts"), CountChanged(0.001f, 0), PerTick);
	TestEqual(TEXT("and all the rest once the pose would show"),
		CountChanged(AcVegetationWind::WinterPoseVisibleWeight, 1), Plants.Num() - PerTick);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundCoverWinterBakeTest, "Mattekar.Seasons.GroundCoverWinterBake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundCoverWinterBakeTest::RunTest(const FString&)
{
	UAcVegetationWindDomain* Domain = NewObject<UAcVegetationWindDomain>();
	constexpr int32 MaxBudget = 2048;
	const auto MakeGrass = [](int32 Count, float Cover, float Variation)
	{
		UInstancedStaticMeshComponent* Comp = NewObject<UInstancedStaticMeshComponent>();
		Comp->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeWinterRole, static_cast<float>(EAcBiomeWinterRole::Grass));
		Comp->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeWinterPoseBaked, 0.0f);
		Comp->SetNumCustomDataFloats(WinterCoverCustomData + 1);
		const FQuat Yaw(FVector::UpVector, FMath::DegreesToRadians(45.0));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Comp->AddInstance(FTransform(Yaw, FVector(Index * 10.0, 0.0, 0.0), FVector(1.0, 1.0, 2.0)));
			Comp->SetCustomDataValue(Index, VariationCustomData, Variation);
			Comp->SetCustomDataValue(Index, WinterCoverCustomData, Cover);
		}
		return Comp;
	};
	const auto TrackGrass = [Domain](UInstancedStaticMeshComponent* Comp) -> UAcVegetationWindDomain::FTracked&
	{
		UAcVegetationWindDomain::FTracked Entry;
		Entry.bVisibleMotion = true;
		Entry.WinterWindIndex = 1;
		Entry.WinterBakedIndex = AcPrimitiveDataSlots::BiomeWinterPoseBaked;
		Entry.bGroundCoverWinterBake = true;
		return Domain->Tracked.Add(Comp, Entry);
	};

	// 1. Oversized HISM (>MaxBudget) is skipped cleanly (stays on shader path, never double-settled).
	UInstancedStaticMeshComponent* Oversized = MakeGrass(3000, 1.0f, 0.5f);
	UAcVegetationWindDomain::FTracked& OversizedEntry = TrackGrass(Oversized);
	int32 Budget = MaxBudget;
	bool bDeferred = false;
	TestFalse(TEXT("Oversized HISM is skipped instead of exceeding budget or double-settling"),
		Domain->UpdateGroundCover(*Oversized, OversizedEntry, true, Budget, MaxBudget, bDeferred));
	TestFalse(TEXT("Oversized HISM does not stall the pending queue"), bDeferred);
	TestEqual(TEXT("Oversized HISM consumes zero budget"), Budget, MaxBudget);
	TestFalse(TEXT("Oversized HISM stays unbaked"), OversizedEntry.bBakedGroundCover);
	TestEqual(TEXT("Oversized HISM keeps shader settle active"),
		Oversized->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeWinterPoseBaked], 0.0f);

	// 2. Two normal HISMs (1200 + 1200) strictly enforce the 2048 per-tick cap without splitting.
	UInstancedStaticMeshComponent* First = MakeGrass(1200, 1.22f, 0.2f);
	UInstancedStaticMeshComponent* Second = MakeGrass(1200, 1.0f, 0.5f);
	UAcVegetationWindDomain::FTracked& FirstEntry = TrackGrass(First);
	UAcVegetationWindDomain::FTracked& SecondEntry = TrackGrass(Second);
	Budget = MaxBudget;
	bDeferred = false;
	TestTrue(TEXT("First HISM bakes atomically within budget"),
		Domain->UpdateGroundCover(*First, FirstEntry, true, Budget, MaxBudget, bDeferred));
	TestFalse(TEXT("First HISM does not defer"), bDeferred);
	TestEqual(TEXT("Budget drops by exact instance count"), Budget, MaxBudget - 1200);
	TestTrue(TEXT("First HISM is marked baked"), FirstEntry.bBakedGroundCover);
	TestEqual(TEXT("First HISM CPD flips to 1"),
		First->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeWinterPoseBaked], 1.0f);

	bDeferred = false;
	TestFalse(TEXT("Second HISM defers rather than spilling past remaining 848 budget"),
		Domain->UpdateGroundCover(*Second, SecondEntry, true, Budget, MaxBudget, bDeferred));
	TestTrue(TEXT("Second HISM reports deferred"), bDeferred);
	TestEqual(TEXT("Deferred HISM consumes zero budget"), Budget, MaxBudget - 1200);
	TestFalse(TEXT("Deferred HISM keeps bBakedGroundCover false"), SecondEntry.bBakedGroundCover);

	// Next tick with fresh budget completes Second atomically.
	Budget = MaxBudget;
	bDeferred = false;
	TestTrue(TEXT("Second HISM bakes atomically on next tick"),
		Domain->UpdateGroundCover(*Second, SecondEntry, true, Budget, MaxBudget, bDeferred));
	TestEqual(TEXT("Next tick budget drops by 1200"), Budget, MaxBudget - 1200);

	// 3. Spring flower handoff reconciles pre-Winter rotations & scales in memory (no HISM write,
	// no budget bypass), even for deep-snow zero-scale culled instances, and stops delayed restore.
	FTransform CulledSample;
	First->GetInstanceTransform(0, CulledSample, false);
	TestTrue(TEXT("Deep-snow grass instance was culled to zero scale"), CulledSample.GetScale3D().IsNearlyZero());
	TArray<FQuat> SavedRotations;
	TArray<FVector> SavedScales;
	TestTrue(TEXT("ConsumeBakedGroundCover returns saved poses"),
		Domain->ConsumeBakedGroundCover(*First, SavedRotations, SavedScales));
	TestEqual(TEXT("Saved rotations match instance count"), SavedRotations.Num(), 1200);
	TestEqual(TEXT("Saved scales match instance count"), SavedScales.Num(), 1200);
	TestTrue(TEXT("Pre-Winter rotation survived zero-scale culling"),
		SavedRotations[0].Equals(FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0)), 0.01));
	TestTrue(TEXT("Pre-Winter grass scale is 2.0 (not Winter-baked 0.0)"),
		FMath::IsNearlyEqual(SavedScales[0].Z, 2.0, 0.01));
	TestFalse(TEXT("Consumed HISM clears bBakedGroundCover"), FirstEntry.bBakedGroundCover);
	TestEqual(TEXT("Consumed HISM clears CPD WinterPoseBaked"),
		First->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::BiomeWinterPoseBaked], 0.0f);

	// Writing Spring flower transforms is never overwritten by a later restore tick.
	TArray<FTransform> SpringScales;
	SpringScales.Add(FTransform(SavedRotations[0], FVector::ZeroVector, FVector(1.5, 1.5, 1.8)));
	First->BatchUpdateInstancesTransforms(0, SpringScales, false, false, true);
	Budget = MaxBudget;
	bDeferred = false;
	TestFalse(TEXT("Delayed Winter restore is a no-op after handoff"),
		Domain->UpdateGroundCover(*First, FirstEntry, false, Budget, MaxBudget, bDeferred));
	FTransform SpringSample;
	First->GetInstanceTransform(0, SpringSample, false);
	TestTrue(TEXT("Spring flower scale is preserved"),
		FMath::IsNearlyEqual(SpringSample.GetScale3D().Z, 1.8, 0.01));

	// 4. Budgeted restore on Second also honors the hard cap atomically.
	Budget = 500;
	bDeferred = false;
	TestFalse(TEXT("Restore defers when remaining budget is below instance count"),
		Domain->UpdateGroundCover(*Second, SecondEntry, false, Budget, MaxBudget, bDeferred));
	TestTrue(TEXT("Restore reports deferred"), bDeferred);
	Budget = MaxBudget;
	bDeferred = false;
	TestTrue(TEXT("Restore completes atomically with sufficient budget"),
		Domain->UpdateGroundCover(*Second, SecondEntry, false, Budget, MaxBudget, bDeferred));
	TestTrue(TEXT("All saved poses are cleared once done"), Domain->BakedGroundCoverPoses.IsEmpty());
	FTransform RestoredSample;
	Second->GetInstanceTransform(0, RestoredSample, false);
	TestTrue(TEXT("Restored scale matches original 2.0"),
		FMath::IsNearlyEqual(RestoredSample.GetScale3D().Z, 2.0, 0.01));
	return true;
}
#endif
