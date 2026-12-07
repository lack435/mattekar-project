#include "AcFireplaceFireComponent.h"

#include "AcBridgeSubsystem.h"
#include "AcFireProfiles.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "AcWorldStreamer.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

// The retail dungeon fixtures the game sets its fire (0x02000485) on top of (#3668), keyed by the
// setup the cell places (a dungeon cell's static is placed by setup, so its FAcScenePlacement::ModelId
// is the 0x02 setup id), with the height of the top over the setup's origin. The heights are measured
// from each setup's one part: the flared bowl of a tall column (GfxObj 0x01000F68), the square tops of
// three more (0x01000F2A, 0x01000F30, 0x010024A6) and the smoking stone pedestal's bowl (0x010009BF).
// The pedestal is common (about 3,800 placements); only the few with a fire set in the bowl burn one.
namespace
{
	struct FFixtureFire
	{
		uint32 Setup = 0;
		double TopCm = 0.;
		const AcFire::FProfile& (*Profile)() = nullptr;
	};
}
static const FFixtureFire FixtureFires[] = {
	{0x020003C7, 555., &AcFire::ColumnBowl},
	{0x02000415, 542., &AcFire::PillarTop},
	{0x02000413, 454., &AcFire::PillarTop},
	{0x02000AB0, 500., &AcFire::PillarTop},
	{0x02000229, 30., &AcFire::PedestalBowl},
	{0x02000242, 30., &AcFire::PedestalBowl},
	{0x02000273, 30., &AcFire::PedestalBowl},
};
// How far across the ground the game's fire may stand from the fixture's axis (a top is about a metre
// across, its centre up to 25 cm off the origin) and how far over or under the top: retail sets it a
// hand over the rim or just under a square top's surface. A fire beside a column, or partway up it,
// is not on its top.
static constexpr double FixtureReachCm = 60.;
static constexpr double FixtureTopToleranceCm = 40.;
// Where a flat fire's own light stands while the kit's fire burns on its fixture: in the flames, over the top.
static constexpr double FixtureLightLiftCm = 70.;

static const FFixtureFire* FindFixtureFire(uint32 Setup)
{
	for (const FFixtureFire& Entry : FixtureFires)
	{
		if (Entry.Setup == Setup) { return &Entry; }
	}
	return nullptr;
}

const AcFire::FProfile* UAcFireplaceFireComponent::FixtureProfile(uint32 Setup)
{
	const FFixtureFire* Entry = FindFixtureFire(Setup);
	return Entry ? &Entry->Profile() : nullptr;
}

const AcFire::FProfile* UAcFireplaceFireComponent::FitFixtureFire(uint32 Setup, const FTransform& FixtureFrame,
	const FVector& Fire, FTransform& OutBed)
{
	const FFixtureFire* Entry = FindFixtureFire(Setup);
	if (!Entry) { return nullptr; }
	const FVector Top = FixtureFrame.TransformPosition(FVector(0, 0, Entry->TopCm));
	if (FVector::DistSquared2D(Fire, Top) > FixtureReachCm * FixtureReachCm ||
		FMath::Abs(Fire.Z - Top.Z) > FixtureTopToleranceCm)
	{
		return nullptr;
	}
	// On the top, where the game set the fire across it, turned with the fixture.
	OutBed = FTransform(FRotator(0, FixtureFrame.Rotator().Yaw, 0), FVector(Fire.X, Fire.Y, Top.Z));
	return &Entry->Profile();
}

UMeshComponent* UAcFireplaceFireComponent::FindFixtureUnder(uint32& OutSetup, FTransform& OutBed) const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer) { return nullptr; }
	const FVector Fire = GetFireAnchor()->GetComponentLocation();
	for (const FFixtureFire& Entry : FixtureFires)
	{
		TArray<AActor*> Found;
		Streamer->FindEnvCellStaticActors(GetFireCellId(), Entry.Setup, Found);
		for (AActor* Fixture : Found)
		{
			UStaticMeshComponent* Mesh = Fixture->FindComponentByClass<UStaticMeshComponent>();
			if (Mesh && FitFixtureFire(Entry.Setup, Fixture->GetActorTransform(), Fire, OutBed))
			{
				OutSetup = Entry.Setup;
				return Mesh;
			}
		}
	}
	return nullptr;
}

void UAcFireplaceFireComponent::UpdateOwnMesh(bool bBurning)
{
	// The flat fire's own cards (logs painted glowing) sit just under a pillar's top and stick through it: retail's
	// sprites covered them, the kit's low fire does not. They give way while it burns and come back after.
	if (bBurning && bFixtureOnly && !HiddenOwnMesh.IsValid())
	{
		UMeshComponent* Mesh = IsValid(Source) ? Cast<UMeshComponent>(Source->GetAttachParent()) : nullptr;
		if (Mesh && Mesh->IsVisible())
		{
			Mesh->SetVisibility(false);
			HiddenOwnMesh = Mesh;
		}
	}
	else if (!bBurning)
	{
		if (UMeshComponent* Mesh = HiddenOwnMesh.Get()) { Mesh->SetVisibility(true); }
		HiddenOwnMesh.Reset();
	}
	// Its own light stood at the flames' foot, where retail's halo of sprites spread its glow over the wall round
	// and above them. In the kit's flames it does that again; only its place changes (UAcSetupLightService keeps the rest).
	if (bBurning && bFixtureOnly && IsValid(StandIn))
	{
		TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
		const FVector InFlames = StandIn->GetComponentTransform().TransformPosition(FVector(0, 0, FixtureLightLiftCm));
		for (UPointLightComponent* Light : Lights)
		{
			if (HearthLights.Contains(Light)) { continue; }
			LiftedLights.FindOrAdd(Light, Light->GetRelativeLocation());
			if (!Light->GetComponentLocation().Equals(InFlames, .01)) { Light->SetWorldLocation(InFlames); }
		}
	}
	else if (!bBurning)
	{
		for (const TPair<TWeakObjectPtr<UPointLightComponent>, FVector>& Lifted : LiftedLights)
		{
			if (UPointLightComponent* Light = Lifted.Key.Get()) { Light->SetRelativeLocation(Lifted.Value); }
		}
		LiftedLights.Reset();
	}
}

void UAcFireplaceFireComponent::UpdateFixtureSprites(bool bBurning)
{
	const UMeshComponent* Fixture = Fireplace.Get();
	AActor* Owner = Fixture ? Fixture->GetOwner() : nullptr;
	if (!Owner || Owner == GetOwner()) { return; }
	// Every frame while it burns: the fixture's program may start an emitter after the fire lit.
	TInlineComponentArray<UAcParticleComponent*> Sprites(Owner);
	for (UAcParticleComponent* Sprite : Sprites)
	{
		Sprite->SetPresentationReplaced(bBurning);
	}
}
