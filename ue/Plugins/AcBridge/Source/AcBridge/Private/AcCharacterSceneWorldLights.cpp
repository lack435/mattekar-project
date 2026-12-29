#include "AcCharacterSceneWorldLights.h"

#include "AcStretchedHideComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "CollisionQueryParams.h"
#include "Components/LocalLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<int32> CVarCullWorldLights(TEXT("ac.CharacterScene.CullWorldLights"), 1,
	TEXT("Hide world local lights that cannot illuminate any visible pixel in a character scene (#9738): 1 on, 0 off."));

/** Extra angular margin beyond the active camera frustum so sway and smooth zoom never toggle a light at the edge. */
static constexpr double FrustumPadDegrees = 6.0;
/** Re-evaluate when the camera moves or turns at least this far (above idle sway so steady frames do 0 traces). */
static constexpr double CameraMoveThresholdCm = 20.0;
static constexpr double CameraTurnThresholdDeg = 2.0;
static constexpr double CameraFovThresholdDeg = 0.5;
static constexpr double CameraAspectThreshold = 0.01;
/** Periodic rescan cadence to catch newly streamed town lamps while the camera stands still. */
static constexpr double RescanIntervalSeconds = 0.5;
/** A trace hitting within this distance of the light center is its own housing or mounting wall (visible). */
static constexpr double HousingToleranceCm = 75.0;
/** Pull lit surface samples slightly off the hit normal before tracing back toward the light. */
static constexpr double SurfaceNormalOffsetCm = 5.0;
/** Maximum non-opaque portal/translucent/masked faces walked past on a single visibility trace. */
static constexpr int32 MaxOpaqueTraceSteps = 16;
/** Outward Fibonacci-sphere rays from the light to find lit surfaces visible through doorways/openings. */
static constexpr int32 OutwardRayCount = 96;
/** Camera-space projected-box reverse trace grid (7x7) for large lights near the camera. */
static constexpr int32 InwardGridSteps = 7;
/** Golden angle in radians for Fibonacci-sphere direction distribution. */
static constexpr double GoldenAngleRad = 2.39996322972865332;
/** Distance squared threshold for treating a light as stationary in the per-camera evaluation cache. */
static constexpr double LightMoveThresholdCmSq = 25.0;
/** Cosine threshold (~2.5 deg) for detecting spotlight rotation changes in the evaluation cache. */
static constexpr double LightForwardCosThreshold = 0.999;
/** Radius / cone deltas that invalidate a cached light evaluation. */
static constexpr float LightRadiusThresholdCm = 5.0f;
static constexpr float LightConeThresholdDeg = 0.5f;

/**
 * Conservative solid-wall blocker test for light occlusion: only visible geometry whose struck material is strictly
 * BLEND_Opaque (never BLEND_Masked cutouts/grates/foliage, never BLEND_Translucent windows/portals, never stretched
 * hides, and never hidden camera proxies) blocks light or sight. When unsure, treat as pass-through so lamps stay.
 */
static bool IsSolidLightBlocker(const FHitResult& Hit)
{
	const UPrimitiveComponent* Component = Hit.GetComponent();
	if (!Component || !Component->IsVisible())
	{
		return false;
	}
	int32 SectionIndex = INDEX_NONE;
	if (const UMaterialInterface* Material = Component->GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, SectionIndex))
	{
		return Material->GetBlendMode() == BLEND_Opaque &&
			!UAcStretchedHideComponent::IsHideSection(*Component, SectionIndex);
	}
	if (const UMaterialInterface* Fallback = Component->GetMaterial(0))
	{
		return Fallback->GetBlendMode() == BLEND_Opaque;
	}
	return true;
}

/**
 * First strictly opaque, visible world surface on ECC_Camera between Start and End, stepping past EnvCell portal
 * faces, translucent windows, masked grates/cutouts, stretched hides, and hidden proxies.
 */
static bool FindSolidBlocker(const UWorld& World, const FVector& Start, const FVector& End,
	const FCollisionQueryParams& Params, FHitResult& OutHit, bool bFailOpenOnStepLimit)
{
	const FVector Delta = End - Start;
	const double LengthSq = Delta.SizeSquared();
	if (LengthSq <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const FVector Direction = Delta / FMath::Sqrt(LengthSq);
	FVector From = Start;
	for (int32 Step = 0; Step < MaxOpaqueTraceSteps; ++Step)
	{
		if (FVector::DotProduct(End - From, Direction) <= 0.0 ||
			!World.LineTraceSingleByChannel(OutHit, From, End, ECC_Camera, Params))
		{
			return false;
		}
		if (IsSolidLightBlocker(OutHit))
		{
			return true;
		}
		From = OutHit.ImpactPoint + Direction * 2.0;
	}
	return !bFailOpenOnStepLimit;
}

static const TCHAR* const LampShadowCVarNames[3] = {
	TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"),
	TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"),
	TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"),
};

void FAcCharacterSceneLampShadows::ResolveForTier(
	int32 ShadowQuality, const TCHAR*& OutRayCount, const TCHAR*& OutSamplesPerRay, const TCHAR*& OutLodBias)
{
	OutLodBias = TEXT("0");
	OutSamplesPerRay = TEXT("4");
	if (ShadowQuality >= 3)
	{
		OutRayCount = TEXT("8");
	}
	else if (ShadowQuality == 2)
	{
		OutRayCount = TEXT("6");
	}
	else
	{
		OutRayCount = TEXT("4");
	}
}

void FAcCharacterSceneLampShadows::Sync()
{
	const IConsoleVariable* ShadowQualityVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ShadowQuality"));
	const int32 Quality = ShadowQualityVar ? ShadowQualityVar->GetInt() : 3;
	if (bApplied && AppliedQuality == Quality)
	{
		return;
	}
	const TCHAR* Values[3] = {};
	ResolveForTier(Quality, Values[0], Values[1], Values[2]);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Overrides[Index].Apply(LampShadowCVarNames[Index], Values[Index]);
	}
	AppliedQuality = Quality;
	Coarseness = 0.0f;
	bApplied = true;
}

float FAcCharacterSceneLampShadows::FindCoarseness(double DrawnPixels, int32 PoolPages)
{
	/** So many pixels to a page of the pool, and the heaviest places' lamps fit it from the first frame. Measured over the
	 *  places at 1080p to 2160p with pools of 1024 and 2048 pages. */
	static constexpr double PixelsPerPage = 1500.0;
	static constexpr double Coarsest = 4.0;
	return static_cast<float>(FMath::Clamp(
		FMath::Log2(FMath::Max(DrawnPixels, 1.0) / (PixelsPerPage * FMath::Max(PoolPages, 1))), 0.0, Coarsest));
}

/** The pixels World's view draws before any upscaling. */
static double FindDrawnPixels(const UWorld& World)
{
	FVector2D Size = FVector2D::ZeroVector;
	if (const UGameViewportClient* Viewport = World.GetGameViewport())
	{
		Viewport->GetViewportSize(Size);
	}
	const IConsoleVariable* ScreenPercentage = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));
	const double Percentage = ScreenPercentage ? ScreenPercentage->GetFloat() : 0.0;
	return Size.X * Size.Y * (Percentage > 0.0 ? FMath::Square(Percentage / 100.0) : 1.0);
}

void FAcCharacterSceneLampShadows::Coarsen(const UWorld& World, bool bPlaceComesIn, float DeltaSeconds)
{
	/** Slow enough that the engine's own control keeps up with the pages finer shadows ask for. It is some frames behind,
	 *  not some seconds, so a long frame gets no more than a short one. */
	static constexpr float FinerPerSecond = 1.0f;
	static constexpr float FinerPerFrame = 1.0f / 30.0f;
	float Wanted = FMath::Max(Coarseness - FMath::Min(FinerPerSecond * DeltaSeconds, FinerPerFrame), 0.0f);
	if (bPlaceComesIn)
	{
		const IConsoleVariable* Pool = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.MaxPhysicalPages"));
		Wanted = Pool ? FindCoarseness(FindDrawnPixels(World), Pool->GetInt()) : 0.0f;
	}
	if (bApplied && Wanted != Coarseness)
	{
		Coarseness = Wanted;
		Overrides[2].Set(FString::SanitizeFloat(Coarseness));
	}
}

void FAcCharacterSceneLampShadows::Restore()
{
	Coarseness = 0.0f;
	if (!bApplied)
	{
		return;
	}
	for (FAcConsoleVariableOverride& Override : Overrides)
	{
		Override.Restore();
	}
	AppliedQuality = INDEX_NONE;
	bApplied = false;
}

FAcCharacterSceneWorldLights::FFrustum FAcCharacterSceneWorldLights::FFrustum::Build(
	const FVector& InEye, const FRotator& Rotation, double FieldOfViewDeg, double Aspect, double PadDeg)
{
	FFrustum Out;
	Out.Eye = InEye;
	const FRotationMatrix Basis(Rotation);
	const FVector Forward = Basis.GetUnitAxis(EAxis::X);
	const FVector Right = Basis.GetUnitAxis(EAxis::Y);
	const FVector Up = Basis.GetUnitAxis(EAxis::Z);
	// Character-scene camera uses AspectRatio_MaintainYFOV anchored to 16:9.
	const double SafeAspect = Aspect > 0.01 ? Aspect : (16.0 / 9.0);
	const double TanHalfV = FMath::Tan(FMath::DegreesToRadians(0.5 * FMath::Clamp(FieldOfViewDeg, 1.0, 170.0))) * (9.0 / 16.0);
	const double PadRad = FMath::DegreesToRadians(FMath::Max(PadDeg, 0.0));
	const double HalfV = FMath::Min(FMath::Atan(TanHalfV) + PadRad, FMath::DegreesToRadians(88.0));
	const double HalfH = FMath::Min(FMath::Atan(TanHalfV * SafeAspect) + PadRad, FMath::DegreesToRadians(88.0));
	const double SinV = FMath::Sin(HalfV);
	const double CosV = FMath::Cos(HalfV);
	const double SinH = FMath::Sin(HalfH);
	const double CosH = FMath::Cos(HalfH);

	Out.Forward = Forward;
	Out.Right = Right;
	Out.Up = Up;
	Out.TanHalfH = FMath::Tan(HalfH);
	Out.TanHalfV = FMath::Tan(HalfV);

	Out.Planes[0] = Forward;
	Out.Planes[1] = (Forward * SinH + Right * CosH).GetSafeNormal();
	Out.Planes[2] = (Forward * SinH - Right * CosH).GetSafeNormal();
	Out.Planes[3] = (Forward * SinV + Up * CosV).GetSafeNormal();
	Out.Planes[4] = (Forward * SinV - Up * CosV).GetSafeNormal();
	return Out;
}

bool FAcCharacterSceneWorldLights::FFrustum::IntersectsSphere(const FVector& Center, double Radius) const
{
	const FVector Offset = Center - Eye;
	for (const FVector& Normal : Planes)
	{
		if (FVector::DotProduct(Offset, Normal) < -Radius)
		{
			return false;
		}
	}
	return true;
}

bool FAcCharacterSceneWorldLights::FFrustum::ContainsPoint(const FVector& Point) const
{
	return IntersectsSphere(Point, 0.0);
}

bool FAcCharacterSceneWorldLights::CanAffectView(
	const UWorld& World, const FFrustum& Frustum, const ULocalLightComponent& Light,
	TConstArrayView<const AActor*> IgnoredActors)
{
	const double Radius = static_cast<double>(Light.AttenuationRadius);
	if (Radius <= 0.0)
	{
		return true;
	}
	const FVector Center = Light.GetComponentLocation();
	if (!Frustum.IntersectsSphere(Center, Radius))
	{
		return false;
	}
	// Unshadowed lights shine through walls, so never wall-cull them once their sphere overlaps the frustum.
	if (!Light.CastShadows)
	{
		return true;
	}

	FCollisionQueryParams Params(SCENE_QUERY_STAT(CharacterSceneWorldLights), /*bTraceComplex=*/true);
	Params.bReturnFaceIndex = true;
	for (const AActor* Actor : IgnoredActors)
	{
		if (Actor)
		{
			Params.AddIgnoredActor(Actor);
		}
	}

	// 1. If the camera has clear opaque line of sight to the light (or hits only its housing/mounting wall), keep it.
	const double HousingSq = FMath::Square(HousingToleranceCm);
	FHitResult CamHit;
	if (!FindSolidBlocker(World, Frustum.Eye, Center, Params, CamHit, /*bFailOpenOnStepLimit=*/true) ||
		FVector::DistSquared(CamHit.ImpactPoint, Center) <= HousingSq)
	{
		return true;
	}

	const USpotLightComponent* Spot = Cast<USpotLightComponent>(&Light);
	const FVector SpotForward = Spot ? Spot->GetForwardVector() : FVector::ZeroVector;
	const double SpotCosOuter = Spot ? FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Spot->OuterConeAngle, 1.0f, 89.0f))) : -1.0;
	const double RadiusSq = FMath::Square(Radius);

	// 2. Outward lit-surface check from the light: cast evenly distributed directions across the light's sphere (or
	// spot cone) to find surfaces the light actually illuminates, then test if any such surface inside the padded
	// frustum is visible from the camera. This catches narrow distant doorways, archways, windows and alcoves where a
	// lamp sits behind the wall beside the opening and lights the interior wall seen through it.
	const FVector AxisZ = Spot ? SpotForward : FVector::UpVector;
	const FVector RefAxis = FMath::Abs(AxisZ.Z) < 0.9 ? FVector::UpVector : FVector::RightVector;
	const FVector AxisX = FVector::CrossProduct(RefAxis, AxisZ).GetSafeNormal();
	const FVector AxisY = FVector::CrossProduct(AxisZ, AxisX).GetSafeNormal();
	for (int32 Index = 0; Index < OutwardRayCount; ++Index)
	{
		const double Fraction = (static_cast<double>(Index) + 0.5) / static_cast<double>(OutwardRayCount);
		const double LocalZ = FMath::Lerp(1.0, SpotCosOuter, Fraction);
		const double RingRadius = FMath::Sqrt(FMath::Max(0.0, 1.0 - LocalZ * LocalZ));
		const double Theta = GoldenAngleRad * static_cast<double>(Index);
		const FVector Dir = (AxisZ * LocalZ + AxisX * (FMath::Cos(Theta) * RingRadius) +
			AxisY * (FMath::Sin(Theta) * RingRadius)).GetSafeNormal();
		FHitResult OutHit;
		if (FindSolidBlocker(World, Center, Center + Dir * Radius, Params, OutHit, /*bFailOpenOnStepLimit=*/false))
		{
			const FVector Surface = OutHit.ImpactPoint;
			if (!Frustum.ContainsPoint(Surface))
			{
				continue;
			}
			const FVector VisStart = Surface + OutHit.ImpactNormal * SurfaceNormalOffsetCm;
			FHitResult VisHit;
			if (!FindSolidBlocker(World, VisStart, Frustum.Eye, Params, VisHit, /*bFailOpenOnStepLimit=*/true))
			{
				return true;
			}
		}
	}

	// 3. Inward camera-space check across the light's projected screen footprint to catch large nearby lights whose
	// visible lit patch subtends a small solid angle from the light itself.
	const FVector Offset = Center - Frustum.Eye;
	const double ViewZ = FVector::DotProduct(Offset, Frustum.Forward);
	const double ViewX = FVector::DotProduct(Offset, Frustum.Right);
	const double ViewY = FVector::DotProduct(Offset, Frustum.Up);

	double MinU = -1.0;
	double MaxU = 1.0;
	double MinV = -1.0;
	double MaxV = 1.0;
	if (ViewZ > Radius + 50.0)
	{
		const double NearZ = ViewZ - Radius;
		const double InvH = 1.0 / (NearZ * FMath::Max(Frustum.TanHalfH, 0.01));
		const double InvV = 1.0 / (NearZ * FMath::Max(Frustum.TanHalfV, 0.01));
		MinU = FMath::Clamp((ViewX - Radius) * InvH, -1.0, 1.0);
		MaxU = FMath::Clamp((ViewX + Radius) * InvH, -1.0, 1.0);
		MinV = FMath::Clamp((ViewY - Radius) * InvV, -1.0, 1.0);
		MaxV = FMath::Clamp((ViewY + Radius) * InvV, -1.0, 1.0);
	}

	const double MaxRayDist = FMath::Max(ViewZ + Radius, Radius * 2.0);
	for (int32 Row = 0; Row < InwardGridSteps; ++Row)
	{
		const double V = FMath::Lerp(MinV, MaxV, static_cast<double>(Row) / static_cast<double>(InwardGridSteps - 1));
		for (int32 Col = 0; Col < InwardGridSteps; ++Col)
		{
			const double U = FMath::Lerp(MinU, MaxU, static_cast<double>(Col) / static_cast<double>(InwardGridSteps - 1));
			const FVector RayDir = (Frustum.Forward + Frustum.Right * (U * Frustum.TanHalfH) +
				Frustum.Up * (V * Frustum.TanHalfV)).GetSafeNormal();
			FHitResult VisHit;
			if (FindSolidBlocker(World, Frustum.Eye, Frustum.Eye + RayDir * MaxRayDist, Params, VisHit, /*bFailOpenOnStepLimit=*/false))
			{
				const FVector Surface = VisHit.ImpactPoint;
				if (FVector::DistSquared(Surface, Center) > RadiusSq)
				{
					continue;
				}
				const FVector ToSurface = Surface - Center;
				if (Spot && FVector::DotProduct(ToSurface.GetSafeNormal(), SpotForward) < SpotCosOuter)
				{
					continue;
				}
				const FVector LitStart = Surface + VisHit.ImpactNormal * SurfaceNormalOffsetCm;
				FHitResult LightHit;
				if (!FindSolidBlocker(World, LitStart, Center, Params, LightHit, /*bFailOpenOnStepLimit=*/true) ||
					FVector::DistSquared(LightHit.ImpactPoint, Center) <= HousingSq)
				{
					return true;
				}
			}
			else
			{
				const double Along = FMath::Max(FVector::DotProduct(Offset, RayDir), 0.0);
				const FVector Closest = Frustum.Eye + RayDir * Along;
				if (FVector::DistSquared(Closest, Center) > RadiusSq)
				{
					continue;
				}
				if (Spot && FVector::DotProduct((Closest - Center).GetSafeNormal(), SpotForward) < SpotCosOuter)
				{
					continue;
				}
				FHitResult SkyHit;
				if (!FindSolidBlocker(World, Closest, Center, Params, SkyHit, /*bFailOpenOnStepLimit=*/true) ||
					FVector::DistSquared(SkyHit.ImpactPoint, Center) <= HousingSq)
				{
					return true;
				}
			}
		}
	}
	return false;
}

FAcCharacterSceneWorldLights::FCachedLightState FAcCharacterSceneWorldLights::FCachedLightState::Capture(
	const ULocalLightComponent& Light)
{
	FCachedLightState Out;
	Out.Location = Light.GetComponentLocation();
	Out.Radius = Light.AttenuationRadius;
	if (const USpotLightComponent* Spot = Cast<USpotLightComponent>(&Light))
	{
		Out.Forward = Spot->GetForwardVector();
		Out.OuterConeAngle = Spot->OuterConeAngle;
	}
	return Out;
}

bool FAcCharacterSceneWorldLights::FCachedLightState::Matches(const FCachedLightState& Other) const
{
	return FVector::DistSquared(Location, Other.Location) <= LightMoveThresholdCmSq &&
		FVector::DotProduct(Forward, Other.Forward) >= LightForwardCosThreshold &&
		FMath::Abs(Radius - Other.Radius) <= LightRadiusThresholdCm &&
		FMath::Abs(OuterConeAngle - Other.OuterConeAngle) <= LightConeThresholdDeg;
}

void FAcCharacterSceneWorldLights::SyncEnabled()
{
	if (CVarCullWorldLights.GetValueOnGameThread() == 0 && !Suppressed.IsEmpty())
	{
		Restore();
	}
}

void FAcCharacterSceneWorldLights::Update(
	UWorld& World, const ACameraActor& Camera, const AActor* RigActor,
	TConstArrayView<const AActor*> FigureActors, double NowSeconds, bool bForce)
{
	if (CVarCullWorldLights.GetValueOnGameThread() == 0)
	{
		Restore();
		return;
	}
	const UCameraComponent* EyeComp = Camera.GetCameraComponent();
	if (!EyeComp)
	{
		return;
	}
	FVector2D ViewportSize(16.0, 9.0);
	if (const UGameViewportClient* Viewport = World.GetGameViewport())
	{
		Viewport->GetViewportSize(ViewportSize);
	}
	const double Aspect = ViewportSize.X > 0.0 && ViewportSize.Y > 0.0 ? ViewportSize.X / ViewportSize.Y : (16.0 / 9.0);
	const FVector Eye = Camera.GetActorLocation();
	const FRotator Rotation = Camera.GetActorRotation();
	const double Fov = static_cast<double>(EyeComp->FieldOfView);

	const bool bCameraChanged = !bHasCamera ||
		FVector::DistSquared(Eye, LastEye) >= FMath::Square(CameraMoveThresholdCm) ||
		!Rotation.Equals(LastRotation, static_cast<float>(CameraTurnThresholdDeg)) ||
		FMath::Abs(Fov - LastFov) >= CameraFovThresholdDeg ||
		FMath::Abs(Aspect - LastAspect) >= CameraAspectThreshold;
	const bool bRescanDue = LastEvalSeconds < 0.0 || (NowSeconds - LastEvalSeconds) >= RescanIntervalSeconds;
	if (!bForce && !bCameraChanged && !bRescanDue)
	{
		return;
	}

	if (bCameraChanged || bForce)
	{
		Evaluated.Reset();
	}

	bHasCamera = true;
	LastEye = Eye;
	LastRotation = Rotation;
	LastFov = Fov;
	LastAspect = Aspect;
	LastEvalSeconds = NowSeconds;

	// Prune destroyed lights from our tracking sets.
	for (auto It = Suppressed.CreateIterator(); It; ++It)
	{
		if (!It->IsValid())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = Evaluated.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	TArray<const AActor*, TInlineAllocator<16>> Ignored;
	if (RigActor)
	{
		Ignored.Add(RigActor);
	}
	for (const AActor* Actor : FigureActors)
	{
		if (Actor)
		{
			Ignored.Add(Actor);
		}
	}

	const FFrustum Frustum = FFrustum::Build(Eye, Rotation, Fov, Aspect, FrustumPadDegrees);
	for (TObjectIterator<ULocalLightComponent> It; It; ++It)
	{
		ULocalLightComponent* Light = *It;
		if (!IsValid(Light) || Light->GetWorld() != &World || !Light->IsRegistered())
		{
			continue;
		}
		const AActor* Owner = Light->GetOwner();
		if (Owner && Ignored.Contains(Owner))
		{
			continue;
		}
		const TWeakObjectPtr<ULocalLightComponent> Key(Light);
		const bool bWeHid = Suppressed.Contains(Key);
		// Only shadow-casting lights carry VSM/SMRT cost; leaving unshadowed lights alone avoids fighting
		// UAcWinterWindowLightComponent::ApplyWeight (which keys window-plane spawns on IsVisible()).
		if (!Light->CastShadows)
		{
			if (bWeHid)
			{
				Light->SetHiddenInGame(false);
				Suppressed.Remove(Key);
			}
			Evaluated.Remove(Key);
			continue;
		}
		// Respect lights already hidden in game by something else, or inactive lights we did not hide.
		if (!bWeHid && (Light->bHiddenInGame || !Light->IsVisible() || !Light->bAffectsWorld))
		{
			continue;
		}
		const FCachedLightState CurrentState = FCachedLightState::Capture(*Light);
		if (const FCachedLightState* PrevState = Evaluated.Find(Key))
		{
			if (CurrentState.Matches(*PrevState))
			{
				continue;
			}
		}
		const bool bCanAffect = CanAffectView(World, Frustum, *Light, Ignored);
		Evaluated.Add(Key, CurrentState);
		if (!bCanAffect && !bWeHid)
		{
			Light->SetHiddenInGame(true);
			Suppressed.Add(Key);
		}
		else if (bCanAffect && bWeHid)
		{
			Light->SetHiddenInGame(false);
			Suppressed.Remove(Key);
		}
	}
}

void FAcCharacterSceneWorldLights::Restore()
{
	for (const TWeakObjectPtr<ULocalLightComponent>& Key : Suppressed)
	{
		if (ULocalLightComponent* Light = Key.Get())
		{
			Light->SetHiddenInGame(false);
		}
	}
	Suppressed.Empty();
	Evaluated.Empty();
	bHasCamera = false;
	LastEvalSeconds = -1.0;
}
