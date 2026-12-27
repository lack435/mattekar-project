#include "AcWeatherDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcSeasonDomain.h"
#include "AcWorldStreamer.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RandomStream.h"
#include "MattekarPlayerSettings.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSpringAridity.h"
#include "ac_bridge_protocol.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<int32> CVarDesertHeat(TEXT("ac.Seasons.DesertHeat"), 1,
	TEXT("Refract distant air over sunlit desert sand at midday."));

static float DesertHeatStrength(float Phase, float Cloud, float Dust)
{
	const float Noon = FMath::SmoothStep(0.40f, 0.51f, Phase) * (1.0f - FMath::SmoothStep(0.62f, 0.74f, Phase));
	return Noon * (1.0f - FMath::SmoothStep(0.20f, 0.48f, Cloud)) * (1.0f - FMath::SmoothStep(0.35f, 0.80f, Dust));
}

static bool IsHotGround(uint16 Word, float Aridity, bool bDesertBasin)
{
	// Dust precipitation is keyed to yellow sand alone. Use the shared
	// desert field to include rock-strewn sand and the arid slopes of
	// Samsur, without giving every grey beach a mirage.
	const uint8 Type = static_cast<uint8>((Word >> 2) & 31u);
	// Heat persists across paths and patchy scrub between dunes in the
	// desert core. At the edge it needs actual sand or sedimentary rock.
	return (Type == 9 && Aridity >= 0.9f) ||
		(AcSpringAridity::IsAridType(Type) && (bDesertBasin || Aridity >= 0.5f));
}

static float HeatGroundWeight(uint16 Word, const FVector& Normal, const FVector& ToSun)
{
	const uint8 Type = static_cast<uint8>((Word >> 2) & 31u);
	const float Cover = Type == 9 ? 0.25f : (Type == 13 || (Word & 3u) != 0 ? 0.55f : 1.0f);
	const float Flat = FMath::SmoothStep(0.86f, 0.995f, static_cast<float>(Normal.Z));
	const float Sun = FMath::SmoothStep(0.0f, 0.85f, static_cast<float>(FVector::DotProduct(Normal, ToSun)));
	return Cover * FMath::Lerp(0.15f, 1.0f, Flat) * Sun;
}

// A player on the grass at an oasis can see heat rise over the surrounding sand.
static bool IsHeatSite(const UAcWorldStreamer& Terrain, double East, double North, uint16& OutWord)
{
	constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const int32 X = FMath::FloorToInt(East / BlockSize);
	const int32 Y = FMath::FloorToInt(North / BlockSize);
	if (X < 0 || Y < 0 || X >= AcUtil::AcExteriorLandblockCount || Y >= AcUtil::AcExteriorLandblockCount)
	{
		return false;
	}
	const uint32 Block = (X << 8) | Y;
	const FVector Local((East - X * BlockSize) / AcUtil::AcToUe, (North - Y * BlockSize) / AcUtil::AcToUe, 0.0);
	if (Terrain.UsesDatOutdoors(Block) || !Terrain.SampleTerrainWord(Block, Local, OutWord))
	{
		return false;
	}
	return IsHotGround(OutWord, Terrain.SampleSpringAridity(East / AcUtil::AcToUe, North / AcUtil::AcToUe),
		AcClimateWeather::IsDesertWeatherArea(Block));
}

// Depth testing protects the foreground. A character *behind* hot air
// could still be refracted, so also mask the sightline to its bounds.
// A direction scaled by the secant of the cone angle fits one RGB vector.
static bool SetHeatSightlines(UMaterialInstanceDynamic& Material, const FAcFrameContextV2& Context,
	const UAcObjectMirror* Mirror)
{
	const APlayerController* Controller = Context.World->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (!Camera || !Mirror)
	{
		return false;
	}
	const FVector Eye = Camera->GetCameraLocation();
	const FVector Forward = Camera->GetCameraRotation().Vector();
	static const FName Masks[] = {
		TEXT("Sight0"), TEXT("Sight1"), TEXT("Sight2"), TEXT("Sight3"),
		TEXT("Sight4"), TEXT("Sight5"), TEXT("Sight6"), TEXT("Sight7"),
		TEXT("Sight8"), TEXT("Sight9"), TEXT("Sight10"), TEXT("Sight11")
	};
	int32 Count = 0;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Context.PresentationFrame().Objects)
	{
		const AcObject& Object = Published.Object;
		if ((Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) == 0 || !Object.cell_id)
		{
			continue;
		}
		const AActor* Actor = Mirror->FindMirroredActor(Object.object_id);
		if (!Actor || Actor->IsHidden())
		{
			continue;
		}
		const FVector Delta = Actor->GetActorLocation() - Eye;
		if (Delta.SizeSquared() < FMath::Square(1700.0) || FVector::DotProduct(Delta, Forward) < 0.0)
		{
			continue;
		}
		FVector Centre = FVector::ZeroVector;
		FVector Extent = FVector::ZeroVector;
		Actor->GetActorBounds(false, Centre, Extent);
		const FVector ToEye = Eye - Centre;
		const double Radius = FMath::Max(150.0, Extent.Size()) + 65.0;
		if (FMath::Abs(ToEye.Z) > ToEye.Size() * 0.24 + Radius)
		{
			continue;
		}
		// Prefer undistorted scenery to missing a character in a crowd.
		if (Count == UE_ARRAY_COUNT(Masks) || ToEye.SizeSquared() <= Radius * Radius)
		{
			return false;
		}
		const FVector Cone = ToEye / FMath::Sqrt(ToEye.SizeSquared() - Radius * Radius);
		Material.SetVectorParameterValue(Masks[Count++], FLinearColor(Cone.X, Cone.Y, Cone.Z));
	}
	while (Count < UE_ARRAY_COUNT(Masks))
	{
		Material.SetVectorParameterValue(Masks[Count++], FLinearColor::Black);
	}
	return true;
}

void UAcWeatherDomain::ResetDesertHeat()
{
	if (IsValid(DesertHeat))
	{
		DesertHeat->DestroyComponent();
	}
	DesertHeat = nullptr;
	DesertHeatMaterial = nullptr;
	HeatScanSeconds = 0.0f;
	LastHeatScan = FVector::ZeroVector;
	DesertHeatVertices.Empty();
	DesertHeatIndices.Empty();
	DesertHeatCoordinates.Empty();
	DesertHeatSiteColors.Empty();
}

void UAcWeatherDomain::UpdateDesertHeat(const FAcFrameContextV2& Context, bool bClear, float DeltaSeconds)
{
	const auto& Frame = Context.PresentationFrame();
	const auto& Place = Context.WorldPresentation();
	const AcSky& Sky = Context.Frame->sky;
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	const UAcWorldStreamer* Terrain = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	const float Strength = DesertHeatStrength(Sky.day_fraction, CurrentCloudCoverage, CurrentDustHaze);
	if (!bClear || (Sky.flags & AC_SKY_DAY_FRACTION_VALID) == 0 || Strength <= 0.0f ||
		!Context.World || !EffectsActor || !Terrain || !Assets || !Frame.bHavePlayerPose || !Frame.bHavePlayerLandblock ||
		Place.bSuppressOverworld || Place.bInEnvCell || Place.bEnclosedInteriorKnown || ShelterAmount >= 0.45f ||
		SurfaceRainIntensity > UE_KINDA_SMALL_NUMBER || SurfaceSnowIntensity > UE_KINDA_SMALL_NUMBER ||
		!Season || Season->GetEffectiveSeason() != EAcSeason::Default || Season->GetInputs().bOriginalView ||
		!Season->GetInputs().bRemasteredWorldArt || UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion() ||
		CVarDesertHeat.GetValueOnGameThread() == 0)
	{
		ResetDesertHeat();
		return;
	}

	static const FName HeatParameter(TEXT("Heat"));
	if (DesertHeat && DesertHeat->IsVisible())
	{
		const bool bClearSight = SetHeatSightlines(*DesertHeatMaterial, Context, Subsystem->GetDomain<UAcObjectMirror>());
		DesertHeatMaterial->SetScalarParameterValue(HeatParameter, bClearSight ? Strength : 0.0f);
	}
	const FVector Origin(Context.World->OriginLocation);
	const FVector Player = Frame.PlayerUeLocation + Origin;
	HeatScanSeconds -= DeltaSeconds;
	if (FVector::DistSquared2D(Player, LastHeatScan) < FMath::Square(400.0) && HeatScanSeconds > 0.0f)
	{
		return;
	}
	LastHeatScan = Player;
	HeatScanSeconds = 3.0f;

	// One depth-tested mesh. Keep the hot air in short, irregular pockets
	// with gaps between them even on a perfectly flat expanse of sand.
	constexpr int32 InitialDesertHeatStrips = 1088;
	constexpr int32 MaxCachedDesertHeatVerts = 12288;
	TArray<FVector>& Vertices = DesertHeatVertices;
	TArray<int32>& Indices = DesertHeatIndices;
	TArray<FVector2D>& Coordinates = DesertHeatCoordinates;
	TArray<FLinearColor>& SiteColors = DesertHeatSiteColors;
	Vertices.Reset();
	Indices.Reset();
	Coordinates.Reset();
	SiteColors.Reset();
	const auto AddStrip = [&](const FVector& Site, const FVector& HalfSpan, double Height, double Phase,
		float Left, float Middle, float Right, const FLinearColor& Color)
	{
		if (Vertices.IsEmpty() && Vertices.Max() < InitialDesertHeatStrips * 6)
		{
			Vertices.Reserve(InitialDesertHeatStrips * 6);
			SiteColors.Reserve(InitialDesertHeatStrips * 6);
			Coordinates.Reserve(InitialDesertHeatStrips * 6);
			Indices.Reserve(InitialDesertHeatStrips * 12);
		}
		const int32 First = Vertices.Num();
		const float Heights[] = { Left, Middle, Right };
		for (int32 Column = 0; Column < 3; ++Column)
		{
			FVector Base = Site + HalfSpan * (Column - 1);
			Base.Z = Heights[Column];
			Vertices.Add(Base - Player);
			Vertices.Add(Base - Player + FVector(0.0, 0.0, Height));
			SiteColors.Add(Color);
			SiteColors.Add(Color);
			Coordinates.Emplace(Phase + 0.5 * Column, 0.0);
			Coordinates.Emplace(Phase + 0.5 * Column, 1.0);
		}
		for (int32 Start = First; Start < First + 4; Start += 2)
		{
			Indices.Add(Start);
			Indices.Add(Start + 1);
			Indices.Add(Start + 2);
			Indices.Add(Start + 2);
			Indices.Add(Start + 1);
			Indices.Add(Start + 3);
		}
	};

	const AcLighting& Lighting = Context.Frame->header.lighting;
	const FVector ToSun = FVector(Lighting.sun_direction.x, -Lighting.sun_direction.y, Lighting.sun_direction.z)
		.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	constexpr double Step = 1200.0;
	// The shader fades out by 198 m. Allow for the 12 m arm, 4 m between
	// scans and the strip half-width. Search one extra cell for jitter.
	constexpr double ScanRange = 22000.0;
	constexpr int32 Radius = static_cast<int32>(ScanRange / Step) + 2;
	const int32 CentreX = FMath::RoundToInt(Player.X / Step);
	const int32 CentreY = FMath::RoundToInt(-Player.Y / Step);
	for (int32 X = CentreX - Radius; X <= CentreX + Radius; ++X)
	{
		for (int32 Y = CentreY - Radius; Y <= CentreY + Radius; ++Y)
		{
			// Seed in absolute terrain coordinates. Rescans and rebases must
			// reproduce the same locations, dimensions and directions.
			const FRandomStream Random(static_cast<int32>(GetTypeHash(FIntPoint(X, Y))));
			const double East = X * Step + Random.FRandRange(-500.0, 500.0);
			const double North = Y * Step + Random.FRandRange(-500.0, 500.0);
			const FVector Site(East, -North, 0.0);
			const double Distance = FVector::DistSquared2D(Site, Player);
			uint16 Word = 0;
			if (Distance < FMath::Square(3500.0) || Distance > FMath::Square(ScanRange) ||
				!IsHeatSite(*Terrain, East, North, Word))
			{
				continue;
			}

			// Sample the slope along and across this strip in UE axes.
			const double HalfWidth = Random.FRandRange(200.0, 480.0);
			const double Height = Random.FRandRange(160.0, 420.0);
			const FVector Across = FRotator(0.0, Random.FRandRange(0.0, 180.0), 0.0).Vector();
			const FVector Along(-Across.Y, Across.X, 0.0);
			const auto Sample = [&](const FVector& Direction, float& OutHeight)
			{
				return Terrain->GetTerrainHeightAtAcCm(East + Direction.X * HalfWidth,
					North - Direction.Y * HalfWidth, OutHeight);
			};
			float Middle = 0.0f;
			float Left = 0.0f;
			float Right = 0.0f;
			float Back = 0.0f;
			float Front = 0.0f;
			if (!Terrain->GetTerrainHeightAtAcCm(East, North, Middle) ||
				!Sample(-Across, Left) || !Sample(Across, Right) || !Sample(-Along, Back) || !Sample(Along, Front))
			{
				continue;
			}
			const FVector Normal = (Across * (Left - Right) + Along * (Back - Front) +
				FVector::UpVector * (2.0 * HalfWidth)).GetSafeNormal();
			// Absolute grid phases in turns survive world origin shifts. Keep each
			// constant across a strip so wrapping never interpolates through a seam.
			const FLinearColor Color(FMath::Frac((0.11 * East + 0.07 * North) / Step),
				FMath::Frac((0.05 * East + 0.19 * North) / Step),
				HeatGroundWeight(Word, Normal, ToSun));
			AddStrip(Site, Across * HalfWidth, Height, Random.RandRange(0, 31), Left, Middle, Right, Color);
		}
	}
	if (Vertices.IsEmpty())
	{
		if (DesertHeat)
		{
			DesertHeat->SetVisibility(false);
		}
		Vertices.Empty();
		Indices.Empty();
		Coordinates.Empty();
		SiteColors.Empty();
		return;
	}
	if (!DesertHeat)
	{
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/Weather/M_AcDesertHeat.M_AcDesertHeat"));
		if (!Material)
		{
			return;
		}
		DesertHeatMaterial = UMaterialInstanceDynamic::Create(Material, EffectsActor);
		DesertHeatMaterial->SetScalarParameterValue(HeatParameter, 0.0f);
		DesertHeat = NewObject<UProceduralMeshComponent>(EffectsActor);
		DesertHeat->SetupAttachment(EffectsActor->GetRootComponent());
		DesertHeat->SetCastShadow(false);
		DesertHeat->SetCanEverAffectNavigation(false);
		DesertHeat->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		DesertHeat->bReceivesDecals = false;
		DesertHeat->SetMaterial(0, DesertHeatMaterial);
		DesertHeat->RegisterComponent();
	}
	DesertHeat->SetWorldLocation(Player - Origin);
	DesertHeat->CreateMeshSection_LinearColor(0, Vertices, Indices, TArray<FVector>(), Coordinates,
		SiteColors, TArray<FProcMeshTangent>(), false);
	DesertHeat->SetVisibility(true);
	if (Vertices.Max() > MaxCachedDesertHeatVerts)
	{
		Vertices.Empty();
		Indices.Empty();
		Coordinates.Empty();
		SiteColors.Empty();
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDesertHeatTest, "Mattekar.Seasons.DesertHeat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDesertHeatTest::RunTest(const FString&)
{
	TestEqual(TEXT("sunny noon"), DesertHeatStrength(0.5625f, 0.1f, 0.0f), 1.0f);
	TestEqual(TEXT("midnight"), DesertHeatStrength(0.0625f, 0.1f, 0.0f), 0.0f);
	TestEqual(TEXT("overcast"), DesertHeatStrength(0.5625f, 0.7f, 0.0f), 0.0f);
	TestEqual(TEXT("dust storm"), DesertHeatStrength(0.5625f, 0.1f, 0.9f), 0.0f);
	constexpr uint16 Sand = 10u << 2;
	TestTrue(TEXT("desert"), IsHotGround(Sand, 0.9f, false));
	TestTrue(TEXT("rock-strewn desert"), IsHotGround(12u << 2, 0.0f, true));
	TestTrue(TEXT("desert path"), IsHotGround(Sand | 1u, 0.9f, false));
	TestTrue(TEXT("desert scrub"), IsHotGround(9u << 2, 1.0f, false));
	TestFalse(TEXT("temperate scrub"), IsHotGround(9u << 2, 0.3f, false));
	TestFalse(TEXT("beach"), IsHotGround(11u << 2, 0.1f, false));
	const FVector Sun = FVector(0.6, 0.0, 0.8);
	const FVector Slope = FVector(0.4, 0.0, 1.0).GetSafeNormal();
	const float Open = HeatGroundWeight(Sand, FVector::UpVector, Sun);
	const float Facing = HeatGroundWeight(Sand, Slope, Sun);
	TestTrue(TEXT("open sand stronger than scrub"), Open > HeatGroundWeight(9u << 2, FVector::UpVector, Sun));
	TestTrue(TEXT("flat sand stronger than slope"), Open > Facing);
	TestTrue(TEXT("sunward stronger than lee"), Facing > HeatGroundWeight(Sand, Slope, FVector(-0.6, 0.0, 0.8)));
	return true;
}
#endif
