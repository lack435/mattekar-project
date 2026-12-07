#include "AcFixtureSmokeComponent.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcForgeCinderComponent.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldPick.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

static constexpr uint32 ChimneySetup = 0x0200043B;
static constexpr uint32 OvenSetup = 0x0200124B;
static constexpr uint32 SalvagingSetup = 0x0200124A;
static constexpr uint32 AlchemySetup = 0x0200124C;
static const TCHAR* VolumePath = TEXT("/Engine/BasicShapes/Cube.Cube");
static const TCHAR* WeatherPath = TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");
static const TCHAR* SparkMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* SparkMaterialPath = TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_ForgeCinder.M_ForgeCinder");

namespace
{
	struct FFixtureProfile
	{
		uint32 Setup;
		const TCHAR* Surface;
		double OutletHeight;
		FVector2D ChargeOffset;
		double VolumeCenterHeight;
		FVector VolumeScale;
		bool bCrucible;
	};
}

static const FFixtureProfile* FindFixtureProfile(uint32 Setup)
{
	static const FFixtureProfile Profiles[] = {
		{ChimneySetup, TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_Chimney.M_Chimney"),
			0., FVector2D::ZeroVector, 360., FVector(17, 17, 7.2), false},
		{OvenSetup, TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_CookingOven.M_CookingOven"),
			238., FVector2D::ZeroVector, 180., FVector(12, 12, 3.6), false},
		// The approved 1.4x bowls faced different headings. These local charge
		// offsets reproduce their off-center wisps at any placement scale and yaw.
		{SalvagingSetup, TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_SalvagingForge.M_SalvagingForge"),
			179.14, FVector2D(6. / 1.4, 10. / 1.4), 95., FVector(14, 14, 4.8), true},
		{AlchemySetup, TEXT("/Game/Mattekar/Rendition/WorldArt/FixtureSmoke/M_AlchemyForge.M_AlchemyForge"),
			174.61, FVector2D(-10. / 1.4, 6. / 1.4), 95., FVector(14, 14, 4.8), true},
	};
	for (const FFixtureProfile& Profile : Profiles)
	{
		if (Profile.Setup == Setup) { return &Profile; }
	}
	return nullptr;
}

UAcFixtureSmokeComponent::UAcFixtureSmokeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = .1f;
	SetMobility(EComponentMobility::Movable);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	SetCastShadow(false);
	SetVisibility(false);
	AcUtil::OptOutOfCameraCollision(*this);
	// The smoke is drawn inside a cube metres wide; picking the fixture by it took clicks meant for its
	// neighbours. The forge is picked by its own art, and the cinders under this volume inherit the tag.
	ComponentTags.Add(AcWorldPick::NoPickTag);
}

UAcFixtureSmokeComponent* UAcFixtureSmokeComponent::Attach(USceneComponent& Source, uint32 Setup, uint32 MirrorId)
{
	AActor* Owner = Source.GetOwner();
	UAcFixtureSmokeComponent* Smoke = NewObject<UAcFixtureSmokeComponent>(Owner);
	Smoke->SetupId = Setup;
	Smoke->ObjectId = MirrorId;
	Owner->AddInstanceComponent(Smoke);
	Smoke->SetupAttachment(&Source);
	Smoke->SetAbsolute(false, true, true);
	Smoke->RegisterComponent();
	Smoke->AddTickPrerequisiteComponent(&Source);
	return Smoke;
}

void UAcFixtureSmokeComponent::AttachProgram(UAcStaticParticleComponent& Program)
{
	const uint32 Setup = Program.GetSetupId();
	if (FindFixtureProfile(Setup))
	{
		Attach(Program, Setup, 0);
	}
}

void UAcFixtureSmokeComponent::ReconcileMirror(AActor& Actor, const AcObject& Object, TWeakObjectPtr<UAcFixtureSmokeComponent>& Slot)
{
	if (Slot.IsValid() && Slot->SetupId != Object.setup_id)
	{
		Slot->DestroyComponent();
		Slot.Reset();
	}
	if (!Slot.IsValid() && FindFixtureProfile(Object.setup_id) && Actor.GetRootComponent())
	{
		Slot = Attach(*Actor.GetRootComponent(), Object.setup_id, Object.object_id);
	}
	if (Slot.IsValid())
	{
		Slot->CellId = Object.cell_id;
		Slot->bNoDraw = (Object.flags & AC_OBJ_NODRAW) != 0;
	}
}

bool UAcFixtureSmokeComponent::ReplacesEmitter(uint32 InfoId) const
{
	return ObjectId != 0 && bPresenting && MatchesEmitter(InfoId);
}

bool UAcFixtureSmokeComponent::MatchesEmitter(uint32 InfoId) const
{
	if (SetupId == SalvagingSetup || SetupId == AlchemySetup)
	{
		// Only the three continuous layers above the charge. One-shot use effects pass through.
		return InfoId == 0x32000681 || InfoId == 0x32000682 || InfoId == 0x320001B0;
	}
	return InfoId == 0x3200020D;
}

bool UAcFixtureSmokeComponent::PrepareVolume()
{
	if (bTriedAssets) { return GetStaticMesh() != nullptr; }
	const FFixtureProfile* Profile = FindFixtureProfile(SetupId);
	if (!Profile) { return false; }
	if (!Load.IsRequested())
	{
		TArray<FSoftObjectPath> Paths{FSoftObjectPath(VolumePath), FSoftObjectPath(Profile->Surface), FSoftObjectPath(WeatherPath)};
		if (Profile->bCrucible)
		{
			Paths.Add(FSoftObjectPath(SparkMeshPath));
			Paths.Add(FSoftObjectPath(SparkMaterialPath));
		}
		Load.Request(Paths);
	}
	if (!Load.IsComplete()) { return false; }
	bTriedAssets = true;
	UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(VolumePath);
	UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(Profile->Surface);
	Weather = AcTownDecorationAssets::Resolve<UMaterialParameterCollection>(WeatherPath);
	if (!Shape || !Material || !Weather) { return false; }
	if (Profile->bCrucible)
	{
		UStaticMesh* SparkShape = AcTownDecorationAssets::Resolve<UStaticMesh>(SparkMeshPath);
		UMaterialInterface* SparkMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(SparkMaterialPath);
		if (!SparkShape || !SparkMaterial) { return false; }
		Cinders = NewObject<UAcForgeCinderComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Cinders);
		Cinders->SetupAttachment(this);
		Cinders->SetAbsolute(false, true, true);
		Cinders->RegisterComponent();
		Cinders->AddTickPrerequisiteComponent(this);
		Cinders->Initialize(*SparkShape, *SparkMaterial, SetupId == AlchemySetup);
	}
	SetMaterial(0, UMaterialInstanceDynamic::Create(Material, this));
	SetStaticMesh(Shape);
	SetWorldScale3D(Profile->VolumeScale);
	SetCullDistance(32000.f);
	return true;
}

void UAcFixtureSmokeComponent::UpdateWind()
{
	// The streamer may wrap an outdoor prop's material. Update the MID actually bound to the volume.
	UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(GetMaterial(0));
	UMaterialParameterCollectionInstance* Collection = GetWorld()->GetParameterCollectionInstance(Weather);
	FLinearColor Wind = FLinearColor::Transparent;
	if (!Material || !Collection || !Collection->GetVectorParameterValue(TEXT("BiomeWind"), Wind)) { return; }
	if (Cinders) { Cinders->SetWind(FVector2D(Wind.R, Wind.G)); }
	const double Now = GetWorld()->GetTimeSeconds();
	History.Add({Now, Wind});
	int32 Expired = 0;
	while (Expired + 1 < History.Num() && History[Expired + 1].Time <= Now - 8.) { ++Expired; }
	History.RemoveAt(0, Expired, EAllowShrinking::No);
	static const FName Names[] = {TEXT("WindPast8"), TEXT("WindPast6"), TEXT("WindPast4"), TEXT("WindPast2")};
	int32 Sample = 0;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const double Time = Now - (8 - 2 * Index);
		while (Sample + 1 < History.Num() && History[Sample + 1].Time <= Time) { ++Sample; }
		const FSample& A = History[Sample];
		const FSample& B = History[FMath::Min(Sample + 1, History.Num() - 1)];
		const float Mix = FMath::Clamp((Time - A.Time) / FMath::Max(.001, B.Time - A.Time), 0., 1.);
		Material->SetVectorParameterValue(Names[Index], FMath::Lerp(A.Wind, B.Wind, Mix));
	}
}

void UAcFixtureSmokeComponent::SetPresenting(bool bEnabled)
{
	if (bPresenting == bEnabled) { return; }
	bPresenting = bEnabled;
	SetVisibility(bEnabled);
	if (Cinders) { Cinders->SetBurning(bEnabled); }
	if (ObjectId) { UAcEffectsDomain::InvalidateNativePresentationFor(*this); }
}

void UAcFixtureSmokeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	USceneComponent* Source = GetAttachParent();
	UAcStaticParticleComponent* Program = Cast<UAcStaticParticleComponent>(Source);
	if (!IsValid(Source) || (!ObjectId && !IsValid(Program))) { DestroyComponent(); return; }
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bRequested = false;
	if (Rendition)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::Effects)
			{
				bRequested = Family.Requested == EMattekarRenditionChoiceV1::Remastered;
				break;
			}
		}
	}
	const bool bReady = bRequested && !bNoDraw && !GetOwner()->IsHidden() && PrepareVolume();
	bool bActive = false;
	if (Program)
	{
		const bool bShow = bReady && Program->IsCellEligible();
		for (const auto& Pair : Program->Emitters)
		{
			if (MatchesEmitter(Pair.Value.InfoId) && IsValid(Pair.Value.Component))
			{
				const bool bLit = bShow && Pair.Value.Component->IsLit();
				Pair.Value.Component->SetPresentationReplaced(bLit);
				bActive |= bLit;
			}
		}
	}
	else if (bReady)
	{
		if (!Effects.IsValid())
		{
			if (UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>())
			{
				Effects = Bridge->GetDomain<UAcEffectsDomain>();
			}
		}
		if (Effects.IsValid() && Effects->IsParticleCellEligible(CellId))
		{
			const FAcNativeParticleOwner* Owner = Effects->GetNativeParticles().GetOwners().Find(ObjectId);
			if (Owner && Owner->bPresent)
			{
				for (const auto& Pair : Owner->Emitters)
				{
					const AcParticleEmitterState& Emitter = Pair.Value.Census;
					bActive |= MatchesEmitter(Emitter.info_id) && !(Emitter.flags & AC_PARTICLE_EMITTER_STOPPED);
				}
			}
		}
	}
	if (bActive)
	{
		const FFixtureProfile& Profile = *FindFixtureProfile(SetupId);
		const FTransform& Transform = Source->GetComponentTransform();
		const FVector Outlet = Transform.TransformPosition(FVector(0., 0., Profile.OutletHeight));
		const FVector WispOffset = Transform.TransformVector(FVector(Profile.ChargeOffset, 0.));
		SetWorldLocation(Outlet + WispOffset + FVector(0., 0., Profile.VolumeCenterHeight));
		// Sparks lift from points across the entire charge, centered on the bowl.
		if (Cinders) { Cinders->SetWorldLocation(Outlet); }
		UpdateWind();
	}
	else { History.Reset(); }
	SetPresenting(bActive);
}

void UAcFixtureSmokeComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (UAcStaticParticleComponent* Program = Cast<UAcStaticParticleComponent>(GetAttachParent()))
	{
		for (const auto& Pair : Program->Emitters)
		{
			if (MatchesEmitter(Pair.Value.InfoId) && IsValid(Pair.Value.Component))
			{
				Pair.Value.Component->SetPresentationReplaced(false);
			}
		}
	}
	SetPresenting(false);
	if (IsValid(Cinders)) { Cinders->DestroyComponent(); }
	Cinders = nullptr;
	Load.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
