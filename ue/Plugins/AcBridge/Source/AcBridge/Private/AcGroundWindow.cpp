#include "AcGroundWindow.h"

#include "HAL/IConsoleManager.h"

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

// The fog cutoff before #4714, kept for every visible ground inside it.
static constexpr float BaseSkyFogCutoffCm = 250000.0f;

int32 AcGroundWindow::GetRadius()
{
	return FMath::Clamp(CVarTerrainRadius.GetValueOnGameThread(), MinRadius, MaxRadius);
}

int32 AcGroundWindow::GetFarRadius()
{
	return CVarFarTerrain.GetValueOnGameThread() != 0
		? FMath::Clamp(CVarFarTerrainRadius.GetValueOnGameThread(), 0, MaxFarRadius) : 0;
}

int32 AcGroundWindow::GetVisibleRadius()
{
	return FMath::Max(GetRadius(), GetFarRadius());
}

float AcGroundWindow::SkyFogCutoffCm(int32 VisibleRadius)
{
	const double Ring = HorizonRingRadiusCm(VisibleRadius);
	// 10 m past the ring's lower rim.
	const double PastRing = FMath::Sqrt(Ring * Ring + HorizonRingDepthCm * HorizonRingDepthCm) + 1000.0;
	return FMath::Max(BaseSkyFogCutoffCm, static_cast<float>(PastRing));
}
