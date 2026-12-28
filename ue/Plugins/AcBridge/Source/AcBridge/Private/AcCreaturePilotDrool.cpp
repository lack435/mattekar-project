// Saliva for an authored creature (fx.json drool): FAcCreatureDroolSim's strands and drops, drawn as
// instanced ellipsoids in world space while the pilot is drawn.

#include "AcCreaturePilotComponent.h"
#include "AcBridgeLog.h"
#include "AcWorldPick.h"
#include "AnimationRuntime.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

static const TCHAR* const DroolMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const DroolMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_CreatureSaliva.M_CreatureSaliva");
static const TCHAR* const AcidDroolMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_CreatureAcidDrool.M_CreatureAcidDrool");
static const TCHAR* const BloodDroolMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_CreatureBloodDrool.M_CreatureBloodDrool");
static const TCHAR* const WeatherCollectionPath = TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");

static const TCHAR* DroolMaterialPathForStyle(EAcCreatureDroolStyle Style)
{
	switch (Style)
	{
	case EAcCreatureDroolStyle::Acid:
		return AcidDroolMaterialPath;
	case EAcCreatureDroolStyle::Blood:
		return BloodDroolMaterialPath;
	default:
		return DroolMaterialPath;
	}
}
// The engine sphere is 100 cm across.
static constexpr double SphereDiameterCm = 100.0;
// Sideways acceleration on the saliva in full wind, cm/s^2.
static constexpr double WindAccelerationCm = 150.0;
// Beyond 14 m, a 3 mm strand is sub-pixel; skip simulation and draw calls so swarms of 20-30 Olthoi stay cheap.
static constexpr double MaxDroolDistanceSqCm = 1400.0 * 1400.0;

static TAutoConsoleVariable<int32> CVarCreatureDrool(
	TEXT("ac.CreatureDrool"), 1,
	TEXT("1 hangs saliva from authored creatures' fx.json drool points; 0 hides it."));

void UAcCreaturePilotComponent::LoadFx()
{
	const USkinnedAsset* Asset = GetSkinnedAsset();
	if (!bFxLoaded && Asset)
	{
		bFxLoaded = true;
		const FReferenceSkeleton& Reference = Asset->GetRefSkeleton();
		TArray<FName> BoneNames;
		for (const FMeshBoneInfo& Bone : Reference.GetRefBoneInfo()) { BoneNames.Add(Bone.Name); }
		FString Error;
		if (!AcLoadCreaturePilotFx(AuthoredDirectory,BoneNames,Fx,Error))
		{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X draws no fx: %s"),TargetObjectId,*Error); }
		for (const FAcCreaturePilotDroolPoint& Point : Fx ? Fx->Drool : TArray<FAcCreaturePilotDroolPoint>())
		{
			// fx.json places the point in the bind pose; it rides its bone from there.
			const int32 Bone = Reference.FindBoneIndex(Point.Bone);
			FAcCreaturePilotDroolPoint& Anchor = DroolAnchors.AddDefaulted_GetRef();
			Anchor.Bone = Point.Bone;
			Anchor.Position = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,Bone).InverseTransformPosition(Point.Position);
			Anchor.Style = Point.Style;
		}
		if (Fx && Fx->Bindings.IsSet())
		{
			for (const FAcCreaturePilotBindingLink& Link : Fx->Bindings->Links)
			{
				const int32 BoneA = Reference.FindBoneIndex(Link.BoneA);
				const int32 BoneB = Reference.FindBoneIndex(Link.BoneB);
				FAcCreaturePilotBindingLink& Local = BindingLinks.AddDefaulted_GetRef();
				Local.BoneA = Link.BoneA;
				Local.PositionA = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,BoneA).InverseTransformPosition(Link.PositionA);
				Local.BoneB = Link.BoneB;
				Local.PositionB = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,BoneB).InverseTransformPosition(Link.PositionB);
				Local.RestLengthCm = Link.RestLengthCm;
			}
			for (const FAcCreaturePilotDustPoint& Point : Fx->Bindings->DustPoints)
			{
				const int32 Bone = Reference.FindBoneIndex(Point.Bone);
				FAcCreaturePilotDustPoint& Local = BindingDustPoints.AddDefaulted_GetRef();
				Local.Bone = Point.Bone;
				Local.Position = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,Bone).InverseTransformPosition(Point.Position);
				Local.RadiusCm = Point.RadiusCm;
			}
			for (const FAcCreaturePilotWaterRim& Rim : Fx->Bindings->WaterRims)
			{
				const int32 Bone = Reference.FindBoneIndex(Rim.Bone);
				const FTransform RefInv = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,Bone).Inverse();
				FAcWaterBasinPose& Local = BindingWaterRims.AddDefaulted_GetRef();
				Local.Bone = Rim.Bone;
				Local.LocalCenter = RefInv.TransformPosition(Rim.Center);
				Local.LocalUp = RefInv.TransformVectorNoScale(FVector::UpVector).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
				Local.LocalRight = RefInv.TransformVectorNoScale(FVector::ForwardVector).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
				Local.LocalForward = RefInv.TransformVectorNoScale(FVector::RightVector).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
				Local.RadiusCm = Rim.RadiusCm;
				Local.SloshHz = Rim.SloshHz;
			}
			if (Fx->Bindings->Style == EAcCreatureBindingStyle::Water && !BindingWaterRims.IsEmpty() && Fit.IsRigid())
			{
				WaterPose = MakeUnique<FAcCreatureWaterPose>();
				if (!WaterPose->Initialize(BoneNames))
				{
					WaterPose.Reset();
				}
			}
		}
	}
}

void UAcCreaturePilotComponent::UpdateDrool(float DeltaTime)
{
	LoadFx();
	bool bWithinDistance = true;
	if (const UWorld* World = GetWorld())
	{
		if (const APlayerController* Controller = World->GetFirstPlayerController())
		{
			if (const APlayerCameraManager* Camera = Controller->PlayerCameraManager)
			{
				bWithinDistance = FVector::DistSquared(GetComponentLocation(),Camera->GetCameraLocation()) <= MaxDroolDistanceSqCm;
			}
		}
	}
	const bool bDraw = bWithinDistance && !DroolAnchors.IsEmpty() && !bFailed && IsVisible() && !LastPose.IsEmpty() &&
		CVarCreatureDrool.GetValueOnGameThread() != 0;
	if (!bDraw)
	{
		// Out of sight or past cull range the drool does not keep falling; it starts afresh when close again.
		bDroolLive = false;
		for (TObjectPtr<UInstancedStaticMeshComponent>& Mesh : DroolMeshes)
		{
			if (Mesh) { Mesh->SetVisibility(false); }
		}
		return;
	}
	if (DroolMeshes.Num() < FAcCreaturePilotFx::DroolStyleCount)
	{
		DroolMeshes.SetNum(FAcCreaturePilotFx::DroolStyleCount);
	}
	TArray<FVector, TInlineAllocator<FAcCreaturePilotFx::MaxDroolPoints>> Anchors;
	TArray<int32, TInlineAllocator<FAcCreaturePilotFx::MaxDroolPoints>> AnchorStyles;
	bool StyleUsed[FAcCreaturePilotFx::DroolStyleCount] = {};
	for (const FAcCreaturePilotDroolPoint& Anchor : DroolAnchors)
	{
		Anchors.Add(GetSocketTransform(Anchor.Bone,RTS_World).TransformPosition(Anchor.Position));
		const int32 StyleIndex = FMath::Clamp(static_cast<int32>(Anchor.Style),0,FAcCreaturePilotFx::DroolStyleCount - 1);
		AnchorStyles.Add(StyleIndex);
		StyleUsed[StyleIndex] = true;
	}
	for (int32 StyleIndex = 0; StyleIndex < FAcCreaturePilotFx::DroolStyleCount; ++StyleIndex)
	{
		if (!StyleUsed[StyleIndex] || DroolMeshes[StyleIndex]) { continue; }
		UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr,DroolMeshPath);
		const TCHAR* const MaterialPath = DroolMaterialPathForStyle(static_cast<EAcCreatureDroolStyle>(StyleIndex));
		UMaterialInterface* DroolMaterial = LoadObject<UMaterialInterface>(nullptr,MaterialPath);
		if (!Sphere || !DroolMaterial)
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no drool mesh or material (%s)"),TargetObjectId,MaterialPath);
			DroolAnchors.Reset();
			return;
		}
		// Its instances are world-space: the component itself stays at the origin.
		UInstancedStaticMeshComponent* Mesh = NewObject<UInstancedStaticMeshComponent>(GetOwner() ? static_cast<UObject*>(GetOwner()) : this);
		Mesh->SetFlags(RF_Transient);
		Mesh->SetStaticMesh(Sphere);
		Mesh->SetMaterial(0,DroolMaterial);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetUsingAbsoluteLocation(true);
		Mesh->SetUsingAbsoluteRotation(true);
		Mesh->SetUsingAbsoluteScale(true);
		// An effect on the creature, not its body: never pick geometry (#3517).
		Mesh->ComponentTags.Add(AcWorldPick::NoPickTag);
		Mesh->RegisterComponent();
		Mesh->SetWorldTransform(FTransform::Identity);
		DroolMeshes[StyleIndex] = Mesh;
	}
	const double Scale = GetComponentScale().X;
	if (!bDroolLive)
	{
		DroolSim.Reset(Anchors,Scale,static_cast<int32>(TargetObjectId),AnchorStyles);
		bDroolLive = true;
	}
	if (!WeatherCollection) { WeatherCollection = LoadObject<UMaterialParameterCollection>(nullptr,WeatherCollectionPath); }
	FLinearColor Wind(0.0f, 0.0f, 0.0f, 0.0f);
	if (WeatherCollection && GetWorld())
	{
		if (const UMaterialParameterCollectionInstance* Weather = GetWorld()->GetParameterCollectionInstance(WeatherCollection))
		{ Weather->GetVectorParameterValue(TEXT("BiomeWind"),Wind); }
	}
	DroolSim.Step(Anchors,FVector(Wind.R,Wind.G,0.0) * WindAccelerationCm,Scale,DeltaTime);
	TArray<FAcCreatureDroolSim::FBlob> Blobs;
	DroolSim.GetBlobs(Scale,Blobs);
	TArray<FTransform> InstancesByStyle[FAcCreaturePilotFx::DroolStyleCount];
	for (const FAcCreatureDroolSim::FBlob& Blob : Blobs)
	{
		const int32 StyleIndex = FMath::Clamp(Blob.Style,0,FAcCreaturePilotFx::DroolStyleCount - 1);
		const double Width = 2.0 * Blob.Radius / SphereDiameterCm;
		InstancesByStyle[StyleIndex].Emplace(FRotationMatrix::MakeFromZ(Blob.Axis).ToQuat(),Blob.Center,
			FVector(Width,Width,Blob.Length / SphereDiameterCm));
	}
	for (int32 StyleIndex = 0; StyleIndex < FAcCreaturePilotFx::DroolStyleCount; ++StyleIndex)
	{
		UInstancedStaticMeshComponent* Mesh = DroolMeshes[StyleIndex];
		if (!Mesh) { continue; }
		const TArray<FTransform>& Instances = InstancesByStyle[StyleIndex];
		if (Mesh->GetInstanceCount() == Instances.Num())
		{
			if (!Instances.IsEmpty())
			{
				Mesh->BatchUpdateInstancesTransforms(0,Instances,true,true);
			}
		}
		else
		{
			Mesh->ClearInstances();
			if (!Instances.IsEmpty())
			{
				Mesh->AddInstances(Instances,false,true);
			}
		}
		Mesh->SetVisibility(!Instances.IsEmpty());
	}
}

void UAcCreaturePilotComponent::DestroyDrool()
{
	for (TObjectPtr<UInstancedStaticMeshComponent>& Mesh : DroolMeshes)
	{
		if (Mesh) { Mesh->DestroyComponent(); }
	}
	DroolMeshes.Reset();
	bDroolLive = false;
}
