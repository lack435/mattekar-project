#include "AcGroundWindWisps.h"

#include "AcBridgeLog.h"
#include "AcCharacterSceneVeil.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Util/AcFrameMath.h"

#include "CollisionQueryParams.h"
#include "Components/SceneComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

static TAutoConsoleVariable<int32> CVarWindGround(TEXT("ac.weather.WindGround"), 1,
	TEXT("1 = enable ground-hugging snow spindrift and desert sand wisps (#8997); 0 = off."));
static TAutoConsoleVariable<float> CVarWindGroundOpacity(TEXT("ac.weather.WindGroundOpacity"), 1.0f,
	TEXT("Developer opacity scale (0..3) for ground-hugging snow spindrift and desert sand wisps."));

static const TCHAR* const GroundWindWispMaterialPath =
	TEXT("/Game/Mattekar/Rendition/Sky/M_AcGroundWindWisp.M_AcGroundWindWisp");

static constexpr double WispGridSpacingCm = 1100.0;
static constexpr double WispMinDistCm = 350.0;
static constexpr double WispMaxDistCm = 6200.0;
static constexpr double WispMinSeaClearanceCm = 18.0;
static constexpr double WispMaxVerticalDeltaCm = 2800.0;

static float WispHash01(int32 Ix, int32 Iy, uint32 Salt)
{
	uint32 H = static_cast<uint32>(Ix) * 374761393u + static_cast<uint32>(Iy) * 668265263u + Salt * 1442695041u;
	H = (H ^ (H >> 13)) * 1274126177u;
	H ^= (H >> 16);
	return static_cast<float>(H & 0x00ffffffu) / static_cast<float>(0x01000000u);
}

static float WispSmoothStep(double Edge0, double Edge1, double X)
{
	const double T = FMath::Clamp((X - Edge0) / FMath::Max(Edge1 - Edge0, 1e-4), 0.0, 1.0);
	return static_cast<float>(T * T * (3.0 - 2.0 * T));
}

// Smooth a station Z profile across AC's sharp 24 m terrain creases (both concave V-valleys and
// convex A-ridges) while guaranteeing OutZ[S] >= RawZ[S] at every station so ribbons never clip
// underground and remain exact on constant planar slopes.
static void SmoothRibbonHeights(const double* RawZ, double* OutZ, int32 Count)
{
	double Curve[UAcGroundWindWisps::StationsPerRibbon];
	double Next[UAcGroundWindWisps::StationsPerRibbon];
	for (int32 S = 0; S < Count; ++S)
	{
		Curve[S] = RawZ[S];
	}
	// Pass 1: unclamped 1-2-1 smoothing with linear-extrapolated endpoints so constant slopes stay exact.
	for (int32 Pass = 0; Pass < 6; ++Pass)
	{
		Next[0] = Curve[0];
		Next[Count - 1] = Curve[Count - 1];
		for (int32 S = 1; S < Count - 1; ++S)
		{
			Next[S] = 0.25 * Curve[S - 1] + 0.50 * Curve[S] + 0.25 * Curve[S + 1];
		}
		for (int32 S = 0; S < Count; ++S)
		{
			Curve[S] = Next[S];
		}
	}
	// Pass 2: compute convex ridge deficit (RawZ - Curve) and diffuse it outward under a max-envelope
	// so ribbons lift aerodynamically over sharp crests without dipping into the terrain.
	double Lift[UAcGroundWindWisps::StationsPerRibbon];
	double MinLift[UAcGroundWindWisps::StationsPerRibbon];
	for (int32 S = 0; S < Count; ++S)
	{
		MinLift[S] = FMath::Max(0.0, RawZ[S] - Curve[S]);
		Lift[S] = MinLift[S];
	}
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		Next[0] = FMath::Max(MinLift[0], 0.75 * Lift[0] + 0.25 * Lift[1]);
		Next[Count - 1] = FMath::Max(MinLift[Count - 1], 0.75 * Lift[Count - 1] + 0.25 * Lift[Count - 2]);
		for (int32 S = 1; S < Count - 1; ++S)
		{
			Next[S] = FMath::Max(MinLift[S], 0.25 * Lift[S - 1] + 0.50 * Lift[S] + 0.25 * Lift[S + 1]);
		}
		for (int32 S = 0; S < Count; ++S)
		{
			Lift[S] = Next[S];
		}
	}
	for (int32 S = 0; S < Count; ++S)
	{
		OutZ[S] = FMath::Max(RawZ[S], Curve[S] + Lift[S]);
	}
}

void UAcGroundWindWisps::ApplyObstacleMask(
	int32 Count,
	const float* SkyExposure,
	const bool* CrossBlocked,
	const bool* SegmentBlocked,
	float* OutStationScale)
{
	for (int32 S = 0; S < Count; ++S)
	{
		OutStationScale[S] = CrossBlocked[S] ? 0.0f : FMath::Clamp(SkyExposure[S], 0.0f, 1.0f);
	}
	for (int32 S = 0; S < Count - 1; ++S)
	{
		if (!SegmentBlocked[S])
		{
			continue;
		}
		// Never draw any triangle straddling a wall: zero both endpoints on the wall face.
		OutStationScale[S] = 0.0f;
		OutStationScale[S + 1] = 0.0f;

		float UpwindSky = 0.0f;
		for (int32 K = 0; K <= S; ++K)
		{
			UpwindSky += SkyExposure[K];
		}
		UpwindSky /= static_cast<float>(S + 1);

		float DownwindSky = 0.0f;
		for (int32 K = S + 1; K < Count; ++K)
		{
			DownwindSky += SkyExposure[K];
		}
		DownwindSky /= static_cast<float>(Count - S - 1);

		if (UpwindSky < 0.5f && DownwindSky >= 0.5f)
		{
			// Ribbon started inside a roofed building and crossed out through its lee wall:
			// suppress everything inside the building while allowing open wind past the wall face.
			for (int32 K = 0; K <= S; ++K)
			{
				OutStationScale[K] = 0.0f;
			}
		}
		else
		{
			// Ribbon struck a building or freestanding wall from upwind: calm wind shadow behind it.
			for (int32 K = S + 1; K < Count; ++K)
			{
				OutStationScale[K] = 0.0f;
			}
		}
	}
}

void UAcGroundWindWisps::BuildWispRibbons(
	const FVector& PlayerLocation,
	const FVector2D& AdvectOffsetCm,
	const FVector2D& WindDir,
	float GustWeight,
	float SnowIntensity,
	float SandIntensity,
	TFunctionRef<bool(double UeX, double UeY, double& OutUeGroundZ, double& OutAbsGroundZ,
		EAcGroundWispSource& OutSource)> SampleGround,
	TFunctionRef<void(const FVector* BottomPts, const FVector* TopPts, int32 Count,
		float* OutStationScale)> EvaluateObstacles,
	TArray<FVector>& OutVerts,
	TArray<int32>& OutTris,
	TArray<FVector>& OutNormals,
	TArray<FVector2D>& OutUVs,
	TArray<FLinearColor>& OutColors)
{
	const int32 TotalVerts = MaxRibbons * VertsPerRibbon;
	const int32 TotalIndices = MaxRibbons * TrisPerRibbon * 3;
	OutVerts.SetNumUninitialized(TotalVerts);
	OutNormals.SetNumUninitialized(TotalVerts);
	OutUVs.SetNumUninitialized(TotalVerts);
	OutColors.SetNumUninitialized(TotalVerts);
	OutTris.SetNumUninitialized(TotalIndices);

	const FVector2D Dir = WindDir.SizeSquared() > 1e-6 ? WindDir.GetSafeNormal() : FVector2D(0.819, 0.574);
	const FVector2D Cross(-Dir.Y, Dir.X);
	const FVector2D PlayerXY(PlayerLocation.X, PlayerLocation.Y);

	// Anchor cells in advected world coordinates so ribbons glide smoothly downwind across terrain.
	const FVector2D GridOriginXY = PlayerXY - AdvectOffsetCm;
	const int32 CenterIx = FMath::FloorToInt(static_cast<float>(GridOriginXY.X / WispGridSpacingCm));
	const int32 CenterIy = FMath::FloorToInt(static_cast<float>(GridOriginXY.Y / WispGridSpacingCm));
	const int32 CellRadius = FMath::CeilToInt(static_cast<float>(WispMaxDistCm / WispGridSpacingCm)) + 1;

	struct FRibbonCandidate
	{
		double DistSq = 0.0;
		float Weight = 0.0f;
		float Seed01 = 0.0f;
		float ClimateSand = 0.0f;
		FVector BottomPts[StationsPerRibbon];
		FVector TopPts[StationsPerRibbon];
	};

	TArray<FRibbonCandidate> Candidates;
	Candidates.Reserve(128);

	for (int32 Dy = -CellRadius; Dy <= CellRadius; ++Dy)
	{
		for (int32 Dx = -CellRadius; Dx <= CellRadius; ++Dx)
		{
			const int32 Ix = CenterIx + Dx;
			const int32 Iy = CenterIy + Dy;
			// Thin slightly so ground wisps form drifting streamers with open ground between them.
			if (WispHash01(Ix, Iy, 1u) < 0.28f)
			{
				continue;
			}
			const double JitterX = (static_cast<double>(WispHash01(Ix, Iy, 2u)) - 0.5) * WispGridSpacingCm * 0.78;
			const double JitterY = (static_cast<double>(WispHash01(Ix, Iy, 3u)) - 0.5) * WispGridSpacingCm * 0.78;
			const FVector2D CenterXY(
				(static_cast<double>(Ix) + 0.5) * WispGridSpacingCm + JitterX + AdvectOffsetCm.X,
				(static_cast<double>(Iy) + 0.5) * WispGridSpacingCm + JitterY + AdvectOffsetCm.Y);
			const FVector2D RelXY = CenterXY - PlayerXY;
			const double DistSq = RelXY.SizeSquared();
			if (DistSq < WispMinDistCm * WispMinDistCm || DistSq > WispMaxDistCm * WispMaxDistCm)
			{
				continue;
			}
			const double Dist = FMath::Sqrt(DistSq);
			const float NearFade = WispSmoothStep(WispMinDistCm, 950.0, Dist);
			const float FarFade = 1.0f - WispSmoothStep(3800.0, WispMaxDistCm, Dist);
			const float DistFade = NearFade * FarFade;
			if (DistFade <= 0.01f)
			{
				continue;
			}

			// Probe ribbon center first to reject water and non-matching biomes before sampling stations.
			double CenterUeZ = 0.0;
			double CenterAbsZ = 0.0;
			EAcGroundWispSource CenterSource = EAcGroundWispSource::None;
			if (!SampleGround(CenterXY.X, CenterXY.Y, CenterUeZ, CenterAbsZ, CenterSource) ||
				CenterAbsZ <= WispMinSeaClearanceCm ||
				CenterSource == EAcGroundWispSource::None ||
				FMath::Abs(CenterUeZ - PlayerLocation.Z) > WispMaxVerticalDeltaCm)
			{
				continue;
			}
			const float SourceIntensity = CenterSource == EAcGroundWispSource::Sand ? SandIntensity : SnowIntensity;
			if (SourceIntensity <= 0.02f)
			{
				continue;
			}

			const double LengthCm = FMath::Lerp(950.0, 1750.0, static_cast<double>(WispHash01(Ix, Iy, 4u)));
			const double HeightCm = FMath::Lerp(45.0, 95.0, static_cast<double>(WispHash01(Ix, Iy, 5u)));
			const double SideSign = WispHash01(Ix, Iy, 6u) >= 0.5f ? 1.0 : -1.0;
			// Broad ground-skimming lateral footprint so ribbons read as sweeping veils from 3rd-person
			// elevated views while still billowing upward over dune crests and snow ridges.
			const double SideLeanCm = FMath::Lerp(180.0, 340.0, static_cast<double>(WispHash01(Ix, Iy, 7u))) * SideSign;

			FRibbonCandidate Ribbon;
			Ribbon.DistSq = DistSq;
			Ribbon.Weight = FMath::Clamp(DistFade * GustWeight * SourceIntensity, 0.0f, 1.0f);
			Ribbon.Seed01 = WispHash01(Ix, Iy, 8u);
			Ribbon.ClimateSand = CenterSource == EAcGroundWispSource::Sand ? 1.0f : 0.0f;

			bool bValid = true;
			FVector2D StationXYs[StationsPerRibbon];
			FVector2D TopXYs[StationsPerRibbon];
			double RawBottomZ[StationsPerRibbon];
			double RawTopZ[StationsPerRibbon];
			for (int32 S = 0; S < StationsPerRibbon; ++S)
			{
				const double T = static_cast<double>(S) / static_cast<double>(StationsPerRibbon - 1) - 0.5;
				const FVector2D StationXY = CenterXY + Dir * (T * LengthCm);
				double BottomUeZ = 0.0;
				double BottomAbsZ = 0.0;
				EAcGroundWispSource BottomSource = EAcGroundWispSource::None;
				if (!SampleGround(StationXY.X, StationXY.Y, BottomUeZ, BottomAbsZ, BottomSource) ||
					BottomAbsZ <= WispMinSeaClearanceCm ||
					BottomSource != CenterSource ||
					FMath::Abs(BottomUeZ - PlayerLocation.Z) > WispMaxVerticalDeltaCm)
				{
					bValid = false;
					break;
				}
				const FVector2D TopXY = StationXY + Cross * SideLeanCm;
				double TopUeZ = 0.0;
				double TopAbsZ = 0.0;
				EAcGroundWispSource TopSource = EAcGroundWispSource::None;
				if (!SampleGround(TopXY.X, TopXY.Y, TopUeZ, TopAbsZ, TopSource) ||
					TopAbsZ <= WispMinSeaClearanceCm ||
					TopSource != CenterSource ||
					FMath::Abs(TopUeZ - PlayerLocation.Z) > WispMaxVerticalDeltaCm)
				{
					bValid = false;
					break;
				}
				StationXYs[S] = StationXY;
				TopXYs[S] = TopXY;
				RawBottomZ[S] = BottomUeZ;
				RawTopZ[S] = TopUeZ;
			}
			if (bValid)
			{
				double SmoothBottomZ[StationsPerRibbon];
				double SmoothTopZ[StationsPerRibbon];
				SmoothRibbonHeights(RawBottomZ, SmoothBottomZ, StationsPerRibbon);
				SmoothRibbonHeights(RawTopZ, SmoothTopZ, StationsPerRibbon);
				for (int32 S = 0; S < StationsPerRibbon; ++S)
				{
					const double Arch = FMath::Sin(static_cast<double>(S) / static_cast<double>(StationsPerRibbon - 1) * UE_PI);
					const double LocalHeight = HeightCm * (0.62 + 0.38 * Arch);
					Ribbon.BottomPts[S] = FVector(StationXYs[S].X - PlayerLocation.X, StationXYs[S].Y - PlayerLocation.Y,
						SmoothBottomZ[S] - PlayerLocation.Z + 8.0);
					Ribbon.TopPts[S] = FVector(TopXYs[S].X - PlayerLocation.X, TopXYs[S].Y - PlayerLocation.Y,
						SmoothTopZ[S] - PlayerLocation.Z + LocalHeight);
				}
				Candidates.Add(Ribbon);
			}
		}
	}

	// Keep the closest MaxRibbons around the player, then draw them far-to-near for clean translucency.
	Candidates.Sort([](const FRibbonCandidate& A, const FRibbonCandidate& B)
	{
		return A.DistSq < B.DistSq;
	});
	if (Candidates.Num() > MaxRibbons)
	{
		Candidates.SetNum(MaxRibbons, EAllowShrinking::No);
	}
	Candidates.Sort([](const FRibbonCandidate& A, const FRibbonCandidate& B)
	{
		return A.DistSq > B.DistSq;
	});

	for (int32 Idx = 0; Idx < MaxRibbons; ++Idx)
	{
		const int32 V0 = Idx * VertsPerRibbon;
		const int32 T0 = Idx * TrisPerRibbon * 3;
		for (int32 Seg = 0; Seg < StationsPerRibbon - 1; ++Seg)
		{
			const int32 B0 = V0 + Seg * 2;
			const int32 Top0 = B0 + 1;
			const int32 B1 = B0 + 2;
			const int32 Top1 = B0 + 3;
			const int32 TriBase = T0 + Seg * 6;
			OutTris[TriBase + 0] = B0;
			OutTris[TriBase + 1] = Top0;
			OutTris[TriBase + 2] = Top1;
			OutTris[TriBase + 3] = B0;
			OutTris[TriBase + 4] = Top1;
			OutTris[TriBase + 5] = B1;
		}

		if (Idx >= Candidates.Num())
		{
			const FLinearColor ZeroColor(0.0f, 0.0f, 0.0f, 0.0f);
			for (int32 K = 0; K < VertsPerRibbon; ++K)
			{
				OutVerts[V0 + K] = FVector::ZeroVector;
				OutNormals[V0 + K] = FVector::UpVector;
				OutUVs[V0 + K] = FVector2D::ZeroVector;
				OutColors[V0 + K] = ZeroColor;
			}
			continue;
		}

		const FRibbonCandidate& Ribbon = Candidates[Idx];
		float StationScale[StationsPerRibbon];
		for (int32 S = 0; S < StationsPerRibbon; ++S)
		{
			StationScale[S] = 1.0f;
		}
		EvaluateObstacles(Ribbon.BottomPts, Ribbon.TopPts, StationsPerRibbon, StationScale);

		float PeakScale = 0.0f;
		for (int32 S = 0; S < StationsPerRibbon; ++S)
		{
			PeakScale = FMath::Max(PeakScale, StationScale[S]);
		}
		if (PeakScale <= 0.001f)
		{
			const FLinearColor ZeroColor(0.0f, 0.0f, 0.0f, 0.0f);
			for (int32 K = 0; K < VertsPerRibbon; ++K)
			{
				OutVerts[V0 + K] = FVector::ZeroVector;
				OutNormals[V0 + K] = FVector::UpVector;
				OutUVs[V0 + K] = FVector2D::ZeroVector;
				OutColors[V0 + K] = ZeroColor;
			}
			continue;
		}

		for (int32 S = 0; S < StationsPerRibbon; ++S)
		{
			const float U = static_cast<float>(S) / static_cast<float>(StationsPerRibbon - 1);
			const int32 B = V0 + S * 2;
			const FLinearColor StationColor(
				Ribbon.Weight * FMath::Clamp(StationScale[S], 0.0f, 1.0f),
				Ribbon.Seed01, Ribbon.ClimateSand, 1.0f);
			OutVerts[B] = Ribbon.BottomPts[S];
			OutVerts[B + 1] = Ribbon.TopPts[S];
			OutNormals[B] = FVector::UpVector;
			OutNormals[B + 1] = FVector::UpVector;
			OutUVs[B] = FVector2D(U, 0.0f);
			OutUVs[B + 1] = FVector2D(U, 1.0f);
			OutColors[B] = StationColor;
			OutColors[B + 1] = StationColor;
		}
	}
}

bool UAcGroundWindWisps::EnsureRig(UWorld& World)
{
	if (Rig && Rig->GetWorld() == &World && Shells && DynamicMaterial)
	{
		return true;
	}
	if (bRigFailed)
	{
		return false;
	}
	Reset();
	ParentMaterial = LoadObject<UMaterialInterface>(nullptr, GroundWindWispMaterialPath);
	if (!ParentMaterial)
	{
		bRigFailed = true;
		UE_LOG(LogAcWeather, Warning, TEXT("AC ground wind wisps: %s missing -- run AcStarSkyAssetGen -GroundWindWispOnly"),
			GroundWindWispMaterialPath);
		return false;
	}
	DynamicMaterial = UMaterialInstanceDynamic::Create(ParentMaterial, this);
	if (!DynamicMaterial)
	{
		bRigFailed = true;
		return false;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	Rig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
	if (!Rig)
	{
		bRigFailed = true;
		return false;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Rig, TEXT("GroundWindWispsRoot"));
	Root->SetMobility(EComponentMobility::Movable);
	Root->RegisterComponent();
	Rig->SetRootComponent(Root);

	Shells = NewObject<UProceduralMeshComponent>(Rig, TEXT("GroundWindWispRibbons"));
	Shells->SetMobility(EComponentMobility::Movable);
	Shells->SetCastShadow(false);
	Shells->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shells->SetCanEverAffectNavigation(false);
	Shells->bReceivesDecals = false;
	Shells->bAffectDynamicIndirectLighting = false;
	Shells->bAffectDistanceFieldLighting = false;
	Shells->bVisibleInRayTracing = false;
	Shells->bUseAsyncCooking = false;
	// Draw after distant rain curtains / rainbow in MTP_AfterMotionBlur.
	Shells->SetTranslucentSortPriority(-20);
	Shells->SetBoundsScale(1.5f);
	Shells->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
	Shells->RegisterComponent();
	Shells->SetVisibility(false);
	bMeshCreated = false;
	bVisible = false;
	return true;
}

void UAcGroundWindWisps::Update(UWorld& World, const FAcGroundWindWispParams& Params)
{
	const float OpacityScale = FMath::Clamp(CVarWindGroundOpacity.GetValueOnGameThread(), 0.0f, 3.0f) *
		UAcCharacterSceneVeil::GetPlaceShare();
	const float SnowIntensity = FMath::Clamp(Params.SnowWispIntensity, 0.0f, 1.0f);
	const float SandIntensity = FMath::Clamp(Params.SandWispIntensity, 0.0f, 1.0f);
	const float OpenExposure = 1.0f - FMath::Clamp(Params.Shelter, 0.0f, 1.0f);
	const float PeakIntensity = FMath::Max(SnowIntensity, SandIntensity) * OpenExposure;
	if (!Params.bVisible || !Params.Streamer || CVarWindGround.GetValueOnGameThread() == 0 ||
		OpacityScale <= 0.001f || PeakIntensity <= 0.01f)
	{
		Hide();
		return;
	}
	if (!EnsureRig(World))
	{
		Hide();
		return;
	}

	const FVector2D Dir = Params.WindDir.SizeSquared() > 1e-6 ? Params.WindDir.GetSafeNormal() : FVector2D(0.819, 0.574);
	const float SafeDt = FMath::Clamp(Params.DeltaSeconds, 0.0f, 0.25f);
	const float GustNorm = FMath::Clamp(Params.GustFactor, 0.0f, 1.0f);
	const float WindNorm = FMath::Clamp(Params.WindStrength, 0.0f, 1.0f);

	// Drift ribbon world anchors downwind; double precision avoids float drift or wrap pops.
	const double DriftSpeedCmPerSec = FMath::Lerp(180.0, 520.0, static_cast<double>(GustNorm)) * FMath::Max(0.35, static_cast<double>(WindNorm));
	AdvectOffsetCm += Dir * (DriftSpeedCmPerSec * static_cast<double>(SafeDt));

	// Integrate downwind texture flow monotonically modulo 1024 matching AcGroundWindWisp.ush's power-of-two periods.
	static constexpr float FlowPhasePeriod = 1024.0f;
	const float FlowSpeed = FMath::Lerp(2.2f, 5.8f, GustNorm) * FMath::Lerp(0.75f, 1.25f, WindNorm);
	FlowPhase = FMath::Fmod(FlowPhase + SafeDt * FlowSpeed, FlowPhasePeriod);

	const float GustWeight = FMath::Lerp(0.55f, 1.15f, GustNorm);

	Rig->SetActorLocation(Params.PlayerLocation);

	UAcWorldStreamer* Streamer = Params.Streamer;
	const FIntVector Origin = Params.WorldOrigin;
	const auto SampleGround = [Streamer, Origin, &Params](
		double UeX, double UeY, double& OutUeGroundZ, double& OutAbsGroundZ, EAcGroundWispSource& OutSource) -> bool
	{
		const double AbsAcX = UeX + static_cast<double>(Origin.X);
		const double AbsAcY = -(UeY + static_cast<double>(Origin.Y));
		OutSource = Params.ClassifyTerrain(AbsAcX, AbsAcY);
		if (OutSource == EAcGroundWispSource::None)
		{
			return false;
		}
		float GroundHeightCm = 0.0f;
		if (!Streamer->GetTerrainHeightAtAcCm(AbsAcX, AbsAcY, GroundHeightCm))
		{
			return false;
		}
		OutAbsGroundZ = static_cast<double>(GroundHeightCm);
		OutUeGroundZ = OutAbsGroundZ - static_cast<double>(Origin.Z);
		return true;
	};

	// Resolve building/wall obstacle channel (WeatherBlocker) and ignore the 3x3 resident terrain
	// actors so horizontal traces only detect solid walls, buildings, roofs, boulders, and trunks.
	const FName WeatherBlockerName = UCollisionProfile::Get()->ReturnChannelNameFromContainerIndex(
		static_cast<int32>(ECC_GameTraceChannel1));
	const ECollisionChannel ObstacleChannel = WeatherBlockerName == FName(TEXT("WeatherBlocker"))
		? ECC_GameTraceChannel1
		: ECC_Visibility;
	FCollisionQueryParams ObstacleQuery(SCENE_QUERY_STAT(AcGroundWindWisps), true, Rig);
	constexpr double BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const double PlayerAcX = Params.PlayerLocation.X + static_cast<double>(Origin.X);
	const double PlayerAcY = -(Params.PlayerLocation.Y + static_cast<double>(Origin.Y));
	const int32 PlayerLbX = FMath::FloorToInt(PlayerAcX / BlockCm);
	const int32 PlayerLbY = FMath::FloorToInt(PlayerAcY / BlockCm);
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 LbX = PlayerLbX + Dx;
			const int32 LbY = PlayerLbY + Dy;
			if (LbX >= 0 && LbY >= 0 && LbX < AcUtil::AcExteriorLandblockCount && LbY < AcUtil::AcExteriorLandblockCount)
			{
				const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
				if (AActor* TerrainActor = Streamer->GetTerrainActorForBiome(Word))
				{
					ObstacleQuery.AddIgnoredActor(TerrainActor);
				}
			}
		}
	}
	// Single broad-phase area check skips all per-ribbon physics traces in open wilderness.
	const bool bHasNearbyStructures = World.OverlapAnyTestByChannel(
		Params.PlayerLocation, FQuat::Identity, ObstacleChannel,
		FCollisionShape::MakeBox(FVector(WispMaxDistCm + 600.0, WispMaxDistCm + 600.0, 3200.0)),
		ObstacleQuery);

	const auto SamplePointSkyExposure = [Streamer, Origin](const FVector& WorldPt) -> float
	{
		const double AcX = WorldPt.X + static_cast<double>(Origin.X);
		const double AcY = -(WorldPt.Y + static_cast<double>(Origin.Y));
		const double AcZ = WorldPt.Z + static_cast<double>(Origin.Z);
		const int32 LbX = FMath::FloorToInt(AcX / BlockCm);
		const int32 LbY = FMath::FloorToInt(AcY / BlockCm);
		if (LbX < 0 || LbY < 0 || LbX >= AcUtil::AcExteriorLandblockCount || LbY >= AcUtil::AcExteriorLandblockCount)
		{
			return 1.0f;
		}
		const uint32 Block = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
		const FVector LocalMeters(
			(AcX - LbX * BlockCm) / AcUtil::AcToUe,
			(AcY - LbY * BlockCm) / AcUtil::AcToUe,
			AcZ / AcUtil::AcToUe);
		float Exposure = 1.0f;
		return Streamer->TrySampleActorSkyExposure(Block, LocalMeters, Exposure) ? Exposure : 1.0f;
	};

	const auto EvaluateObstacles = [&World, &Params, ObstacleChannel, &ObstacleQuery,
		bHasNearbyStructures, &SamplePointSkyExposure](
		const FVector* BottomPts, const FVector* TopPts, int32 Count, float* OutStationScale)
	{
		float SkyExp[StationsPerRibbon];
		bool CrossBlocked[StationsPerRibbon];
		bool SegmentBlocked[StationsPerRibbon];
		FVector BottomWorld[StationsPerRibbon];
		FVector TopWorld[StationsPerRibbon];
		FBox RibbonBox(ForceInit);
		bool bAnyOpen = false;
		for (int32 S = 0; S < Count; ++S)
		{
			BottomWorld[S] = Params.PlayerLocation + BottomPts[S];
			TopWorld[S] = Params.PlayerLocation + TopPts[S];
			SkyExp[S] = FMath::Min(
				SamplePointSkyExposure(BottomWorld[S]),
				SamplePointSkyExposure(TopWorld[S]));
			CrossBlocked[S] = false;
			SegmentBlocked[S] = false;
			if (SkyExp[S] > 0.01f)
			{
				bAnyOpen = true;
			}
			RibbonBox += BottomWorld[S] + FVector(0.0, 0.0, 25.0);
			RibbonBox += TopWorld[S] + FVector(0.0, 0.0, 120.0);
		}
		if (!bAnyOpen)
		{
			for (int32 S = 0; S < Count; ++S)
			{
				OutStationScale[S] = 0.0f;
			}
			return;
		}
		if (bHasNearbyStructures)
		{
			// Expand upward to detect roofs/overhangs as well as walls/fences intersecting this ribbon.
			const FBox QueryBox(
				RibbonBox.Min - FVector(35.0, 35.0, 0.0),
				RibbonBox.Max + FVector(35.0, 35.0, 1200.0));
			if (World.OverlapAnyTestByChannel(
					QueryBox.GetCenter(), FQuat::Identity, ObstacleChannel,
					FCollisionShape::MakeBox(QueryBox.GetExtent()), ObstacleQuery))
			{
				FVector PBottom[StationsPerRibbon];
				FVector PTop[StationsPerRibbon];
				FVector PMid[StationsPerRibbon];
				for (int32 S = 0; S < Count; ++S)
				{
					PBottom[S] = BottomWorld[S] + FVector(0.0, 0.0, 45.0);
					PTop[S] = TopWorld[S] + FVector(0.0, 0.0, 45.0);
					PMid[S] = 0.5 * (PBottom[S] + PTop[S]);
					if (SkyExp[S] > 0.01f)
					{
						if (World.LineTraceTestByChannel(PBottom[S], PTop[S], ObstacleChannel, ObstacleQuery))
						{
							CrossBlocked[S] = true;
						}
						else if (World.LineTraceTestByChannel(
								PMid[S], PMid[S] + FVector(0.0, 0.0, 2500.0), ObstacleChannel, ObstacleQuery))
						{
							SkyExp[S] = 0.0f;
						}
					}
				}
				for (int32 S = 0; S < Count - 1; ++S)
				{
					if (SkyExp[S] <= 0.01f && SkyExp[S + 1] <= 0.01f)
					{
						continue;
					}
					SegmentBlocked[S] =
						World.LineTraceTestByChannel(PMid[S], PMid[S + 1], ObstacleChannel, ObstacleQuery) ||
						World.LineTraceTestByChannel(PBottom[S], PBottom[S + 1], ObstacleChannel, ObstacleQuery) ||
						World.LineTraceTestByChannel(PTop[S], PTop[S + 1], ObstacleChannel, ObstacleQuery);
				}
			}
		}
		ApplyObstacleMask(Count, SkyExp, CrossBlocked, SegmentBlocked, OutStationScale);
	};

	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	BuildWispRibbons(Params.PlayerLocation, AdvectOffsetCm, Dir, GustWeight, SnowIntensity, SandIntensity,
		SampleGround, EvaluateObstacles, Verts, Tris, Normals, UVs, Colors);
	if (!bMeshCreated)
	{
		Shells->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UVs, Colors, TArray<FProcMeshTangent>(), false);
		Shells->SetMaterial(0, DynamicMaterial);
		bMeshCreated = true;
	}
	else
	{
		Shells->UpdateMeshSection_LinearColor(0, Verts, Normals, UVs, Colors, TArray<FProcMeshTangent>());
	}

	// Per-ribbon SnowIntensity / SandIntensity is already baked into vertex color R; pass OpenExposure here.
	DynamicMaterial->SetVectorParameterValue(TEXT("WispParams"),
		FLinearColor(OpenExposure, OpacityScale, Params.NightBlend, FlowPhase));
	DynamicMaterial->SetVectorParameterValue(TEXT("SunDirection"),
		FLinearColor(static_cast<float>(Params.SunDirection.X), static_cast<float>(Params.SunDirection.Y),
			static_cast<float>(Params.SunDirection.Z), 0.0f));
	DynamicMaterial->SetVectorParameterValue(TEXT("SunColor"),
		FLinearColor(Params.SunColor.R, Params.SunColor.G, Params.SunColor.B, 1.0f));
	DynamicMaterial->SetVectorParameterValue(TEXT("FogTint"), Params.FogTint);

	if (!bVisible)
	{
		Shells->SetVisibility(true);
		bVisible = true;
	}
}

void UAcGroundWindWisps::Hide()
{
	if (Shells && bVisible)
	{
		Shells->SetVisibility(false);
		bVisible = false;
	}
}

void UAcGroundWindWisps::Reset()
{
	if (Rig)
	{
		AcWorldTeardown::DestroyActorUnlessTearingDown(Rig);
	}
	Rig = nullptr;
	Shells = nullptr;
	ParentMaterial = nullptr;
	DynamicMaterial = nullptr;
	AdvectOffsetCm = FVector2D::ZeroVector;
	FlowPhase = 0.0f;
	bMeshCreated = false;
	bVisible = false;
	bRigFailed = false;
}
