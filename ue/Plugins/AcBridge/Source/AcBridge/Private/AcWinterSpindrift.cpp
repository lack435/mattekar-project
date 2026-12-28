#include "AcWinterSpindrift.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcPresentationFrame.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonAssets.h"
#include "AcSeasonDomain.h"
#include "AcVegetationWind.h"
#include "AcWinterRoofSnow.h"
#include "AcWinterRoofSnowMesh.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcFrameMath.h"
#include "Util/AcParticleWind.h"
#include "Util/AcSeasonVegetation.h"
#include "Util/AcWindGust.h"
#include "Util/AcWinterCap.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/RandomStream.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"

static TAutoConsoleVariable<int32> CVarSpindrift(
	TEXT("ac.Seasons.Spindrift"), 1, TEXT("Winter powder on gusts. 0 off, 1 on, 2 log burst cost and source."));
static const FName FirTag(TEXT("AcPowderFir"));
static const FName BroadleafTag(TEXT("AcPowderBroadleaf"));
static constexpr double PowderRange = 4000.0;

TOptional<AcSpindrift::FRoofRun> AcSpindrift::FindRidge(const FProcMeshSection& Section)
{
	const FBox& Bounds = Section.SectionLocalBox;
	if (FMath::Min(Bounds.GetSize().X, Bounds.GetSize().Y) < 260.0 || Bounds.Max.Z < 250.0) { return {}; }

	// Sweep both building axes before placement rotation. A shed's highest
	// edge can be well off centre, so take the actual high point per slice.
	TOptional<FRoofRun> Crest;
	double CrestScore = -MAX_dbl;
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		const int32 Cross = 1 - Axis;
		const double Step = FMath::Max(75.0, Bounds.GetSize()[Axis] / 128.0);
		TArray<const FVector*, TInlineAllocator<48>> Slices;
		Slices.AddZeroed(1 + FMath::FloorToInt32(Bounds.GetSize()[Axis] / Step));
		for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
		{
			// Ice, bare stone, worn decks, undersides and a mere dusting cannot shed powder.
			const FVector& Point = Vertex.Position;
			if (Vertex.Color.B >= AcWinterRoofSnowMesh::ThinColor || !Vertex.Color.A || Vertex.Color.R < 15 || Point.Z < 200.0 || Vertex.Normal.Z < 0.20) { continue; }
			const FVector*& High = Slices[FMath::FloorToInt32((Point[Axis] - Bounds.Min[Axis]) / Step)];
			if (!High || Point.Z > High->Z) { High = &Point; }
		}
		// Follow a level run through a short chimney interruption. Require
		// several supporting slices so isolated high points cannot form a ridge.
		for (int32 First = 0; First < Slices.Num(); ++First)
		{
			const FVector* Start = Slices[First];
			if (!Start) { continue; }
			int32 Last = First;
			int32 Support = 1;
			for (int32 Index = First + 1; Index < Slices.Num() && Index - Last <= 3; ++Index)
			{
				const FVector* Point = Slices[Index];
				if (!Point || FMath::Abs((*Point)[Cross] - (*Start)[Cross]) > 85.0 ||
					FMath::Abs(Point->Z - Start->Z) > 35.0) { continue; }
				Last = Index;
				++Support;
				const double Length = (*Point)[Axis] - (*Start)[Axis];
				// Prefer the full span of a lumpy crest without letting a long low eave win.
				const double Score = FMath::Min(Point->Z, Start->Z) + FMath::Min(0.06 * Length, 60.0);
				if (Support >= 4 && Length >= 230.0 && Score > CrestScore)
				{
					Crest = FRoofRun{FVector3f(*Start), FVector3f(*Point)};
					CrestScore = Score;
				}
			}
		}
	}
	return Crest;
}

void UAcWinterSpindrift::TagCrown(UStaticMeshComponent& Component, uint32 ModelId)
{
	if (AcSeasonVegetation::IsDustedConifer(ModelId))
	{
		Component.ComponentTags.Add(FirTag);
	}
	else if (AcSeasonVegetation::IsWinterBroadleaf(ModelId))
	{
		Component.ComponentTags.Add(BroadleafTag);
	}
}

bool UAcWinterSpindrift::EnsurePool(UWorld& World)
{
	if (IsValid(Rig) && Rig->GetWorld() == &World) { return true; }
	// The season preload owns the asset. Never flush streaming for a gust.
	UNiagaraSystem* System = FindObject<UNiagaraSystem>(nullptr, AcSeasonAssets::WinterSpindriftSystem);
	if (!System || System->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad)) { return false; }
	Reset();
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Rig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Rig) { return false; }
	USceneComponent* Root = NewObject<USceneComponent>(Rig);
	Rig->SetRootComponent(Root);
	Root->RegisterComponent();
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		UNiagaraComponent* Slot = NewObject<UNiagaraComponent>(Rig);
		Slot->SetupAttachment(Root);
		Slot->SetAutoActivate(false);
		Slot->SetAutoDestroy(false);
		Slot->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Slot->SetCanEverAffectNavigation(false);
		Slot->SetAsset(System);
		Slot->RegisterComponent();
		Pool.Add(Slot);
	}
	for (int32 Index = 0; Index < MoundCapacity; ++Index)
	{
		UNiagaraComponent* Slot = NewObject<UNiagaraComponent>(Rig);
		Slot->SetupAttachment(Root);
		Slot->SetAutoActivate(false);
		Slot->SetAutoDestroy(false);
		Slot->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Slot->SetCanEverAffectNavigation(false);
		Slot->SetAsset(System);
		Slot->RegisterComponent();
		MoundPool.Add(Slot);
		MoundStartSeconds[Index] = -100.0;
	}
	NextMoundSlot = 0;
	NextMoundEmitSeconds = 0.0;
	return true;
}

void UAcWinterSpindrift::Reset()
{
	for (UNiagaraComponent* Slot : Pool)
	{
		if (IsValid(Slot)) { Slot->DeactivateImmediate(); }
	}
	Pool.Reset();
	for (UNiagaraComponent* Slot : MoundPool)
	{
		if (IsValid(Slot)) { Slot->DeactivateImmediate(); }
	}
	MoundPool.Reset();
	for (double& Started : MoundStartSeconds)
	{
		Started = -100.0;
	}
	NextMoundSlot = 0;
	NextMoundEmitSeconds = 0.0;
	if (IsValid(Rig)) { Rig->Destroy(); }
	Rig = nullptr;
	NextSearch = 0.0;
	Used = 0;
}

bool UAcWinterSpindrift::EmitMoundPuff(UWorld& World, const FVector& AbsoluteCm, const FVector& VelocityCmPerSec,
	float Cover, float BodyRadiusCm)
{
	if (Cover < 0.20f || CVarSpindrift.GetValueOnGameThread() <= 0 ||
		UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion())
	{
		return false;
	}
	if (!EnsurePool(World) || MoundPool.IsEmpty())
	{
		return false;
	}
	const double Now = World.GetTimeSeconds();
	if (Now < NextMoundEmitSeconds)
	{
		return false;
	}
	// Never re-activate a stateless NS_AcSpindrift slot until its previous bursts have finished (~2.5 s);
	// recycling a still-active slot on the same frame overflows stateless spawn infos (#8622).
	constexpr double MinSlotReuseSeconds = 2.6;
	int32 Chosen = INDEX_NONE;
	for (int32 Offset = 0; Offset < MoundPool.Num(); ++Offset)
	{
		const int32 Index = (NextMoundSlot + Offset) % MoundPool.Num();
		if (IsValid(MoundPool[Index]) && !MoundPool[Index]->IsActive() &&
			(Now - MoundStartSeconds[Index]) >= MinSlotReuseSeconds)
		{
			Chosen = Index;
			break;
		}
	}
	if (Chosen == INDEX_NONE)
	{
		return false;
	}
	UNiagaraComponent* Slot = MoundPool[Chosen];
	NextMoundSlot = (Chosen + 1) % MoundPool.Num();
	MoundStartSeconds[Chosen] = Now;
	NextMoundEmitSeconds = Now + 0.45;

	const FVector2D Vel2D(VelocityCmPerSec.X, VelocityCmPerSec.Y);
	const float Speed = static_cast<float>(Vel2D.Size());
	const float SpeedScale = FMath::Clamp((Speed - 40.0f) / 480.0f, 0.25f, 1.0f);
	const float SizeScale = FMath::Clamp(BodyRadiusCm / 38.0f, 0.75f, 1.40f);
	const FVector2D Along = Speed > 1.0f ? Vel2D / Speed : FVector2D(1.0, 0.0);
	const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Along.Y, Along.X));
	// Release at leaf-canopy height across the disturbed foliage rim so it reads as soft powder shaken from the leaves.
	const FVector LocalPos = AbsoluteCm - FVector(World.OriginLocation) +
		FVector(Along.X * (BodyRadiusCm * 0.25f), Along.Y * (BodyRadiusCm * 0.25f), 86.0);
	Slot->SetWorldLocationAndRotation(LocalPos, FRotator(0.0, Yaw, 0.0));

	const float ExtentXY = FMath::Clamp(54.0f * SizeScale, 42.0f, 84.0f);
	Slot->SetVariableVec3(TEXT("User.ReleaseExtent"), FVector(ExtentXY, ExtentXY, 24.0));
	const float Density = FMath::Lerp(0.75f, 1.25f, SpeedScale) * FMath::Clamp(Cover, 0.45f, 1.0f);
	// Emphasize soft translucent Mist veils over crisp Powder specks so the puff reads as fine powder cloud, not dots.
	for (int32 Weight = 1; Weight <= 4; ++Weight)
	{
		Slot->SetVariableInt(FName(*FString::Printf(TEXT("User.Mist%d"), Weight)),
			FMath::Max(2, FMath::RoundToInt(Weight * 5.5f * Density)));
		Slot->SetVariableInt(FName(*FString::Printf(TEXT("User.Powder%d"), Weight)),
			FMath::Max(1, FMath::RoundToInt(Weight * 1.2f * Density)));
	}
	const float GrainScale = FMath::Lerp(1.30f, 1.75f, SpeedScale) * FMath::Clamp(SizeScale, 0.85f, 1.20f);
	Slot->SetVariableVec2(TEXT("User.ReleaseScale"), FVector2D(GrainScale, GrainScale));
	const FVector Kick(FMath::Lerp(28.0f, 75.0f, SpeedScale), 0.0, FMath::Lerp(58.0f, 108.0f, SpeedScale));
	Slot->SetVariableVec3(TEXT("User.ReleaseKick"), Kick);
	Slot->SetVariableVec3(TEXT("User.ReleaseTravel"), FVector(FMath::Lerp(35.0f, 82.0f, SpeedScale), 0.0, -16.0));
	const float Alpha = FMath::Clamp(Cover * FMath::Lerp(0.42f, 0.64f, SpeedScale), 0.24f, 0.64f);
	Slot->SetVariableLinearColor(TEXT("User.ContactTint"), FLinearColor(0.90f, 0.94f, 1.0f, Alpha));
	Slot->Activate(true);
	return true;
}

namespace
{
	struct FRidgePatch
	{
		double Centre = 0.0;
		double Length = 0.0;
	};
}

// Walk the same random partition downwind across searches in this gust.
static TOptional<FRidgePatch> PickRidgePatch(double Length, uint32 Seed, int32 Index)
{
	if (Length < 100.0) { return {}; }
	FRandomStream Random(static_cast<int32>(Seed));
	const int32 Limit = FMath::Clamp(FMath::FloorToInt32(Length / 350.0), 1, 3);
	const int32 Count = Random.RandRange(1, Limit);
	if (Index >= Count) { return {}; }
	Random.Initialize(static_cast<int32>(HashCombine(Seed, GetTypeHash(Index))));
	const double Band = Length / Count;
	const double Span = FMath::Min(FMath::Max(100.0, Band * 0.65), 100.0 + 100.0 * Random.FRand());
	const double Offset = (Band - Span) * (0.20 + 0.60 * Random.FRand());
	return FRidgePatch{Index * Band + Offset + 0.5 * Span, Span};
}

namespace
{
	struct FPowderSearch
	{
		FVector Eye = FVector::ZeroVector;
		FVector Forward = FVector::ZeroVector;
		FVector Origin = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		float Time = 0.0f;
		AcWindGust::FState Wind;
		TConstArrayView<uint32> Previous;
		float BestScore = 0.0f;
		uint32 Source = 0;
		FVector Position = FVector::ZeroVector;
		const TCHAR* Kind = nullptr;
		bool bTree = false;
		float Opacity = 0.0f;
		FVector Extent = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;

		FVector LocalTravel() const
		{
			// ShapeLocation adds its age offset in emitter space, even
			// when the ridge runs backwards or the tree has a random yaw.
			// On a ridge the air supports the grains. Cancel most of the
			// shared emitter's gravitational drop over a typical lifetime.
			const FVector Travel = bTree ? (Direction * 340.0 - FVector::UpVector * 95.0) * Wind.Wind.Size() :
				Direction * (225.0 * Wind.Wind.Size()) + FVector::UpVector * 35.0;
			return Rotation.UnrotateVector(Travel);
		}

		void Consider(const FVector& At, uint32 Key, const TCHAR* Label, float Load, bool bCrown, float Bias,
			const FVector& HalfSize, const FRotator& Orientation)
		{
			const FVector Delta = At - Eye;
			const double Distance = Delta.Size();
			if (Load <= 0.0f || Distance > PowderRange || Distance < 100.0 || Previous.Contains(Key)) { return; }
			const float Facing = static_cast<float>(FVector::DotProduct(Delta, Forward) / Distance);
			if (Facing < 0.60f) { return; }
			const float Strength = static_cast<float>(Wind.Wind.Size());
			const float Speed = static_cast<float>(AcWindGust::AirVelocity(Wind, FVector2D(At + Origin), Time).Size());
			const float Peak = FMath::Lerp(0.67f, 0.87f, Wind.SnowBlend);
			if (Speed < Strength * (AcWindGust::SteadyAirCmPerSecond + Peak * AcWindGust::GustAirCmPerSecond)) { return; }
			const float Range = 1.0f - FMath::SmoothStep(3200.0f, 4000.0f, static_cast<float>(Distance));
			const float Score = Range * (Facing + Speed * 0.001f + Bias + Load * 0.16f - Distance * 0.0001f);
			if (Range > 0.03f && Score > BestScore)
			{
				BestScore = Score;
				Source = Key;
				Position = At;
				Extent = HalfSize;
				Rotation = Orientation;
				Kind = Label;
				bTree = bCrown;
				Opacity = Range * FMath::Min(Load, 1.0f) * FMath::SmoothStep(0.10f, 0.63f, Strength);
			}
		}

		void Crown(UStaticMeshComponent& Tree)
		{
			const bool bFir = Tree.ComponentHasTag(FirTag);
			if ((!bFir && !Tree.ComponentHasTag(BroadleafTag)) || !Tree.IsVisible() || Tree.bHiddenInGame ||
				!Tree.IsRegistered() || !Tree.GetStaticMesh()) { return; }
			// Bounds include up to several metres of wind clearance. A small
			// broadleaf would otherwise release powder above its highest twig.
			const UStaticMesh& Mesh = *Tree.GetStaticMesh();
			FBox Local = Mesh.GetBoundingBox();
			Local.Min += Mesh.GetNegativeBoundsExtension();
			Local.Max -= Mesh.GetPositiveBoundsExtension();
			auto Sample = [&](const FTransform& Transform, float Load, int32 Index)
			{
				const FBox Bounds = Local.TransformBy(Transform);
				if (Bounds.GetSize().Z < 250.0) { return; }
				const FVector Size = Local.GetExtent() * Transform.GetScale3D().GetAbs();
				const FVector At = Bounds.GetCenter() + FVector::UpVector * Size.Z * (bFir ? 0.31 : 0.46);
				const FVector Shell = Size * (bFir ? FVector(0.67, 0.67, 0.56) : FVector(0.86, 0.86, 0.4));
				const float Radius = AcVegetationWind::TreeRadiusCm();
				const bool bMoving = Tree.bEvaluateWorldPositionOffset && (Radius < 0 || Bounds.ComputeSquaredDistanceToPoint(Eye) < Radius * Radius);
				Consider(At, HashCombine(Tree.GetUniqueID(), GetTypeHash(Index)), bFir ? TEXT("fir") : TEXT("broadleaf"),
					Load, true, bMoving ? 0.08f : -0.13f, Shell, FRotator(0.0, Transform.Rotator().Yaw, 0.0));
			};
			if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Tree))
			{
				constexpr int32 Slot = AcSeasonVegetation::SceneryWinterCoverCustomData;
				if (Instances->NumCustomDataFloats <= Slot) { return; }
				for (const int32 Index : Instances->GetInstancesOverlappingSphere(Eye, PowderRange, true))
				{
					FTransform Transform = FTransform::Identity;
					const int32 Offset = Index * Instances->NumCustomDataFloats + Slot;
					if (Instances->PerInstanceSMCustomData.IsValidIndex(Offset) &&
						Instances->GetInstanceTransform(Index, Transform, true))
					{
						Sample(Transform, Instances->PerInstanceSMCustomData[Offset], Index);
					}
				}
			}
			else
			{
				const FCustomPrimitiveData& Data = Tree.GetCustomPrimitiveData();
				constexpr int32 Slot = AcPrimitiveDataSlots::WinterAffinity;
				if (Data.Data.IsValidIndex(Slot)) { Sample(Tree.GetComponentTransform(), Data.Data[Slot], 0); }
			}
		}
	};
}

void UAcWinterSpindrift::Tick(UAcWorldStreamer& Streamer, const FAcFrameContextV2& Context)
{
	const UAcSeasonDomain* Season = Streamer.Subsystem ? Streamer.Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	const float Cover = Season ? UAcWinterRoofSnow::SeasonCover(Season->GetWinterWeight()) : 0.0f;
	const int32 Mode = CVarSpindrift.GetValueOnGameThread();
	if (Cover <= 0 || Mode <= 0 || !Context.bInWorld || !Context.World || !Streamer.Assets ||
		Streamer.Assets->GetSurfaceShaderTier() < 2 || !AcUtil::IsOutdoorParticleCell(Context.WorldPresentation().PlayerCellId) ||
		UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion())
	{
		if (Rig) { Reset(); }
		return;
	}
	UWorld& World = *Context.World;
	const APlayerController* Controller = World.GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Camera || (Rig && Rig->GetWorld() != &World)) { Reset(); return; }
	const FVector Eye = Camera->GetCameraLocation();
	for (UNiagaraComponent* Slot : Pool)
	{
		if (Slot->IsActive() && FVector::DistSquared(Eye, Slot->GetComponentLocation()) > FMath::Square(PowderRange))
		{
			Slot->DeactivateImmediate();
		}
	}
	const double Now = World.GetTimeSeconds();
	if (Now < NextSearch || !Context.PresentationFrame().bCoherent) { return; }
	// Sample only during the front, then skip at least one full winter gust.
	if (Used && (Used == Capacity || Now - GroupStart > 1.25))
	{
		NextSearch = GroupStart + 13.0;
		Used = 0;
		return;
	}
	NextSearch = Now + 0.18;
	const double Begin = FPlatformTime::Seconds();
	const UMaterialParameterCollectionInstance* Weather = Streamer.Assets->BiomeMotionMPC
		? World.GetParameterCollectionInstance(Streamer.Assets->BiomeMotionMPC) : nullptr;
	FLinearColor Wind = FLinearColor::Transparent;
	FLinearColor Phase = FLinearColor::Transparent;
	if (!Weather || !Weather->GetVectorParameterValue(TEXT("BiomeWind"), Wind) ||
		!Weather->GetVectorParameterValue(TEXT("WindPhaseOffset"), Phase)) { return; }
	FPowderSearch Search;
	Search.Wind.Wind = FVector2D(Wind.R, Wind.G);
	if (Search.Wind.Wind.SizeSquared() <= FMath::Square(0.20)) { return; }
	Search.Wind.PhaseOffset = FVector2D(Phase.R, Phase.G);
	Weather->GetScalarParameterValue(TEXT("SnowWindBlend"), Search.Wind.SnowBlend);
	Search.Direction = FVector(Wind.R, Wind.G, 0.0).GetSafeNormal();
	Search.Eye = Eye;
	Search.Forward = Camera->GetCameraRotation().Vector();
	Search.Time = static_cast<float>(Now);
	Search.Origin = FVector(World.OriginLocation);
	Search.Previous = MakeArrayView(Sources, Used);
	if (const UAcWinterRoofSnow* Snow = Streamer.WinterRoofSnow)
	{
		for (const auto& [Key, Ridge] : Snow->PowderSites)
		{
			const UAcWinterRoofSnow::FPlacement* Placement = Snow->Placements.Find(Key);
			const UStaticMeshComponent* Slab = Placement ? Placement->Slab.Get() : nullptr;
			if (!Slab || !Slab->IsVisible() || !Slab->GetOwner() || Slab->GetOwner()->IsHidden() ||
				Placement->CoverWeight <= 0.0f) { continue; }
			const FTransform& Transform = Slab->GetComponentTransform();
			const float Load = FMath::Min(Placement->CoverWeight, Cover) * Placement->Affinity;
			const FVector Start = Transform.TransformPosition(FVector(Ridge.Start));
			const FVector End = Transform.TransformPosition(FVector(Ridge.End));
			const FVector Along = End - Start;
			const uint32 Seed = HashCombine(Key, GetTypeHash(Used ? GroupStart : Now));
			const double Length = Along.Size();
			for (int32 Index = 0; Index < Capacity; ++Index)
			{
				const uint32 Source = HashCombine(Slab->GetUniqueID(), GetTypeHash(Index));
				if (Search.Previous.Contains(Source)) { continue; }
				const TOptional<FRidgePatch> Patch = PickRidgePatch(Length, Seed, Index);
				if (!Patch) { break; }
				const bool bReverse = FVector::DotProduct(Along, Search.Direction) < 0.0;
				const FVector At = FMath::Lerp(bReverse ? End : Start, bReverse ? Start : End, Patch->Centre / Length);
				Search.Consider(At + FVector::UpVector * 10.0, Source, TEXT("ridge"), Load, false, 0.08f,
					FVector(Patch->Length * 0.5, 31.0, 14.0), Along.Rotation());
				break;
			}
		}
	}

	// Only the blocks intersecting the camera circle, including across a rebase.
	const FVector Absolute = Eye + Search.Origin;
	constexpr double Block = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	auto Cell = [](double Coordinate) { return FMath::Clamp(FMath::FloorToInt32(Coordinate / Block), 0, 255); };
	for (int32 X = Cell(Absolute.X - PowderRange); X <= Cell(Absolute.X + PowderRange); ++X)
	{
		for (int32 Y = Cell(-Absolute.Y - PowderRange); Y <= Cell(-Absolute.Y + PowderRange); ++Y)
		{
			const uint32 Word = (X << 8) | Y;
			if (AActor* Scenery = Streamer.State().SceneryActors.FindRef(Word).Get(); Scenery && !Scenery->IsHidden())
			{
				Scenery->ForEachComponent<UInstancedStaticMeshComponent>(false,
					[&Search](UInstancedStaticMeshComponent* Tree) { Search.Crown(*Tree); });
			}
			if (const TArray<TWeakObjectPtr<AActor>>* Actors = Streamer.State().SceneActors.Find(Word))
			{
				for (const TWeakObjectPtr<AActor>& Weak : *Actors)
				{
					AActor* Actor = Weak.Get();
					if (!Actor || Actor->IsHidden()) { continue; }
					if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent()))
					{
						Search.Crown(*Mesh);
					}
				}
			}
		}
	}
	if (!Search.Kind || !EnsurePool(World)) { return; }
	if (!Used) { GroupStart = Now; }
	NextSearch = Now + (Search.bTree ? 0.18 : 0.39);
	UNiagaraComponent* Slot = Pool[Used];
	Sources[Used++] = Search.Source;
	if (Slot->IsActive())
	{
		// Groups are a gust apart, so a slot has long finished; were it still live, Activate(true) would keep its
		// bursts and overflow the stateless emitters' spawn infos (#8622).
		Slot->DeactivateImmediate();
	}
	Slot->SetWorldLocationAndRotation(Search.Position, Search.Rotation);
	Slot->SetVariableVec3(TEXT("User.ReleaseExtent"), Search.Extent);
	// Seven overlapping bursts use four distinct weights. A torn wisp
	// needs only 80 grains, while a whole crown keeps its original 832.
	for (int32 Weight = 1; Weight <= 4; ++Weight)
	{
		Slot->SetVariableInt(FName(*FString::Printf(TEXT("User.Mist%d"), Weight)), Weight * (Search.bTree ? 24 : 2));
		Slot->SetVariableInt(FName(*FString::Printf(TEXT("User.Powder%d"), Weight)), Weight * (Search.bTree ? 28 : 3));
	}
	const double Width = Search.bTree ? 0.65 : 1.3;
	Slot->SetVariableVec2(TEXT("User.ReleaseScale"), FVector2D(Width, Width));
	const double Strength = Search.Wind.Wind.Size();
	// The drag module damps the crest lift over roughly half a second.
	// The gust then carries the powder until it disperses.
	const FVector Kick = Search.bTree ? FVector::ZeroVector :
		(Search.Direction * 115.0 + FVector::UpVector * 180.0) * Strength;
	Slot->SetVariableVec3(TEXT("User.ReleaseKick"), Kick);
	Slot->SetVariableVec3(TEXT("User.ReleaseTravel"), Search.LocalTravel());
	const float Alpha = Search.Opacity * (Search.bTree ? Cover * 0.78f : 1.0f);
	Slot->SetVariableLinearColor(TEXT("User.ContactTint"), Search.bTree ?
		FLinearColor(0.86f, 0.92f, 1.0f, Alpha) : FLinearColor(0.68f, 0.78f, 0.92f, Alpha));
	Slot->Activate(true);
	if (Mode > 1)
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("Spindrift %d/%d %s at %s alpha=%.2f time=%.2f span=%.1fm cost=%.3fms"),
			Used, Capacity, Search.Kind, *(Search.Position + Search.Origin).ToString(), Alpha, Now, Search.Extent.X * 0.02,
			(FPlatformTime::Seconds() - Begin) * 1000.0);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpindriftTest, "Mattekar.Seasons.Spindrift.Sources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpindriftTest::RunTest(const FString&)
{
	FProcMeshSection Section;
	auto Add = [&Section](const FVector& Point, FColor Color)
	{
		FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = Point;
		Vertex.Normal = FVector::UpVector;
		Vertex.Color = Color;
		Section.SectionLocalBox += Point;
	};
	Add(FVector(-300, 300, 600), FColor(90, 0, 0, 0));
	Add(FVector(300, -300, 500), FColor(255, 255, 255, 255));
	TestFalse(TEXT("worn decks and ice do not shed"), AcSpindrift::FindRidge(Section).IsSet());
	for (int32 X = -300; X <= 300; X += 75)
	{
		Add(FVector(X, 0, 450), FColor(75, 0, 60, 255)); // stone with its cover half broken up
		Add(FVector(X, -300, 320), FColor(55, 255, 0, 255));
	}
	Add(FVector(0, 0, 660), FColor(70, 0, 0, 255)); // chimney
	const TOptional<AcSpindrift::FRoofRun> Ridge = AcSpindrift::FindRidge(Section);
	if (!TestTrue(TEXT("finds the crest"), Ridge.IsSet())) { return false; }
	TestEqual(TEXT("releases across the whole run"), Ridge->End.X - Ridge->Start.X, 600.0f);
	TestEqual(TEXT("never releases at the low lip"), Ridge->Start.Z, 450.0f);
	for (int32 Y = -150; Y <= 150; Y += 75)
	{
		Add(FVector(300, Y, 595), FColor(55, 255, 0, 255));
	}
	const TOptional<AcSpindrift::FRoofRun> Shed = AcSpindrift::FindRidge(Section);
	if (!TestTrue(TEXT("finds the shed top"), Shed.IsSet())) { return false; }
	TestEqual(TEXT("prefer the higher edge to longer lower runs"), Shed->Start.Z, 595.0f);
	TestEqual(TEXT("uses the other building axis"), Shed->End.Y - Shed->Start.Y, 300.0f);

	bool bStaggered = false;
	for (uint32 Seed = 0; Seed < 16; ++Seed)
	{
		double PreviousEnd = 0.0;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const TOptional<FRidgePatch> Patch = PickRidgePatch(1160.0, Seed, Index);
			if (!Patch) { break; }
			bStaggered |= Index > 0;
			TestTrue(TEXT("short, separate, downwind patches"), Index < 3 && Patch->Length >= 100.0 &&
				Patch->Length <= 200.0 && Patch->Centre - Patch->Length * 0.5 > PreviousEnd);
			PreviousEnd = Patch->Centre + Patch->Length * 0.5;
			TestTrue(TEXT("inside the ridge"), PreviousEnd <= 1160.0);
		}
	}
	TestTrue(TEXT("long ridges can tear in several places"), bStaggered);

	FPowderSearch Search;
	Search.Forward = FVector::ForwardVector;
	Search.Wind.Wind = FVector2D(1.0, 0.0);
	Search.Wind.SnowBlend = 1.0f;
	Search.Direction = FVector::ForwardVector;
	Search.Rotation = FRotator(0, 180, 0);
	TestTrue(TEXT("reversed ridge carries powder downwind"),
		Search.Rotation.RotateVector(Search.LocalTravel()).Equals(FVector(225, 0, 35)));
	Search.Rotation = FRotator(0, 73, 0);
	Search.bTree = true;
	TestTrue(TEXT("rotated crown sheds along the same gust"),
		Search.Rotation.RotateVector(Search.LocalTravel()).Equals(FVector(340, 0, -95)));
	const FVector Tree(1800, 0, 350);
	int32 Hits = 0;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Search.Time = Index * 0.1f;
		Search.BestScore = 0.0f;
		Search.Consider(Tree, 1, TEXT("fir"), 1.0f, true, 0.0f, FVector::OneVector, FRotator::ZeroRotator);
		if (Search.BestScore > 0.0f)
		{
			++Hits;
			Search.BestScore = 0.0f;
			Search.Consider(Tree, 2, TEXT("bare"), 0.0f, true, 0.0f, FVector::OneVector, FRotator::ZeroRotator);
			Search.Consider(Tree * 3.0, 3, TEXT("far"), 1.0f, false, 0.0f, FVector::OneVector, FRotator::ZeroRotator);
			const uint32 Used[] = {1};
			Search.Previous = MakeArrayView(Used);
			Search.Consider(Tree, 1, TEXT("repeat"), 1.0f, true, 0.0f, FVector::OneVector, FRotator::ZeroRotator);
			Search.Previous = {};
			TestEqual(TEXT("skip bare, distant and already used sources"), Search.BestScore, 0.0f);
		}
	}
	TestTrue(TEXT("only the passing front sheds"), Hits > 0 && Hits < 100);
	return true;
}
#endif
