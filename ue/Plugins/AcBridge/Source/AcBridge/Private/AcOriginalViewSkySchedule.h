#pragma once

#include "AcCore/AcDatRegionLighting.h"
#include "AcOriginalViewDatSource.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

struct AcBridgeFrame;

namespace AcOriginalView
{
	struct FFrame;

	struct FCloudLighting
	{
		float Emissive = 0.0f;
		float Diffuse = 1.0f;
	};

	// The region's fog and moving-cloud schedule, read from the installed portal DAT.
	// Retail frames use the client's day group and phase. Native frames use the published
	// effective day group and phase when available, including developer capture holds.
	// Native regions without a standard weather snapshot use synchronized game time.
	class FSkySchedule final
	{
	public:
		explicit FSkySchedule(const FDatSource& InDatSource) : DatSource(InDatSource) {}
		void ApplyFog(const AcBridgeFrame& Source, bool bNative, FFrame& OutFrame);
		TOptional<FCloudLighting> SampleCloud(const AcBridgeFrame& Source, bool bNative, uint32 GfxId);
		// The region's realized sky rows at the frame's day group and phase.
		bool SampleRows(const AcBridgeFrame& Source, bool bNative, std::vector<AcCore::FRegionSkyRow>& OutRows);

	private:
		struct FFog
		{
			FVector2f RangeMeters{FVector2f::ZeroVector};
			FColor Color{FColor::Black};
		};

		TOptional<AcCore::FRegionDayPhase> FindDayPhase(const AcBridgeFrame& Source, bool bNative);

		FDatSource DatSource;
		AcCore::FDatRegionLighting Region;
		TOptional<FFog> Current;
		bool bLoadAttempted = false;
		bool bLoaded = false;
	};
}
