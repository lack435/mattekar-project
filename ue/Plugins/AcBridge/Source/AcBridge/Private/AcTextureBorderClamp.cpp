#include "AcTextureBorderClamp.h"

#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "Math/IntVector.h"

static bool ShouldClampAxis(TConstArrayView<FAcTextureCorner> Corners, int32 Axis)
{
	constexpr float BorderTolerance = 0.01f;
	constexpr float PositionsPerCentimetre = 20.0f;
	// An edge that wraps around the part has both of its ends on both borders.
	constexpr int32 JoinedCorners = 2;
	TSet<FIntVector> LowBorder;
	TSet<FIntVector> HighBorder;
	for (const FAcTextureCorner& Corner : Corners)
	{
		const float Coordinate = Corner.Uv[Axis];
		if (Coordinate < -BorderTolerance || Coordinate > 1.0f + BorderTolerance)
		{
			return false;
		}
		const FIntVector Position(FMath::RoundToInt(Corner.Position.X * PositionsPerCentimetre),
			FMath::RoundToInt(Corner.Position.Y * PositionsPerCentimetre),
			FMath::RoundToInt(Corner.Position.Z * PositionsPerCentimetre));
		if (Coordinate < BorderTolerance)
		{
			LowBorder.Add(Position);
		}
		else if (Coordinate > 1.0f - BorderTolerance)
		{
			HighBorder.Add(Position);
		}
	}
	return !Corners.IsEmpty() && LowBorder.Intersect(HighBorder).Num() < JoinedCorners;
}

FAcTextureBorderClamp FAcTextureBorderClamp::Find(TConstArrayView<FAcTextureCorner> Corners)
{
	return { ShouldClampAxis(Corners, 0), ShouldClampAxis(Corners, 1) };
}

void FAcTextureBorderClamp::ApplyTo(UTexture2D& Texture) const
{
	Texture.AddressX = bU ? TA_Clamp : TA_Wrap;
	Texture.AddressY = bV ? TA_Clamp : TA_Wrap;
}
