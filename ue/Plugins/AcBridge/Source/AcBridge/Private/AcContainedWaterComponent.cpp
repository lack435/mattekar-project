#include "AcContainedWaterComponent.h"

#include "AcContainedWaterProfiles.h"
#include "AcTownDecorationAssets.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static const TCHAR* const WaterMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcContainedWater");
// The same surface, see-through: a vessel's own floor shows under it (FVessel::bClear).
static const TCHAR* const ClearWaterMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcContainedWaterClear");
static const TCHAR* const LowReflectionMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcContainedWaterBlue");
// The engine plane: 100 cm square, facing up.
static const TCHAR* const SurfaceMeshPath = TEXT("/Engine/BasicShapes/Plane");
static constexpr float SurfaceMeshHalfCm = 50.f;
// How often the water draws or hides with its vessel.
static constexpr float FollowSeconds = .1f;
// How often shown water looks overhead again: the surroundings build after it (a cell's ceiling
// answers the camera only once it is drawn), so one look at attach is not enough.
static constexpr float SkyLookSeconds = 2.f;
// A roof this far up still keeps the rain off.
static constexpr float SkySearchCm = 1200.f;
static constexpr float SkyLookStartCm = 15.f;
// The looks stand this share of the way from the middle of the opening to its outline.
static constexpr double SkyLookSpread = .5;

UAcContainedWaterComponent::UAcContainedWaterComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = FollowSeconds;
}

const TCHAR* UAcContainedWaterComponent::SpoutThreadMaterialPath()
{
	return TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcWaterSpoutThread");
}

const TCHAR* UAcContainedWaterComponent::SpoutDropMaterialPath()
{
	return TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcWaterSpoutDrop");
}

const TCHAR* UAcContainedWaterComponent::SpoutCardMaterialPath()
{
	return TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcWaterSpoutCard");
}

const TCHAR* UAcContainedWaterComponent::PourThreadMaterialPath()
{
	return TEXT("/Game/Mattekar/RuntimeContent/Effects/ContainedWater/M_AcWaterPourThread");
}

TArray<FSoftObjectPath> UAcContainedWaterComponent::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(WaterMaterialPath), AcTownDecorationAssets::ObjectPath(ClearWaterMaterialPath),
		AcTownDecorationAssets::ObjectPath(LowReflectionMaterialPath), AcTownDecorationAssets::ObjectPath(SurfaceMeshPath),
		AcTownDecorationAssets::ObjectPath(SpoutThreadMaterialPath()), AcTownDecorationAssets::ObjectPath(SpoutDropMaterialPath()),
		AcTownDecorationAssets::ObjectPath(SpoutCardMaterialPath()), AcTownDecorationAssets::ObjectPath(PourThreadMaterialPath())};
}

bool UAcContainedWaterComponent::AreAssetsReady()
{
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		if (!Path.ResolveObject()) { return false; }
	}
	return true;
}

UAcContainedWaterComponent* UAcContainedWaterComponent::Attach(UPrimitiveComponent& Host, const FTransform& Placement,
	const AcContainedWater::FVessel& Vessel)
{
	AActor* Owner = Host.GetOwner();
	if (!Owner || !AreAssetsReady()) { return nullptr; }
	UAcContainedWaterComponent* Water = NewObject<UAcContainedWaterComponent>(Owner);
	Water->Host = &Host;
	Owner->AddInstanceComponent(Water);
	Water->SetupAttachment(&Host);
	// The vessel's turn and scale carry over: a larger placement holds a larger surface.
	Water->SetRelativeTransform(FTransform(Placement.GetRotation(), Placement.TransformPosition(Vessel.Center), Placement.GetScale3D()));
	Water->RegisterComponent();
	Water->Build(Vessel);
	return Water;
}

void UAcContainedWaterComponent::Build(const AcContainedWater::FVessel& Vessel)
{
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(SurfaceMeshPath);
	UMaterialInterface* Master = AcTownDecorationAssets::Resolve<UMaterialInterface>(
		Vessel.bClear ? (Vessel.bLowReflection ? LowReflectionMaterialPath : ClearWaterMaterialPath) : WaterMaterialPath);
	check(Mesh && Master);
	HalfExtent = Vessel.HalfExtent;
	OpeningYaw = FMath::DegreesToRadians(static_cast<double>(Vessel.OpeningYawDeg));
	Surface = AddPiece(*Master, FTransform(FQuat(FVector::UpVector, OpeningYaw), FVector::ZeroVector,
		FVector(HalfExtent.X / SurfaceMeshHalfCm, HalfExtent.Y / SurfaceMeshHalfCm, 1.)));
	Surface->ComponentTags.Add(TEXT("MattekarContainedWater"));

	Material = Surface->CreateAndSetMaterialInstanceDynamic(0);
	Material->SetVectorParameterValue(TEXT("Opening"), FLinearColor(
		static_cast<float>(HalfExtent.X), static_cast<float>(HalfExtent.Y), Vessel.CornerRadiusCm,
		Vessel.Opening == AcContainedWater::EOpening::Octagon ? 3.f : Vessel.Opening == AcContainedWater::EOpening::Hexagon ? 2.f
		: Vessel.Opening == AcContainedWater::EOpening::Ellipse ? 1.f : 0.f));
	Material->SetVectorParameterValue(TEXT("Lining"), FLinearColor(Vessel.Lining.R, Vessel.Lining.G, Vessel.Lining.B, Vessel.DepthCm));
	Material->SetVectorParameterValue(TEXT("Fall"), FLinearColor(Vessel.FallInnerCm, Vessel.FallOuterCm, Vessel.FallStrength, 0.f));
	// Absolute AC position: the gust fronts stand on it, and a rebase must not reseed the water.
	// A float holds it to half a centimetre, which a front 36 m long never sees.
	const UWorld* World = GetWorld();
	const FVector Absolute = GetComponentLocation() + (World ? FVector(World->OriginLocation) : FVector::ZeroVector);
	const float Seed = static_cast<float>(FMath::Fmod(FMath::Abs(Absolute.X * .01731 + Absolute.Y * .02917), 1.0) * 97.0);
	Material->SetVectorParameterValue(TEXT("Anchor"), FLinearColor(
		static_cast<float>(Absolute.X), static_cast<float>(Absolute.Y), Seed, 0.f));
	// Dry and still until the first look overhead: a room's water must not catch rain while its ceiling streams in.
	Material->SetScalarParameterValue(TEXT("Exposure"), SkyExposure);
	SkyLookCooldown = SkyLookSeconds * .5f;
	BuildSpout(Vessel);
	BuildPours(Vessel);
}

FVector2D UAcContainedWaterComponent::ToOpening(const FVector& Point) const
{
	const double Cos = FMath::Cos(OpeningYaw);
	const double Sin = FMath::Sin(OpeningYaw);
	return FVector2D(Point.X * Cos + Point.Y * Sin, Point.Y * Cos - Point.X * Sin);
}

UStaticMeshComponent* UAcContainedWaterComponent::AddPiece(UMaterialInterface& PieceMaterial, const FTransform& Relative, int32 Instances)
{
	UStaticMeshComponent* Piece = Instances > 0
		? NewObject<UInstancedStaticMeshComponent>(GetOwner())
		: NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Piece);
	Piece->SetupAttachment(this);
	Piece->SetRelativeTransform(Relative);
	Piece->SetMobility(EComponentMobility::Movable);
	Piece->SetStaticMesh(AcTownDecorationAssets::Resolve<UStaticMesh>(SurfaceMeshPath));
	Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Piece->SetCollisionResponseToAllChannels(ECR_Ignore);
	AcUtil::OptOutOfCameraCollision(*Piece);
	Piece->SetGenerateOverlapEvents(false);
	Piece->SetCanEverAffectNavigation(false);
	// Water in and over its vessel: it shadows nothing, and Lumen keeps the vessel's own cards.
	// Both flags: a distance field with no cards would turn every Lumen hit on it into a gap.
	Piece->SetCastShadow(false);
	Piece->SetAffectDistanceFieldLighting(false);
	Piece->SetAffectDynamicIndirectLighting(false);
	// Lit as the vessel that holds it is: a prop's dungeon ambient, or a room fixture's own.
	if (const UPrimitiveComponent* Holder = Host.Get())
	{
		const FLightingChannels& Channels = Holder->LightingChannels;
		Piece->SetLightingChannels(Channels.bChannel0, Channels.bChannel1, Channels.bChannel2);
	}
	Piece->SetMaterial(0, &PieceMaterial);
	Piece->SetVisibility(false);
	Piece->RegisterComponent();
	if (UInstancedStaticMeshComponent* Swarm = Cast<UInstancedStaticMeshComponent>(Piece))
	{
		// Every instance stands on the piece's origin; the shader places each from its per-instance random.
		TArray<FTransform> Origins;
		Origins.Init(FTransform::Identity, Instances);
		Swarm->AddInstances(Origins, false);
	}
	return Piece;
}

float UAcContainedWaterComponent::FindSkyExposure() const
{
	const UWorld* World = GetWorld();
	if (!World) { return 0.f; }
	// Its own vessel is no roof: the hidden retail prop its host stands on is still the camera's
	// body, and a look that starts inside it would always strike it. Only the vessel is passed
	// over, not its actor: landblock scenery shares one actor, and a neighbour on it may well be
	// a roof. Mirrored cell geometry blocks the camera channel (#2804), so a room, a dungeon or
	// an eave all count.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcContainedWaterSky), false);
	for (const USceneComponent* Part = Host.Get(); Part; Part = Part->GetAttachParent())
	{
		if (const UPrimitiveComponent* Body = Cast<UPrimitiveComponent>(Part)) { Params.AddIgnoredComponent(Body); }
	}
	const FTransform& Frame = GetComponentTransform();
	const FVector2D Reach = HalfExtent * SkyLookSpread;
	const FVector Looks[] = {FVector::ZeroVector, FVector(Reach.X, 0., 0.), FVector(-Reach.X, 0., 0.),
		FVector(0., Reach.Y, 0.), FVector(0., -Reach.Y, 0.)};
	int32 Open = 0;
	for (const FVector& Look : Looks)
	{
		const FVector Base = Frame.TransformPosition(Look);
		FHitResult Hit;
		if (!World->LineTraceSingleByChannel(Hit, Base + FVector(0., 0., SkyLookStartCm), Base + FVector(0., 0., SkySearchCm), ECC_Camera, Params))
		{
			++Open;
		}
	}
	return static_cast<float>(Open) / static_cast<float>(UE_ARRAY_COUNT(Looks));
}

void UAcContainedWaterComponent::SetSkyExposure(float Exposure)
{
	if (FMath::IsNearlyEqual(Exposure, SkyExposure)) { return; }
	SkyExposure = Exposure;
	if (Material) { Material->SetScalarParameterValue(TEXT("Exposure"), SkyExposure); }
}

void UAcContainedWaterComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UPrimitiveComponent* Vessel = Host.Get();
	if (!Vessel) { DestroyComponent(); return; }
	if (!IsValid(Surface)) { return; }
	const bool bShown = Vessel->IsVisible() && !Vessel->bHiddenInGame;
	if (Surface->IsVisible() != bShown) { Surface->SetVisibility(bShown); }
	UpdateSpout(bShown && (!bSpoutIsEffect || IsEffectsRemastered()));
	if (bShown && (SkyLookCooldown -= DeltaTime) <= 0.f)
	{
		SkyLookCooldown = SkyLookSeconds;
		SetSkyExposure(FindSkyExposure());
	}
}

void UAcContainedWaterComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	UpdateSpout(false);
	for (UStaticMeshComponent* Piece : SpoutPieces)
	{
		if (IsValid(Piece)) { Piece->DestroyComponent(); }
	}
	SpoutPieces.Reset();
	if (IsValid(Surface)) { Surface->DestroyComponent(); }
	Surface = nullptr;
	Material = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
