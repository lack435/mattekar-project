#include "AcFireComponent.h"

#include "AcFireProfiles.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldPick.h"
#include "AcWorldTeardownHelpers.h"
#include "Algo/AnyOf.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

const FName UAcFireComponent::ShelteredActorTag(TEXT("MattekarFireSheltered"));

static const TCHAR* const FireRoot = TEXT("/Game/Mattekar/RuntimeContent/Effects/Fire/");
static const TCHAR* const BoxMeshPath = TEXT("/Engine/BasicShapes/Cube");
static const TCHAR* const CardMeshPath = TEXT("/Engine/BasicShapes/Plane");
static const TCHAR* const MaterialNames[] = {
	TEXT("M_AcFireVolume"), TEXT("M_AcFireTongue"), TEXT("M_AcFireEmber"), TEXT("M_AcFireSmoke"), TEXT("M_AcFireHaze")};
enum class EFireMaterial : uint8 { Volume, Tongue, Ember, Smoke, Haze };
// Where no surface stops the camera this close overhead, the fire is open to the sky.
static constexpr float OpenCeilingCm = 400.f;
static constexpr float CeilingSearchCm = 700.f;
// How often a burning fire looks overhead again; a found surface moves the smoke only past this much.
static constexpr float CeilingTraceSeconds = 1.f;
// How often an unlit replaced flame looks for its stand-in being shown (#4568).
static constexpr float UnlitPollSeconds = .25f;
static constexpr float CeilingToleranceCm = 2.f;
// The share of a smoke card that AcFireSmoke (AcFire.ush) draws: its fade ends at .92.
static constexpr float SmokeVisibleShare = .92f;
// The volume's box around the fire: the warp pushes gas past the fuel's edge and the
// tallest puffs past the mean flame height (AcFire.ush skips the empty space).
static constexpr float BoxAcross = 1.45f;
static constexpr float BoxUp = 1.55f;
// The furthest wind moves a flame, as a share of its height, either way: AcFireFlameLean, pushed by
// the strongest gust (AcFireFlameGust * AcFireGustLimit), times AcFireFlameLeanReach squared
// (AcFire.ush). A burning fire's box holds it.
static constexpr float BoxLeanShare = .28f * (1.f + .5f * 1.2f) * 1.1f * 1.1f;
// A replaced flame's own light sits within a fixture's reach of it (a wall torch's, 20 cm).
static constexpr float FixtureLightReachCm = 120.f;

static UMaterialInterface* FireMaterial(EFireMaterial Material)
{
	return AcTownDecorationAssets::Resolve<UMaterialInterface>(
		FString(FireRoot) + MaterialNames[static_cast<int32>(Material)]);
}

UAcFireComponent::UAcFireComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	// The volume box and the shader-placed cards are drawn art, not the fixture's shape; every piece
	// rides this component, so the pick leaves them all out and picks the fixture by its own meshes.
	ComponentTags.Add(AcWorldPick::NoPickTag);
}

TArray<FSoftObjectPath> UAcFireComponent::AssetPaths()
{
	TArray<FSoftObjectPath> Paths{AcTownDecorationAssets::ObjectPath(BoxMeshPath), AcTownDecorationAssets::ObjectPath(CardMeshPath)};
	for (const TCHAR* Name : MaterialNames)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(FireRoot) + Name));
	}
	return Paths;
}

bool UAcFireComponent::AreAssetsReady()
{
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		if (!Path.ResolveObject()) { return false; }
	}
	return true;
}

UAcFireComponent* UAcFireComponent::Attach(USceneComponent& Frame, const FTransform& Placement, const AcFire::FProfile& Profile,
	EAcFireCeiling CeilingSource)
{
	AActor* Owner = Frame.GetOwner();
	if (!Owner || !AreAssetsReady()) { return nullptr; }
	UAcFireComponent* Fire = NewObject<UAcFireComponent>(Owner);
	Fire->CeilingSource = CeilingSource;
	Owner->AddInstanceComponent(Fire);
	Fire->SetupAttachment(&Frame);
	// The fixture's turn carries over (the box and cards turn with it); its scale does not.
	Fire->SetRelativeTransform(FTransform(Placement.GetRotation(), Placement.TransformPosition(Profile.Base)));
	Fire->RegisterComponent();
	Fire->Build(Profile);
	Fire->SetLit(false);
	return Fire;
}

bool UAcFireComponent::ReplaceFlame(UStaticMeshComponent& StandIn, const AcFire::FProfile& Profile, EAcFireCeiling CeilingSource)
{
	TArray<FTransform> Placements;
	if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&StandIn))
	{
		for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
		{
			Instances->GetInstanceTransform(Index, Placements.AddDefaulted_GetRef(), false);
		}
	}
	else { Placements.Add(FTransform::Identity); }
	if (Placements.IsEmpty() || !StandIn.GetOwner() || !AreAssetsReady()) { return false; }
	for (const FTransform& Placement : Placements)
	{
		// The cards, embers and smoke are sized in world centimetres by their shaders, so the
		// fire takes its stand-in's scale through its profile, not through its transform.
		const float Scale = static_cast<float>(StandIn.GetComponentScale().GetAbsMax() * Placement.GetScale3D().GetAbsMax());
		UAcFireComponent* Fire = Attach(StandIn, Placement, FMath::IsNearlyEqual(Scale, 1.f) ? Profile : AcFire::Scaled(Profile, Scale),
			CeilingSource);
		// Its relative scale is already one: recompute the transform, not just the flag.
		Fire->SetUsingAbsoluteScale(true);
		Fire->UpdateComponentToWorld();
		Fire->StandIn = &StandIn;
		Fire->bReplacesFlame = true;
		Fire->SetComponentTickEnabled(true);
	}
	// Out of every view, its visibility untouched: that stays the owner's, and the fires' signal.
	StandIn.SetRenderInMainPass(false);
	StandIn.SetRenderInDepthPass(false);
	StandIn.SetVisibleInRayTracing(false);
	return true;
}

void UAcFireComponent::Retire(USceneComponent& StandIn)
{
	for (USceneComponent* Child : TArray<TObjectPtr<USceneComponent>>(StandIn.GetAttachChildren()))
	{
		if (UAcFireComponent* Fire = Cast<UAcFireComponent>(Child)) { Fire->DestroyComponent(); }
	}
}

UStaticMeshComponent* UAcFireComponent::AddPiece(UStaticMesh& Mesh, UMaterialInterface& Material, const FTransform& Relative,
	bool bShaderPlaced, int32 Instances)
{
	UStaticMeshComponent* Piece = Instances > 0
		? NewObject<UInstancedStaticMeshComponent>(GetOwner())
		: NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Piece);
	Piece->SetupAttachment(this);
	Piece->SetRelativeTransform(Relative);
	Piece->SetMobility(EComponentMobility::Movable);
	Piece->SetStaticMesh(&Mesh);
	Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Piece->SetCollisionResponseToAllChannels(ECR_Ignore);
	AcUtil::OptOutOfCameraCollision(*Piece);
	Piece->SetGenerateOverlapEvents(false);
	Piece->SetCanEverAffectNavigation(false);
	// Light, not a surface: it neither shadows nor lights the room (the fixture light does).
	Piece->SetCastShadow(false);
	Piece->bAffectDistanceFieldLighting = false;
	// The cards, smoke and embers are placed by the vertex shader, well outside the plane.
	Piece->SetBoundsScale(bShaderPlaced ? 8.f : 1.f);
	Piece->ComponentTags.Add(TEXT("MattekarFireKit"));
	Piece->SetMaterial(0, &Material);
	Piece->RegisterComponent();
	if (UInstancedStaticMeshComponent* Swarm = Cast<UInstancedStaticMeshComponent>(Piece))
	{
		// Every ember stands on the fuel base; the shader places each from its per-instance random.
		TArray<FTransform> Base;
		Base.Init(FTransform::Identity, Instances);
		Swarm->AddInstances(Base, false);
	}
	Pieces.Add(Piece);
	return Piece;
}

void UAcFireComponent::Build(const AcFire::FProfile& Profile)
{
	UStaticMesh* Box = AcTownDecorationAssets::Resolve<UStaticMesh>(BoxMeshPath);
	UStaticMesh* Card = AcTownDecorationAssets::Resolve<UStaticMesh>(CardMeshPath);
	check(Box && Card);
	EmberHeightCm = Profile.EmberHeightCm;
	SmokeHeightCm = Profile.SmokeHeightCm;
	FlameHeight = Profile.FlameHeight;
	bFlameInGlass = Profile.bFlameInGlass;
	const float Seed = PlacementSeed();
	const float Shift = FMath::Frac(Seed * .618f);

	const FVector BoxSize(Profile.Footprint.X * BoxAcross, Profile.Footprint.Y * BoxAcross, Profile.FlameHeight * BoxUp);
	StillBoxSize = BoxSize;
	VolumeBox = AddPiece(*Box, *FireMaterial(EFireMaterial::Volume),
		FTransform(FQuat::Identity, FVector(0, 0, BoxSize.Z * .5f), BoxSize / 100.f), false);
	UMaterialInstanceDynamic* Volume = VolumeBox->CreateAndSetMaterialInstanceDynamic(0);
	Volume->SetScalarParameterValue(TEXT("Width"), Profile.Footprint.X);
	Volume->SetScalarParameterValue(TEXT("Depth"), Profile.Footprint.Y);
	Volume->SetScalarParameterValue(TEXT("FlameHeight"), Profile.FlameHeight);
	Volume->SetScalarParameterValue(TEXT("Seed"), Profile.Seed + Seed);
	Volume->SetScalarParameterValue(TEXT("Heat"), Profile.FlameHeat);
	Volume->SetVectorParameterValue(TEXT("BoxSize"), FLinearColor(BoxSize.X, BoxSize.Y, BoxSize.Z, 0.f));
	Volume->SetVectorParameterValue(TEXT("Tint"), Profile.Tint);
	FlameMaterials.Add(Volume);

	for (const AcFire::FTongueCard& Tongue : Profile.Tongues)
	{
		UMaterialInstanceDynamic* Material = AddPiece(*Card, *FireMaterial(EFireMaterial::Tongue),
			FTransform(Tongue.Offset + FVector(0, 0, Profile.TongueRise)), true)->CreateAndSetMaterialInstanceDynamic(0);
		Material->SetScalarParameterValue(TEXT("CardWidth"), Tongue.Width);
		Material->SetScalarParameterValue(TEXT("CardHeight"), Tongue.Width * Profile.TongueAspect);
		Material->SetScalarParameterValue(TEXT("FlameHeight"), Profile.FlameHeight);
		Material->SetScalarParameterValue(TEXT("BaseHeight"), static_cast<float>(Tongue.Offset.Z) + Profile.TongueRise);
		Material->SetScalarParameterValue(TEXT("Playback"), Profile.TonguePlayback);
		Material->SetScalarParameterValue(TEXT("Heat"), Profile.FlameHeat);
		Material->SetScalarParameterValue(TEXT("Phase"), FMath::Frac(Tongue.Phase + Shift));
		Material->SetScalarParameterValue(TEXT("BaseFade"), Profile.TongueBaseFade);
		Material->SetVectorParameterValue(TEXT("Tint"), Profile.Tint);
		FlameMaterials.Add(Material);
	}

	auto Swarm = [&](int32 Count, float Size, float Brightness, bool bPop)
	{
		if (Count <= 0) { return; }
		UMaterialInstanceDynamic* Material = AddPiece(*Card, *FireMaterial(EFireMaterial::Ember), FTransform::Identity, true, Count)
			->CreateAndSetMaterialInstanceDynamic(0);
		Material->SetScalarParameterValue(TEXT("Width"), Profile.Footprint.X);
		Material->SetScalarParameterValue(TEXT("Depth"), Profile.Footprint.Y);
		Material->SetScalarParameterValue(TEXT("FlameHeight"), Profile.FlameHeight);
		Material->SetScalarParameterValue(TEXT("Size"), Size);
		Material->SetScalarParameterValue(TEXT("Brightness"), Brightness);
		Material->SetScalarParameterValue(TEXT("FireSeed"), Profile.Seed + Seed);
		Material->SetScalarParameterValue(TEXT("Share"), bPop ? 1.f : Profile.EmberShare);
		Material->SetScalarParameterValue(TEXT("Rise"), Profile.EmberRise);
		Material->SetScalarParameterValue(TEXT("Pop"), bPop ? 1.f : 0.f);
		Material->SetScalarParameterValue(TEXT("PopPeriod"), Profile.PopPeriodSeconds);
		Material->SetScalarParameterValue(TEXT("PopChance"), Profile.PopChance);
		Material->SetVectorParameterValue(TEXT("Tint"), Profile.Tint);
		SwarmMaterials.Add(Material);
	};
	Swarm(Profile.EmberCount, Profile.EmberSize, Profile.EmberBrightness, false);
	Swarm(Profile.PopCount, Profile.PopSize, Profile.PopBrightness, true);

	for (const AcFire::FSmokeCard& Smoke : Profile.Smoke)
	{
		UMaterialInstanceDynamic* Material = AddPiece(*Card, *FireMaterial(EFireMaterial::Smoke), FTransform(Smoke.Offset), true)
			->CreateAndSetMaterialInstanceDynamic(0);
		Material->SetScalarParameterValue(TEXT("CardWidth"), Smoke.Width);
		Material->SetScalarParameterValue(TEXT("Phase"), Smoke.Phase + Seed);
		Material->SetScalarParameterValue(TEXT("Speed"), Smoke.Speed);
		Material->SetScalarParameterValue(TEXT("Density"), Profile.SmokeDensity);
		SmokeMaterials.Add(Material);
		SmokeBases.Add(static_cast<float>(Smoke.Offset.Z));
	}
	if (Profile.HazeDiameter > 0.f)
	{
		Haze = AddPiece(*Card, *FireMaterial(EFireMaterial::Haze),
			FTransform(FQuat::Identity, FVector::ZeroVector, FVector(Profile.HazeDiameter / 100.f)), false);
		Haze->CreateAndSetMaterialInstanceDynamic(0)->SetScalarParameterValue(TEXT("Density"), Profile.HazeDensity);
	}
	RefreshCeiling();
}

void UAcFireComponent::RefreshCeiling()
{
	CeilingTraceCooldown = CeilingTraceSeconds;
	const float Found = FindCeiling();
	// The first trace always applies: no surface is found below the trace's 40 cm start.
	if (FMath::IsNearlyEqual(Found, Ceiling, CeilingToleranceCm)) { return; }
	Ceiling = Found;
	// Each column runs up to the ceiling and thins out before it: AcFireSmoke draws nothing past
	// SmokeVisibleShare of its card, so the card ends where that share meets the ceiling, however
	// low (a landing 70 cm over a torch, #3651).
	for (int32 Index = 0; Index < SmokeMaterials.Num(); ++Index)
	{
		const float PlumeHeight = SmokeHeightCm > 0.f ? FMath::Min(Ceiling, SmokeHeightCm) : Ceiling;
		SmokeMaterials[Index]->SetScalarParameterValue(TEXT("CardHeight"),
			FMath::Max(1.f, (PlumeHeight - SmokeBases[Index]) / SmokeVisibleShare));
	}
	for (UMaterialInstanceDynamic* Material : SwarmMaterials)
	{
		Material->SetScalarParameterValue(TEXT("Ceiling"),
			EmberHeightCm > 0.f ? FMath::Min(Ceiling - 5.f, EmberHeightCm) : Ceiling - 5.f);
	}
	// Smoke pools only where something overhead stops it.
	if (Haze)
	{
		Haze->SetRelativeLocation(FVector(0, 0, Ceiling - 12.f));
		Haze->SetVisibility(IsPieceShown(*Haze));
	}
}

void UAcFireComponent::RefreshWindExposure()
{
	const float Exposure = GetOwner()->ActorHasTag(ShelteredActorTag) ? 0.f : 1.f;
	for (const TArray<TObjectPtr<UMaterialInstanceDynamic>>* Materials : {&SmokeMaterials, &SwarmMaterials})
	{
		for (UMaterialInstanceDynamic* Material : *Materials)
		{
			Material->SetScalarParameterValue(TEXT("WindExposure"), Exposure);
		}
	}
	const float FlameExposure = bFlameInGlass ? 0.f : Exposure;
	for (UMaterialInstanceDynamic* Material : FlameMaterials)
	{
		Material->SetScalarParameterValue(TEXT("WindExposure"), FlameExposure);
	}
	// A still flame keeps the small box: raymarching the room for a lean is not free.
	const float Lean = FlameExposure * FlameHeight * BoxLeanShare * 2.f;
	const FVector BoxSize = StillBoxSize + FVector(Lean, Lean, 0.f);
	VolumeBox->SetRelativeScale3D(BoxSize / 100.f);
	UMaterialInstanceDynamic* Volume = FlameMaterials[0];
	Volume->SetVectorParameterValue(TEXT("BoxSize"), FLinearColor(BoxSize.X, BoxSize.Y, BoxSize.Z, 0.f));
	const float Yaw = FMath::DegreesToRadians(static_cast<float>(GetComponentRotation().Yaw));
	Volume->SetScalarParameterValue(TEXT("BoxYawCos"), FMath::Cos(Yaw));
	Volume->SetScalarParameterValue(TEXT("BoxYawSin"), FMath::Sin(Yaw));
}

bool UAcFireComponent::IsPieceShown(const UPrimitiveComponent& Piece) const
{
	return bLit && (&Piece != Haze || Ceiling < OpenCeilingCm);
}

float UAcFireComponent::FindCeiling() const
{
	const UWorld* World = GetWorld();
	if (!World) { return OpenCeilingCm; }
	const FVector Base = GetComponentLocation();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcFireCeiling), false,
		CeilingSource == EAcFireCeiling::BeyondOwner ? GetOwner() : nullptr);
	FHitResult Hit;
	// Mirrored cell geometry blocks the camera channel (#2804), not visibility. A cooking pot hung
	// over the fire is no ceiling: smoke rises past it to the room's own (#3657), and past the pot
	// set down in a stove's coals (#3665). Every other surface, a hood or canopy included, stops it.
	static const FName SmokeTransparent[] = {TEXT("AcSource_0x02000345"), TEXT("AcSource_0x010017F6"),
		TEXT("AcSource_0x02000351")};
	// Each pass ignores the pot it struck, so the trace climbs; the bound only guards a pathology.
	for (int32 Pass = 0; Pass < 16; ++Pass)
	{
		if (!World->LineTraceSingleByChannel(Hit, Base + FVector(0, 0, 40), Base + FVector(0, 0, CeilingSearchCm), ECC_Camera, Params))
		{
			return OpenCeilingCm;
		}
		const UPrimitiveComponent* Struck = Hit.GetComponent();
		const bool bPot = Struck && Algo::AnyOf(SmokeTransparent, [Struck](const FName& Tag) { return Struck->ComponentHasTag(Tag); });
		if (!bPot)
		{
			return FMath::Min(Hit.ImpactPoint.Z - Base.Z, OpenCeilingCm);
		}
		Params.AddIgnoredComponent(Struck);
	}
	return OpenCeilingCm;
}

float UAcFireComponent::PlacementSeed() const
{
	// Absolute AC position: world origin rebasing must not reseed a fire.
	const UWorld* World = GetWorld();
	const FVector Absolute = GetComponentLocation() + (World ? FVector(World->OriginLocation) : FVector::ZeroVector);
	return static_cast<float>(FMath::Fmod(FMath::Abs(Absolute.X * .01731 + Absolute.Y * .02917), 1.0) * 97.0);
}

UPointLightComponent* UAcFireComponent::FindNearestLight() const
{
	TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
	UPointLightComponent* Nearest = nullptr;
	double NearestDistance = FMath::Square(FixtureLightReachCm);
	for (UPointLightComponent* Light : Lights)
	{
		const double Distance = FVector::DistSquared(Light->GetComponentLocation(), GetComponentLocation());
		if (Distance < NearestDistance)
		{
			Nearest = Light;
			NearestDistance = Distance;
		}
	}
	return Nearest;
}

void UAcFireComponent::SetPulseLight(UPointLightComponent* Light)
{
	PulseLight = Light;
}

bool UAcFireComponent::IsBurning(const AActor& Owner)
{
	TInlineComponentArray<const UAcFireComponent*> Fires;
	Owner.GetComponents(Fires);
	return IsBurning(Fires);
}

bool UAcFireComponent::IsOpenFireBurning(const AActor& Owner)
{
	TInlineComponentArray<const UAcFireComponent*> Fires;
	Owner.GetComponents(Fires);
	return IsOpenFireBurning(Fires);
}

bool UAcFireComponent::IsBurning(TConstArrayView<const UAcFireComponent*> Fires)
{
	return Algo::AnyOf(Fires, [](const UAcFireComponent* Fire) { return Fire->IsLit(); });
}

bool UAcFireComponent::IsOpenFireBurning(TConstArrayView<const UAcFireComponent*> Fires)
{
	return Algo::AnyOf(Fires, [](const UAcFireComponent* Fire) { return Fire->IsLit() && !Fire->bFlameInGlass; });
}

void UAcFireComponent::SetLit(bool bInLit)
{
	const bool bLighting = bInLit && !bLit;
	bLit = bInLit;
	// Lighting is the moment the surroundings are drawn too: look overhead again now.
	if (bLighting)
	{
		RefreshCeiling();
		RefreshWindExposure();
	}
	for (UPrimitiveComponent* Piece : Pieces)
	{
		if (IsValid(Piece) && Piece->IsVisible() != IsPieceShown(*Piece)) { Piece->SetVisibility(IsPieceShown(*Piece)); }
	}
	SetComponentTickEnabled(bLit || bReplacesFlame);
	// A lit flame follows its light's flicker every frame. An unlit replaced flame only watches for
	// its stand-in being shown: a quarter second is soon enough for that, and a town keeps hundreds
	// of them unlit by day (#4568).
	SetComponentTickInterval(bLit ? 0.0f : UnlitPollSeconds);
}

void UAcFireComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bReplacesFlame)
	{
		const UStaticMeshComponent* Shown = StandIn.Get();
		if (!Shown) { DestroyComponent(); return; }
		if (Shown->GetVisibleFlag() != bLit) { SetLit(Shown->GetVisibleFlag()); }
		// A flame that starts out unlit slows to its poll from its first tick (SetLit sets it after).
		if (!bLit && GetComponentTickInterval() < UnlitPollSeconds) { SetComponentTickInterval(UnlitPollSeconds); }
		// An owner may add the flame's light after the flame (and move it while it presents).
		if (bLit && !PulseLight.IsValid() && (LightSearchCooldown -= DeltaTime) <= 0.f)
		{
			PulseLight = FindNearestLight();
			LightSearchCooldown = 1.f;
		}
	}
	if (bLit && (CeilingTraceCooldown -= DeltaTime) <= 0.f) { RefreshCeiling(); }
	const UPointLightComponent* Light = PulseLight.Get();
	if (!Light || Light->Intensity <= 0.f) { return; }
	// The light's own flicker relative to its running mean: the flame brightens and dims
	// with the light that the setup light service writes. Read only.
	MeanIntensity = MeanIntensity <= 0.f ? Light->Intensity : FMath::Lerp(MeanIntensity, Light->Intensity, .03f);
	const float Pulse = FMath::Clamp(Light->Intensity / MeanIntensity, .8f, 1.25f);
	for (UMaterialInstanceDynamic* Material : FlameMaterials)
	{
		if (Material) { Material->SetScalarParameterValue(TEXT("Pulse"), Pulse); }
	}
}

void UAcFireComponent::PostInitProperties()
{
	Super::PostInitProperties();
	UAcSetupLightService::NoteOwnerPartsChanged();
}

void UAcFireComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	UAcSetupLightService::NoteOwnerPartsChanged();
	const bool bTearingDown = AcWorldTeardown::IsWorldTearingDown(GetWorld());
	if (!bTearingDown)
	{
		for (UPrimitiveComponent* Piece : Pieces)
		{
			if (IsValid(Piece)) { Piece->DestroyComponent(); }
		}
	}
	Pieces.Reset();
	FlameMaterials.Reset();
	SmokeMaterials.Reset();
	SmokeBases.Reset();
	SwarmMaterials.Reset();
	Haze = nullptr;
	VolumeBox = nullptr;
	if (!bTearingDown)
	{
		if (UStaticMeshComponent* Shown = StandIn.Get())
		{
			Shown->SetRenderInMainPass(true);
			Shown->SetRenderInDepthPass(true);
			Shown->SetVisibleInRayTracing(true);
		}
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
