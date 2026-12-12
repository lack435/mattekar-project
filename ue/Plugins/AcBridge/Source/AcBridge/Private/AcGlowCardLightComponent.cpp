#include "AcGlowCardLightComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDarkVolume.h"
#include "AcDatRoomSurface.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFixtureOwnLight.h"
#include "AcGlowSphere.h"
#include "AcParticleGlowCard.h"
#include "AcParticles.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeTexture.h"
#include "AcStaticParticles.h"
#include "AcWorldPortalComponent.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "Util/AcFrameMath.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include <filesystem>
#include <vector>

// Each glow card mesh's colour: its texture's mean, weighted by brightness and alpha, at full
// value (measured from the DAT textures). Black is retail's darkness card. Unknown meshes are white.
static FLinearColor CardTint(uint32 GfxId)
{
	switch (GfxId)
	{
	case 0x01001749: case 0x0100205D: return FLinearColor(.46f, .66f, 1.f);   // blue
	case 0x0100192C: return FLinearColor(1.f, .10f, .75f);                  // magenta
	case 0x010016FD: return FLinearColor(1.f, .86f, .50f);                  // warm yellow
	case 0x01001748: case 0x0100272C: return FLinearColor(.46f, 1.f, .59f); // green
	case 0x0100192B: return FLinearColor(1.f, .53f, .10f);                  // orange
	case 0x0100174E: case 0x0100205E: return FLinearColor(1.f, .10f, .10f); // red
	case 0x0100205F: return FLinearColor(.85f, .22f, 1.f);                  // violet
	case 0x01001A6F: return FLinearColor::Black;                            // darkness
	default: return FLinearColor::White;
	}
}

// A card's colour from its own mesh's texture in the session's DATs (AcGlowCard::MeasureTint), so a
// card a custom DAT recolours or adds keeps its own colour (MATTEKAR-11: a warm card came out green).
// The table above stands in when there are no DATs to read (the retail backend) or the mesh does not
// decode. Each mesh is read once per DAT directory.
static FLinearColor ReadCardTint(const UWorld* World, uint32 GfxId)
{
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const FString* Directory = Reader ? Reader->FindNativeDatDirectory() : nullptr;
	if (!Directory || Directory->IsEmpty())
	{
		return CardTint(GfxId);
	}
	static FString MeasuredDirectory;
	static TMap<uint32, FLinearColor> Measured;
	if (MeasuredDirectory != *Directory)
	{
		MeasuredDirectory = *Directory;
		Measured.Reset();
	}
	if (const FLinearColor* Known = Measured.Find(GfxId))
	{
		return *Known;
	}
	FLinearColor Tint = CardTint(GfxId);
	const std::filesystem::path Portal(*(*Directory / TEXT("client_portal.dat")));
	std::vector<uint8> Bytes;
	AcCore::FDatGfxObjDrawing Drawing;
	AcCore::FDatGfxObjSurfaceData Surfaces;
	FAcRuntimeMaterialBindingData Binding;
	FAcRuntimeTextureData Texture;
	TArray<FColor> Texels;
	if (AcDatRoom::ReadPortalRecord(Portal, GfxId, Bytes) &&
		AcCore::DecodeDatGfxObjDrawing(Bytes.data(), Bytes.size(), Drawing, &Surfaces) && !Surfaces.Surfaces.empty() &&
		AcDatRoom::LoadSurface(Portal, Surfaces.Surfaces.front(), Binding, Texture) && Binding.TextureSourceId &&
		FAcRuntimeTexture::DecodeTexels(Texture, Texels) && AcGlowCard::MeasureTint(Texels, Tint))
	{
		UE_LOG(LogAcObjectMirror, Log, TEXT("Glow card 0x%08X: tint %s from its texture (table %s)"), GfxId, *Tint.ToString(),
			*CardTint(GfxId).ToString());
	}
	Measured.Add(GfxId, Tint);
	return Tint;
}

// Tuned live with the user in dungeons 02DF and 0117. The light lights the card's own corner, not
// the whole room (many cards share one), standing up off the floor (retail sets most cards on it);
// its source is wide, so it leaves no hot spot.
static constexpr float LumensPerSquareMetre = 3150.f;
static constexpr float ReachPerSize = .79f;
static constexpr float SourcePerSize = .3f;
static constexpr float RaisePerSize = .5f;
static constexpr float CeilingShare = .6f;
// The light grows with the card's area only up to a card this size: past it the light keeps that
// card's strength and spreads it over its wider reach. At full strength a 10 m card lit its whole
// room as brightly as a small card lights its corner, and Incunabula Vault's pale green ones bleached
// it (#4410). A volcano's stand-ins keep their own tuning (VolcanicSiteLightShare).
static constexpr float FullLightSizeCm = 600.f;
// A light stands its source's radius clear of any wall round it, so it never burns a spot into one
// (retail sets cards against walls, and a few into them): rays this many ways round, level and this
// far (radians) up and down, take up to this many steps away from what they hit. A hit whose surface
// faces more up or down than this is a floor or ceiling, which LightRaiseCm keeps it off. A step
// stops halfway to whatever stands ahead, so in a passage narrower than that clearance the light
// settles midway across it instead of passing through the far wall.
static constexpr int32 WallRays = 12;
static constexpr double WallRayPitch = .35;
static constexpr int32 WallSteps = 3;
static constexpr double WallNormalMaxZ = .7;
// The air is a dense, small glow round the spot: it works off AirPerSize of the card's size, each
// glow sphere about one and a half of that in radius, a little up off the floor, two drifting round.
static constexpr int32 GlowSpheres = 2;
static constexpr float AirPerSize = .35f;
static constexpr float GlowPerSize = 1.45f;
static constexpr float GlowOrbitPerSize = .5f;
static constexpr float GlowRaisePerSize = .15f;
static constexpr float GlowStrength = .054f;
// A glow card's glow belongs in the air round it, not on the walls: its light keeps this share of
// the tuned strength and its air this many times the tuned glow, and both are scaled so that every
// tint is as bright as magenta, the tint 02DF was tuned in (Rec. 709 luminance of the linear tint).
// At full light Incunabula Vault's pale green cards, two and a half times as bright, bleached its
// walls (#4410). A lightless fixture's halo, which is that fixture's only light, and a volcano's
// stand-ins keep their own tuning.
static constexpr float CardLightShare = .1f;
static constexpr float CardGlowShare = 3.f;
static constexpr float ReferenceTintLuminance = .2126f * 1.f + .7152f * .1f + .0722f * .75f;
// A darkness card stands in as its sprite did (AcDarkVolume): retail's darkness texture (0x06003E93) is
// black, at most 59/255 opaque in its middle and fading as 1 - d^2/R^2 to nothing 0.406 of its width
// from it, on a 1.45 x 1.4 m quad scaled by the particle's scale, so its darkness reaches this share of
// the card's size (re/offsets/particles.md). On retail's screen one card kept 77% of what was behind its
// middle and the eight stacked in 0058's shaft about a quarter. It counts only within its cell, as
// retail drew the card only where its cell shows. Black local fog at a fixed density kept about 1% through a 10 m card's
// middle and fogged whatever room it reached (#4635).
static constexpr float DarkPerSize = .58f;
// Retail blended the sprite into the displayed picture; ours multiplies linear light ahead of the
// tone curve, whose toe deepens a darkening about 1.6 times in a dungeon this dark (measured live
// against retail per card and per stack in 02DC and 0058, #4657). This share of the sprite's opacity
// darkens the displayed picture as retail's did.
static constexpr float DarkToneShare = .6f;
static constexpr float DarkOpacity = 59.f / 255.f * DarkToneShare;
// A card counts as within its cell's box this close outside it; one farther out (two in 0116) keeps
// its whole volume rather than lose it.
static constexpr float DarkCellSlackCm = 10.f;
static constexpr float DarkUnboundedCm = 1e9f;
// How fast the air's clock runs; radians per second round the spot; how far the glow breathes
// (each way), and how fast.
static constexpr double DriftRate = 2.5;
static constexpr double OrbitRate = .3;
static constexpr float Breath = .3f;
static constexpr double BreathRate = .35;
// Past this far from the camera the light and air fade out and the card stops ticking every frame;
// outdoors the air reaches as far as retail drew the card when that is farther (RetailReachCm).
static constexpr float FadeStartCm = 4500.f;
static constexpr float DrawDistanceCm = 6000.f;
static constexpr float FarTickSeconds = .25f;
// A fixture's light this close to a card makes the card that fixture's glow (in 0117 a candle's
// card hangs 2 m over it; a torch's sits on it).
static constexpr float GlowFixtureReachCm = 250.f;
static constexpr double FixtureSettleSeconds = 5.;
// A card this close to a world portal's root is that portal's halo (the meeting hall portals' card
// stands within 10 cm of it; a card a step away is a card of its own); how often it asks whether one stands there.
static constexpr float PortalReachCm = 30.f;
static constexpr double PortalCheckSeconds = .5;
// Outdoors a volcano's cards keep a light of their own (#3707): the 10 m cards ringing its rim faked
// the crater's heat seen from afar, so each stands in as a card this many times its size, its air a
// broad haze its light shows in, seen from that much farther off. So large, its air and light keep
// these shares of the tuned strength (tuned live on the 1554 rim), and its light stands this share of
// its size in toward the crater's middle: over the crater, not on the rim's outer face, where it burned
// a hot spot into the rock.
static constexpr float VolcanicSiteScale = 2.5f;
static constexpr float VolcanicSiteGlowShare = .15f;
static constexpr float VolcanicSiteLightShare = .3f;
static constexpr float VolcanicSiteInwardPerSize = .8f;

// Look development: multipliers on the tuned values above, read live (1 leaves them as tuned).
static TAutoConsoleVariable<float> CVarGlowStrength(TEXT("ac.GlowCards.Glow"), 1.f,
	TEXT("Multiplier on the glow card stand-ins' glowing air (UAcGlowCardLightComponent)."));
static TAutoConsoleVariable<float> CVarGlowDark(TEXT("ac.GlowCards.Dark"), 1.f,
	TEXT("Multiplier on how dark the darkness cards' stand-ins (black fog) are."));
static TAutoConsoleVariable<float> CVarGlowDrift(TEXT("ac.GlowCards.Drift"), 1.f,
	TEXT("Multiplier on how fast the glow card stand-ins' air drifts and breathes."));
static TAutoConsoleVariable<float> CVarGlowLight(TEXT("ac.GlowCards.Light"), 1.f,
	TEXT("Multiplier on the glow card stand-ins' light intensity."));
static TAutoConsoleVariable<float> CVarGlowReach(TEXT("ac.GlowCards.Reach"), 1.f,
	TEXT("Multiplier on how far the glow card stand-ins' light reaches (its attenuation radius), apart from the air."));
static TAutoConsoleVariable<float> CVarGlowSize(TEXT("ac.GlowCards.Size"), 1.f,
	TEXT("Multiplier on the size of the glow card stand-ins' air and the reach of their light."));

static float Tuned(const TAutoConsoleVariable<float>& Variable)
{
	return FMath::Max(0.f, Variable.GetValueOnGameThread());
}

UAcGlowCardLightComponent::UAcGlowCardLightComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = FarTickSeconds;
}

void UAcGlowCardLightComponent::Attach(UAcStaticParticleComponent& Program)
{
	// The volcanic sites are the world streamer's, built from the terrain when the world loads; looked up
	// only for an outdoor card that could have one.
	AttachWithSites(Program, [&Program](uint32 LandblockWord) -> const FAcVolcanicGroundEnvelope*
	{
		const UWorld* World = Program.GetWorld();
		const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
		return Streamer ? Streamer->FindVolcanicGroundEnvelope(LandblockWord) : nullptr;
	});
}

void UAcGlowCardLightComponent::AttachWithSites(UAcStaticParticleComponent& Program,
	TFunctionRef<const FAcVolcanicGroundEnvelope*(uint32 LandblockWord)> FindSite)
{
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	// A program replaced on the actor (its setup changed) takes the stand-in with it.
	if (UAcGlowCardLightComponent* Existing = Actor->FindComponentByClass<UAcGlowCardLightComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	// Every card, indoors or out; a lightless fixture's halo only indoors (outdoors a fixture's own
	// remaster carries its glow). Outdoors a card off a volcano is its air alone (#3724).
	const bool bInterior = (Program.ParentCellId & 0xFFFF) >= 0x100;
	if (!Program.bGlowCard && !(Program.bGlowFixture && bInterior)) { return; }
	const uint32 LandblockWord = Program.ParentCellId >> 16;
	const FAcVolcanicGroundEnvelope* Site = (!bInterior && !AcWorldStreamerPrivate::IsVolcanicStudyLandblock(LandblockWord))
		? FindSite(LandblockWord) : nullptr;
	UAcGlowCardLightComponent* Component = NewObject<UAcGlowCardLightComponent>(Actor);
	Component->Source = &Program;
	Component->bFixture = Program.bGlowFixture;
	Component->bOutdoor = !bInterior;
	Component->bAirOnly = !bInterior && !Site;
	if (Site)
	{
		Component->Scale = VolcanicSiteScale;
		Component->GlowShare = VolcanicSiteGlowShare;
		Component->LightShare = VolcanicSiteLightShare;
		Component->bTowardCrater = true;
		Component->CraterAcM = FVector2D(Site->CenterXcm * 0.01f, -Site->CenterYcm * 0.01f);
	}
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

bool UAcGlowCardLightComponent::ReadCard()
{
	const FAcParticleSetupProgram* Setup = Source->Programs ? Source->Programs->Setups.Find(Source->SetupId) : nullptr;
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	if (!Setup || !Assets) { return false; }
	// A fixture's program draws its flame or sparks too: the sprite to stand in for is its glow.
	const FAcParticleOperation* Operation = AcGlowCard::FindGlow(*Source->Programs, Setup->DefaultScript,
		[Assets](uint32 GfxId) { return Assets->GetParticleDrawPolicy(GfxId).FacingMode; });
	const FAcEmitterSpec* Spec = Operation ? Source->Programs->EmitterInfos.Find(Operation->EmitterInfo) : nullptr;
	if (!Spec) { return false; }
	Tint = ReadCardTint(GetWorld(), Spec->GfxId);
	bDark = Tint == FLinearColor::Black;
	if (!bDark && !bFixture && !bTowardCrater)
	{
		const float Even = EvenTintShare(Tint);
		LightShare = CardLightShare * Even;
		GlowShare = CardGlowShare * Even;
	}
	const float CardScale = FMath::Max(Spec->StartScale, Spec->FinalScale);
	SizeCm = CardScale * 100.f * Scale;
	AirDrawCm = DrawDistanceCm * Scale;
	if (bOutdoor)
	{
		AirDrawCm = FMath::Max(AirDrawCm, RetailReachCm(Assets->GetParticleDrawPolicy(Spec->GfxId), CardScale));
	}
	// The hook's offset in AC metres, into UE: (x, -y, z) x 100.
	OffsetCm = FVector(Operation->Offset.X, -Operation->Offset.Y, Operation->Offset.Z) * 100.;
	const FVector Here = Source->GetComponentLocation();
	Seed = FMath::Frac(Here.X * .00137 + Here.Y * .00211 + Here.Z * .00073) * 100.;
	return true;
}

float UAcGlowCardLightComponent::RetailReachCm(const FAcParticleDrawPolicy& Policy, float CardScale)
{
	// Past a level's ideal distance (the neutral degrade bias) retail moved on to the next; the card
	// drew until the level after its last drawn one, the terminal empty one.
	for (int32 Index = Policy.DegradeLevels.Num() - 1; Index >= 0; --Index)
	{
		if (Policy.DegradeLevels[Index].GfxId != 0)
		{
			return Policy.DegradeLevels[Index].IdealDistance * CardScale * 100.f;
		}
	}
	return 0.f;
}

float UAcGlowCardLightComponent::EvenTintShare(const FLinearColor& Tint)
{
	const float Luminance = .2126f * Tint.R + .7152f * Tint.G + .0722f * Tint.B;
	return Luminance > KINDA_SMALL_NUMBER ? ReferenceTintLuminance / Luminance : 1.f;
}

float UAcGlowCardLightComponent::LightRaiseCm() const
{
	// Retail sets most cards on the floor (594 of 598 in dungeon 02DF): a light there burned a hot
	// spot into it. It stands half the card's size over the floor, so a card set up off the floor
	// (over a candle, say) raises it less or not at all, and no more than CeilingShare of the way
	// to the ceiling over the card, so a low room keeps it under its roof.
	const FVector Base = Source->GetComponentTransform().TransformPosition(OffsetCm);
	const float OverFloor = SizeCm * RaisePerSize;
	FHitResult Hit;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcGlowCardCeiling), true, GetOwner());
	float Wanted = OverFloor;
	if (GetWorld()->LineTraceSingleByChannel(Hit, Base + FVector(0, 0, 10), Base - FVector(0, 0, OverFloor), ECC_Camera, Query))
	{
		Wanted = FMath::Max(0.f, OverFloor - static_cast<float>(Hit.Distance - 10.));
	}
	else
	{
		Wanted = 0.f;
	}
	if (Wanted > 0.f && GetWorld()->LineTraceSingleByChannel(Hit, Base + FVector(0, 0, 10),
		Base + FVector(0, 0, Wanted / CeilingShare), ECC_Camera, Query))
	{
		return FMath::Min(Wanted, static_cast<float>(Hit.Distance + 10.) * CeilingShare);
	}
	return Wanted;
}

FVector UAcGlowCardLightComponent::ClearOfWalls(const FVector& At, float WantedCm, float& OutClearCm) const
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcGlowCardWalls), true, GetOwner());
	FVector Here = At;
	for (int32 Step = 0;; ++Step)
	{
		float Nearest = WantedCm;
		FVector Away = FVector::ZeroVector;
		for (int32 Ray = 0; Ray < WallRays; ++Ray)
		{
			const double Yaw = UE_DOUBLE_TWO_PI * Ray / WallRays;
			for (const double Pitch : {-WallRayPitch, 0., WallRayPitch})
			{
				const FVector Direction(FMath::Cos(Yaw) * FMath::Cos(Pitch), FMath::Sin(Yaw) * FMath::Cos(Pitch), FMath::Sin(Pitch));
				FHitResult Hit;
				if (!GetWorld()->LineTraceSingleByChannel(Hit, Here, Here + Direction * WantedCm, ECC_Camera, Query) ||
					FMath::Abs(Hit.ImpactNormal.Z) > WallNormalMaxZ)
				{
					continue;
				}
				Nearest = FMath::Min(Nearest, static_cast<float>(Hit.Distance));
				Away -= FVector(Direction.X, Direction.Y, 0.) * (WantedCm - Hit.Distance);
			}
		}
		OutClearCm = Nearest;
		if (Step == WallSteps || Nearest >= WantedCm || Away.SizeSquared2D() < 1.)
		{
			return Here;
		}
		const FVector Direction = Away.GetSafeNormal2D();
		double Move = WantedCm - Nearest;
		FHitResult Ahead;
		if (GetWorld()->LineTraceSingleByChannel(Ahead, Here, Here + Direction * (Move + WantedCm), ECC_Camera, Query))
		{
			Move = FMath::Min(Move, (Ahead.Distance - Nearest) * .5);
			// A wall the rays round it passed between (a post) can stand nearer than any they hit.
			if (FMath::Abs(Ahead.ImpactNormal.Z) <= WallNormalMaxZ)
			{
				OutClearCm = FMath::Min(OutClearCm, static_cast<float>(Ahead.Distance));
			}
		}
		if (Move < 1.)
		{
			return Here;
		}
		Here += Direction * Move;
	}
}

float UAcGlowCardLightComponent::TunedLumens() const
{
	const float LitSizeCm = bTowardCrater ? SizeCm : FMath::Min(SizeCm, FullLightSizeCm);
	return LumensPerSquareMetre * FMath::Square(LitSizeCm / 100.f) * LightShare;
}

FBox UAcGlowCardLightComponent::DarkClip(const FVector& Card, const FBox* Cell)
{
	if (Cell && Cell->ExpandBy(DarkCellSlackCm).IsInsideOrOn(Card))
	{
		return *Cell;
	}
	return FBox(FVector(-DarkUnboundedCm), FVector(DarkUnboundedCm));
}

bool UAcGlowCardLightComponent::FindDarkCell(FBox& OutCell) const
{
	const UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	const AActor* Shell = Streamer ? Streamer->FindEnvCellShellActor(Source->ParentCellId) : nullptr;
	const UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh)
	{
		return false;
	}
	OutCell = Mesh->Bounds.GetBox();
	return true;
}

void UAcGlowCardLightComponent::Present(bool bShown, bool bAir)
{
	if (bShown && bAir && !bDark && Glows.Num() < GlowSpheres)
	{
		while (Glows.Num() < GlowSpheres)
		{
			UStaticMeshComponent* Glow = AcGlowSphere::Create(*GetOwner(), *Source);
			if (!Glow) { break; }
			Glow->SetAbsolute(false, false, true);
			Glow->SetRelativeLocation(OffsetCm);
			Glow->RegisterComponent();
			Glows.Add(Glow);
		}
	}
	if (bShown && bAir && bDark && bDarkCellRead && !Dark)
	{
		Dark = AcDarkVolume::Create(*GetOwner(), *Source);
		if (Dark)
		{
			Dark->SetAbsolute(false, false, true);
			Dark->SetRelativeLocation(OffsetCm);
			Dark->RegisterComponent();
		}
	}
	if (bShown && !Light && !bDark && !bAirOnly)
	{
		Light = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Light);
		Light->SetupAttachment(Source);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(OffsetCm + FVector(0, 0, LightRaiseCm()));
		Light->SetLightColor(Tint);
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetAttenuationRadius(SizeCm * ReachPerSize);
		Light->SetSourceRadius(SizeCm * SourcePerSize);
		Light->SetCastShadows(false);
		Light->SetVolumetricScatteringIntensity(0.f);
		Light->bAffectTranslucentLighting = false;
		Light->MaxDrawDistance = DrawDistanceCm * Scale;
		Light->MaxDistanceFadeRange = (DrawDistanceCm - FadeStartCm) * Scale;
		Light->RegisterComponent();
		if (!bTowardCrater)
		{
			const float SourceCm = SizeCm * SourcePerSize;
			float ClearCm = SourceCm;
			Light->SetWorldLocation(ClearOfWalls(Light->GetComponentLocation(), SourceCm, ClearCm));
			Light->SetSourceRadius(ClearCm);
		}
		else
		{
			const FVector Crater = AcUtil::AcWorldToUe(FVector(CraterAcM.X, CraterAcM.Y, 0.), GetWorld());
			const FVector At = Light->GetComponentLocation();
			const FVector2D Toward(Crater.X - At.X, Crater.Y - At.Y);
			const double Pull = FMath::Min(Toward.Size(), static_cast<double>(SizeCm * VolcanicSiteInwardPerSize));
			Light->SetWorldLocation(At + FVector(Toward.GetSafeNormal() * Pull, 0.));
		}
	}
	for (UStaticMeshComponent* Glow : Glows)
	{
		if (IsValid(Glow)) { Glow->SetVisibility(bShown && bAir); }
	}
	if (Dark) { Dark->SetVisibility(bShown && bAir); }
	if (Light) { Light->SetVisibility(bShown); }
}

void UAcGlowCardLightComponent::Animate(double Seconds, float Fade)
{
	const double Clock = (Seconds + Seed) * DriftRate * Tuned(CVarGlowDrift);
	const float Size = SizeCm * Tuned(CVarGlowSize);
	const float Air = Size * AirPerSize;
	float Mean = 0.f;
	for (int32 Index = 0; Index < Glows.Num(); ++Index)
	{
		UStaticMeshComponent* Glow = Glows[Index];
		if (!IsValid(Glow)) { continue; }
		// Each sphere circles the spot at its own pace and height, so the glow keeps changing shape.
		const double Angle = Clock * OrbitRate * (1. + .37 * Index) + Index * 2.1;
		const double Orbit = Air * GlowOrbitPerSize * (.6 + .4 * AcAuthoredProp::Noise(Clock * .2, Index * 13. + Seed));
		const double Bob = Air * (GlowRaisePerSize + .1 * FMath::Sin(Clock * .5 + Index * 1.7));
		const float Radius = Air * GlowPerSize;
		Glow->SetRelativeLocation(OffsetCm + FVector(FMath::Cos(Angle) * Orbit, FMath::Sin(Angle) * Orbit, Bob));
		const float Swell = 1.f + Breath * (2.f * static_cast<float>(AcAuthoredProp::Noise(Clock * BreathRate, Index * 7. + Seed)) - 1.f);
		Mean += Swell;
		// Two spheres overlap: each carries half the glow.
		const FLinearColor Colour = Tint * (GlowStrength * GlowShare * Tuned(CVarGlowStrength) * Swell * Fade / Glows.Num());
		AcGlowSphere::SetShape(*Glow, Radius, Colour, static_cast<float>(Seed) + Index * 3.7f);
		AcGlowSphere::SetDrift(*Glow, Clock);
	}
	if (Dark)
	{
		AcDarkVolume::SetShape(*Dark, SizeCm * DarkPerSize * Tuned(CVarGlowSize),
			DarkCell.ShiftBy(Source->GetComponentLocation()), DarkOpacity * Tuned(CVarGlowDark) * Fade);
	}
	if (Light)
	{
		const float Breathing = Glows.Num() > 0 ? Mean / Glows.Num() : 1.f;
		Light->SetIntensity(TunedLumens() * Tuned(CVarGlowLight) * (.85f + .15f * Breathing));
		Light->SetAttenuationRadius(Size * ReachPerSize * Tuned(CVarGlowReach));
	}
}

void UAcGlowCardLightComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	if (!bRead && !(bRead = ReadCard())) { return; }
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	FVector Camera = FVector::ZeroVector;
	const UAcEffectsDomain* Effects = Source->Effects.Get();
	// Without a view this frame the card counts as out of sight.
	const double Distance = Effects && Effects->GetParticleViewCamera(Camera) ?
		FVector::Distance(Camera, Source->GetComponentLocation()) : TNumericLimits<double>::Max();
	// A card on a world portal's spot was that portal's halo (MATTEKAR-7: a green glow filled a meeting
	// hall portal's doorway): the portal's own effect stands in for it while one stands there. The
	// portal is a server object that can arrive long after the room's statics, and leave again, so the
	// card keeps asking, at a walking pace.
	const double Now = GetWorld()->GetTimeSeconds();
	if (!bDark && Now >= NextPortalCheckSeconds)
	{
		bOnPortal = UAcWorldPortalComponent::IsNear(*GetWorld(),
			Source->GetComponentTransform().TransformPosition(OffsetCm), PortalReachCm);
		NextPortalCheckSeconds = Now + PortalCheckSeconds;
	}
	// A fixture whose remastered presentation brings its own light, or burns the kit's fire (a burning
	// frame, a brazier), needs no stand-in while it does.
	const bool bShown = Distance < AirDrawCm && Assets && !bOnPortal &&
		!AcGlowCard::AreShown(Assets->GetRequestedEffectsRendition()) && Source->IsCellEligible() &&
		!(bFixture && (FAcFixtureOwnLight::IsLighting(*GetOwner()) || UAcFireComponent::IsBurning(*GetOwner())));
	// A card on a lit fixture (over a candle, round a torch) was that fixture's glow: its own light
	// stands in for it. A room places its statics over several frames, so the card asks again
	// until a few seconds after it was read, and once more as it first comes into view. A fixture's
	// own halo stands in for that lightless fixture, whatever burns beside it.
	if (FixtureCheckUntilSeconds < 0.) { FixtureCheckUntilSeconds = Now + FixtureSettleSeconds; }
	if (!bFixture && !bDark && Effects && (Now < FixtureCheckUntilSeconds || (bShown && !bFixtureChecked)))
	{
		bFixtureChecked |= bShown;
		if (Effects->HasFixtureLightNear(Source->GetComponentTransform().TransformPosition(OffsetCm), GlowFixtureReachCm))
		{
			DestroyComponent();
			return;
		}
	}
	// A darkness card's volume counts only within its cell, once its room has placed its shell (or has
	// had time to). The box is kept relative to the program, which moves with the world's origin.
	if (bDark && bShown && !bDarkCellRead)
	{
		FBox Cell(ForceInit);
		const bool bFoundCell = FindDarkCell(Cell);
		if (bFoundCell || Now >= FixtureCheckUntilSeconds)
		{
			DarkCell = DarkClip(Source->GetComponentTransform().TransformPosition(OffsetCm), bFoundCell ? &Cell : nullptr)
				.ShiftBy(-Source->GetComponentLocation());
			bDarkCellRead = true;
		}
	}
	const float Fade = 1.f - FMath::SmoothStep(AirDrawCm * (FadeStartCm / DrawDistanceCm), AirDrawCm, static_cast<float>(Distance));
	Present(bShown, Fade > 0.f);
	// Drift every frame only while it can be seen.
	SetComponentTickInterval(bShown ? 0.f : FarTickSeconds);
	if (bShown) { Animate(GetWorld()->GetTimeSeconds(), Fade); }
}

void UAcGlowCardLightComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (IsValid(Light)) { Light->DestroyComponent(); }
	if (IsValid(Dark)) { Dark->DestroyComponent(); }
	for (UStaticMeshComponent* Glow : Glows)
	{
		if (IsValid(Glow)) { Glow->DestroyComponent(); }
	}
	Light = nullptr;
	Dark = nullptr;
	Glows.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
