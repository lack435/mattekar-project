#include "AcForgeCinderComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

UAcForgeCinderComponent::UAcForgeCinderComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetMobility(EComponentMobility::Movable);
}

void UAcForgeCinderComponent::Initialize(UStaticMesh& Shape, UMaterialInterface& Material, bool bGreen)
{
	bAlchemy = bGreen;
	Random.GenerateNewSeed();
	for (int32 Index = 0; Index < 5; ++Index)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Mesh);
		Mesh->SetupAttachment(this);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		Mesh->SetVisibility(false);
		AcUtil::OptOutOfCameraCollision(*Mesh);
		Mesh->SetStaticMesh(&Shape);
		Mesh->SetMaterial(0, UMaterialInstanceDynamic::Create(&Material, Mesh));
		Mesh->RegisterComponent();
		Cinders.AddDefaulted_GetRef().Mesh = Mesh;
	}
}

void UAcForgeCinderComponent::SetBurning(bool bBurning)
{
	SetComponentTickEnabled(bBurning);
	if (!bBurning)
	{
		NextBurst = 0.f;
		for (FCinder& Cinder : Cinders)
		{
			Cinder.Lifetime = 0.f;
			if (UStaticMeshComponent* Mesh = Cinder.Mesh.Get()) { Mesh->SetVisibility(false); }
		}
	}
}

void UAcForgeCinderComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const float Step = FMath::Min(DeltaTime, .1f);
	NextBurst -= Step;
	int32 Remaining = 0;
	if (NextBurst <= 0.f)
	{
		NextBurst = Random.FRandRange(.65f, 1.65f);
		const float Chance = Random.FRand();
		Remaining = Chance < .66f ? 1 : (Chance < .93f ? 2 : 3);
	}
	for (FCinder& Cinder : Cinders)
	{
		UStaticMeshComponent* Mesh = Cinder.Mesh.Get();
		if (!Mesh) { continue; }
		if (Remaining && Cinder.Age >= Cinder.Lifetime)
		{
			--Remaining;
			Cinder.Age = 0.f;
			Cinder.Phase = Random.FRandRange(0.f, 2.f * PI);
			const FVector Radial(FMath::Cos(Cinder.Phase), FMath::Sin(Cinder.Phase), 0.);
			Cinder.Position = Radial * Random.FRandRange(14.f, 48.f);
			Cinder.Velocity = Radial * 10. + FVector(0., 0., Random.FRandRange(60.f, 110.f));
			Cinder.Lifetime = Random.FRandRange(.72f, 1.6f);
			Cinder.Radius = Random.FRandRange(.6f, 1.25f);
			Mesh->SetVisibility(true);
		}
		if (Cinder.Age >= Cinder.Lifetime) { continue; }
		Cinder.Age += Step;
		if (Cinder.Age >= Cinder.Lifetime)
		{
			Mesh->SetVisibility(false);
			continue;
		}
		const float Fraction = Cinder.Age / Cinder.Lifetime;
		const float Heat = 1.f - Fraction;
		Cinder.Velocity += Step * FVector(Wind.X * 68. + 15. * FMath::Cos(Fraction * 7.f + Cinder.Phase),
			Wind.Y * 68. + 15. * FMath::Sin(Fraction * 5.f + Cinder.Phase), -29.);
		Cinder.Position += Cinder.Velocity * Step;
		const float Radius = Cinder.Radius * (1.f - .66f * Fraction);
		Mesh->SetRelativeTransform(FTransform(FRotationMatrix::MakeFromZ(Cinder.Velocity).ToQuat(),
			Cinder.Position, Radius * FVector(.022, .022, .050)));
		if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))
		{
			const FLinearColor Color = bAlchemy
				? FLinearColor(1.35f * Heat * Heat, 5.3f * Heat + .1f, 2.25f * Heat * Heat)
				: FLinearColor(8.f * Heat + .3f, 1.85f * Heat * Heat + .04f, .14f * Heat * Heat * Heat);
			Material->SetVectorParameterValue(TEXT("Incandescence"), Color);
		}
	}
}

void UAcForgeCinderComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (const FCinder& Cinder : Cinders)
	{
		if (UStaticMeshComponent* Mesh = Cinder.Mesh.Get()) { Mesh->DestroyComponent(); }
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
