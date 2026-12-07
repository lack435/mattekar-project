// Saliva for an authored creature (fx.json drool): FAcCreatureDroolSim's strands and drops, drawn as
// instanced ellipsoids in world space while the pilot is drawn.

#include "AcCreaturePilotComponent.h"
#include "AcBridgeLog.h"
#include "AcWorldPick.h"
#include "AnimationRuntime.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

static const TCHAR* const DroolMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const DroolMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_CreatureSaliva.M_CreatureSaliva");
static const TCHAR* const WeatherCollectionPath = TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");
// The engine sphere is 100 cm across.
static constexpr double SphereDiameterCm = 100.0;
// Sideways acceleration on the saliva in full wind, cm/s^2.
static constexpr double WindAccelerationCm = 150.0;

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
			DroolAnchors.Emplace(Point.Bone,
				FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,Bone).InverseTransformPosition(Point.Position));
		}
	}
}

void UAcCreaturePilotComponent::UpdateDrool(float DeltaTime)
{
	LoadFx();
	const bool bDraw = !DroolAnchors.IsEmpty() && !bFailed && IsVisible() && !LastPose.IsEmpty() &&
		CVarCreatureDrool.GetValueOnGameThread() != 0;
	if (!bDraw)
	{
		// Out of sight the saliva does not keep falling; it starts afresh when the creature returns.
		bDroolLive = false;
		if (DroolMesh) { DroolMesh->SetVisibility(false); }
		return;
	}
	if (!DroolMesh)
	{
		UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr,DroolMeshPath);
		UMaterialInterface* Saliva = LoadObject<UMaterialInterface>(nullptr,DroolMaterialPath);
		if (!Sphere || !Saliva)
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no saliva mesh or material"),TargetObjectId);
			DroolAnchors.Reset();
			return;
		}
		// Its instances are world-space: the component itself stays at the origin.
		DroolMesh = NewObject<UInstancedStaticMeshComponent>(GetOwner() ? static_cast<UObject*>(GetOwner()) : this);
		DroolMesh->SetFlags(RF_Transient);
		DroolMesh->SetStaticMesh(Sphere);
		DroolMesh->SetMaterial(0,Saliva);
		DroolMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		DroolMesh->SetCastShadow(false);
		DroolMesh->SetMobility(EComponentMobility::Movable);
		DroolMesh->SetUsingAbsoluteLocation(true);
		DroolMesh->SetUsingAbsoluteRotation(true);
		DroolMesh->SetUsingAbsoluteScale(true);
		// An effect on the creature, not its body: never pick geometry (#3517).
		DroolMesh->ComponentTags.Add(AcWorldPick::NoPickTag);
		DroolMesh->RegisterComponent();
		DroolMesh->SetWorldTransform(FTransform::Identity);
	}
	TArray<FVector> Anchors;
	for (const TPair<FName,FVector>& Anchor : DroolAnchors)
	{
		Anchors.Add(GetSocketTransform(Anchor.Key,RTS_World).TransformPosition(Anchor.Value));
	}
	const double Scale = GetComponentScale().X;
	if (!bDroolLive)
	{
		DroolSim.Reset(Anchors,Scale,static_cast<int32>(TargetObjectId));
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
	TArray<FTransform> Instances;
	Instances.Reserve(Blobs.Num());
	for (const FAcCreatureDroolSim::FBlob& Blob : Blobs)
	{
		const double Width = 2.0 * Blob.Radius / SphereDiameterCm;
		Instances.Emplace(FRotationMatrix::MakeFromZ(Blob.Axis).ToQuat(),Blob.Center,
			FVector(Width,Width,Blob.Length / SphereDiameterCm));
	}
	if (DroolMesh->GetInstanceCount() == Instances.Num())
	{
		DroolMesh->BatchUpdateInstancesTransforms(0,Instances,true,true);
	}
	else
	{
		DroolMesh->ClearInstances();
		DroolMesh->AddInstances(Instances,false,true);
	}
	DroolMesh->SetVisibility(true);
}

void UAcCreaturePilotComponent::DestroyDrool()
{
	if (DroolMesh) { DroolMesh->DestroyComponent(); }
	DroolMesh = nullptr;
	bDroolLive = false;
}
