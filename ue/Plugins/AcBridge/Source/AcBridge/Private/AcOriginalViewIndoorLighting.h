#pragma once

#include "AcAssetLibrary.h"
#include "AcOriginalViewRaster.h"
#include "Math/IntVector.h"

struct FAcCoherentPresentationFrameV1;
class UAcWorldStreamer;

namespace AcOriginalView
{
	struct FRoomViews;

	inline constexpr int32 MaxIndoorDeviceLights = 8;

	struct FLocalLight
	{
		EAcSetupLightType Type = EAcSetupLightType::Point;
		FVector3f Position{FVector3f::ZeroVector};
		FVector3f Direction{FVector3f::ZeroVector};
		FVector3f Color{FVector3f::OneVector};
		float Intensity = 0.0f;
		float Falloff = 0.0f;
		float Cone = 0.0f;
	};

	FLocalLight PlaceLocalLight(const FAcLight& Light, const FTransform& Transform, const FVector& Camera);
	TArray<uint32> OriginalViewLightCells(const UAcWorldStreamer& Streamer, const FRoomViews& Views);
	void GatherOriginalViewStaticLights(const UAcWorldStreamer& Streamer, const UAcAssetLibrary& Assets,
		TConstArrayView<uint32> Cells, const FIntVector& Origin, const FVector& Camera,
		TArray<FLocalLight>& OutLights);
	TArray<FLocalLight> CollectOriginalViewDeviceLights(const UAcAssetLibrary& Assets,
		const FAcCoherentPresentationFrameV1& Presentation, TConstArrayView<uint32> Cells,
		const FIntVector& Origin, const FVector& Camera);
	FVector3f LightIndoorVertex(const FVertex& Vertex, const FDraw& Draw, const FVector3f& Ambient,
		TConstArrayView<FLocalLight> DeviceLights, TConstArrayView<FLocalLight> ShellStaticLights);
}
