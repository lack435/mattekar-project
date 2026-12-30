#include "AcGroundWindow.h"

#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "RHI.h"

static TAutoConsoleVariable<int32> CVarTerrainRadius(TEXT("ac.TerrainRadius"), AcGroundWindow::DefaultRadius,
	TEXT("Landblocks streamed each side of the player's (terrain, buildings, scenery): the Landscape quality\n")
	TEXT("tier sets it (Low 5, Medium 6, High 7, Ultra 8). Clamped to 3..8. Applies live."),
	ECVF_Scalability);
static TAutoConsoleVariable<int32> CVarFarTerrainRadius(TEXT("ac.FarTerrainRadius"), 24,
	TEXT("Landblocks of coarse far terrain each side of the player's, past the streamed window (#4719): the\n")
	TEXT("Landscape quality tier sets it (Low 12, Medium 16, High 24, Ultra 32). Clamped to 0..48. Applies live."),
	ECVF_Scalability);
static TAutoConsoleVariable<int32> CVarFarTerrain(TEXT("ac.FarTerrain"), 1,
	TEXT("1 = draw coarse far terrain past the streamed window (#4719); 0 = none (the horizon ring stands just\n")
	TEXT("past the window, as before)."));

static TAutoConsoleVariable<int32> CVarSceneRadius(TEXT("ac.CharacterScene.Radius"), -1,
	TEXT("Landblocks streamed each side of the character scene's (#9476), 0 to 8; the far terrain draws the rest.\n")
	TEXT("-1 = by the PC's memory, 5, or 3 where video or main memory is short, and no more than each place needs."));

// The fog cutoff before #4714, kept for every visible ground inside it.
static constexpr float BaseSkyFogCutoffCm = 250000.0f;

static TOptional<int32> SceneRadius;
static TArray<AcGroundWindow::FScenePlace> ScenePlaces;
static uint32 SceneRevision = 0;

/** Nearer the figure than this a building is kept behind the camera too: its shadow may fall into the picture. */
static constexpr double SceneNearCm = 7000.0;
/** A room is no farther across than this from its origin, furniture and all. */
static constexpr double SceneRoomCm = 1500.0;
/** Past this far from the figure nobody tells a furnished room from a lit window. */
static constexpr double SceneRoomReachCm = 25000.0;
/** The blocks round a place reach its wooded skyline (#9988) where there is room for them. */
static constexpr int32 WideSceneRadius = 5;
static constexpr int32 NarrowSceneRadius = 3;
/** Three places of the wide radius took 7 GB of video memory and 14 GB of main memory. */
static constexpr int64 LeastWideVideoMemory = 9LL * 1024 * 1024 * 1024;
static constexpr uint64 LeastWideMemory = 20ULL * 1024 * 1024 * 1024;

int32 AcGroundWindow::ChooseSceneRadius(int32 Asked, int64 VideoMemory, uint64 PhysicalMemory)
{
	if (Asked >= 0)
	{
		return FMath::Min(Asked, MaxRadius);
	}
	const bool bRoomy = (VideoMemory <= 0 || VideoMemory >= LeastWideVideoMemory) && PhysicalMemory >= LeastWideMemory;
	return FMath::Min(bRoomy ? WideSceneRadius : NarrowSceneRadius, GetPlayerRadius());
}

int32 AcGroundWindow::FindSceneRadius()
{
	FTextureMemoryStats Video;
	RHIGetTextureMemoryStats(Video);
	return ChooseSceneRadius(CVarSceneRadius.GetValueOnGameThread(), Video.DedicatedVideoMemory,
		FPlatformMemory::GetConstants().TotalPhysical);
}

void AcGroundWindow::SetScene(int32 Radius, TConstArrayView<FScenePlace> Places)
{
	if (SceneRadius != Radius || ScenePlaces != Places)
	{
		SceneRadius = Radius;
		ScenePlaces = Places;
		++SceneRevision;
	}
}

void AcGroundWindow::ClearScene()
{
	if (SceneRadius.IsSet())
	{
		SceneRadius.Reset();
		ScenePlaces.Reset();
		++SceneRevision;
	}
}

bool AcGroundWindow::IsScene()
{
	return SceneRadius.IsSet();
}

TConstArrayView<AcGroundWindow::FScenePlace> AcGroundWindow::GetScenePlaces()
{
	return ScenePlaces;
}

int32 AcGroundWindow::CountViews()
{
	return FMath::Max(ScenePlaces.Num(), 1);
}

uint32 AcGroundWindow::GetSceneRevision()
{
	return SceneRevision;
}

static int32 CountBlocksBetween(uint32 Landblock, uint32 Other)
{
	return FMath::Max(
		FMath::Abs(static_cast<int32>((Landblock >> 8) & 0xFF) - static_cast<int32>((Other >> 8) & 0xFF)),
		FMath::Abs(static_cast<int32>(Landblock & 0xFF) - static_cast<int32>(Other & 0xFF)));
}

int32 AcGroundWindow::DistanceTo(uint32 Landblock, uint32 PlayerLandblock)
{
	int32 Nearest = CountBlocksBetween(Landblock, PlayerLandblock);
	for (const FScenePlace& Place : ScenePlaces)
	{
		Nearest = FMath::Min(Nearest, CountBlocksBetween(Landblock, Place.Landblock));
	}
	return Nearest;
}

bool AcGroundWindow::IsNear(uint32 Landblock, uint32 PlayerLandblock, int32 Radius)
{
	return DistanceTo(Landblock, PlayerLandblock) <= Radius;
}

/** Whether a box may be in Place's view, or reaches within KeepCm of its figure. Never false for one in view. */
static bool MaySee(const AcGroundWindow::FScenePlace& Place, const FBox2D& Box, double KeepCm)
{
	const FVector2D Figure(Place.FigureCm);
	if (Box.ComputeSquaredDistanceToPoint(Figure) <= FMath::Square(KeepCm))
	{
		return true;
	}
	const FVector2D Forward(FMath::Cos(FMath::DegreesToRadians(Place.CameraYaw)), FMath::Sin(FMath::DegreesToRadians(Place.CameraYaw)));
	const FVector2D Eye = Figure - Forward * Place.ViewBehindCm;
	// Both sides of the view and the line across it at the eye: a box wholly beyond one is out of it.
	for (const double Turn : {90.0 - Place.HalfView, 0.0, Place.HalfView - 90.0})
	{
		const FVector2D Inward = Forward.GetRotated(Turn);
		bool bBeyond = true;
		for (const FVector2D& Corner : {Box.Min, FVector2D(Box.Min.X, Box.Max.Y), FVector2D(Box.Max.X, Box.Min.Y), Box.Max})
		{
			bBeyond &= FVector2D::DotProduct(Corner - Eye, Inward) < 0.0;
		}
		if (bBeyond)
		{
			return false;
		}
	}
	return true;
}

static bool AnyPlaceMaySee(const FBox2D& Box, double KeepCm)
{
	return ScenePlaces.ContainsByPredicate(
		[&Box, KeepCm](const AcGroundWindow::FScenePlace& Place) { return MaySee(Place, Box, KeepCm); });
}

/** AnyPlaceMaySee for what stands in Landblock. A place's view has no end, so another's far ground may lie in it: only the
 *  places whose own ground the block is count. */
static bool AnyPlaceMaySeeIn(uint32 Landblock, const FBox2D& Box, double KeepCm, double ReachCm = UE_DOUBLE_BIG_NUMBER)
{
	return ScenePlaces.ContainsByPredicate([Landblock, &Box, KeepCm, ReachCm](const AcGroundWindow::FScenePlace& Place)
	{
		return CountBlocksBetween(Landblock, Place.Landblock) <= AcGroundWindow::GetRadius(Place) &&
			Box.ComputeSquaredDistanceToPoint(FVector2D(Place.FigureCm)) <= FMath::Square(ReachCm) && MaySee(Place, Box, KeepCm);
	});
}

/** Local metres in a landblock, in absolute Unreal centimetres. */
static FVector2D ToAbsoluteCm(uint32 Landblock, const FVector2D& Local)
{
	return FVector2D(((Landblock >> 8) & 0xFF) * static_cast<double>(AcUtil::AcLandblockMeters) + Local.X,
		-((Landblock & 0xFF) * static_cast<double>(AcUtil::AcLandblockMeters) + Local.Y)) * AcUtil::AcToUe;
}

bool AcGroundWindow::WantsLandblock(uint32 Landblock)
{
	if (!IsScene())
	{
		return true;
	}
	const FVector2D South = ToAbsoluteCm(Landblock, FVector2D::ZeroVector);
	const FVector2D North = ToAbsoluteCm(Landblock, FVector2D(AcUtil::AcLandblockMeters, AcUtil::AcLandblockMeters));
	return AnyPlaceMaySeeIn(Landblock, FBox2D(FVector2D(South.X, North.Y), FVector2D(North.X, South.Y)), SceneNearCm);
}

bool AcGroundWindow::MaySee(const FBox2D& AbsoluteCm)
{
	return !IsScene() || AnyPlaceMaySee(AbsoluteCm, 0.0);
}

bool AcGroundWindow::MayShow(const FBox& AbsoluteCm, TConstArrayView<FVector> Suns, TConstArrayView<FSphere> Lamps)
{
	if (!IsScene())
	{
		return true;
	}
	/** Beside the view: most lamps' shadows reach no farther, nor does what sways or turns. */
	constexpr double BesideCm = 1000.0;
	/** Round the figure, behind its camera too: what bounces light onto it, or shows in what it wears. */
	constexpr double NearCm = 3000.0;
	/** How far the ground may fall away below what stands on it, and take its shadow farther. */
	constexpr double FallCm = 1000.0;
	const FBox2D Flat(FVector2D(AbsoluteCm.Min) - BesideCm, FVector2D(AbsoluteCm.Max) + BesideCm);
	if (AnyPlaceMaySee(Flat, NearCm))
	{
		return true;
	}
	// A shadow ends where its lamp's light does: one of a lamp that reaches no farther than BesideCm is in Flat already.
	if (Lamps.ContainsByPredicate([&AbsoluteCm](const FSphere& Lamp)
		{
			const FVector2D Centre(Lamp.Center);
			return Lamp.W > BesideCm && AbsoluteCm.ComputeSquaredDistanceToPoint(Lamp.Center) <= FMath::Square(Lamp.W) &&
				AnyPlaceMaySee(FBox2D(Centre - Lamp.W, Centre + Lamp.W), 0.0);
		}))
	{
		return true;
	}
	return Suns.ContainsByPredicate([&AbsoluteCm, &Flat](const FVector& Sun)
	{
		// Of a low sun, no more than ten times the height.
		const FVector2D Throw = FVector2D(Sun) / FMath::Max(-Sun.Z, 0.1) * (AbsoluteCm.GetSize().Z + FallCm);
		return AnyPlaceMaySee(Flat + FBox2D(Flat.Min + Throw, Flat.Max + Throw), 0.0);
	});
}

bool AcGroundWindow::MaySeeBlocks(const FScenePlace& Place, int32 MinX, int32 MinY, int32 MaxX, int32 MaxY)
{
	constexpr double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * AcUtil::AcToUe;
	return ::MaySee(Place, FBox2D(FVector2D(MinX, -(MaxY + 1)) * BlockCm, FVector2D(MaxX + 1, -MinY) * BlockCm), 0.0);
}

bool AcGroundWindow::WantsRoom(uint32 Landblock, const FVector2D& Local)
{
	if (!IsScene())
	{
		return true;
	}
	const FVector2D Room = ToAbsoluteCm(Landblock, Local);
	return AnyPlaceMaySeeIn(Landblock, FBox2D(Room - SceneRoomCm, Room + SceneRoomCm), 0.0, SceneRoomReachCm);
}

int32 AcGroundWindow::GetRadius()
{
	return SceneRadius.IsSet() ? *SceneRadius : GetPlayerRadius();
}

int32 AcGroundWindow::GetRadius(const FScenePlace& Place)
{
	return LimitRadius(GetRadius(), Place.MostRadius);
}

int32 AcGroundWindow::LimitRadius(int32 Radius, int32 MostRadius)
{
	// A radius asked for goes for every place, to see what a wider one would show.
	return CVarSceneRadius.GetValueOnGameThread() >= 0 ? Radius : FMath::Min(Radius, MostRadius);
}

int32 AcGroundWindow::GetShownRadius()
{
	return ScenePlaces.IsEmpty() ? GetRadius() : GetRadius(ScenePlaces[0]);
}

int32 AcGroundWindow::GetPlayerRadius()
{
	return FMath::Clamp(CVarTerrainRadius.GetValueOnGameThread(), MinRadius, MaxRadius);
}

int32 AcGroundWindow::GetFarRadius()
{
	return CVarFarTerrain.GetValueOnGameThread() != 0
		? FMath::Clamp(CVarFarTerrainRadius.GetValueOnGameThread(), 0, MaxFarRadius) : 0;
}

bool AcGroundWindow::HasFarGround()
{
	const int32 FarRadius = GetFarRadius();
	return ScenePlaces.IsEmpty() ? FarRadius > GetRadius() : ScenePlaces.ContainsByPredicate([FarRadius](const FScenePlace& Place)
	{
		return FarRadius > GetRadius(Place);
	});
}

int32 AcGroundWindow::GetVisibleRadius()
{
	return FMath::Max(GetShownRadius(), GetFarRadius());
}

float AcGroundWindow::SkyFogCutoffCm(int32 VisibleRadius)
{
	const double Ring = HorizonRingRadiusCm(VisibleRadius);
	// 10 m past the ring's lower rim.
	const double PastRing = FMath::Sqrt(Ring * Ring + HorizonRingDepthCm * HorizonRingDepthCm) + 1000.0;
	return FMath::Max(BaseSkyFogCutoffCm, static_cast<float>(PastRing));
}
