#include "AcOlthoiLightOrganComponent.h"
#include "AcOlthoiCompactJunction.h"
#include "AcOlthoiDiagonal.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FOrganMount
{
	FName Profile;
	int32 Quadrant = 0;
	FVector Point = FVector::ZeroVector;
	FVector Normal = FVector::UpVector;
	float Scale = 1.f;
	FLinearColor Colour = FLinearColor::White;
	float Power = 0.f;
	float Radius = 0.f;
	float Falloff = 1.f;
	bool bNative = false;
};
}

static const FOrganMount OrganMounts[] = {
#include "AcOlthoiLightOrganData.inl"
#include "AcOlthoiGalleryLights.inl"
};

static FString OrganAsset(const TCHAR* Name)
{
	return FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/")) + Name;
}

static TArray<FOrganMount> MountsFor(FName Profile, int32 Quadrant)
{
	TArray<FOrganMount> Result;
	if (Profile == TEXT("room_transition"))
	{
		for (const FOrganMount& Mount : OrganMounts)
		{
			if (Mount.Profile == TEXT("arm_y") && Mount.Quadrant == 0 && Mount.Point.Z < 300)
			{
				// A transition's one retail marker is this lilac's light, as a tunnel's is its lilac's: reused,
				// not doubled by a light of its own.
				FOrganMount Native = Mount;
				Native.bNative = true;
				Result.Add(Native);
				return Result;
			}
		}
		return Result;
	}
	const bool bCrossing = Profile == TEXT("four_way");
	for (const FOrganMount& Mount : OrganMounts)
	{
		if ((Mount.Quadrant != INDEX_NONE && Mount.Quadrant != Quadrant) ||
			Mount.Profile != (bCrossing ? FName(TEXT("junction")) : Profile)) { continue; }
		if (bCrossing && (Mount.Point.Y < 350 || FMath::Abs(Mount.Point.X) < 250)) { continue; }
		Result.Add(Mount);
		if (bCrossing)
		{
			FOrganMount Mirrored = Mount;
			Mirrored.Point.Y *= -1;
			Mirrored.Normal.Y *= -1;
			Mirrored.bNative = false;
			Result.Add(Mirrored);
		}
	}
	return Result;
}

UAcOlthoiLightOrganComponent::UAcOlthoiLightOrganComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .1f;
}

TArray<FSoftObjectPath> UAcOlthoiLightOrganComponent::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(OrganAsset(TEXT("SM_root"))),
		AcTownDecorationAssets::ObjectPath(OrganAsset(TEXT("SM_membrane"))),
		AcTownDecorationAssets::ObjectPath(OrganAsset(TEXT("M_membrane")))};
}

bool UAcOlthoiLightOrganComponent::AreAssetsReady()
{
	return AcTownDecorationAssets::Resolve<UStaticMesh>(OrganAsset(TEXT("SM_root"))) &&
		AcTownDecorationAssets::Resolve<UStaticMesh>(OrganAsset(TEXT("SM_membrane"))) &&
		AcTownDecorationAssets::Resolve<UMaterialInterface>(OrganAsset(TEXT("M_membrane")));
}

bool UAcOlthoiLightOrganComponent::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, FName Profile, const FTransform& Frame, double Grade)
{
	UStaticMesh* Root = AcTownDecorationAssets::Resolve<UStaticMesh>(OrganAsset(TEXT("SM_root")));
	UStaticMesh* Membrane = AcTownDecorationAssets::Resolve<UStaticMesh>(OrganAsset(TEXT("SM_membrane")));
	if (!Root || !Membrane)
	{
		return false;
	}
	UAcOlthoiLightOrganComponent* Component = NewObject<UAcOlthoiLightOrganComponent>(Shell.GetOwner());
	Component->Source = &Shell;
	const int32 Quadrant = (FMath::RoundToInt(Shell.GetComponentRotation().Yaw / 90.) % 4 + 4) % 4;
	TArray<const FAcScenePlacement*> Markers;
	for (const FAcScenePlacement& Placement : Cell.Statics)
	{
		if (Placement.ModelId == 0x02000817)
		{
			Markers.Add(&Placement);
		}
	}
	const bool bCompact = Profile == TEXT("compact_junction");
	const bool bDiagonal = Profile == TEXT("diagonal");
	const FName Donor = bDiagonal ? FName(TEXT("arm_y")) : bCompact ? FName(TEXT("junction")) : Profile;
	for (FOrganMount Mount : MountsFor(Donor, Quadrant))
	{
		if (bCompact || bDiagonal)
		{
			const int32 Bays = Mount.Point.X < -100. ? 2 : 4;
			const auto SeatPoint = [bDiagonal, Bays](const FVector& Point)
			{
				return bDiagonal ? AcOlthoiDiagonal::Point(Point, Bays / 2, Bays) : AcOlthoiCompactJunction::Point(Point);
			};
			FVector Along, Other;
			Mount.Normal.FindBestAxisVectors(Along, Other);
			const FVector Across = FVector::CrossProduct(Mount.Normal, Along);
			const FVector Seat = SeatPoint(Mount.Point);
			Mount.Normal = FVector::CrossProduct(SeatPoint(Mount.Point + Along) - Seat,
				SeatPoint(Mount.Point + Across) - Seat).GetSafeNormal(UE_SMALL_NUMBER, Mount.Normal);
			Mount.Point = Seat;
		}
		FVector FaceNormal = Mount.Normal / Frame.GetScale3D();
		FaceNormal.Y -= Grade * FaceNormal.Z;
		const FVector Normal = Frame.TransformVectorNoScale(FaceNormal).GetSafeNormal();
		FVector Point = Frame.TransformPosition(Mount.Point);
		// The graded bay starts at Y=302 in the saved arm's local coordinates.
		Point.Z += Grade * (Mount.Point.Y - 302.) * Frame.GetScale3D().Y;
		const FTransform Transform(FRotationMatrix::MakeFromZ(Normal).ToQuat(), Point + Normal * 1.5, FVector(Mount.Scale));
		for (UStaticMesh* Mesh : {Root, Membrane})
		{
			UStaticMeshComponent* Added = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh,
				EAcPresentationLighting::SourceProxy, NAME_None, Transform);
			if (!Added)
			{
				Component->DestroyComponent();
				return false;
			}
			Component->Meshes.Add(Added);
			AcUtil::OptOutOfCameraCollision(*Added);
			Added->ComponentTags.Add(TEXT("MattekarOlthoiLightOrgan"));
			if (Mesh == Membrane)
			{
				Added->SetCastShadow(false);
				UMaterialInstanceDynamic* Material = Added->CreateDynamicMaterialInstance(0);
				if (!Material)
				{
					Component->DestroyComponent();
					return false;
				}
				Material->SetScalarParameterValue(TEXT("VeinGlow"), .65f);
				const float Maximum = FMath::Max3(Mount.Colour.R, Mount.Colour.G, Mount.Colour.B);
				Material->SetVectorParameterValue(TEXT("VeinTint"), Mount.Colour / Maximum);
			}
		}
		const FVector Emitter = Point + Normal * 22.;
		if (Mount.bNative && Markers.Num() == 1)
		{
			Component->bHasNative = true;
			// Both frames use the same landblock origin; subtract before applying the shell frame.
			const FVector WorldMarker = Shell.GetComponentLocation() + (Markers[0]->AcPos - Cell.AcPos) * FVector(100, -100, 100);
			Component->NativeMarker = Shell.GetComponentTransform().InverseTransformPosition(WorldMarker);
			Component->NativeEmitter = Emitter;
			Component->NativeTint = Mount.Colour;
			continue;
		}
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Shell.GetOwner());
		Light->SetupAttachment(&Shell);
		Light->SetRelativeLocation(Emitter);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Unitless);
		Light->SetUseInverseSquaredFalloff(false);
		Light->SetIntensity(Mount.Power);
		Light->SetLightColor(Mount.Colour);
		Light->SetAttenuationRadius(Mount.Radius);
		Light->SetLightFalloffExponent(Mount.Falloff);
		Light->SetSourceRadius(12.f);
		Light->SetCastShadows(true);
		Light->SetVisibility(false);
		Light->ComponentTags.Add(TEXT("MattekarOlthoiOrganLight"));
		Light->RegisterComponent();
		Component->Lights.Add(Light);
	}
	if (Component->Meshes.IsEmpty())
	{
		Component->DestroyComponent();
		return true;
	}
	Component->RegisterComponent();
	return true;
}

bool UAcOlthoiLightOrganComponent::IsPresented() const
{
	return Source && !Source->GetOwner()->IsHidden() && !Meshes.IsEmpty() &&
		IsValid(Meshes[0]) && Meshes[0]->IsVisible();
}

void UAcOlthoiLightOrganComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const bool bVisible = IsPresented();
	for (UPointLightComponent* Light : Lights)
	{
		if (Light && Light->IsVisible() != bVisible)
		{
			Light->SetVisibility(bVisible);
		}
	}
}

bool UAcOlthoiLightOrganComponent::FindNativeLightLook(const ULightComponent& Light, FAcOlthoiOrganLightLook& OutLook)
{
	const AActor* Owner = Light.GetOwner();
	if (!Owner)
	{
		return false;
	}
	for (TObjectIterator<UAcOlthoiLightOrganComponent> It; It; ++It)
	{
		const UAcOlthoiLightOrganComponent& Organ = **It;
		if (Organ.GetWorld() == Light.GetWorld() && Organ.bHasNative && Organ.IsPresented() &&
			Organ.Source->GetComponentTransform().TransformPosition(Organ.NativeMarker).Equals(Owner->GetActorLocation(), 1.))
		{
			OutLook.Location = Organ.Source->GetComponentTransform().TransformPosition(Organ.NativeEmitter);
			OutLook.Colour = Organ.NativeTint;
			return true;
		}
	}
	return false;
}

void UAcOlthoiLightOrganComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Lights)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (IsValid(Mesh)) { Mesh->DestroyComponent(); }
	}
	Lights.Empty();
	Meshes.Empty();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
