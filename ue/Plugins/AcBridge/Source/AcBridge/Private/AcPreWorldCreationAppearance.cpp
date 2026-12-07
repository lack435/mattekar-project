#include "AcPreWorldCreationAppearance.h"

#include "Math/UnrealMathUtility.h"

namespace AcPreWorldCreationAppearance
{
	int32 ShadeStop(float Shade, int32 StopCount)
	{
		if (StopCount <= 0)
		{
			return 0;
		}
		// The client's own arithmetic, in double as it does it.
		const double Clamped = FMath::Clamp(static_cast<double>(Shade), 0.0, 1.0);
		return FMath::Clamp(static_cast<int32>((static_cast<double>(StopCount) - 1.0e-6) * Clamped), 0, StopCount - 1);
	}

	float StopShade(int32 Stop, int32 StopCount)
	{
		if (StopCount <= 0)
		{
			return 0.0f;
		}
		return (static_cast<float>(FMath::Clamp(Stop, 0, StopCount - 1)) + 0.5f) / static_cast<float>(StopCount);
	}

	TOptional<float> StepStop(float Shade, int32 StopCount, int32 Direction)
	{
		if (StopCount <= 0 || Direction == 0)
		{
			return {};
		}
		const int32 Current = ShadeStop(Shade, StopCount);
		const int32 Next = FMath::Clamp(Current + (Direction < 0 ? -1 : 1), 0, StopCount - 1);
		if (Next == Current)
		{
			return {};
		}
		return StopShade(Next, StopCount);
	}

	bool HasFaceAndClothing(uint32 HeritageKey)
	{
		return HeritageKey != 6u && HeritageKey != 12u && HeritageKey != 13u;
	}

	float FaceFramingDistance(uint32 HeritageKey)
	{
		switch (HeritageKey)
		{
		case 6u:
			return 210.0f;
		case 12u:
			return 340.0f;
		case 13u:
			return 500.0f;
		default:
			// As close as the zoom goes (AcPreWorldClampPreviewDistance).
			return 120.0f;
		}
	}

	float FaceFramingHeight(uint32 HeritageKey)
	{
		switch (HeritageKey)
		{
		case 12u:
			return 185.0f;
		case 13u:
			return 275.0f;
		default:
			return 165.0f;
		}
	}
}
