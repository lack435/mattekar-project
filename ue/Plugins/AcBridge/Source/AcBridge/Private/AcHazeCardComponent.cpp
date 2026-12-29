#include "AcHazeCardComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcEffectsDomain.h"
#include "AcOwnPrimitiveData.h"
#include "AcParticleHazeCard.h"
#include "AcParticles.h"
#include "AcPrimitiveDataSlots.h"
#include "AcStaticParticles.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<float> CVarHazeSize(TEXT("ac.HazeCards.Size"), 1.f,
	TEXT("Multiplier on the size of the Remastered haze cards' lenses."));
static TAutoConsoleVariable<float> CVarHazeBreath(TEXT("ac.HazeCards.Breath"), 1.f,
	TEXT("Multiplier on how fast the Remastered haze cards' lenses wander, swell and thicken."));
static TAutoConsoleVariable<float> CVarHazeSpin(TEXT("ac.HazeCards.Spin"), 1.f,
	TEXT("Multiplier on how fast a Remastered haze whirl's lenses circle its spot."));

// File-local tuning, named apart from its siblings' in a unity build.
namespace AcHazeCardPrivate
{
// The lens is drawn on the engine sphere, whose radius at scale 1 is this (cm).
static constexpr double LensMeshRadiusCm = 50.;
// How many lenses hold a haze's air, how far out they rest (a share of retail's scatter, most of
// them nearer its middle as retail's quads are), how far up and down (a share of across: retail's
// sheets lie low and level), and how far over the marker they scatter from.
static constexpr int32 LensCount = 10;
static constexpr float SpreadShare = .8f;
static constexpr float VerticalShare = .25f;
static constexpr double ScatterLiftCm = 60.;
// A layer that fills its room (retail's red and magenta sheets in a dungeon, which the builders laid so
// close that they fill the air, #8609). How many lenses hold it (few and strong, as large ones overlap
// over the whole view), how thin one gets, how far it swells and how far it wanders (little, as each
// counts for more), and how much brighter, taller and wider it stands than the usual low, faint layer.
static constexpr int32 RoomLensCount = 4;
static constexpr float RoomThinnestShare = .7f;
static constexpr float RoomSwell = .15f;
static constexpr float RoomWanderPerRadius = .15f;
static constexpr float RoomBrightness = 3.8f;
static constexpr float RoomHeight = 1.8f;
static constexpr float RoomSize = 1.6f;
// Its noise drifts slower too: with so few lenses the patches no longer even out where the camera stands
// inside one, and the haze round it would pulse.
static constexpr float RoomDriftScale = .35f;
// Hung up in a tall chamber it is seen edge on, where so tall a haze is a flat wall and retail's level
// sheets are streaks with dark rock between them: from this far over the floor (cm) it starts to lie
// flat, wholly so from the second, and stands that tall and that much brighter then.
static constexpr double HangStartCm = 200.;
static constexpr double HangWhollyCm = 300.;
static constexpr float HangHeight = .4f;
static constexpr float HangBrightness = 1.2f;
// A lens's radius per unit of retail's final quad scale (its two-metre quad, faded toward the edge,
// about half grown when it reads best): the five-metre template's lenses are about 3.4 m across.
static constexpr float RadiusPerFinalScaleCm = 56.f;
// A column: how many lenses climb it, across what share of retail's ring they rise, how wide one is
// at the column's head per unit of the sprites' final scale (and what share of that at its foot), how
// far over the sprites' climb its head stands per unit of their final scale (they swell as they
// rise), and what share of the climb a lens takes to fade in at the foot and out at the head.
static constexpr int32 ColumnLensCount = 8;
static constexpr float ColumnSpreadShare = .6f;
static constexpr float ColumnRadiusPerFinalScaleCm = 28.f;
static constexpr float ColumnFootShare = .45f;
static constexpr float ColumnHeadroomPerFinalScaleCm = 30.f;
static constexpr float ColumnFadeInShare = .25f;
static constexpr float ColumnFadeOutShare = .4f;
// A bank: retail's sprites are born metres wide round the spot and rise for their life, so the mist
// fills a dome. How far its lenses rest from the spot and how large one is, per unit of the sprites'
// final scale, and what share of the sprites' climb its middle stands over the marker.
static constexpr float BankSpreadPerFinalScaleCm = 30.f;
static constexpr float BankRadiusPerFinalScaleCm = 45.f;
static constexpr float BankLiftShare = .5f;
// A whirl (#5039): how many lenses churn in it, what share of retail's widest circle they keep to (the
// innermost a share of that), how large one is per unit of the sprites' final scale (and what share of
// that at the foot), how far under the ceiling a lens's middle stays per unit of its radius, the share of the climb a lens
// takes to fade in at the foot and out at the head, the share of the climb its walls are measured at,
// and the least it climbs under a low ceiling (cm).
static constexpr int32 WhirlLensCount = 12;
static constexpr float WhirlSpreadShare = .8f;
static constexpr float WhirlInnerShare = .3f;
static constexpr float WhirlRadiusPerFinalScaleCm = 30.f;
static constexpr float WhirlFootShare = .5f;
static constexpr float WhirlCeilingPerRadius = .5f;
static constexpr float WhirlFadeInShare = .2f;
static constexpr float WhirlFadeOutShare = .35f;
static constexpr float WhirlWallHeightShare = .3f;
static constexpr float WhirlLowestClimbCm = 150.f;
// Placements of one setup this close together are one placement twice (cm).
static constexpr double TwinDistanceCm = 50.;
// A lens short of a wall stops this share of its radius before it.
static constexpr float WallStandOffShare = .35f;
// The breathing: cycles per second of the wander, size and density clocks (each lens runs them at
// its own pace round these), how far a lens wanders (a share of its radius), how far it swells and
// shrinks (each way), and how thin it gets (its density never falls below this share).
static constexpr double BreathRate = .2;
static constexpr float WanderPerRadius = .3f;
static constexpr float Swell = .3f;
static constexpr float ThinnestShare = .3f;
// Past this far from the camera the haze fades out and stops ticking every frame.
static constexpr float FadeStartCm = 4500.f;
static constexpr float DrawDistanceCm = 6000.f;
static constexpr float FarTickSeconds = .25f;

static float Tuned(const TAutoConsoleVariable<float>& Variable)
{
	return FMath::Max(0.f, Variable.GetValueOnGameThread());
}

// Signed smooth noise, -1..1.
static double Wave(double Time, double Seed)
{
	return 2. * AcAuthoredProp::Noise(Time, Seed) - 1.;
}
}

UAcHazeCardComponent::UAcHazeCardComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = AcHazeCardPrivate::FarTickSeconds;
}

void UAcHazeCardComponent::Attach(UAcStaticParticleComponent& Program)
{
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	// A program replaced on the actor (its setup changed) takes the stand-in with it.
	if (UAcHazeCardComponent* Existing = Actor->FindComponentByClass<UAcHazeCardComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	if (!Program.bHazeCard) { return; }
	UAcHazeCardComponent* Component = NewObject<UAcHazeCardComponent>(Actor);
	Component->Source = &Program;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

bool UAcHazeCardComponent::ReadCard()
{
	const FAcParticleSetupProgram* Setup = Source->Programs ? Source->Programs->Setups.Find(Source->SetupId) : nullptr;
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	if (!Setup || !Assets) { return false; }
	const FAcParticleOperation* Operation = AcHazeCard::FindHaze(*Source->Programs, Setup->DefaultScript,
		[Assets](uint32 GfxId) { return Assets->GetParticleDrawPolicy(GfxId).FacingMode; });
	const FAcEmitterSpec* Spec = Operation ? Source->Programs->EmitterInfos.Find(Operation->EmitterInfo) : nullptr;
	if (!Spec) { return false; }
	Material = AcHazeCard::CreateStandInMaterial(*this, Spec->GfxId);
	bTinted = Material != nullptr;
	Kind = AcHazeCard::HazeKind(*Spec, Assets->GetParticleDrawPolicy(Spec->GfxId).FacingMode);
	Brightness = Kind == EAcHazeKind::Whirl ? AcHazeCard::WhirlBrightness(Spec->GfxId) : 1.f;
	const float FinalScale = FMath::Max(Spec->StartScale, Spec->FinalScale);
	// Retail's sprites climb at their mean rise speed for their life.
	const float MeanClimbCmPerSecond = static_cast<float>(Spec->A.Z) * (Spec->MinA + Spec->MaxA) * .5f * 100.f;
	if (Kind == EAcHazeKind::Column)
	{
		SpreadCm = Spec->MaxOffset * 100.f * AcHazeCardPrivate::ColumnSpreadShare;
		RadiusCm = FinalScale * AcHazeCardPrivate::ColumnRadiusPerFinalScaleCm;
		ClimbCmPerSecond = MeanClimbCmPerSecond;
		ClimbCm = ClimbCmPerSecond * static_cast<float>(Spec->Lifespan) +
			FinalScale * AcHazeCardPrivate::ColumnHeadroomPerFinalScaleCm;
	}
	else if (Kind == EAcHazeKind::Whirl)
	{
		// A whirl fixture pairs a narrow emitter with a wide one; its haze fills the wider.
		const FAcEmitterSpec* Widest = AcHazeCard::FindWidestWhirl(*Source->Programs, Setup->DefaultScript,
			[Assets](uint32 GfxId) { return Assets->GetParticleDrawPolicy(GfxId).FacingMode; });
		const FAcEmitterSpec& Wide = Widest ? *Widest : *Spec;
		SpreadCm = AcHazeCard::WhirlRadiusMetres(Wide) * 100.f * AcHazeCardPrivate::WhirlSpreadShare;
		RadiusCm = FMath::Max(Wide.StartScale, Wide.FinalScale) * AcHazeCardPrivate::WhirlRadiusPerFinalScaleCm;
		ClimbCmPerSecond = static_cast<float>(Wide.A.Z) * (Wide.MinA + Wide.MaxA) * .5f * 100.f;
		// Capped under the room's ceiling once Present can measure it.
		ClimbCm = ClimbCmPerSecond * static_cast<float>(Wide.Lifespan);
		// Retail's sprites circle round their path at retail's pace and the way retail turns (#5073): the
		// swirl's speed and direction are its mood.
		AcHazeCard::WhirlSpin(Wide, SpinAtMinB, SpinAtMaxB);
		// One that gathers out of clear air runs backwards: wide and large at the foot, tight at the head.
		bGathering = AcHazeCard::IsGatheringWhirl(Wide);
	}
	else if (Kind == EAcHazeKind::Bank)
	{
		SpreadCm = FinalScale * AcHazeCardPrivate::BankSpreadPerFinalScaleCm;
		RadiusCm = FinalScale * AcHazeCardPrivate::BankRadiusPerFinalScaleCm;
		// The bank rests where its sprites spend their life; its lenses breathe there, not climb.
		ClimbCm = MeanClimbCmPerSecond * static_cast<float>(Spec->Lifespan);
	}
	else
	{
		SpreadCm = Spec->MaxOffset * 100.f * AcHazeCardPrivate::SpreadShare;
		RadiusCm = FinalScale * AcHazeCardPrivate::RadiusPerFinalScaleCm;
	}
	bFillsRoom = FillsRoom(Kind, Source->SetupId, Source->ParentCellId);
	// The hook's offset in AC metres, into UE: (x, -y, z) x 100.
	OriginCm = FVector(Operation->Offset.X, -Operation->Offset.Y, Operation->Offset.Z) * 100.;
	const FVector Here = Source->GetComponentLocation();
	Seed = FMath::Frac(Here.X * .00137 + Here.Y * .00211 + Here.Z * .00073) * 100.;
	return true;
}

bool UAcHazeCardComponent::FillsRoom(EAcHazeKind HazeKind, uint32 SetupId, uint32 CellId)
{
	return HazeKind == EAcHazeKind::Layer && (CellId & 0xFFFF) >= 0x100 && (SetupId == 0x02000696 || SetupId == 0x02000695);
}

void UAcHazeCardComponent::Present(bool bShown)
{
	UStaticMesh* Sphere = bShown && bTinted && Lenses.IsEmpty() ?
		LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")) : nullptr;
	if (Sphere)
	{
		// Homes are fixed per placement: retail scatters its quads round the spot, most of them near
		// its middle; a home behind a wall is pulled back into the air short of it.
		FRandomStream Random(static_cast<int32>(Seed * 1000.));
		// Retail sets the marker on the floor: scattered from there, every home below it would meet
		// the floor at once and pile onto the marker. Scatter from a little over it instead.
		// A column's sprites are born across a level ring at the emitter and climb from there; a
		// bank's stand over it about halfway up their climb.
		const bool bColumn = Kind == EAcHazeKind::Column;
		const bool bWhirl = Kind == EAcHazeKind::Whirl;
		const double LiftCm = bColumn || bWhirl ? 0. : AcHazeCardPrivate::ScatterLiftCm +
			(Kind == EAcHazeKind::Bank ? ClimbCm * AcHazeCardPrivate::BankLiftShare : 0.);
		const FVector Origin = Source->GetComponentTransform().TransformPosition(OriginCm) + FVector(0., 0., LiftCm);
		FCollisionQueryParams Query(SCENE_QUERY_STAT(AcHazeCardHome), true, GetOwner());
		if (bWhirl)
		{
			// A whirl climbs no higher than its room: its lenses' middles stay under the ceiling.
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, Origin, Origin + FVector(0., 0., ClimbCm + RadiusCm), ECC_Camera, Query))
			{
				ClimbCm = FMath::Clamp(static_cast<float>(Hit.Distance) - RadiusCm * AcHazeCardPrivate::WhirlCeilingPerRadius,
					AcHazeCardPrivate::WhirlLowestClimbCm, ClimbCm);
			}
			// How far it may circle each way before a wall, measured low in its climb.
			const FVector WallFrom = Origin + FVector(0., 0., ClimbCm * AcHazeCardPrivate::WhirlWallHeightShare);
			WallCm.SetNum(WallDirections);
			for (int32 Direction = 0; Direction < WallDirections; ++Direction)
			{
				const double Angle = UE_TWO_PI * Direction / WallDirections;
				const FVector Toward(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
				WallCm[Direction] = SpreadCm;
				if (GetWorld()->LineTraceSingleByChannel(Hit, WallFrom, WallFrom + Toward * SpreadCm, ECC_Camera, Query))
				{
					WallCm[Direction] = FMath::Max(0.f, static_cast<float>(Hit.Distance) - RadiusCm * AcHazeCardPrivate::WallStandOffShare);
				}
			}
		}
		const int32 Count = bWhirl ? AcHazeCardPrivate::WhirlLensCount :
			(bColumn ? AcHazeCardPrivate::ColumnLensCount : (bFillsRoom ? AcHazeCardPrivate::RoomLensCount : AcHazeCardPrivate::LensCount));
		if (bFillsRoom)
		{
			FHitResult Floor;
			const FVector Depth(0., 0., LiftCm + AcHazeCardPrivate::HangWhollyCm);
			const double HangCm = GetWorld()->LineTraceSingleByChannel(Floor, Origin, Origin - Depth, ECC_Camera, Query) ?
				Floor.Distance - LiftCm : AcHazeCardPrivate::HangWhollyCm;
			Hang = static_cast<float>(FMath::SmoothStep(AcHazeCardPrivate::HangStartCm, AcHazeCardPrivate::HangWhollyCm, HangCm));
		}
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (bWhirl)
			{
				// Spread round the spot and up the climb, each circling at its own distance.
				Orbits.Add(FVector(Random.FRandRange(0.f, UE_TWO_PI),
					SpreadCm * FMath::Lerp(AcHazeCardPrivate::WhirlInnerShare, 1.f, FMath::Sqrt(Random.FRand())),
					static_cast<float>(Index) / Count));
			}
			FVector Direction = Random.VRand();
			if (bFillsRoom)
			{
				// So few would often all fall to one side: each keeps to its own slice of the round.
				const double Angle = UE_TWO_PI * (Index + Random.FRand()) / Count;
				Direction = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * Direction.Size2D() + FVector(0., 0., Direction.Z);
			}
			Direction.Z *= bColumn ? 0. : AcHazeCardPrivate::VerticalShare;
			FVector Home = Origin + Direction * SpreadCm * FMath::Sqrt(Random.FRand());
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, Origin, Home, ECC_Camera, Query))
			{
				const FVector Toward = (Home - Origin).GetSafeNormal();
				const float Clear = FMath::Max(0.f, static_cast<float>(Hit.Distance) - RadiusCm * AcHazeCardPrivate::WallStandOffShare);
				Home = Origin + Toward * Clear;
			}
			Homes.Add(Source->GetComponentTransform().InverseTransformPosition(Home));
			UStaticMeshComponent* Lens = NewObject<UStaticMeshComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Lens);
			Lens->SetupAttachment(Source);
			Lens->SetMobility(EComponentMobility::Movable);
			Lens->SetStaticMesh(Sphere);
			Lens->SetMaterial(0, Material);
			Lens->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Lens->SetCanEverAffectNavigation(false);
			Lens->SetCastShadow(false);
			AcOwnPrimitiveData::Mark(*Lens);
			// Level whatever the placement's turn: the lens's shader squashes along world up.
			Lens->SetAbsolute(false, true, true);
			Lens->SetRelativeLocation(Homes.Last());
			Lens->RegisterComponent();
			Lenses.Add(Lens);
		}
	}
	for (UStaticMeshComponent* Lens : Lenses)
	{
		if (IsValid(Lens)) { Lens->SetVisibility(bShown); }
	}
}

void UAcHazeCardComponent::Animate(double Seconds, float Fade)
{
	if (!Material)
	{
		return;
	}
	const float Flatness = AcHazeCard::TuneStandInMaterial(*Material, Kind, (Source->ParentCellId & 0xFFFF) < 0x100,
		bFillsRoom ? AcHazeCardPrivate::RoomBrightness * FMath::Lerp(1.f, AcHazeCardPrivate::HangBrightness, Hang) : Brightness,
		bFillsRoom ? FMath::Lerp(AcHazeCardPrivate::RoomHeight, AcHazeCardPrivate::HangHeight, Hang) : 1.f,
		bFillsRoom ? AcHazeCardPrivate::RoomDriftScale : 1.f);
	const float SwellShare = bFillsRoom ? AcHazeCardPrivate::RoomSwell : AcHazeCardPrivate::Swell;
	const float WanderShare = bFillsRoom ? AcHazeCardPrivate::RoomWanderPerRadius : AcHazeCardPrivate::WanderPerRadius;
	const float Thinnest = bFillsRoom ? AcHazeCardPrivate::RoomThinnestShare : AcHazeCardPrivate::ThinnestShare;
	const double Clock = (Seconds + Seed) * AcHazeCardPrivate::BreathRate * AcHazeCardPrivate::Tuned(CVarHazeBreath);
	const float Radius = RadiusCm * AcHazeCardPrivate::Tuned(CVarHazeSize) * (bFillsRoom ? AcHazeCardPrivate::RoomSize : 1.f);
	for (int32 Index = 0; Index < Lenses.Num(); ++Index)
	{
		UStaticMeshComponent* Lens = Lenses[Index];
		if (!IsValid(Lens) || !Homes.IsValidIndex(Index)) { continue; }
		// Each lens runs its clocks at its own pace and phase, so the haze never swells all at once.
		const double Own = Clock * (.8 + .45 * FMath::Frac(Index * .618)) + Index * 7.31;
		const double Key = Seed + Index * 13.;
		const float Wander = Radius * WanderShare;
		const FVector Drift(AcHazeCardPrivate::Wave(Own, Key) * Wander, AcHazeCardPrivate::Wave(Own, Key + 3.) * Wander,
			AcHazeCardPrivate::Wave(Own * .7, Key + 5.) * Wander * AcHazeCardPrivate::VerticalShare);
		float Size = Radius * (1.f + SwellShare * static_cast<float>(AcHazeCardPrivate::Wave(Own * 1.3, Key + 11.)));
		float Thickness = FMath::Lerp(Thinnest, 1.f,
			static_cast<float>(AcAuthoredProp::Noise(Own * 1.7, Key + 17.)));
		FVector Climb{FVector::ZeroVector};
		if (Kind == EAcHazeKind::Column && ClimbCm > 0.f)
		{
			// Evenly spaced up the column, each lens climbs at retail's pace and starts again at the
			// foot, swelling as it rises; faded in at the foot and out at the head, so none pops.
			const float Height = FMath::Frac(static_cast<float>(Index) / Lenses.Num() +
				static_cast<float>(Seconds * ClimbCmPerSecond / ClimbCm));
			Climb.Z = Height * ClimbCm;
			Size *= FMath::Lerp(AcHazeCardPrivate::ColumnFootShare, 1.f, Height);
			Thickness *= FMath::SmoothStep(0.f, AcHazeCardPrivate::ColumnFadeInShare, Height) *
				(1.f - FMath::SmoothStep(1.f - AcHazeCardPrivate::ColumnFadeOutShare, 1.f, Height));
		}
		if (Kind == EAcHazeKind::Whirl && Orbits.IsValidIndex(Index) && ClimbCm > 0.f && WallCm.Num() == WallDirections)
		{
			// Each lens circles the spot at its own pace as it climbs, widening and swelling as it rises
			// (narrowing and shrinking, for a whirl that gathers), and starts again at the foot; faded in
			// at the foot and out at the head, so none pops. It keeps short of the wall the way it faces.
			const FVector& Orbit = Orbits[Index];
			const float Height = FMath::Frac(static_cast<float>(Orbit.Z + Seconds * ClimbCmPerSecond / ClimbCm));
			const float Grown = bGathering ? 1.f - Height : Height;
			// Each lens at its own scale within retail's per-sprite range, so a range crossing zero
			// holds lenses turning each way and nearly still ones.
			const double Angle = Orbit.X + Seconds * AcHazeCardPrivate::Tuned(CVarHazeSpin) *
				FMath::Lerp(SpinAtMinB, SpinAtMaxB, FMath::Frac(Index * .618f));
			const int32 Facing = FMath::RoundToInt32(FMath::Frac(Angle / UE_TWO_PI) * WallDirections) % WallDirections;
			const float Out = FMath::Min(static_cast<float>(Orbit.Y) * FMath::Lerp(AcHazeCardPrivate::WhirlFootShare, 1.f, Grown),
				WallCm[Facing]);
			const FVector Spot = Source->GetComponentTransform().TransformPosition(OriginCm);
			Size *= FMath::Lerp(AcHazeCardPrivate::WhirlFootShare, 1.f, Grown);
			Thickness *= FMath::SmoothStep(0.f, AcHazeCardPrivate::WhirlFadeInShare, Height) *
				(1.f - FMath::SmoothStep(1.f - AcHazeCardPrivate::WhirlFadeOutShare, 1.f, Height));
			Lens->SetWorldLocation(Spot + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, Height * ClimbCm) + Drift);
		}
		else
		{
			Lens->SetRelativeLocation(Homes[Index] + Drift + Climb);
		}
		Lens->SetWorldScale3D(FVector(1., 1., Flatness) * (FMath::Max(Size, 1.f) / AcHazeCardPrivate::LensMeshRadiusCm));
		Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, Thickness * Fade);
		Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HazeSeed, FMath::Frac(static_cast<float>(Key * .618)));
		Lens->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HazeRadius, Size);
	}
}

UAcHazeCardComponent* UAcHazeCardComponent::FindTwin() const
{
	const FVector Here = Source->GetComponentLocation();
	for (TObjectIterator<UAcHazeCardComponent> It; It; ++It)
	{
		UAcHazeCardComponent* Other = *It;
		// The first of the pair stands; a stand-in already giving way is no twin to give way to.
		if (Other == this || !IsValid(Other) || Other->GetWorld() != GetWorld() || !Other->bRead ||
			Other->Twin.IsValid() || !IsValid(Other->Source) || Other->Source->SetupId != Source->SetupId)
		{
			continue;
		}
		if (FVector::DistSquared(Here, Other->Source->GetComponentLocation()) <=
			FMath::Square(AcHazeCardPrivate::TwinDistanceCm))
		{
			return Other;
		}
	}
	return nullptr;
}

void UAcHazeCardComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	if (!bRead)
	{
		if (!(bRead = ReadCard())) { return; }
		Twin = FindTwin();
	}
	// The twin it gave way to is gone (its cell unloaded first): stand, unless another twin stands.
	else if (Twin.IsStale()) { Twin = FindTwin(); }
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	FVector Camera = FVector::ZeroVector;
	const UAcEffectsDomain* Effects = Source->Effects.Get();
	// Without a view this frame the haze counts as out of sight.
	const double Distance = Effects && Effects->GetParticleViewCamera(Camera) ?
		FVector::Distance(Camera, Source->GetComponentLocation()) : TNumericLimits<double>::Max();
	const bool bShown = !Twin.IsValid() && Distance < AcHazeCardPrivate::DrawDistanceCm && Assets &&
		!AcHazeCard::AreShown(Assets->GetRequestedEffectsRendition()) && Source->IsCellEligible();
	Present(bShown);
	// Breathe every frame only while it can be seen.
	SetComponentTickInterval(bShown ? 0.f : AcHazeCardPrivate::FarTickSeconds);
	if (bShown)
	{
		Animate(GetWorld()->GetTimeSeconds(), 1.f - FMath::SmoothStep(AcHazeCardPrivate::FadeStartCm,
			AcHazeCardPrivate::DrawDistanceCm, static_cast<float>(Distance)));
	}
}

void UAcHazeCardComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UStaticMeshComponent* Lens : Lenses)
	{
		if (IsValid(Lens)) { Lens->DestroyComponent(); }
	}
	Lenses.Reset();
	Homes.Reset();
	Orbits.Reset();
	WallCm.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
