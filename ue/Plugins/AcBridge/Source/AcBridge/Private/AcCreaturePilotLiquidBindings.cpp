// Optical crystal and surface-tension water floating-construct bindings (fx-7 bindings.style = crystal | water),
// split out from AcCreaturePilotBindings.cpp to keep each translation unit cohesive and well under size limits.

#include "AcCreaturePilotBindingsInternal.h"
#include "AcCreaturePilotComponent.h"
#include "AcBridgeLog.h"
#include "AcWorldPick.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "ProceduralMeshComponent.h"

static const TCHAR* const BindingWaterCrestMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureWaterCrest.M_CreatureWaterCrest");
static const TCHAR* const BindingWaterPuddleMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreatureWaterPuddle.M_CreatureWaterPuddle");
static const TCHAR* const BindingPrismRayMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePrismRay.M_CreaturePrismRay");
static const TCHAR* const BindingPrismCausticsMaterialPath =
	TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePrismCaustics.M_CreaturePrismCaustics");

static bool IsBindingMaterialReady(const UMaterialInterface* Material)
{
	if (!Material)
	{
		return false;
	}
#if WITH_EDITOR
	for (const UMaterialInterface* Current = Material; Current;)
	{
		if (!Current->IsComplete())
		{
			return false;
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
		Current = Instance ? Instance->Parent.Get() : nullptr;
	}
#endif
	return true;
}

static void RequestBindingMaterialShaders(UMaterialInterface* Material)
{
#if WITH_EDITOR
	TArray<UMaterialInterface*, TInlineAllocator<4>> Incomplete;
	for (UMaterialInterface* Current = Material; Current;)
	{
		if (!Current->IsComplete())
		{
			Incomplete.AddUnique(Current);
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
		Current = Instance ? Instance->Parent.Get() : nullptr;
	}
	if (Incomplete.IsEmpty())
	{
		return;
	}
	FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::SyncWithRenderingThread);
	for (UMaterialInterface* Item : Incomplete)
	{
		UpdateContext.AddMaterialInterface(Item);
		Item->CacheShaders(EMaterialShaderPrecompileMode::Background);
	}
#else
	(void)Material;
#endif
}

static const FName WaterAuraSplashCountParam(TEXT("User.SplashCount"));
static const FName WaterAuraGroundZParam(TEXT("User.GroundZ"));
static const FName WaterAuraScaleParam(TEXT("User.SpringScale"));
static const FName WaterAuraSpringParams[FAcCreatureWaterBasinSim::MaxBasins] = {
	FName(TEXT("User.Spring0")), FName(TEXT("User.Spring1")), FName(TEXT("User.Spring2")), FName(TEXT("User.Spring3")),
	FName(TEXT("User.Spring4")), FName(TEXT("User.Spring5")), FName(TEXT("User.Spring6")), FName(TEXT("User.Spring7"))
};
static const FName WaterAuraSplashPosParams[FAcCreatureWaterBasinSim::MaxSplashSources] = {
	FName(TEXT("User.SplashPos0")), FName(TEXT("User.SplashPos1")), FName(TEXT("User.SplashPos2")),
	FName(TEXT("User.SplashPos3")), FName(TEXT("User.SplashPos4")), FName(TEXT("User.SplashPos5")),
	FName(TEXT("User.SplashPos6")), FName(TEXT("User.SplashPos7")), FName(TEXT("User.SplashPos8")),
	FName(TEXT("User.SplashPos9")), FName(TEXT("User.SplashPos10")), FName(TEXT("User.SplashPos11"))
};
static const FName WaterAuraSplashVelParams[FAcCreatureWaterBasinSim::MaxSplashSources] = {
	FName(TEXT("User.SplashVel0")), FName(TEXT("User.SplashVel1")), FName(TEXT("User.SplashVel2")),
	FName(TEXT("User.SplashVel3")), FName(TEXT("User.SplashVel4")), FName(TEXT("User.SplashVel5")),
	FName(TEXT("User.SplashVel6")), FName(TEXT("User.SplashVel7")), FName(TEXT("User.SplashVel8")),
	FName(TEXT("User.SplashVel9")), FName(TEXT("User.SplashVel10")), FName(TEXT("User.SplashVel11"))
};
static const FName WaterAuraSplashMetaParams[FAcCreatureWaterBasinSim::MaxSplashSources] = {
	FName(TEXT("User.SplashMeta0")), FName(TEXT("User.SplashMeta1")), FName(TEXT("User.SplashMeta2")),
	FName(TEXT("User.SplashMeta3")), FName(TEXT("User.SplashMeta4")), FName(TEXT("User.SplashMeta5")),
	FName(TEXT("User.SplashMeta6")), FName(TEXT("User.SplashMeta7")), FName(TEXT("User.SplashMeta8")),
	FName(TEXT("User.SplashMeta9")), FName(TEXT("User.SplashMeta10")), FName(TEXT("User.SplashMeta11"))
};

void UAcCreaturePilotComponent::BindWaterAuraComponent(UNiagaraComponent& Component)
{
	if (!BindingWaterRims.IsEmpty() && CachedWaterAura.Get() != &Component)
	{
		CachedWaterAura = &Component;
		PushWaterAuraSources(GetComponentLocation().Z, bBindingsLive);
	}
}

void UAcCreaturePilotComponent::PushWaterAuraSources(double GroundZCm, bool bAlive)
{
	UNiagaraComponent* Aura = CachedWaterAura.Get();
	if (!Aura || !Aura->IsActive())
	{
		return;
	}
	Aura->SetVariableFloat(WaterAuraGroundZParam, static_cast<float>(GroundZCm));
	if (!bAlive)
	{
		Aura->SetVariableFloat(WaterAuraSplashCountParam, 0.0f);
		return;
	}
	const TConstArrayView<FAcWaterSpring> Springs = WaterBasinSim.GetSprings();
	Aura->SetVariableFloat(WaterAuraScaleParam, static_cast<float>(GetComponentScale().X));
	for (int32 Index = 0; Index < Springs.Num(); ++Index)
	{
		const FAcWaterSpring& Spring = Springs[Index];
		Aura->SetVariableVec4(WaterAuraSpringParams[Index], FVector4(Spring.Center, Spring.Brightness));
	}
	const TConstArrayView<FAcWaterSplashSource> Sources = WaterBasinSim.GetSplashSources();
	const int32 Count = FMath::Min(Sources.Num(), FAcCreatureWaterBasinSim::MaxSplashSources);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FAcWaterSplashSource& Splash = Sources[Index];
		Aura->SetVariableVec3(WaterAuraSplashPosParams[Index], Splash.WorldPosition);
		Aura->SetVariableVec3(WaterAuraSplashVelParams[Index], Splash.WorldVelocity);
		Aura->SetVariableVec4(WaterAuraSplashMetaParams[Index],
			FVector4(Splash.Intensity, Splash.Phase, Splash.RadiusCm,
				static_cast<double>(Splash.Kind) + static_cast<double>(FMath::Clamp(Splash.Seed, 0.0f, 0.99f))));
	}
	Aura->SetVariableFloat(WaterAuraSplashCountParam, static_cast<float>(Count));
}

void UAcCreaturePilotComponent::UpdateWaterBindings(float DeltaTime, const FAcCreaturePilotBindings& Config,
	UObject* Outer, double Scale, double GroundZCm, bool bAlive)
{
	if (BindingFilamentMesh) { BindingFilamentMesh->SetVisibility(false); }
	if (BindingMoteMesh) { BindingMoteMesh->SetVisibility(false); }
	if (BindingPebbleMesh) { BindingPebbleMesh->SetVisibility(false); }
	if (Config.Strength <= 0.0f)
	{
		if (BindingMagmaMesh) { BindingMagmaMesh->SetVisibility(false); }
		if (BindingWaterBasinMesh) { BindingWaterBasinMesh->SetVisibility(false); }
		if (BindingDustMesh) { BindingDustMesh->SetVisibility(false); }
		if (BindingCausticDecal) { BindingCausticDecal->SetVisibility(false); }
		PushWaterAuraSources(GroundZCm, false);
		return;
	}

	// The sheet mesh, spray and wet ground share the same ankle rims.
	for (FAcWaterBasinPose& Pose : BindingWaterRims)
	{
		Pose.BoneWorld = GetSocketTransform(Pose.Bone, RTS_World);
	}
	if (!BindingWaterBasinMesh)
	{
		if (UMaterialInterface* CrestBase = LoadObject<UMaterialInterface>(nullptr, BindingWaterCrestMaterialPath))
		{
			if (!bWaterBasinShadersRequested)
			{
				RequestBindingMaterialShaders(CrestBase);
				bWaterBasinShadersRequested = true;
			}
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(CrestBase, Outer);
			Mid->SetVectorParameterValue(TEXT("WaterColour"), Config.Colour);
			Mid->SetScalarParameterValue(TEXT("WaterStrength"), Config.Strength);
			BindingWaterBasinMaterial = Mid;
			BindingWaterBasinMesh = AcCreatureBindingsInternal::CreateBridgeMesh(Outer, Mid);
			BindingWaterBasinMesh->SetCastShadow(false);
			BindingWaterBasinMesh->SetTranslucentSortPriority(1);
			BindingWaterBasinMesh->SetVisibility(false);
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT object=0x%08X: no water crest material (%s)"),
				TargetObjectId, BindingWaterCrestMaterialPath);
		}
	}
	if (BindingWaterBasinMesh && BindingWaterBasinMaterial)
	{
		const UWorld* World = GetWorld();
		if (!World || !bAlive || !IsBindingMaterialReady(BindingWaterBasinMaterial))
		{
			BindingWaterBasinMesh->SetVisibility(false);
		}
		else
		{
			WaterBasinSim.Step(BindingWaterRims, Scale, World->GetTimeSeconds(), GroundZCm, WaterBasinBuffers);
			if (!WaterBasinBuffers.Positions.IsEmpty())
			{
				// RGB stores foam, spring light and tear masks. Mesh updates
				// otherwise apply an sRGB curve that creation skips.
				constexpr bool bConvertToSRGB = false;
				if (WaterBasinBuiltSignature != WaterBasinBuffers.TopologySignature)
				{
					BindingWaterBasinMesh->CreateMeshSection_LinearColor(
						0, WaterBasinBuffers.Positions, WaterBasinBuffers.Triangles,
						WaterBasinBuffers.Normals, WaterBasinBuffers.Uvs,
						WaterBasinBuffers.Colors, WaterBasinBuffers.Tangents, false, bConvertToSRGB);
					WaterBasinBuiltSignature = WaterBasinBuffers.TopologySignature;
				}
				else
				{
					BindingWaterBasinMesh->UpdateMeshSection_LinearColor(
						0, WaterBasinBuffers.Positions, WaterBasinBuffers.Normals,
						WaterBasinBuffers.Uvs, WaterBasinBuffers.Colors, WaterBasinBuffers.Tangents, bConvertToSRGB);
				}
				if (!BindingWaterBasinMesh->IsVisible()) { BindingWaterBasinMesh->SetVisibility(true); }
			}
			else if (BindingWaterBasinMesh->IsVisible())
			{
				BindingWaterBasinMesh->SetVisibility(false);
			}
		}
	}
	PushWaterAuraSources(GroundZCm, bAlive && BindingWaterBasinMesh && BindingWaterBasinMesh->IsVisible());

	// Ground-conformed dark wet puddle, outward foot ripples, and sunlit/moonlit water caustics.
	if (!bAlive)
	{
		if (BindingCausticDecal) { BindingCausticDecal->SetVisibility(false); }
		return;
	}
	if (!BindingCausticDecal)
	{
		if (UMaterialInterface* PuddleBase = LoadObject<UMaterialInterface>(nullptr, BindingWaterPuddleMaterialPath))
		{
			if (!bCausticShadersRequested)
			{
				RequestBindingMaterialShaders(PuddleBase);
				bCausticShadersRequested = true;
			}
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(PuddleBase, Outer);
			UDecalComponent* Decal = NewObject<UDecalComponent>(Outer);
			Decal->SetFlags(RF_Transient);
			Decal->SetUsingAbsoluteLocation(true);
			Decal->SetUsingAbsoluteRotation(true);
			Decal->SetUsingAbsoluteScale(true);
			Decal->SetFadeScreenSize(0.0f);
			Decal->SetDecalMaterial(Mid);
			Decal->SetVisibility(false);
			Decal->ComponentTags.Add(AcWorldPick::NoPickTag);
			Decal->RegisterComponent();
			BindingCausticMaterial = Mid;
			BindingCausticDecal = Decal;
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT object=0x%08X: no water puddle material (%s)"),
				TargetObjectId, BindingWaterPuddleMaterialPath);
		}
	}
	if (BindingCausticDecal && BindingCausticMaterial)
	{
		if (!IsBindingMaterialReady(BindingCausticMaterial))
		{
			if (BindingCausticDecal->IsVisible()) { BindingCausticDecal->SetVisibility(false); }
		}
		else
		{
			const FVector ComponentLoc = GetComponentLocation();
			const float ClampedDt = FMath::Clamp(DeltaTime, 0.0f, 0.1f);
			const float ObjectSeed = FMath::Frac(static_cast<float>(TargetObjectId) * 0.61803399f);
			const double DecalRadiusCm = 175.0 * Scale;
			const FVector DecalOrigin(ComponentLoc.X, ComponentLoc.Y, GroundZCm + 24.0 * Scale);
			const FRotator DecalRot(-90.0, 0.0, 0.0);
			BindingCausticDecal->SetWorldLocation(DecalOrigin);
			BindingCausticDecal->SetWorldRotation(DecalRot);
			BindingCausticDecal->DecalSize = FVector(105.0 * Scale, DecalRadiusCm, DecalRadiusCm);

			static const FName BoneShinL(TEXT("shin_l"));
			static const FName BoneShinR(TEXT("shin_r"));
			const auto FootCenter = [&](FName Bone, double Side)
			{
				// The shin pivot is at the knee and can travel well past the planted foot.
				if (const FAcWaterBasinPose* Rim = BindingWaterRims.FindByPredicate(
					[Bone](const FAcWaterBasinPose& Pose) { return Pose.Bone == Bone; }))
				{
					return Rim->BoneWorld.TransformPosition(Rim->LocalCenter);
				}
				return DoesSocketExist(Bone) ? GetSocketTransform(Bone, RTS_World).GetLocation()
					: ComponentLoc + FVector(Side * 38.0 * Scale, 0.0, 25.0 * Scale);
			};

			const FTransform DecalXf(DecalRot, DecalOrigin);
			const auto ProjectFoot = [&DecalXf, DecalRadiusCm](const FVector& WorldPos) -> FVector2D
			{
				const FVector Local = DecalXf.InverseTransformPosition(WorldPos);
				return FVector2D(
					FMath::Clamp(Local.Z / DecalRadiusCm, -0.72, 0.72),
					FMath::Clamp(Local.Y / DecalRadiusCm, -0.72, 0.72));
			};
			const FVector2D RawFootL = ProjectFoot(FootCenter(BoneShinL, 1.0));
			const FVector2D RawFootR = ProjectFoot(FootCenter(BoneShinR, -1.0));
			if (!bHasCrystalSmoothState)
			{
				CrystalSmoothLegL = RawFootL;
				CrystalSmoothLegR = RawFootR;
				bHasCrystalSmoothState = true;
			}
			else
			{
				const double Alpha = 1.0 - FMath::Exp(-14.0 * static_cast<double>(ClampedDt));
				CrystalSmoothLegL = FMath::Lerp(CrystalSmoothLegL, RawFootL, Alpha);
				CrystalSmoothLegR = FMath::Lerp(CrystalSmoothLegR, RawFootR, Alpha);
			}

			BindingCausticMaterial->SetVectorParameterValue(TEXT("WaterColour"), Config.Colour);
			BindingCausticMaterial->SetScalarParameterValue(TEXT("WaterStrength"), Config.Strength);
			BindingCausticMaterial->SetScalarParameterValue(TEXT("WaterSeed"), ObjectSeed);
			BindingCausticMaterial->SetVectorParameterValue(TEXT("WaterLegs"),
				FLinearColor(static_cast<float>(CrystalSmoothLegL.X), static_cast<float>(CrystalSmoothLegL.Y),
					static_cast<float>(CrystalSmoothLegR.X), static_cast<float>(CrystalSmoothLegR.Y)));
			if (!BindingCausticDecal->IsVisible()) { BindingCausticDecal->SetVisibility(true); }
		}
	}
}

struct FCrystalRaySpec
{
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	double HalfWidthCm = 2.0;
	float Intensity = 1.0f;
	float Seed = 0.0f;
	float RayClass = 1.0f;
};

static void UpdateCrystalRayMesh(UProceduralMeshComponent* Mesh,
	TConstArrayView<FAcCreatureBindingsSim::FLinkPose> LinkPoses, const FVector& CameraLocation,
	const FQuat& BodyRotation, float WidthCm, int32 Strands, double Scale, float MotionBoost,
	float ArmLEnergy, float ArmREnergy, float TorsoEnergy, float ObjectSeed,
	int32& InOutBuiltRayCount)
{
	if (!Mesh) { return; }

	TArray<FCrystalRaySpec, TInlineAllocator<32>> Rays;
	const double BaseHalfWidth = FMath::Clamp(static_cast<double>(WidthCm), 1.0, 12.0) * 0.5 * Scale;

	// 1. Delicate straight optical light-rays bridging each intact floating crystal joint.
	for (int32 LinkIndex = 0; LinkIndex < LinkPoses.Num(); ++LinkIndex)
	{
		const FAcCreatureBindingsSim::FLinkPose& Link = LinkPoses[LinkIndex];
		const double Gap = (Link.PointB - Link.PointA).Size();
		const double MaxGap = FMath::Max(Link.RestLengthCm * 4.6, Link.RestLengthCm + 145.0 * Scale);
		if (Gap < 1.5 || Gap > MaxGap)
		{
			continue;
		}
		const float Seed = FMath::Frac(ObjectSeed + static_cast<float>(LinkIndex) * 0.371f);
		const float Hierarchy = (LinkIndex == 0) ? 1.15f : (LinkIndex <= 4 ? 0.92f : 0.78f);
		const float LimbBoost = (LinkIndex == 1 || LinkIndex == 2) ? (1.0f + 0.90f * ArmLEnergy)
			: (LinkIndex == 3 || LinkIndex == 4) ? (1.0f + 0.90f * ArmREnergy)
			: (LinkIndex == 0) ? (1.0f + 0.65f * TorsoEnergy) : 1.0f;
		Rays.Add({Link.PointA, Link.PointB, BaseHalfWidth * (1.0 + 0.25 * (LimbBoost - 1.0)),
			Hierarchy * MotionBoost * LimbBoost, Seed, 1.0f});

		if (Strands >= 2)
		{
			const FVector Axis = (Link.PointB - Link.PointA) / Gap;
			const FVector Ref = (FMath::Abs(Axis.Z) < 0.9) ? FVector::UpVector : FVector::ForwardVector;
			const FVector Perp = FVector::CrossProduct(Axis, Ref).GetSafeNormal();
			const double FanCm = BaseHalfWidth * 0.85;
			Rays.Add({Link.PointA + Perp * (FanCm * 0.35), Link.PointB - Perp * FanCm,
				BaseHalfWidth * 0.72, Hierarchy * 0.58f * MotionBoost * LimbBoost, FMath::Frac(Seed + 0.43f), 1.0f});
		}
	}

	// 2. Radial Empyrean prism diffraction rays fanning softly outward from the pelvis core gem.
	if (!LinkPoses.IsEmpty())
	{
		const FVector PelvisCore = LinkPoses[0].PointA;
		static const FVector LocalRadialDirs[4] = {
			FVector( 0.86, 0.08,  0.48),
			FVector(-0.86, 0.08,  0.48),
			FVector( 0.84, 0.04, -0.44),
			FVector(-0.84, 0.04, -0.44)
		};
		const float AttackPeak = FMath::Max3(ArmLEnergy, ArmREnergy, TorsoEnergy);
		const double RadialLen = (78.0 + 22.0 * AttackPeak) * Scale;
		for (int32 DirIndex = 0; DirIndex < 4; ++DirIndex)
		{
			const FVector WorldDir = BodyRotation.RotateVector(LocalRadialDirs[DirIndex]).GetSafeNormal();
			const float Seed = FMath::Frac(ObjectSeed + 0.71f + static_cast<float>(DirIndex) * 0.23f);
			Rays.Add({PelvisCore + WorldDir * (6.0 * Scale), PelvisCore + WorldDir * RadialLen,
				BaseHalfWidth * (1.15 + 0.30 * AttackPeak), 0.88f * MotionBoost * (1.0f + 0.75f * AttackPeak), Seed, 0.0f});
		}
	}

	const int32 RayCount = Rays.Num();
	if (RayCount == 0)
	{
		Mesh->SetVisibility(false);
		return;
	}

	const int32 TotalVerts = RayCount * 4;
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> Uvs;
	TArray<FLinearColor> Colors;
	TArray<FProcMeshTangent> Tangents;
	Positions.SetNumUninitialized(TotalVerts);
	Normals.SetNumUninitialized(TotalVerts);
	Uvs.SetNumUninitialized(TotalVerts);
	Colors.SetNumUninitialized(TotalVerts);
	Tangents.SetNumUninitialized(TotalVerts);

	for (int32 RayIndex = 0; RayIndex < RayCount; ++RayIndex)
	{
		const FCrystalRaySpec& Ray = Rays[RayIndex];
		const FVector Delta = Ray.End - Ray.Start;
		const FVector Axis = Delta.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		const FVector Mid = 0.5 * (Ray.Start + Ray.End);
		const FVector ToCam = (CameraLocation - Mid).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		FVector Side = FVector::CrossProduct(Axis, ToCam);
		if (Side.SizeSquared() > 1e-6)
		{
			Side.Normalize();
		}
		else
		{
			const FVector Ref = (FMath::Abs(Axis.Z) < 0.9) ? FVector::UpVector : FVector::ForwardVector;
			Side = FVector::CrossProduct(Axis, Ref).GetSafeNormal();
		}
		const FVector Normal = FVector::CrossProduct(Side, Axis).GetSafeNormal(UE_SMALL_NUMBER, ToCam);
		const FVector Offset = Side * Ray.HalfWidthCm;
		const FLinearColor Color(Ray.Intensity, Ray.Seed, Ray.RayClass, 1.0f);
		const FProcMeshTangent Tangent(Axis, false);
		const int32 BaseV = RayIndex * 4;

		Positions[BaseV + 0] = Ray.Start - Offset;
		Positions[BaseV + 1] = Ray.Start + Offset;
		Positions[BaseV + 2] = Ray.End - Offset;
		Positions[BaseV + 3] = Ray.End + Offset;

		Uvs[BaseV + 0] = FVector2D(0.0, 0.0);
		Uvs[BaseV + 1] = FVector2D(0.0, 1.0);
		Uvs[BaseV + 2] = FVector2D(1.0, 0.0);
		Uvs[BaseV + 3] = FVector2D(1.0, 1.0);

		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			Normals[BaseV + Corner] = Normal;
			Colors[BaseV + Corner] = Color;
			Tangents[BaseV + Corner] = Tangent;
		}
	}

	if (InOutBuiltRayCount != RayCount)
	{
		TArray<int32> Triangles;
		Triangles.SetNumUninitialized(RayCount * 6);
		for (int32 RayIndex = 0; RayIndex < RayCount; ++RayIndex)
		{
			const int32 BaseV = RayIndex * 4;
			const int32 BaseT = RayIndex * 6;
			Triangles[BaseT + 0] = BaseV + 0;
			Triangles[BaseT + 1] = BaseV + 1;
			Triangles[BaseT + 2] = BaseV + 2;
			Triangles[BaseT + 3] = BaseV + 2;
			Triangles[BaseT + 4] = BaseV + 1;
			Triangles[BaseT + 5] = BaseV + 3;
		}
		Mesh->CreateMeshSection_LinearColor(0, Positions, Triangles, Normals, Uvs, Colors, Tangents, false);
		InOutBuiltRayCount = RayCount;
	}
	else
	{
		Mesh->UpdateMeshSection_LinearColor(0, Positions, Normals, Uvs, Colors, Tangents);
	}
	Mesh->SetVisibility(true);
}

void UAcCreaturePilotComponent::UpdateCrystalBindings(float DeltaTime, const FAcCreaturePilotBindings& Config,
	TConstArrayView<FAcCreatureBindingsSim::FLinkPose> LinkPoses, UObject* Outer,
	double Scale, double GroundZCm, bool bAlive)
{
	if (BindingFilamentMesh) { BindingFilamentMesh->SetVisibility(false); }
	if (BindingMoteMesh) { BindingMoteMesh->SetVisibility(false); }
	if (BindingPebbleMesh) { BindingPebbleMesh->SetVisibility(false); }
	if (BindingDustMesh) { BindingDustMesh->SetVisibility(false); }

	const FVector ComponentLoc = GetComponentLocation();
	const float ClampedDt = FMath::Clamp(DeltaTime, 0.0f, 0.1f);

	static const FName BoneTorso(TEXT("torso"));
	static const FName BoneArmL(TEXT("forearm_l"));
	static const FName BoneArmR(TEXT("forearm_r"));
	static const FName BoneShinL(TEXT("shin_l"));
	static const FName BoneShinR(TEXT("shin_r"));
	const auto SafeBoneTransform = [this](const FName& BoneName, const FVector& Fallback) -> FTransform
	{
		return DoesSocketExist(BoneName) ? GetSocketTransform(BoneName, RTS_World)
			: FTransform(GetComponentQuat(), Fallback);
	};
	const FTransform TorsoXf = SafeBoneTransform(BoneTorso, ComponentLoc + FVector(0.0, 0.0, 185.0 * Scale));
	const FTransform ArmLXf = SafeBoneTransform(BoneArmL, ComponentLoc + FVector(75.0 * Scale, 0.0, 130.0 * Scale));
	const FTransform ArmRXf = SafeBoneTransform(BoneArmR, ComponentLoc + FVector(-75.0 * Scale, 0.0, 130.0 * Scale));
	const FTransform ShinLXf = SafeBoneTransform(BoneShinL, ComponentLoc + FVector(30.0 * Scale, 0.0, 45.0 * Scale));
	const FTransform ShinRXf = SafeBoneTransform(BoneShinR, ComponentLoc + FVector(-30.0 * Scale, 0.0, 45.0 * Scale));

	float SpeedCmPerSec = 0.0f;
	float ArmLSpeed = 0.0f;
	float ArmRSpeed = 0.0f;
	float TorsoSpeed = 0.0f;
	FVector ArmLVel = FVector::ZeroVector;
	FVector ArmRVel = FVector::ZeroVector;
	if (bHasCrystalLastLocation && ClampedDt > 1e-4f)
	{
		const FVector RootDelta = ComponentLoc - CrystalLastLocation;
		const double StepDist = RootDelta.Size();
		if (StepDist < 200.0)
		{
			SpeedCmPerSec = static_cast<float>(StepDist / ClampedDt);
			const FVector ArmLDelta = (ArmLXf.GetLocation() - CrystalPrevArmL) - RootDelta;
			const FVector ArmRDelta = (ArmRXf.GetLocation() - CrystalPrevArmR) - RootDelta;
			const FVector TorsoDelta = (TorsoXf.GetLocation() - CrystalPrevTorso) - RootDelta;
			ArmLVel = ArmLDelta / ClampedDt;
			ArmRVel = ArmRDelta / ClampedDt;
			ArmLSpeed = static_cast<float>(ArmLVel.Size());
			ArmRSpeed = static_cast<float>(ArmRVel.Size());
			TorsoSpeed = static_cast<float>(TorsoDelta.Size() / ClampedDt);
		}
		else
		{
			bHasCrystalSmoothState = false;
		}
	}
	CrystalLastLocation = ComponentLoc;
	CrystalPrevArmL = ArmLXf.GetLocation();
	CrystalPrevArmR = ArmRXf.GetLocation();
	CrystalPrevTorso = TorsoXf.GetLocation();
	bHasCrystalLastLocation = true;

	const auto UpdateEnergy = [ClampedDt](float& InOutEnergy, float Speed, float Threshold, float Range)
	{
		const float Target = FMath::Clamp((Speed - Threshold) / Range, 0.0f, 1.0f);
		const float Rate = (Target > InOutEnergy) ? 14.0f : 3.2f;
		InOutEnergy = FMath::FInterpTo(InOutEnergy, Target, ClampedDt, Rate);
	};
	UpdateEnergy(CrystalArmLEnergy, ArmLSpeed, 35.0f * static_cast<float>(Scale), 240.0f * static_cast<float>(Scale));
	UpdateEnergy(CrystalArmREnergy, ArmRSpeed, 35.0f * static_cast<float>(Scale), 240.0f * static_cast<float>(Scale));
	UpdateEnergy(CrystalTorsoEnergy, TorsoSpeed + 0.5f * FMath::Max(ArmLSpeed, ArmRSpeed),
		28.0f * static_cast<float>(Scale), 180.0f * static_cast<float>(Scale));

	const float ActivitySpeed = SpeedCmPerSec + 0.85f * FMath::Max(ArmLSpeed, ArmRSpeed) + 0.5f * TorsoSpeed;
	CrystalMotionPhase = FMath::Fmod(CrystalMotionPhase + ClampedDt * (0.48f + ActivitySpeed * 0.0085f), 1000.0f);

	if (!bAlive || Config.Strength <= 0.0f)
	{
		if (BindingMagmaMesh) { BindingMagmaMesh->SetVisibility(false); }
		if (BindingCausticDecal) { BindingCausticDecal->SetVisibility(false); }
		return;
	}

	// 1. Prismatic light-ray ribbons bridging floating crystal joints and fanning from the pelvis core.
	FVector CameraLocation = ComponentLoc + FVector(0.0, -300.0, 150.0);
	if (const UWorld* World = GetWorld())
	{
		if (const APlayerController* Controller = World->GetFirstPlayerController())
		{
			if (const APlayerCameraManager* Camera = Controller->PlayerCameraManager)
			{
				CameraLocation = Camera->GetCameraLocation();
			}
		}
	}
	if (!BindingMagmaMesh)
	{
		if (UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, BindingPrismRayMaterialPath))
		{
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMaterial, Outer);
			Mid->SetVectorParameterValue(TEXT("RayColour"), Config.Colour);
			Mid->SetScalarParameterValue(TEXT("RayStrength"), Config.Strength);
			BindingMagmaMaterial = Mid;
			BindingMagmaMesh = AcCreatureBindingsInternal::CreateBridgeMesh(Outer, Mid);
			BindingMagmaMesh->SetCastShadow(false);
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT object=0x%08X: no prism ray material (%s)"),
				TargetObjectId, BindingPrismRayMaterialPath);
		}
	}
	if (BindingMagmaMesh)
	{
		const float MotionBoost = 1.0f + FMath::Clamp(ActivitySpeed / 350.0f, 0.0f, 0.55f);
		const float ObjectSeed = FMath::Frac(static_cast<float>(TargetObjectId) * 0.61803399f);
		UpdateCrystalRayMesh(BindingMagmaMesh, LinkPoses, CameraLocation, GetComponentQuat(),
			Config.WidthCm, Config.Strands, Scale, MotionBoost,
			CrystalArmLEnergy, CrystalArmREnergy, CrystalTorsoEnergy, ObjectSeed, MagmaBuiltStrandCount);
	}

	// 2. Ground-projected rainbow prismatic caustics ("splitting" light from real moving legs, arms, and torso).
	if (!BindingCausticDecal)
	{
		if (UMaterialInterface* CausticBase = LoadObject<UMaterialInterface>(nullptr, BindingPrismCausticsMaterialPath))
		{
			if (!bCausticShadersRequested)
			{
				RequestBindingMaterialShaders(CausticBase);
				bCausticShadersRequested = true;
			}
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(CausticBase, Outer);
			UDecalComponent* Decal = NewObject<UDecalComponent>(Outer);
			Decal->SetFlags(RF_Transient);
			Decal->SetUsingAbsoluteLocation(true);
			Decal->SetUsingAbsoluteRotation(true);
			Decal->SetUsingAbsoluteScale(true);
			Decal->SetFadeScreenSize(0.0f);
			Decal->SetDecalMaterial(Mid);
			Decal->SetVisibility(false);
			Decal->ComponentTags.Add(AcWorldPick::NoPickTag);
			Decal->RegisterComponent();
			BindingCausticMaterial = Mid;
			BindingCausticDecal = Decal;
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT object=0x%08X: no prism caustics material (%s)"),
				TargetObjectId, BindingPrismCausticsMaterialPath);
		}
	}
	if (BindingCausticDecal && BindingCausticMaterial)
	{
		if (!IsBindingMaterialReady(BindingCausticMaterial))
		{
			if (BindingCausticDecal->IsVisible()) { BindingCausticDecal->SetVisibility(false); }
		}
		else
		{
			const float ObjectSeed = FMath::Frac(static_cast<float>(TargetObjectId) * 0.61803399f);
			const double DecalRadiusCm = 245.0 * Scale;
			const FVector DecalOrigin(ComponentLoc.X, ComponentLoc.Y, GroundZCm + 24.0 * Scale);
			const FRotator DecalRot(-90.0, 0.0, 0.0);
			BindingCausticDecal->SetWorldLocation(DecalOrigin);
			BindingCausticDecal->SetWorldRotation(DecalRot);
			BindingCausticDecal->DecalSize = FVector(105.0 * Scale, DecalRadiusCm, DecalRadiusCm);

			const FTransform DecalXf(DecalRot, DecalOrigin);
			const auto ProjectToDecalP = [&DecalXf, DecalRadiusCm, GroundZCm, Scale](const FVector& WorldPos, double OutwardBiasCm) -> FVector2D
			{
				const double HeightAboveGround = FMath::Max(0.0, WorldPos.Z - GroundZCm);
				const FVector Local = DecalXf.InverseTransformPosition(WorldPos);
				FVector2D P(Local.Z / DecalRadiusCm, Local.Y / DecalRadiusCm);
				if (OutwardBiasCm > 0.0)
				{
					const double Len = P.Size();
					const double SmoothLen = FMath::Sqrt(Len * Len + 0.16 * 0.16);
					const double Push = (OutwardBiasCm + HeightAboveGround * 0.22) / DecalRadiusCm;
					P += (P / SmoothLen) * Push;
				}
				return FVector2D(FMath::Clamp(P.X, -0.84, 0.84), FMath::Clamp(P.Y, -0.84, 0.84));
			};

			const FVector2D RawLegLP = ProjectToDecalP(ShinLXf.GetLocation(), 30.0 * Scale);
			const FVector2D RawLegRP = ProjectToDecalP(ShinRXf.GetLocation(), 30.0 * Scale);
			const FVector2D RawArmLP = ProjectToDecalP(ArmLXf.GetLocation(), 38.0 * Scale);
			const FVector2D RawArmRP = ProjectToDecalP(ArmRXf.GetLocation(), 38.0 * Scale);
			const FVector2D RawTorsoP = ProjectToDecalP(TorsoXf.GetLocation(), 0.0);

			const FVector TorsoFwdLocal = DecalXf.InverseTransformVectorNoScale(TorsoXf.GetUnitAxis(EAxis::Y));
			const FVector2D TorsoDir(TorsoFwdLocal.Z, TorsoFwdLocal.Y);
			const float TargetTorsoAngle = (TorsoDir.SizeSquared() > 1e-4)
				? static_cast<float>(FMath::Atan2(TorsoDir.Y, TorsoDir.X)) : CrystalTorsoAngle;
			const float TargetArmLAngle = (RawArmLP.SizeSquared() > 1e-4)
				? static_cast<float>(FMath::Atan2(RawArmLP.Y, RawArmLP.X)) : CrystalArmLAngle;
			const float TargetArmRAngle = (RawArmRP.SizeSquared() > 1e-4)
				? static_cast<float>(FMath::Atan2(RawArmRP.Y, RawArmRP.X)) : CrystalArmRAngle;

			if (!bHasCrystalSmoothState)
			{
				CrystalSmoothLegL = RawLegLP;
				CrystalSmoothLegR = RawLegRP;
				CrystalSmoothArmL = RawArmLP;
				CrystalSmoothArmR = RawArmRP;
				CrystalSmoothTorso = RawTorsoP;
				CrystalArmLAngle = TargetArmLAngle;
				CrystalArmRAngle = TargetArmRAngle;
				CrystalTorsoAngle = TargetTorsoAngle;
				bHasCrystalSmoothState = true;
			}
			else
			{
				const double PosAlpha = 1.0 - FMath::Exp(-12.0 * static_cast<double>(ClampedDt));
				const float AngAlpha = 1.0f - FMath::Exp(-8.5f * ClampedDt);
				CrystalSmoothLegL = FMath::Lerp(CrystalSmoothLegL, RawLegLP, PosAlpha);
				CrystalSmoothLegR = FMath::Lerp(CrystalSmoothLegR, RawLegRP, PosAlpha);
				CrystalSmoothArmL = FMath::Lerp(CrystalSmoothArmL, RawArmLP, PosAlpha);
				CrystalSmoothArmR = FMath::Lerp(CrystalSmoothArmR, RawArmRP, PosAlpha);
				CrystalSmoothTorso = FMath::Lerp(CrystalSmoothTorso, RawTorsoP, PosAlpha);
				CrystalArmLAngle += FMath::FindDeltaAngleRadians(CrystalArmLAngle, TargetArmLAngle) * AngAlpha;
				CrystalArmRAngle += FMath::FindDeltaAngleRadians(CrystalArmRAngle, TargetArmRAngle) * AngAlpha;
				CrystalTorsoAngle += FMath::FindDeltaAngleRadians(CrystalTorsoAngle, TargetTorsoAngle) * AngAlpha;
			}

			BindingCausticMaterial->SetScalarParameterValue(TEXT("PrismStrength"), Config.Strength);
			BindingCausticMaterial->SetScalarParameterValue(TEXT("PrismPhase"), CrystalMotionPhase);
			BindingCausticMaterial->SetScalarParameterValue(TEXT("PrismSeed"), ObjectSeed);
			BindingCausticMaterial->SetScalarParameterValue(TEXT("PrismYaw"), 0.0f);
			BindingCausticMaterial->SetVectorParameterValue(TEXT("PrismColour"), Config.Colour);
			BindingCausticMaterial->SetVectorParameterValue(TEXT("PrismLegs"),
				FLinearColor(static_cast<float>(CrystalSmoothLegL.X), static_cast<float>(CrystalSmoothLegL.Y),
					static_cast<float>(CrystalSmoothLegR.X), static_cast<float>(CrystalSmoothLegR.Y)));
			BindingCausticMaterial->SetVectorParameterValue(TEXT("PrismArms"),
				FLinearColor(static_cast<float>(CrystalSmoothArmL.X), static_cast<float>(CrystalSmoothArmL.Y),
					static_cast<float>(CrystalSmoothArmR.X), static_cast<float>(CrystalSmoothArmR.Y)));
			BindingCausticMaterial->SetVectorParameterValue(TEXT("PrismArmMeta"),
				FLinearColor(CrystalArmLAngle, CrystalArmLEnergy, CrystalArmRAngle, CrystalArmREnergy));
			BindingCausticMaterial->SetVectorParameterValue(TEXT("PrismTorso"),
				FLinearColor(static_cast<float>(CrystalSmoothTorso.X), static_cast<float>(CrystalSmoothTorso.Y),
					CrystalTorsoAngle, CrystalTorsoEnergy));
			if (!BindingCausticDecal->IsVisible()) { BindingCausticDecal->SetVisibility(true); }
		}
	}
}
