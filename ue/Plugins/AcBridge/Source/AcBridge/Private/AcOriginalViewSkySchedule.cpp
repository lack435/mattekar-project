#include "AcOriginalViewSkySchedule.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatContainer.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewUiLayout.h"
#include "Misc/Paths.h"
#include "Util/AcFrameMath.h"
#include "ac_bridge_protocol.h"
#include <filesystem>

TOptional<AcCore::FRegionDayPhase> AcOriginalView::FSkySchedule::FindDayPhase(const AcBridgeFrame& Source, bool bNative)
{
	if (!bLoadAttempted)
	{
		bLoadAttempted = true;
		const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		AcCore::FDatContainer Portal;
		bLoaded = !Directory.IsEmpty() && Portal.Open(std::filesystem::path(*Directory) / "client_portal.dat") &&
			Region.Load(Portal);
		if (!bLoaded)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Original View sky schedule unavailable: no region in the portal DAT in '%s'."),
				*Directory);
		}
	}
	if (!bLoaded)
	{
		return {};
	}
	// Both publishers expose the effective Dereth schedule. This includes a retail weather
	// pin and the native capture holds, while game_time stays synchronized with the server.
	if ((Source.weather.flags & AC_WEATHER_VALID) != 0 && (Source.sky.flags & AC_SKY_DAY_FRACTION_VALID) != 0)
	{
		return AcCore::FRegionDayPhase{Source.weather.day_group_index, Source.sky.day_fraction};
	}
	const AcLighting& Lighting = Source.header.lighting;
	if (!bNative || (Lighting.flags & AC_LIGHTING_STATE_VALID) == 0)
	{
		return {};
	}
	// Regions without the standard weather profile still have a native sky calendar.
	const std::optional<AcCore::FRegionDayPhase> DayPhase = Region.FindDayPhase(Lighting.game_time);
	return DayPhase ? TOptional<AcCore::FRegionDayPhase>(*DayPhase) : TOptional<AcCore::FRegionDayPhase>();
}

void AcOriginalView::FSkySchedule::ApplyFog(const AcBridgeFrame& Source, bool bNative, FFrame& OutFrame)
{
	const TOptional<AcCore::FRegionDayPhase> DayPhase = FindDayPhase(Source, bNative);
	if (!DayPhase)
	{
		return;
	}
	// Retail retains the current device fog through an interval without a sample.
	if (const std::optional<AcCore::FRegionFogSample> Fog = Region.SampleFog(*DayPhase))
	{
		Current = FFog{FVector2f(Fog->NearMeters, Fog->FarMeters), FColor(Fog->Color)};
	}
	if (Current.IsSet())
	{
		OutFrame.FogRangeCentimeters = Current->RangeMeters * AcUtil::AcToUe;
		const FColor Color = Current->Color;
		OutFrame.FogColor = FVector3f(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f);
	}
}

bool AcOriginalView::FSkySchedule::SampleRows(const AcBridgeFrame& Source, bool bNative,
	std::vector<AcCore::FRegionSkyRow>& OutRows)
{
	const TOptional<AcCore::FRegionDayPhase> DayPhase = FindDayPhase(Source, bNative);
	if (!DayPhase)
	{
		OutRows.clear();
		return false;
	}
	return Region.SampleSkyRows(*DayPhase, OutRows);
}

TOptional<AcOriginalView::FCloudLighting> AcOriginalView::FSkySchedule::SampleCloud(
	const AcBridgeFrame& Source, bool bNative, uint32 GfxId)
{
	const TOptional<AcCore::FRegionDayPhase> DayPhase = FindDayPhase(Source, bNative);
	if (!DayPhase)
	{
		return {};
	}
	const std::optional<AcCore::FRegionCloudSample> Cloud = Region.SampleCloud(*DayPhase);
	if (!Cloud || Cloud->GfxId != GfxId)
	{
		return {};
	}
	return FCloudLighting{Cloud->Emissive, Cloud->Diffuse};
}
