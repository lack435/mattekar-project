#include "AcOlthoiWideRoomLights.h"

#include "AcHoltburgPresentationComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"

static double WideNumber(const FJsonObject& Object, const TCHAR* Name, double Default)
{
	double Result = Default;
	Object.TryGetNumberField(Name, Result);
	return Result;
}

static FVector WideVector(const FJsonObject& Object, const TCHAR* Name)
{
	const TArray<TSharedPtr<FJsonValue>>& Values = Object.GetArrayField(Name);
	return Values.Num() == 3 ? FVector(Values[0]->AsNumber(), Values[1]->AsNumber(), Values[2]->AsNumber()) : FVector::ZeroVector;
}

UAcOlthoiWideRoomLights::UAcOlthoiWideRoomLights()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UAcOlthoiWideRoomLights::Initialize(UStaticMeshComponent& InSource, const FJsonObject& Record,
	const TArray<UStaticMeshComponent*>& Pieces)
{
	Source = &InSource;
	const TArray<TSharedPtr<FJsonValue>>& Specifications = Record.GetArrayField(TEXT("pieces"));
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		bool bMotion = false;
		if (Specifications[Index]->AsObject()->TryGetBoolField(TEXT("motion"), bMotion) && bMotion)
		{
			MotionMaterials.Add(Pieces[Index]->CreateDynamicMaterialInstance(0));
		}
	}
	for (const TSharedPtr<FJsonValue>& Value : Record.GetArrayField(TEXT("lights")))
	{
		const FJsonObject& Specification = *Value->AsObject();
		bool bSpot = false, bShadow = true;
		Specification.TryGetBoolField(TEXT("spot"), bSpot);
		Specification.TryGetBoolField(TEXT("shadow"), bShadow);
		UPointLightComponent* Light = bSpot ? NewObject<USpotLightComponent>(GetOwner()) : NewObject<UPointLightComponent>(GetOwner());
		Light->SetupAttachment(&InSource);
		Light->SetMobility(EComponentMobility::Movable);
		Light->ComponentTags.Add(TEXT("MattekarOlthoiLight"));
		Light->ComponentTags.Add(TEXT("MattekarOlthoiWideRoomLight"));
		Light->SetRelativeLocation(WideVector(Specification, TEXT("position")));
		const FVector Colour = WideVector(Specification, TEXT("colour"));
		Light->SetLightColor(FLinearColor(Colour.X, Colour.Y, Colour.Z));
		Light->SetIntensityUnits(ELightUnits::Unitless);
		Light->SetUseInverseSquaredFalloff(false);
		Light->SetIntensity(WideNumber(Specification, TEXT("power"), 0));
		Light->SetAttenuationRadius(WideNumber(Specification, TEXT("radius"), 0));
		Light->SetLightFalloffExponent(WideNumber(Specification, TEXT("falloff"), 2));
		Light->SetSourceRadius(WideNumber(Specification, TEXT("source"), 14));
		Light->SetSourceLength(WideNumber(Specification, TEXT("length"), 0));
		Light->SetSpecularScale(WideNumber(Specification, TEXT("specular"), 1));
		Light->SetCastShadows(bShadow);
		Light->SetIndirectLightingIntensity(WideNumber(Specification, TEXT("indirect"), 1));
		if (USpotLightComponent* Spot = Cast<USpotLightComponent>(Light))
		{
			const FVector Rotation = WideVector(Specification, TEXT("rotation"));
			Spot->SetRelativeRotation(FRotator(Rotation.X, Rotation.Y, Rotation.Z));
			Spot->SetInnerConeAngle(WideNumber(Specification, TEXT("inner"), 45));
			Spot->SetOuterConeAngle(WideNumber(Specification, TEXT("outer"), 75));
		}
		Light->SetVisibility(false);
		Light->RegisterComponent();
		Lights.Add(Light);
	}
}

void UAcOlthoiWideRoomLights::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Source.IsValid()) { DestroyComponent(); return; }
	const bool bVisible = UAcHoltburgPresentationComponent::IsPresented(*Source.Get());
	for (UPointLightComponent* Light : Lights) { Light->SetVisibility(bVisible); }
	UMaterialParameterCollection* Weather = FindObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	const float Reduced = Weather ? UKismetMaterialLibrary::GetScalarParameterValue(GetWorld(), Weather, TEXT("BiomeReducedMotion")) : 0;
	if (bVisible) { MotionTime += FMath::Max(0.f, DeltaTime) * (1 - FMath::Clamp(Reduced, 0.f, 1.f)); }
	for (UMaterialInstanceDynamic* Material : MotionMaterials)
	{
		if (!Material) { continue; }
		Material->SetScalarParameterValue(TEXT("TissueTime"), MotionTime);
		Material->SetScalarParameterValue(TEXT("OrganTime"), MotionTime);
	}
}

void UAcOlthoiWideRoomLights::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Lights) { if (IsValid(Light)) { Light->DestroyComponent(); } }
	Lights.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
