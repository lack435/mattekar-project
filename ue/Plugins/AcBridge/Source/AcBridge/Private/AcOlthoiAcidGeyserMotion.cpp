#include "AcOlthoiAcidGeyserMotion.h"

#include "AcDungeonAmbientChannels.h"
#include "AcParticles.h"
#include "AcTownDecorationAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Math/RotationMatrix.h"
#include "Util/AcMeshCollision.h"

static constexpr double Gravity = 980.;
static constexpr double PoolHeight = -75.;
static constexpr double RippleLife = .8;
static constexpr int32 NeckSegments = 6;
static constexpr int32 SplashDrops = 8;
static constexpr const TCHAR* DropPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/WeaponElements/SM_AcWeaponAcidDrop");
static constexpr const TCHAR* NeckPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/WeaponElements/SM_AcWeaponAcidThread");
static constexpr const TCHAR* FlowPath = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser/M_flow");

// Original upper-lining attachment points and the accepted staggered release schedule.
namespace
{
struct FGeyserDrip
{
	FVector Anchor = FVector::ZeroVector;
	double Period = 0.;
	double Phase = 0.;
	double Grow = 0.;
	double Reach = 0.;
	double Size = 0.;
};
}

static const FGeyserDrip Drips[] = {
	{FVector(-2.9251626274, -13.9575636532, 84.8104416078), 5.7, 0., 1.8, 7., 4.},
	{FVector(-10.7239631148, -.8861302560, 85.0805019077), 6.8, 2.7, 2.4, 9., 4.5},
	{FVector(1.1151381686, 10.9537667519, 84.5535026570), 7.9, 5.2, 2.1, 6., 3.8},
	{FVector(19.3282359131, 10.5555231140, 83.1621092684), 6.1, 1.2, 2.8, 10., 4.2}
};

static double Saturate(double Value) { return FMath::Clamp(Value, 0., 1.); }

static bool IsInsidePool(const FVector& Position, double Margin = 0.)
{
	const double X = (Position.X + 5.) / 36.;
	const double Y = (Position.Y - 4.) / 45.;
	const double Angle = FMath::Atan2(Y, X);
	const double Radius = 1. + .045 * FMath::Sin(3. * Angle + .35) + .024 * FMath::Sin(7. * Angle - .85);
	return FMath::Sqrt(X * X + Y * Y) < Radius - Margin / 36.;
}

UAcOlthoiAcidGeyserMotion::UAcOlthoiAcidGeyserMotion()
{
	PrimaryComponentTick.bCanEverTick = false;
}

TArray<FSoftObjectPath> UAcOlthoiAcidGeyserMotion::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(DropPath), AcTownDecorationAssets::ObjectPath(NeckPath),
		AcTownDecorationAssets::ObjectPath(FlowPath)};
}

bool UAcOlthoiAcidGeyserMotion::AreAssetsReady()
{
	return AcTownDecorationAssets::Resolve<UStaticMesh>(DropPath) &&
		AcTownDecorationAssets::Resolve<UStaticMesh>(NeckPath) && AcTownDecorationAssets::Resolve<UMaterialInterface>(FlowPath);
}

UAcOlthoiAcidGeyserMotion::FSample UAcOlthoiAcidGeyserMotion::Evaluate(double Seconds, const FVector& Down, float Emission)
{
	FSample Sample;
	Sample.Drops.Reserve(4 * (1 + SplashDrops));
	Sample.Necks.Reserve(4 * NeckSegments);
	Sample.Impacts.Reserve(4);
	const FVector Up = -Down;
	const auto AddBlob = [](TArray<FBlob>& Output, const FVector& Position, const FVector& Axis, const FVector& Scale, double Opacity)
	{
		FBlob Blob;
		Blob.Opacity = static_cast<float>(Saturate(Opacity));
		Blob.Pose = FTransform(FRotationMatrix::MakeFromX(Axis).ToQuat(), Position,
			Blob.Opacity > 0.f ? Scale.ComponentMax(FVector(.001)) : FVector(.001));
		Output.Add(Blob);
	};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FGeyserDrip& Drip = Drips[Index];
		const double Wick = Drip.Anchor.Z - 58.;
		const double Age = FMath::Fmod(Seconds + Drip.Phase, Drip.Period);
		const double Grown = Saturate(Age / Drip.Grow);
		const FVector Release = Drip.Anchor + Down * (Wick + Drip.Reach + .3 * Drip.Size);
		const double Acceleration = -Gravity * Down.Z;
		const double Velocity = 20. * Down.Z;
		const double Flight = (Velocity + FMath::Sqrt(Velocity * Velocity + 2. * Acceleration * (Release.Z - PoolHeight))) / Acceleration;
		FVector Landing = Release + Down * (20. * Flight + .5 * Gravity * Flight * Flight);
		Landing.Z = PoolHeight;
		const double Fall = Age - Drip.Grow;
		const double ImpactAge = Fall - Flight;
		const bool bHanging = Fall < 0.;
		const bool bFalling = Fall >= 0. && Fall < Flight;
		const double Formed = Saturate(Age / .30);
		const double Hang = Wick * Formed * Formed * (3. - 2. * Formed) + Drip.Reach * FMath::Pow(Grown, 2.4) + .3 * Drip.Size * Grown;
		double Size = Drip.Size;
		double Stretch = 0.;
		if (bHanging)
		{
			Size *= .35 + .65 * Grown;
			Stretch = .9 + .8 * Grown * Grown;
			AddBlob(Sample.Drops, Drip.Anchor + Down * Hang, Up, FVector(Size * Stretch, Size, Size), Saturate(Grown / .12) * Emission);
		}
		else
		{
			const double Elapsed = FMath::Clamp(Fall, 0., Flight);
			Stretch = 1.6 + FMath::Min((20. + Gravity * Elapsed) / 400., .8);
			AddBlob(Sample.Drops, Release + Down * (20. * Elapsed + .5 * Gravity * Elapsed * Elapsed), Up,
				FVector(Size * Stretch, Size, Size), bFalling ? Emission : 0.);
		}
		const double NeckLength = bHanging ? FMath::Max(0., Hang - Size * Stretch * .92) :
			FMath::Max(0., Wick + Drip.Reach + .3 * Drip.Size - Drip.Size * 1.7 * .92) * FMath::Square(Saturate(1. - FMath::Max(0., Fall) / .12));
		for (int32 Segment = 0; Segment < NeckSegments; ++Segment)
		{
			FVector Points[2] = {FVector::ZeroVector, FVector::ZeroVector};
			for (int32 End = 0; End < 2; ++End)
			{
				const double Weight = static_cast<double>(Segment + End) / NeckSegments;
				const double Bow = .24 * FMath::Sin(Seconds * .8 + Index) * FMath::Sin(PI * Weight);
				Points[End] = Drip.Anchor + Down * (NeckLength * Weight) + FVector(Bow, .3 * Bow, 0.);
			}
			const FVector Delta = Points[1] - Points[0];
			const double Width = .70 * (1. - .52 * (Segment + .5) / NeckSegments);
			AddBlob(Sample.Necks, Points[0], Delta.GetSafeNormal(1.e-8, FVector::ForwardVector),
				FVector(Delta.Length() * 1.04, Width, Width), NeckLength > .08 ? Emission : 0.);
		}
		const bool bImpact = ImpactAge >= 0. && ImpactAge < RippleLife && IsInsidePool(Landing);
		Sample.Impacts.Add(FLinearColor(Landing.X, Landing.Y, FMath::Max(0., ImpactAge), bImpact ? Emission : 0.f));
		for (int32 Particle = 0; Particle < SplashDrops; ++Particle)
		{
			const double Seed = Index * 13. + Particle * 1.618;
			const double Angle = Particle * 2. * PI / SplashDrops + Index * .71;
			const double Speed = 22. + 33. * (.5 + .5 * FMath::Sin(Seed * 2.1));
			const double Rise = 125. + 60. * (.5 + .5 * FMath::Cos(Seed * 1.7));
			const FVector Launch(FMath::Cos(Angle) * Speed, FMath::Sin(Angle) * Speed, Rise);
			const double Hop = 2. * Rise / Gravity;
			const double Elapsed = FMath::Min(FMath::Max(0., ImpactAge) * .5, Hop);
			const FVector Position = Landing + Launch * Elapsed + Down * (.5 * Gravity * Elapsed * Elapsed);
			const bool bShown = bImpact && Elapsed < Hop && IsInsidePool(Position, .3);
			const double Fade = bShown ? Saturate(Elapsed / .025) * Saturate((Hop - Elapsed) / .045) * Emission : 0.;
			const FVector Travel = Launch + Down * (Gravity * Elapsed);
			const double SplashSize = 2.2 + .8 * (.5 + .5 * FMath::Sin(Seed * 3.1));
			AddBlob(Sample.Drops, Position, -Travel.GetSafeNormal(1.e-8, FVector::ForwardVector),
				FVector(SplashSize * (1.1 + FMath::Min(Travel.Length() * .004, .6)), SplashSize, SplashSize), Fade);
		}
	}
	return Sample;
}

UInstancedStaticMeshComponent* UAcOlthoiAcidGeyserMotion::CreateFlow(UStaticMesh& Mesh, UMaterialInterface& Material, int32 Count)
{
	UInstancedStaticMeshComponent* Component = NewObject<UInstancedStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Component);
	Component->SetupAttachment(Source);
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(&Mesh);
	Component->SetMaterial(0, &Material);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCollisionResponseToAllChannels(ECR_Ignore);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->SetCastShadow(false);
	Component->SetAffectDistanceFieldLighting(false);
	Component->SetAffectDynamicIndirectLighting(false);
	Component->SetVisibility(false);
	Component->NumCustomDataFloats = 1;
	AcDungeonAmbientChannels::SelectProp(*Component);
	AcUtil::OptOutOfCameraCollision(*Component);
	Component->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
	Component->RegisterComponent();
	for (int32 Index = 0; Index < Count; ++Index) { Component->AddInstance(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(.001))); }
	return Component;
}

bool UAcOlthoiAcidGeyserMotion::Initialize(UMeshComponent& InSource, UStaticMeshComponent& Pool)
{
	if (Source || !AreAssetsReady() || InSource.GetComponentTransform().InverseTransformVectorNoScale(-FVector::UpVector).Z > -.1) { return false; }
	const UMaterialInterface* Material = Pool.GetMaterial(0);
	float Clock = 0.f;
	if (!Material || !Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GeyserTime")), Clock)) { return false; }
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FLinearColor Impact = FLinearColor::Transparent;
		if (!Material->GetVectorParameterValue(FMaterialParameterInfo(*FString::Printf(TEXT("GeyserImpact%d"), Index)), Impact)) { return false; }
	}
	PoolMaterial = Pool.CreateDynamicMaterialInstance(0);
	if (!PoolMaterial) { return false; }
	Source = &InSource;
	const FVector Absolute = Source->GetComponentLocation() + FVector(GetWorld()->OriginLocation);
	Phase = FMath::Fmod(FMath::Abs(Absolute.X * .01731 + Absolute.Y * .02917), 1.) * 5.;
	UMaterialInterface* Flow = AcTownDecorationAssets::Resolve<UMaterialInterface>(FlowPath);
	Drops = CreateFlow(*AcTownDecorationAssets::Resolve<UStaticMesh>(DropPath), *Flow, 4 * (1 + SplashDrops));
	Necks = CreateFlow(*AcTownDecorationAssets::Resolve<UStaticMesh>(NeckPath), *Flow, 4 * NeckSegments);
	return true;
}

void UAcOlthoiAcidGeyserMotion::Place(UInstancedStaticMeshComponent& Component, const TArray<FBlob>& Blobs)
{
	TArray<FTransform> Transforms;
	Transforms.Reserve(Blobs.Num());
	for (const FBlob& Blob : Blobs) { Transforms.Add(Blob.Pose); }
	Component.BatchUpdateInstancesTransforms(0, Transforms, false, false, true);
	for (int32 Index = 0; Index < Blobs.Num(); ++Index)
	{
		Component.SetCustomDataValue(Index, 0, Blobs[Index].Opacity, Index == Blobs.Num() - 1);
	}
}

void UAcOlthoiAcidGeyserMotion::RestoreEmitters()
{
	for (const TWeakObjectPtr<UAcParticleComponent>& Emitter : Emitters)
	{
		if (Emitter.IsValid()) { Emitter->SetPresentationReplaced(false); }
	}
	Emitters.Reset();
}

void UAcOlthoiAcidGeyserMotion::Update(bool bShown, bool bEffects, float DeltaSeconds)
{
	if (!IsValid(Source) || !Drops || !Necks || !PoolMaterial || !GetWorld()) { RestoreEmitters(); return; }
	const bool bActive = bShown && bEffects;
	bool bEmitting = false;
	if (bActive)
	{
		TInlineComponentArray<UAcParticleComponent*> NativeEmitters(GetOwner());
		for (UAcParticleComponent* Emitter : NativeEmitters)
		{
			bEmitting |= Emitter->IsLit() || Emitter->GetLiveParticleCount() > 0;
			Emitter->SetPresentationReplaced(true);
			Emitters.AddUnique(Emitter);
		}
		Emitters.RemoveAll([](const TWeakObjectPtr<UAcParticleComponent>& Emitter) { return !Emitter.IsValid(); });
		if (!Weather) { Weather = FindObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather")); }
		const float Motion = 1.f - FMath::Clamp(Weather ? UKismetMaterialLibrary::GetScalarParameterValue(GetWorld(), Weather, TEXT("BiomeReducedMotion")) : 0.f, 0.f, 1.f);
		MotionSeconds += FMath::Max(0.f, DeltaSeconds) * Motion;
	}
	else { RestoreEmitters(); }
	Drops->SetVisibility(bActive && bEmitting);
	Necks->SetVisibility(bActive && bEmitting);
	const FVector Down = Source->GetComponentTransform().InverseTransformVectorNoScale(-FVector::UpVector);
	const FSample Sample = Evaluate(MotionSeconds + Phase, Down, bActive && bEmitting ? 1.f : 0.f);
	Place(*Drops, Sample.Drops);
	Place(*Necks, Sample.Necks);
	PoolMaterial->SetScalarParameterValue(TEXT("GeyserTime"), static_cast<float>(MotionSeconds));
	for (int32 Index = 0; Index < Sample.Impacts.Num(); ++Index)
	{
		PoolMaterial->SetVectorParameterValue(FName(*FString::Printf(TEXT("GeyserImpact%d"), Index)), Sample.Impacts[Index]);
	}
}

void UAcOlthoiAcidGeyserMotion::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RestoreEmitters();
	for (UInstancedStaticMeshComponent* Component : {Drops.Get(), Necks.Get()})
	{
		if (IsValid(Component)) { Component->DestroyComponent(); }
	}
	Drops = nullptr; Necks = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
