#include "AcOlthoiHiveMotion.h"
#include "AcBridgeLog.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcOlthoiWholeRoom.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "UObject/UObjectIterator.h"

// The level a colony takes with no native driver: the dungeon's retail light markers' own level.
static constexpr float RetailMarkerLevel = 263.9f;

UAcOlthoiHiveMotion::UAcOlthoiHiveMotion()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UAcOlthoiHiveMotion::Initialize(UStaticMeshComponent& InSource, UStaticMeshComponent& InAnchor,
	const FAcOlthoiHiveGroup& Group, const TArray<UStaticMeshComponent*>& Pieces)
{
	Source=&InSource; Anchor=&InAnchor; Specs=Group.Lights;
	Weather=FindObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	for (UStaticMeshComponent* Piece : Pieces)
	{
		if (Piece->ComponentHasTag(TEXT("MattekarOlthoiGalleryTissue")))
		{
			TissueMeshes.Add(Piece);
		}
	}
	for (const FAcOlthoiHiveLight& Spec : Specs)
	{
		FAcOlthoiLightState& State=Lights.AddDefaulted_GetRef(); State.Mesh=Pieces[Spec.Piece];
		if (Spec.MotionIndex!=INDEX_NONE) { State.Mesh->SetMobility(EComponentMobility::Movable); }
		State.Material=Cast<UMaterialInstanceDynamic>(State.Mesh->GetMaterial(0));
		if (!State.Material) { State.Material=State.Mesh->CreateDynamicMaterialInstance(0); }
		if (State.Material) { State.Material->SetVectorParameterValue(TEXT("HiveColour"),Spec.Colour); }
		if (Spec.Strength <= 0.f)
		{
			continue;
		}
		UPointLightComponent* Light=Spec.bSpot?NewObject<USpotLightComponent>(GetOwner()):NewObject<UPointLightComponent>(GetOwner());
		State.Light=Light; Light->SetupAttachment(&InSource); Light->SetMobility(EComponentMobility::Movable);
		Light->ComponentTags.Add(TEXT("MattekarOlthoiLight")); Light->SetRelativeLocation(Spec.Position);
		Light->SetIntensityUnits(ELightUnits::Unitless); Light->SetUseInverseSquaredFalloff(false);
		Light->SetLightFalloffExponent(2); Light->SetAttenuationRadius(Spec.Radius);
		Light->SetLightColor(Spec.Colour); Light->SetCastShadows(true); Light->SetIntensity(0);
		Light->SetSourceRadius(Spec.bSpot?(Spec.MotionIndex==INDEX_NONE?24.0f:22.0f):(Spec.MotionIndex==INDEX_NONE?14.0f:10.0f));
		Light->LightingChannels.bChannel0=true; Light->LightingChannels.bChannel1=false; Light->LightingChannels.bChannel2=false;
		if (USpotLightComponent* Spot=Cast<USpotLightComponent>(Light))
		{
			Spot->SetInnerConeAngle(Spec.MotionIndex==INDEX_NONE?18:30);
			Spot->SetOuterConeAngle(Spec.MotionIndex==INDEX_NONE?44:64);
			Spot->SetRelativeRotation((Spec.Target-Spec.Position).Rotation());
		}
		Light->RegisterComponent();
	}
}

void UAcOlthoiHiveMotion::RefreshDrivers()
{
	// Dressing precedes native fixtures. Revisit after streaming and when a nearer
	// fixture arrives; never latch permanently onto another cell's first light.
	for (int32 Index=0; Index<Lights.Num(); ++Index)
	{
		FAcOlthoiLightState& State=Lights[Index];
		const FAcOlthoiHiveLight& Spec=Specs[Index];
		const FVector Position=Source->GetComponentTransform().TransformPosition(Spec.DriverOffset);
		double Best=FMath::Square(1000.0);
		UPointLightComponent* Previous=State.Driver.Get();
		State.Driver.Reset();
		for (TObjectIterator<UPointLightComponent> It; It; ++It)
		{
			if (It->GetWorld()!=GetWorld() || !It->IsRegistered() || It->ComponentHasTag(TEXT("MattekarOlthoiLight"))) { continue; }
			const AActor* Owner=It->GetOwner();
			const USceneComponent* Root=Owner?Owner->GetRootComponent():nullptr;
			if (!Root || !Root->ComponentTags.ContainsByPredicate([](FName Tag)
				{ return Tag.ToString().StartsWith(TEXT("AcSource_0x")); })) { continue; }
			const double Distance=FVector::DistSquared(It->GetComponentLocation(),Position);
			if (Distance<Best) { Best=Distance; State.Driver=*It; }
		}
		if (Previous!=State.Driver.Get())
		{
			UE_LOG(LogAcWorldStream,Verbose,TEXT("OlthoiHive: %s driver %s, %.1f cm"),
				*GetNameSafe(Source.Get()),*GetNameSafe(State.Driver.Get()),FMath::Sqrt(Best));
		}
	}
}

void UAcOlthoiHiveMotion::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime,TickType,ThisTickFunction);
	if (!Source.IsValid() || !Anchor.IsValid()) { DestroyComponent(); return; }
	const bool bShown=Anchor->IsVisible() && !Anchor->GetOwner()->IsHidden() && UAcHoltburgPresentationComponent::IsDrawn(*Source.Get());
	const double Seconds=GetWorld()->GetTimeSeconds();
	if (Seconds>=NextDriverRefresh)
	{
		RefreshDrivers();
		NextDriverRefresh=Seconds+1;
		if (!Weather) { Weather=FindObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather")); }
	}
	const float Still=1-FMath::Clamp(Weather?UKismetMaterialLibrary::GetScalarParameterValue(GetWorld(),Weather,TEXT("BiomeReducedMotion")):0.0f,0.0f,1.0f);
	if (bShown)
	{
		TissueTime += FMath::Max(0.f, DeltaTime) * Still;
	}
	for (UStaticMeshComponent* Mesh : TissueMeshes)
	{
		if (!IsValid(Mesh)) { continue; }
		// Surface-tier changes may replace a binding; keep the local phase on the drawn MID.
		UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
		if (!Material) { Material = Mesh->CreateDynamicMaterialInstance(0); }
		if (Material)
		{
			Material->SetScalarParameterValue(TEXT("TissueTime"), static_cast<float>(TissueTime));
		}
	}
	// A whole-room remaster owns its room's light and retires the retail lights in it (#4225), so its
	// colonies are the room's light and keep the markers' level instead of following one.
	const bool bOwnsLighting = AcOlthoiWholeRoom::OwnsLighting(*Source.Get());
	for (int32 Index=0; Index<Lights.Num(); ++Index)
	{
		FAcOlthoiLightState& State=Lights[Index]; const FAcOlthoiHiveLight& Spec=Specs[Index];
		if (!State.Mesh) { continue; }
		const float Level=State.Driver.IsValid() && !bOwnsLighting?State.Driver->Intensity:RetailMarkerLevel;
		if (State.Mesh->GetMaterial(0)!=State.Material)
		{
			State.Material=Cast<UMaterialInstanceDynamic>(State.Mesh->GetMaterial(0));
			if (!State.Material) { State.Material=State.Mesh->CreateDynamicMaterialInstance(0); }
			if (State.Material) { State.Material->SetVectorParameterValue(TEXT("HiveColour"),Spec.Colour); }
		}
		float LightWeight=1, GlowWeight=1;
		if (Spec.MotionIndex!=INDEX_NONE)
		{
			const int32 Motion=Spec.MotionIndex;
			const double Period=8.8+(Motion*7%9)*.57;
			const double Phase=Seconds*UE_TWO_PI/Period+Motion*2.399963;
			double Wave=FMath::Pow(.5+.5*FMath::Sin(Phase),1.55);
			Wave=FMath::Clamp(.82*Wave+.18*(.5+.5*FMath::Sin(Phase*.61+Motion)),0.0,1.0);
			LightWeight=.82f+Still*(.58f+.48f*Wave-.82f); GlowWeight=.95f+Still*(.48f+1.12f*Wave-.95f);
			if (bShown)
			{
				const FVector Normal=(Spec.Position-Spec.Centre).GetSafeNormal();
				const double Sway=Still*FMath::Sin(Phase*.73+Motion*.6);
				const double Lift=Still*.7*FMath::Sin(Phase*.87+Motion);
				const double Scale=Spec.Scale*(1+Still*(-.06+.18*Wave));
				State.Mesh->SetRelativeScale3D(FVector(Scale));
				State.Mesh->SetRelativeLocation(Spec.Centre+Normal*(Still*1.8*Wave)+FVector(Sway*1.6,0,Lift)-Spec.DonorCentre*Scale);
				const FVector Position=Spec.Position+Normal*(Still*5*(Wave-.5))+FVector(Sway*8,0,Lift);
				if (State.Light)
				{
					State.Light->SetRelativeLocation(Position);
				}
				if (Spec.bSpot && State.Light)
				{
					const double Sweep=Still*22*FMath::Sin(Phase*.66+Motion*.8);
					State.Light->SetRelativeRotation((Spec.Target+FVector(Sweep,0,Sweep*.35)-Position).Rotation());
				}
			}
		}
		if (State.Light)
		{
			State.Light->SetIntensity(bShown?Level*Spec.Strength*LightWeight:0);
			State.Light->SetVisibility(bShown);
		}
		if (Spec.Glow>0 && State.Material) { State.Material->SetScalarParameterValue(TEXT("HiveGlow"),bShown?Level*Spec.Glow*GlowWeight:0); }
	}
}

void UAcOlthoiHiveMotion::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (FAcOlthoiLightState& State : Lights) { if (State.Light) { State.Light->DestroyComponent(); } }
	Lights.Reset(); Super::OnComponentDestroyed(bDestroyingHierarchy);
}
