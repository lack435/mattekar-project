#include "AcContainedWaterComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcContainedWaterProfiles.h"
#include "AcEffectsDomain.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

// How many segments a stream's thread is laid out in, and how many droplets hop out of its splash.
static constexpr int32 SegmentsPerStream = 24;
static constexpr int32 SplashesPerStream = 7;
// A thread's width across, a splash droplet's, and the jet's body at the nozzle (cm).
static constexpr float ThreadWidthCm = .8f;
static constexpr float DropSizeCm = 1.f;
static constexpr float JetWidthCm = 3.2f;
// The jet's own card stops short of the top, where it has broken into droplets.
static constexpr float JetCardShare = .85f;
// The mist hangs round the top of the jet, this wide for the jet's height.
static constexpr float MistWidthShare = 1.1f;
static constexpr float ThreadStrength = 1.f;
static constexpr float DropStrength = 1.f;
static constexpr float JetOpacity = .35f;
static constexpr float HeavyJetOpacity = .75f;
static constexpr float MistOpacity = .07f;
// The threads, droplets and cards are placed by their vertex shaders, well away from the plane they are.
static constexpr float SpoutBoundsScale = 8.f;
// A pour's splash. A rope a few centimetres wide lands far harder than a spout's thin stream, and
// the first pass (the spout's own numbers) read as a dribble (user: "need to be made more
// impactful"). Droplets hop from this many spots within this distance of where the rope meets the
// water (cm), this large (cm) and thrown this much harder than a spout's. Their hops are shown over
// this long (s), twice their true time: at true speed so many droplets read as flicker (user: "move
// too fast"). It must fit the kit's 600 s clock a whole number of times.
static constexpr int32 PourSplashSpots = 10;
static constexpr float PourSplashReachCm = 2.6f;
static constexpr float PourDropSizeCm = 1.6f;
static constexpr float PourSplashForce = 1.3f;
static constexpr float PourSplashSeconds = .48f;
// A pale patch of churned water this wide and this strong lies on the water there, and a thin spray
// this wide and this strong hangs with its middle this high over it. The patch lies flat: as a card
// facing the camera the water cut it in a hard line (user).
static constexpr float PourFoamWidthCm = 15.f;
static constexpr float PourFoamOpacity = .5f;
static constexpr float PourFoamLiftCm = .4f;
static constexpr float PourSprayHeightCm = 9.f;
static constexpr float PourSprayWidthCm = 16.f;
static constexpr float PourSprayOpacity = .12f;
// The card material's Mist: a round card facing the camera, or one lying flat.
static constexpr float MistFacing = 1.f;
static constexpr float MistFlat = 2.f;
// How far short of what it runs into a card fades out (cm); a card lying on the water must not.
static constexpr float CardSoftCm = 4.f;
static constexpr float CardHardCm = .02f;
// The splash swarm lays its droplets out from a nozzle this far over the water (cm): just over it.
static constexpr float PourSplashNozzleCm = .5f;
static constexpr double GravityCm = 981.;

void UAcContainedWaterComponent::BuildSpout(const AcContainedWater::FVessel& Vessel)
{
	const AcContainedWater::FSpout& Spout = Vessel.Spout;
	UMaterialInterface* Thread = AcTownDecorationAssets::Resolve<UMaterialInterface>(SpoutThreadMaterialPath());
	UMaterialInterface* Drop = AcTownDecorationAssets::Resolve<UMaterialInterface>(SpoutDropMaterialPath());
	UMaterialInterface* Card = AcTownDecorationAssets::Resolve<UMaterialInterface>(SpoutCardMaterialPath());
	if (Spout.JetHeightCm <= 0.f || Spout.Streams <= 0 || !Thread || !Drop || !Card) { return; }
	SpoutRetailSetup = Spout.RetailSetup;
	bSpoutIsEffect = true;
	// The shaders work in world centimetres from the nozzle, so a scaled placement scales the numbers.
	const float Scale = static_cast<float>(GetComponentScale().GetAbsMax());
	const FTransform Nozzle(Spout.Nozzle - Vessel.Center);
	// The streams come down round the nozzle, which need not stand over the middle of the water.
	if (Material)
	{
		const FVector2D Under = ToOpening(Nozzle.GetLocation());
		Material->SetVectorParameterValue(TEXT("FallAt"), FLinearColor(static_cast<float>(Under.X), static_cast<float>(Under.Y), 0.f, 0.f));
	}
	const float JetHeight = Spout.JetHeightCm * Scale;
	const float Seed = static_cast<float>(FMath::Fmod(FMath::Abs(GetComponentLocation().X * .0173 + GetComponentLocation().Y * .0291), 1.0) * 97.0);
	const bool bOwnLanding = Spout.LandOuterCm > 0.f;
	const float LandInner = bOwnLanding ? Spout.LandInnerCm : Vessel.FallInnerCm;
	const float LandOuter = bOwnLanding ? Spout.LandOuterCm : Vessel.FallOuterCm;
	// Both swarms are laid out from the same streams.
	auto AddSwarm = [&](UMaterialInterface& Water, int32 PerStream, float Strength)
	{
		UStaticMeshComponent* Piece = AddPiece(Water, Nozzle, Spout.Streams * PerStream);
		UMaterialInstanceDynamic* Swarm = Piece->CreateAndSetMaterialInstanceDynamic(0);
		Swarm->SetScalarParameterValue(TEXT("JetHeight"), JetHeight);
		Swarm->SetScalarParameterValue(TEXT("Fall"), static_cast<float>(Nozzle.GetLocation().Z) * Scale);
		Swarm->SetVectorParameterValue(TEXT("Band"), FLinearColor(LandInner * Scale, LandOuter * Scale, 0.f, 0.f));
		Swarm->SetScalarParameterValue(TEXT("Streams"), static_cast<float>(Spout.Streams));
		Swarm->SetScalarParameterValue(TEXT("Seed"), Seed);
		Swarm->SetScalarParameterValue(TEXT("Opacity"), Strength);
		SpoutPieces.Add(Piece);
		return Swarm;
	};
	// The threads: every instance is one segment of one stream, and is told which.
	UMaterialInstanceDynamic* Threads = AddSwarm(*Thread, SegmentsPerStream, ThreadStrength);
	Threads->SetScalarParameterValue(TEXT("Segments"), static_cast<float>(SegmentsPerStream));
	// A heavier jet's water is thicker throughout; it still rises and lands where its height and band say.
	const float Heavy = Scale * Spout.Size;
	Threads->SetScalarParameterValue(TEXT("Width"), ThreadWidthCm * Heavy);
	NumberSegments(*SpoutPieces.Last(), SegmentsPerStream);
	UMaterialInstanceDynamic* Drops = AddSwarm(*Drop, SplashesPerStream, DropStrength);
	Drops->SetScalarParameterValue(TEXT("Size"), DropSizeCm * Heavy);
	Drops->SetScalarParameterValue(TEXT("Force"), 1.f);
	auto AddCard = [&](float Height, float Width, bool bMist, float Opacity)
	{
		UStaticMeshComponent* Piece = AddPiece(*Card, Nozzle);
		UMaterialInstanceDynamic* Sheet = Piece->CreateAndSetMaterialInstanceDynamic(0);
		Sheet->SetScalarParameterValue(TEXT("Height"), Height);
		Sheet->SetScalarParameterValue(TEXT("Width"), Width);
		Sheet->SetScalarParameterValue(TEXT("Mist"), bMist ? 1.f : 0.f);
		Sheet->SetScalarParameterValue(TEXT("Seed"), Seed);
		Sheet->SetScalarParameterValue(TEXT("Opacity"), Opacity);
		SpoutPieces.Add(Piece);
	};
	// A thicker body of water lets less through: a heavy jet reads as a column, not a glassy thread.
	AddCard(JetHeight * JetCardShare, JetWidthCm * Heavy, false,
		FMath::Clamp(JetOpacity * Spout.Size, JetOpacity, HeavyJetOpacity));
	AddCard(JetHeight, JetHeight * MistWidthShare, true, MistOpacity);
	for (UStaticMeshComponent* Piece : SpoutPieces)
	{
		Piece->SetBoundsScale(SpoutBoundsScale);
		Piece->ComponentTags.Add(TEXT("MattekarWaterSpout"));
	}
}

void UAcContainedWaterComponent::NumberSegments(UStaticMeshComponent& Threads, int32 PerStream)
{
	UInstancedStaticMeshComponent& Segments = *CastChecked<UInstancedStaticMeshComponent>(&Threads);
	Segments.SetNumCustomDataFloats(2);
	for (int32 Index = 0; Index < Segments.GetInstanceCount(); ++Index)
	{
		Segments.SetCustomData(Index, {static_cast<float>(Index / PerStream), static_cast<float>(Index % PerStream)},
			Index + 1 == Segments.GetInstanceCount());
	}
}

static bool IsPouring(const AcContainedWater::FVessel& Vessel, const AcContainedWater::FPour& Pour)
{
	return !Pour.Throw.IsNearlyZero() && Pour.Mouth.Z > Vessel.Center.Z;
}

void UAcContainedWaterComponent::BuildPours(const AcContainedWater::FVessel& Vessel)
{
	// A spout and its vessel's mouths can pour together (the Viamontian fountain's jet over its four heads).
	const bool bSpout = !SpoutPieces.IsEmpty();
	TArray<FVector, TInlineAllocator<4>> Landings;
	for (const AcContainedWater::FPour& Pour : Vessel.Pours)
	{
		if (!IsPouring(Vessel, Pour)) { continue; }
		const int32 Built = SpoutPieces.Num();
		Landings.Add(BuildPour(Vessel, Pour));
		if (SpoutPieces.Num() == Built) { Landings.Pop(); continue; }
		if (Pour.RetailSetup)
		{
			SpoutRetailSetup = Pour.RetailSetup;
			bSpoutIsEffect = true;
		}
	}
	// The rings start where each of one or two ropes meets the water. Beside a spout, or from more mouths
	// round the middle, they keep the vessel's band round the nozzle or the middle.
	if (Material && !Landings.IsEmpty() && !bSpout && Landings.Num() <= 2)
	{
		const FVector2D First = ToOpening(Landings[0]);
		const FVector2D Other = ToOpening(Landings.Last());
		Material->SetVectorParameterValue(TEXT("FallAt"), FLinearColor(static_cast<float>(First.X),
			static_cast<float>(First.Y), static_cast<float>(Other.X), static_cast<float>(Other.Y)));
		Material->SetVectorParameterValue(TEXT("Fall"), FLinearColor(Vessel.FallInnerCm, Vessel.FallOuterCm,
			Vessel.FallStrength, static_cast<float>(Landings.Num())));
	}
}

FVector UAcContainedWaterComponent::BuildPour(const AcContainedWater::FVessel& Vessel, const AcContainedWater::FPour& Pour)
{
	UMaterialInterface* Thread = AcTownDecorationAssets::Resolve<UMaterialInterface>(PourThreadMaterialPath());
	UMaterialInterface* Drop = AcTownDecorationAssets::Resolve<UMaterialInterface>(SpoutDropMaterialPath());
	UMaterialInterface* Card = AcTownDecorationAssets::Resolve<UMaterialInterface>(SpoutCardMaterialPath());
	const double Fall = Pour.Mouth.Z - Vessel.Center.Z;
	// Where the rope meets the water: the rings start there, and the splash and the foam stand there.
	const double Flight = (Pour.Throw.Z + FMath::Sqrt(FMath::Square(Pour.Throw.Z) + 2. * GravityCm * Fall)) / GravityCm;
	const FVector Landing = FVector(Pour.Mouth.X + Pour.Throw.X * Flight, Pour.Mouth.Y + Pour.Throw.Y * Flight, Vessel.Center.Z) - Vessel.Center;
	if (!Thread || !Drop || !Card) { return Landing; }
	const int32 FirstPiece = SpoutPieces.Num();
	const float Scale = static_cast<float>(GetComponentScale().GetAbsMax());
	const float Seed = static_cast<float>(FMath::Fmod(FMath::Abs(GetComponentLocation().X * .0173 + GetComponentLocation().Y * .0291
		+ Pour.Mouth.X * .0071 + Pour.Mouth.Y * .0113), 1.0) * 97.0);

	// The rope: one body and its strands, every instance one segment of one of them.
	const int32 Streams = 1 + FMath::Max(Pour.Strands, 0);
	UStaticMeshComponent* Rope = AddPiece(*Thread, FTransform(Pour.Mouth - Vessel.Center), Streams * SegmentsPerStream);
	UMaterialInstanceDynamic* Threads = Rope->CreateAndSetMaterialInstanceDynamic(0);
	// The shader works in world centimetres from the mouth, so the throw turns and scales with the placement.
	const FVector Throw = GetComponentQuat().RotateVector(Pour.Throw) * Scale;
	Threads->SetVectorParameterValue(TEXT("Throw"), FLinearColor(static_cast<float>(Throw.X), static_cast<float>(Throw.Y), static_cast<float>(Throw.Z), 0.f));
	Threads->SetScalarParameterValue(TEXT("Fall"), static_cast<float>(Fall) * Scale);
	Threads->SetScalarParameterValue(TEXT("Segments"), static_cast<float>(SegmentsPerStream));
	Threads->SetScalarParameterValue(TEXT("Width"), Pour.WidthCm * Scale);
	Threads->SetScalarParameterValue(TEXT("Seed"), Seed);
	Threads->SetScalarParameterValue(TEXT("Opacity"), ThreadStrength);
	Threads->SetVectorParameterValue(TEXT("Tint"), Pour.Tint);
	NumberSegments(*Rope, SegmentsPerStream);
	SpoutPieces.Add(Rope);

	// Its splash is the spout's droplets, hopping from a few spots round where it lands.
	const FTransform Landed(Landing + FVector(0., 0., PourSplashNozzleCm));
	UStaticMeshComponent* Splash = AddPiece(*Drop, Landed, PourSplashSpots * SplashesPerStream);
	UMaterialInstanceDynamic* Drops = Splash->CreateAndSetMaterialInstanceDynamic(0);
	Drops->SetScalarParameterValue(TEXT("JetHeight"), 0.f);
	Drops->SetScalarParameterValue(TEXT("Fall"), PourSplashNozzleCm * Scale);
	Drops->SetVectorParameterValue(TEXT("Band"), FLinearColor(0.f, PourSplashReachCm * Scale, 0.f, 0.f));
	Drops->SetScalarParameterValue(TEXT("Streams"), static_cast<float>(PourSplashSpots));
	Drops->SetScalarParameterValue(TEXT("Seed"), Seed);
	Drops->SetScalarParameterValue(TEXT("Opacity"), DropStrength);
	Drops->SetScalarParameterValue(TEXT("Size"), PourDropSizeCm * Scale);
	Drops->SetScalarParameterValue(TEXT("Force"), PourSplashForce);
	Drops->SetScalarParameterValue(TEXT("Life"), PourSplashSeconds);
	Drops->SetVectorParameterValue(TEXT("Tint"), Pour.Tint);
	SpoutPieces.Add(Splash);

	// And the churned water there is the spout's mist card twice: a patch lying on the water, and a spray over it.
	auto AddBlot = [&](float Lay, float Height, float Width, float Opacity, float Soft, float BlotSeed)
	{
		UStaticMeshComponent* Piece = AddPiece(*Card, Landed);
		UMaterialInstanceDynamic* Blot = Piece->CreateAndSetMaterialInstanceDynamic(0);
		Blot->SetScalarParameterValue(TEXT("Height"), Height * Scale);
		Blot->SetScalarParameterValue(TEXT("Width"), Width * Scale);
		Blot->SetScalarParameterValue(TEXT("Mist"), Lay);
		Blot->SetScalarParameterValue(TEXT("Seed"), BlotSeed);
		Blot->SetScalarParameterValue(TEXT("Opacity"), Opacity);
		Blot->SetScalarParameterValue(TEXT("Soft"), Soft * Scale);
		SpoutPieces.Add(Piece);
	};
	AddBlot(MistFlat, PourFoamLiftCm - PourSplashNozzleCm, PourFoamWidthCm, PourFoamOpacity, CardHardCm, Seed);
	AddBlot(MistFacing, PourSprayHeightCm, PourSprayWidthCm, PourSprayOpacity, CardSoftCm, Seed + 11.f);
	for (int32 Index = FirstPiece; Index < SpoutPieces.Num(); ++Index)
	{
		SpoutPieces[Index]->SetBoundsScale(SpoutBoundsScale);
		SpoutPieces[Index]->ComponentTags.Add(TEXT("MattekarWaterPour"));
	}
	return Landing;
}

bool UAcContainedWaterComponent::IsEffectsRemastered()
{
	if (!AssetLibrary.IsValid())
	{
		const UWorld* World = GetWorld();
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		AssetLibrary = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
	}
	// Unknown is not Remastered: the spout waits rather than draw over a Classic choice.
	const UAcAssetLibrary* Library = AssetLibrary.Get();
	return Library && Library->GetRequestedEffectsRendition() == 2;
}

UAcStaticParticleComponent* UAcContainedWaterComponent::FindRetailSprites() const
{
	// One actor can carry several programs (landblock scenery shares one, each at its placement):
	// this vessel's is its own setup's, standing inside its opening.
	TInlineComponentArray<UAcStaticParticleComponent*> Programs(GetOwner());
	UAcStaticParticleComponent* Nearest = nullptr;
	double NearestDistance = FMath::Square(HalfExtent.GetMax() * GetComponentScale().GetAbsMax());
	for (UAcStaticParticleComponent* Program : Programs)
	{
		const double Distance = FVector::DistSquaredXY(Program->GetComponentLocation(), GetComponentLocation());
		if (Program->GetSetupId() == SpoutRetailSetup && Distance < NearestDistance)
		{
			Nearest = Program;
			NearestDistance = Distance;
		}
	}
	return Nearest;
}

bool UAcContainedWaterComponent::ReplacesRetailSprites(const AActor& Actor)
{
	TInlineComponentArray<UAcContainedWaterComponent*> Waters(&Actor);
	for (const UAcContainedWaterComponent* Water : Waters)
	{
		if (Water->bSpoutIsEffect && Water->bSpoutShown) { return true; }
	}
	return false;
}

void UAcContainedWaterComponent::UpdateSpout(bool bDrawn)
{
	if (SpoutPieces.IsEmpty()) { return; }
	if (bSpoutIsEffect && bSpoutShown != bDrawn)
	{
		// ReplacesRetailSprites answers differently now: the native rows give way or come back on the next tick,
		// not the next client frame (#4327).
		UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	}
	bSpoutShown = bDrawn;
	for (UStaticMeshComponent* Piece : SpoutPieces)
	{
		if (IsValid(Piece) && Piece->IsVisible() != bSpoutShown) { Piece->SetVisibility(bSpoutShown); }
	}
	// Retail's program attaches on its own schedule: look for it until it is there. A pour has none.
	if (bSpoutIsEffect && !RetailSprites.IsValid() && GetOwner())
	{
		RetailSprites = FindRetailSprites();
	}
	if (UAcStaticParticleComponent* Program = RetailSprites.Get())
	{
		// Its emitters come and go with its script, so every one is told each time.
		for (const TPair<uint32, FAcStaticParticleEmitter>& Pair : Program->Emitters)
		{
			if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(bSpoutShown); }
		}
	}
}
