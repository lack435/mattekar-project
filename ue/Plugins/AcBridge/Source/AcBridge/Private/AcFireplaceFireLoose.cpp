#include "AcFireplaceFireComponent.h"

#include "AcBridgeSubsystem.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcParticlePresentation.h"
#include "AcStaticParticles.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialShared.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshGeometry.h"

// What a loose fire stands on: the game sets it on a bench's or crate's top, an anvil's face, a
// floor or a roof. One the size of furniture (no wider than this) burns across its whole top;
// a floor or roof burns where the fire stands.
static constexpr double FitLargestCm = 300.;
// How far from a fire an actor may stand and still hold what it burns on (a tent's whole shell).
static constexpr double SupportReachCm = 2000.;
// How far round its middle the burning tent's roof holds its outdoor fires.
static constexpr double BuildingReachCm = 900.;
// How far a fire chars round itself on a floor or roof, and how far past a fitted fire's top.
static constexpr double LooseCharCm = 90.;
static constexpr double FittedCharMarginCm = 25.;
// A floor or roof fire looks for its surface this far over and under where the game set it, and
// steps in up to SeatSteps times this far off an eave it overhangs.
static constexpr double SeatAboveCm = 60.;
static constexpr double SeatBelowCm = 150.;
static constexpr double SeatStepCm = 20.;
static constexpr int32 SeatSteps = 8;
static constexpr int32 CharHooks = 16;
// A charred mesh's translucency (its overlay) sorts behind every fire, whatever its bounds.
static constexpr int32 CharSortPriority = -100;

FSoftObjectPath UAcFireplaceFireComponent::CharMaterialPath()
{
	return FSoftObjectPath(TEXT("/Game/Mattekar/RuntimeContent/Effects/Fire/M_AcFireChar.M_AcFireChar"));
}

// A drawn, solid part a fire can stand on and char: not a particle card or a fire's own piece, and
// nothing see-through. A glow card's stand-in spheres (#3668, the burning dungeon) and glass are
// translucent: the char overlay belongs on a surface, not on light or air.
static bool IsBurnablePart(const UStaticMeshComponent& Mesh)
{
	if (!Mesh.GetStaticMesh() || Mesh.IsA<UAcParticlePrimitive>() || Mesh.IsA<UInstancedStaticMeshComponent>() ||
		Cast<UAcFireComponent>(Mesh.GetAttachParent()))
	{
		return false;
	}
	for (int32 Index = 0; Index < Mesh.GetNumMaterials(); ++Index)
	{
		const UMaterialInterface* Material = Mesh.GetMaterial(Index);
		if (Material && !IsOpaqueOrMaskedBlendMode(*Material)) { return false; }
	}
	return true;
}

// Whether a mesh's own material moves its surface (a tent's canvas in the wind). An overlay draws
// the mesh unmoved, so a char on it would fight the moving cloth; such a mesh takes none.
static bool MovesItsSurface(const UStaticMeshComponent& Mesh)
{
	for (int32 Index = 0; Index < Mesh.GetNumMaterials(); ++Index)
	{
		const UMaterialInterface* Material = Mesh.GetMaterial(Index);
		const UMaterial* Base = Material ? Material->GetMaterial_Concurrent() : nullptr;
		if (Base && Base->HasVertexPositionOffsetConnected()) { return true; }
	}
	return false;
}

// The drawn mesh a fire at Point stands on: its bounds hold the fire across, and of those its top
// is the nearest under the fire, or a little over it (a fire set down into a crate's open top).
static UStaticMeshComponent* FindSupport(UWorld& World, const FVector& Point, const AActor* Skip)
{
	UStaticMeshComponent* Best = nullptr;
	double BestTop = -TNumericLimits<double>::Max();
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor* Actor = *It;
		if (Actor == Skip || FVector::DistSquared2D(Actor->GetActorLocation(), Point) > SupportReachCm * SupportReachCm ||
			Actor->FindComponentByClass<UAcFireplaceFireComponent>())
		{
			continue;
		}
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			if (!Mesh->IsVisible() || !IsBurnablePart(*Mesh)) { continue; }
			const FBox Box = AcUtil::DrawnGeometryBox(*Mesh);
			if (Point.X < Box.Min.X - 10. || Point.X > Box.Max.X + 10. || Point.Y < Box.Min.Y - 10. ||
				Point.Y > Box.Max.Y + 10. || Box.Max.Z > Point.Z + 30. || Box.Max.Z < Point.Z - 60. || Box.Max.Z <= BestTop)
			{
				continue;
			}
			Best = Mesh;
			BestTop = Box.Max.Z;
		}
	}
	return Best;
}

// Where a fire at Point meets the surface of what it burns on (Burning's meshes) under it. The
// game sets some a hand over a roof or out past its eave; the kit's fire shows that, so it steps in
// toward the middle of what it burns on until a surface lies under it. Where none does, the fire
// stays where the game set it. Traced against those meshes alone: a tent answers no world channel.
static FVector SeatOnSurface(const FVector& Point, const AActor& Burning)
{
	FVector2D Step = FVector2D(Burning.GetComponentsBoundingBox().GetCenter() - Point);
	Step = Step.IsNearlyZero() ? FVector2D::ZeroVector : Step.GetSafeNormal() * SeatStepCm;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(&Burning);
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(AcSeatLooseFire), true);
	for (int32 Index = 0; Index <= SeatSteps; ++Index)
	{
		const FVector Over = Point + FVector(Step * Index, 0.);
		const FVector Start = Over + FVector(0, 0, SeatAboveCm);
		const FVector End = Over - FVector(0, 0, SeatBelowCm);
		double Nearest = TNumericLimits<double>::Max();
		FVector Seat = Over;
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			FHitResult Hit;
			if (IsBurnablePart(*Mesh) && Mesh->LineTraceComponent(Hit, Start, End, Query) && Hit.Time < Nearest)
			{
				Nearest = Hit.Time;
				Seat = Hit.ImpactPoint;
			}
		}
		if (Nearest < TNumericLimits<double>::Max()) { return Seat; }
	}
	return Point;
}

UMeshComponent* UAcFireplaceFireComponent::FindBurningBuilding(FTransform& OutBed) const
{
	const FVector Point = GetFireAnchor()->GetComponentLocation();
	for (TObjectIterator<UAcHoltburgPresentationComponent> It; It; ++It)
	{
		const AActor* Building = It->GetOwner();
		if (!Building || Building->GetWorld() != GetWorld() ||
			FVector::DistSquared2D(Building->GetActorLocation(), Point) > BuildingReachCm * BuildingReachCm ||
			!AcWorldStreamerPrivate::HasSourceModel(*Building, AcBurning::BuildingSetup))
		{
			continue;
		}
		if (UStaticMeshComponent* Mesh = Building->FindComponentByClass<UStaticMeshComponent>())
		{
			OutBed = FTransform(FRotator(0, Mesh->GetComponentRotation().Yaw, 0), Point);
			return Mesh;
		}
	}
	return nullptr;
}

UMeshComponent* UAcFireplaceFireComponent::FindOutdoorGround() const
{
	const uint32 Landblock = GetFireCellId() >> 16;
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	// An env cell's fire is the interior hosts' (FindOven, FindInCell); a kit outdoors spawns with its landblock.
	if (!Streamer || (GetFireCellId() & 0xFFFF) >= 0x100 || !Streamer->IsLandblockSceneBuilt(Landblock))
	{
		return nullptr;
	}
	const AActor* Terrain = Streamer->GetTerrainActorForBiome(Landblock);
	return Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
}

UMeshComponent* UAcFireplaceFireComponent::FindServerFloor(FTransform& OutBed) const
{
	// A server HotSpot only, in an env cell: a placed fire on a bare floor keeps retail's until it has a look (#3668).
	if (!ObjectId || (GetFireCellId() & 0xFFFF) < 0x100) { return nullptr; }
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	// A dungeon's only: a building's room (a house's fireplace keeps its own fire) never burns a loose floor fire.
	bool bSeenOutside = true;
	if (!Streamer || !Streamer->TryGetCellSeenOutside(GetFireCellId(), bSeenOutside) || bSeenOutside) { return nullptr; }
	AActor* Shell = Streamer->FindEnvCellShellActor(GetFireCellId());
	UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh) { return nullptr; }
	OutBed = FTransform(FRotator(0, GetFireAnchor()->GetComponentRotation().Yaw, 0), GetFireAnchor()->GetComponentLocation());
	return Mesh;
}

UMeshComponent* UAcFireplaceFireComponent::FindOutdoorSupport(UMeshComponent* Ground, FTransform& OutBed)
{
	if (!Ground) { return nullptr; }
	const FVector Point = GetFireAnchor()->GetComponentLocation();
	UStaticMeshComponent* Support = FindSupport(*GetWorld(), Point, GetOwner());
	// A flat landblock's terrain may lie where a support would; it is the ground all the same.
	if (Support && Support->GetOwner() == Ground->GetOwner()) { Support = nullptr; }
	if (Support && AcWorldStreamerPrivate::HasSourceModel(*Support->GetOwner(), AcBurning::Stove)) { return nullptr; }
	UMeshComponent* Found = Support ? static_cast<UMeshComponent*>(Support) : Ground;
	bOnGround = !Support;
	OutBed = FTransform(FRotator(0, Found->GetComponentRotation().Yaw, 0), Point);
	return Found;
}

// A burning-dungeon blaze (#3668) takes in the furniture-sized pieces (crates, barrels, a table, rubble)
// standing round its setup within this reach across the floor, and burns over all of them.
static constexpr double BlazeReachCm = 220.;
// The pile's floor is at most this far under the setup, and a piece's top at most this far over it.
static constexpr double BlazeBelowCm = 60.;
static constexpr double BlazeAboveCm = 260.;
// With no pile round it, a blaze covers a stretch of floor this size round its setup.
static constexpr double BlazeBareCm = 160.;
// Retail's sheets of flame stood about 2 m over the pile; the fire wall's streak lower. A pile's blaze
// burns from a little under its top, so it reads as the pile alight, not a fire hidden inside it.
static constexpr float BlazeFlameCm = 220.f;
static constexpr float FireWallFlameCm = 170.f;
static constexpr double BlazeSinkCm = 45.;

UStaticMeshComponent* UAcFireplaceFireComponent::GatherPile(TArray<TWeakObjectPtr<AActor>>& OutPieces, FBox& OutFurniture) const
{
	const FVector Point = GetFireAnchor()->GetComponentLocation();
	UStaticMeshComponent* Nearest = nullptr;
	double NearestSquared = TNumericLimits<double>::Max();
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		const AActor* Actor = *It;
		// Placed scenery only: a creature, or what it holds, walking past is no part of the pile (it would
		// change the pile every time it moved, and the blaze would be fitted over and over).
		if (Actor == GetOwner() || FVector::DistSquared2D(Actor->GetActorLocation(), Point) > FMath::Square(BlazeReachCm + 150.) ||
			Actor->GetAttachParentActor() || Actor->FindComponentByClass<USkeletalMeshComponent>())
		{
			continue;
		}
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			if (!Mesh->IsVisible() || !IsBurnablePart(*Mesh)) { continue; }
			const FBox Box = AcUtil::DrawnGeometryBox(*Mesh);
			const FVector Size = Box.GetSize();
			// Furniture only: not a room's shell or floor, and nothing floating over the pile.
			if (Size.X > FitLargestCm || Size.Y > FitLargestCm || Box.Min.Z < Point.Z - BlazeBelowCm ||
				Box.Max.Z > Point.Z + BlazeAboveCm || Box.ComputeSquaredDistanceToPoint(FVector(Point.X, Point.Y, Box.GetCenter().Z)) >
				BlazeReachCm * BlazeReachCm)
			{
				continue;
			}
			OutFurniture += Box;
			OutPieces.AddUnique(Mesh->GetOwner());
			const double Squared = Box.ComputeSquaredDistanceToPoint(Point);
			if (Squared < NearestSquared) { NearestSquared = Squared; Nearest = Mesh; }
		}
	}
	return Nearest;
}

bool UAcFireplaceFireComponent::FitBlaze(UMeshComponent*& InOutFound, FTransform& InOutBed, AcFire::FProfile& OutProfile)
{
	if (DungeonFireSetup != 0x020017DF && DungeonFireSetup != 0x02001806 && DungeonFireSetup != 0x020016F9) { return false; }
	PileActors.Reset();
	const FVector Point = GetFireAnchor()->GetComponentLocation();
	FBox Furniture(ForceInit);
	UStaticMeshComponent* Nearest = GatherPile(PileActors, Furniture);
	FBox Pile = Furniture;
	// Retail's own reach: the fire wall streaks about 1.5 m either way along its x; the others burn round themselves.
	const FTransform Frame(FRotator(0, GetFireAnchor()->GetComponentRotation().Yaw, 0), Point);
	const FVector2D Own = DungeonFireSetup == 0x020017DF ? FVector2D(300., 80.) : FVector2D(BlazeBareCm, BlazeBareCm);
	for (const FVector2D Corner : {FVector2D(-1, -1), FVector2D(1, -1), FVector2D(-1, 1), FVector2D(1, 1)})
	{
		Pile += Frame.TransformPosition(FVector(Corner.X * Own.X * .5, Corner.Y * Own.Y * .5, 0.));
	}
	const FVector Size = Pile.GetSize();
	const FVector Centre = Pile.GetCenter();
	const double BedZ = Furniture.IsValid ? FMath::Max(Point.Z, Furniture.Max.Z - BlazeSinkCm) : Point.Z;
	InOutBed = FTransform(FRotator::ZeroRotator, FVector(Centre.X, Centre.Y, BedZ));
	OutProfile = AcFire::Blaze(FVector2D(FMath::Clamp(Size.X * .9, 80., 420.), FMath::Clamp(Size.Y * .9, 80., 420.)),
		DungeonFireSetup == 0x020017DF ? FireWallFlameCm : BlazeFlameCm);
	if (Nearest) { InOutFound = Nearest; }
	CharActor = Nearest ? Nearest->GetOwner() : nullptr;
	// The char reaches down the pile's sides from its top.
	CharCentre = FVector(Centre.X, Centre.Y, Furniture.IsValid ? Furniture.GetCenter().Z : Point.Z);
	CharRadiusCm = FVector2D(Size.X, Size.Y).Size() * .5 + FittedCharMarginCm;
	BlazeExtent = FVector(Size.X, Size.Y, Furniture.IsValid ? Furniture.GetSize().Z : 0.);
	return true;
}

bool UAcFireplaceFireComponent::FitLooseFire(UMeshComponent*& InOutFound, FTransform& InOutBed, AcFire::FProfile& OutProfile,
	bool bFloorOnly)
{
	const FVector Point = GetFireAnchor()->GetComponentLocation();
	if (bOwnFire)
	{
		// The A-frame chars round its own fire, from the floor to over its apex.
		CharActor = InOutFound->GetOwner();
		CharCentre = InOutFound->GetComponentLocation() + FVector(0, 0, 50);
		CharRadiusCm = 110.;
		return false;
	}
	UStaticMeshComponent* Support = bOnGround || bFloorOnly ? nullptr : FindSupport(*GetWorld(), Point, GetOwner());
	CharActor = Support ? Support->GetOwner() : InOutFound->GetOwner();
	CharRadiusCm = LooseCharCm;
	const FVector Size = Support ? AcUtil::Lod0GeometryBox(*Support->GetStaticMesh()).GetSize() * Support->GetComponentScale().GetAbs() :
		FVector::ZeroVector;
	if (!Support || Size.X > FitLargestCm || Size.Y > FitLargestCm)
	{
		// On a floor or roof: seated on the surface under it, drawn in off an eave it overhangs.
		const AActor* Burning = CharActor.Get();
		InOutBed.SetLocation(Burning ? SeatOnSurface(Point, *Burning) : Point);
		CharCentre = InOutBed.GetLocation();
		// On the ground: a landblock's whole terrain would draw the char's overlay over again, so it takes none.
		if (bOnGround) { CharActor.Reset(); }
		return false;
	}
	// Across the top's middle, at the height the game set the fire; turned with the object, upright
	// even where it leans (a toppled bench).
	const FVector Middle = AcUtil::DrawnGeometryBox(*Support).GetCenter();
	const FVector2D Footprint(FMath::Clamp(Size.X * .85, 30., 260.), FMath::Clamp(Size.Y * .85, 30., 260.));
	InOutBed = FTransform(FRotator(0, Support->GetComponentRotation().Yaw, 0), FVector(Middle.X, Middle.Y, Point.Z));
	OutProfile = AcFire::BurningObject(Footprint);
	InOutFound = Support;
	CharCentre = InOutBed.GetLocation();
	CharRadiusCm = FMath::Max(Footprint.X, Footprint.Y) * .5 + FittedCharMarginCm;
	return true;
}

bool UAcFireplaceFireComponent::Chars(const AActor& Target) const
{
	return CharActor.Get() == &Target || PileActors.ContainsByPredicate([&Target](const TWeakObjectPtr<AActor>& Piece)
	{
		return Piece.Get() == &Target;
	});
}

bool UAcFireplaceFireComponent::IsPileCurrent() const
{
	// The pile's pieces stream with their cells: one gone or one come back since the fit leaves a piece
	// unburnt or uncharred until the blaze is fitted again.
	TArray<TWeakObjectPtr<AActor>> Pieces;
	FBox Furniture(ForceInit);
	GatherPile(Pieces, Furniture);
	return Pieces.Num() == PileActors.Num() && !Pieces.ContainsByPredicate([this](const TWeakObjectPtr<AActor>& Piece)
	{
		return !PileActors.Contains(Piece);
	});
}

void UAcFireplaceFireComponent::UpdateChar(bool bBurning)
{
	if (bBurning == bCharring) { return; }
	bCharring = bBurning;
	if (AActor* Target = CharActor.Get()) { RefreshChar(*Target); }
	for (const TWeakObjectPtr<AActor>& Piece : PileActors)
	{
		if (AActor* Target = Piece.Get(); Target && Target != CharActor.Get()) { RefreshChar(*Target); }
	}
}

void UAcFireplaceFireComponent::RefreshChar(AActor& Target)
{
	TArray<const UAcFireplaceFireComponent*> Burning;
	for (TObjectIterator<UAcFireplaceFireComponent> It; It; ++It)
	{
		if (It->bCharring && It->Chars(Target) && It->GetWorld() == Target.GetWorld()) { Burning.Add(*It); }
	}
	UMaterialInterface* Char = Cast<UMaterialInterface>(CharMaterialPath().ResolveObject());
	TInlineComponentArray<UStaticMeshComponent*> Meshes(&Target);
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (!IsBurnablePart(*Mesh)) { continue; }
		UMaterialInstanceDynamic* Overlay = Cast<UMaterialInstanceDynamic>(Mesh->GetOverlayMaterial());
		const bool bOurs = Char && Overlay && Overlay->Parent == Char;
		// Another overlay (a highlight) keeps the mesh; ours goes when no fire chars it.
		if (!Char || (!bOurs && Mesh->GetOverlayMaterial())) { continue; }
		// The fires that reach this mesh, nearest first, in its own space scaled to cm, so the char holds
		// still as the world's origin moves and its cracks keep their size; a hook's radius rides in its
		// alpha.
		const FBox Box = Mesh->Bounds.GetBox();
		TArray<const UAcFireplaceFireComponent*> Reaching = MovesItsSurface(*Mesh) ? TArray<const UAcFireplaceFireComponent*>() :
			Burning.FilterByPredicate([&Box](const UAcFireplaceFireComponent* Fire)
			{
				return Box.ComputeSquaredDistanceToPoint(Fire->CharCentre) < FMath::Square(Fire->CharRadiusCm * 1.5);
			});
		if (Reaching.IsEmpty())
		{
			if (bOurs)
			{
				Mesh->SetOverlayMaterial(nullptr);
				if (Mesh->TranslucencySortPriority == CharSortPriority) { Mesh->SetTranslucentSortPriority(0); }
			}
			continue;
		}
		Reaching.Sort([&Box](const UAcFireplaceFireComponent& A, const UAcFireplaceFireComponent& B)
		{
			return Box.ComputeSquaredDistanceToPoint(A.CharCentre) < Box.ComputeSquaredDistanceToPoint(B.CharCentre);
		});
		if (!bOurs)
		{
			Overlay = UMaterialInstanceDynamic::Create(Char, Mesh);
			Mesh->SetOverlayMaterial(Overlay);
			// The char is translucent, as the fire is, and a tent's wall sorts by its middle: drawn
			// after a fire in front of it, it blackened the fire from some angles. It draws first.
			if (Mesh->TranslucencySortPriority == 0) { Mesh->SetTranslucentSortPriority(CharSortPriority); }
		}
		const FTransform& Frame = Mesh->GetComponentTransform();
		const double Scale = FMath::Max(Frame.GetScale3D().GetAbsMax(), UE_KINDA_SMALL_NUMBER);
		const int32 Count = FMath::Min(Reaching.Num(), CharHooks);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FVector Local = Frame.InverseTransformPosition(Reaching[Index]->CharCentre) * Scale;
			Overlay->SetVectorParameterValue(*FString::Printf(TEXT("Hook%d"), Index),
				FLinearColor(Local.X, Local.Y, Local.Z, Reaching[Index]->CharRadiusCm));
		}
		Overlay->SetScalarParameterValue(TEXT("HookCount"), static_cast<float>(Count));
		Overlay->SetScalarParameterValue(TEXT("LocalScale"), static_cast<float>(Scale));
	}
}
