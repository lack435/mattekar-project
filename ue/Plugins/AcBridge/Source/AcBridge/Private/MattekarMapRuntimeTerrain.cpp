#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeShared.h"

#include "AcMapAtlas.h"

// The close zooms' terrain (ADR 0026): the control map's terrain types change on the landscape's 24 m cells, so drawn
// as they are a river or a field edge is a staircase. Here the land colours and the share of water are blurred across
// the landblock's neighbours, the water is cut back to a crisp coastline along the blurred edge, roads stay sharp, and
// the ground is shaded by its slope and ruled with height contours.

/**
 * Blur radius in control pixels (1.5 m each): two box passes of this radius soften edges over about one terrain cell
 * (24 m), the size of the staircase's steps.
 */
static constexpr int32 GMapTerrainBlurRadius = 16;
static constexpr int32 GMapTerrainMargin = 2 * GMapTerrainBlurRadius;
static constexpr int32 GMapTerrainFieldSize = MattekarMapRuntimePrivate::TilePixels + 2 * GMapTerrainMargin;
/** Contour interval and the heavier index contour, in metres. */
static constexpr double GMapContourMetres = 10.0;
static constexpr int32 GMapIndexContourEvery = 5;

/** The water types: 16 WaterRunning to 20 WaterDeepSea, and 22 FauxWaterRunning (the waterfall pools), as the world's. */
static bool IsMapWaterType(uint8 Type)
{
	return (Type >= 16 && Type <= 20) || Type == 22;
}

/**
 * A terrain type the world uses to mark the ground, one cell wide (obsidian: the dotted line round the newcomers'
 * lands, where the dangers rise). It is smoothed only a little and drawn over the smoothed ground, so it stays a line.
 */
static bool IsMapMarkType(uint8 Type)
{
	return Type == 6;
}

/** The marks' blur radius: enough to round the cells, not to wash them out. */
static constexpr int32 GMapMarkBlurRadius = 3;

/** Two horizontal then two vertical box passes of Radius over a Size x Size plane (about a Gaussian). */
static void BlurMapTerrainPlane(TArray<float>& Plane, TArray<float>& Scratch, int32 Size, int32 Radius)
{
	const float Inverse = 1.0f / static_cast<float>(2 * Radius + 1);
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		const bool bHorizontal = Pass < 2;
		for (int32 Line = 0; Line < Size; ++Line)
		{
			auto At = [&](int32 Along) -> float
			{
				const int32 Clamped = FMath::Clamp(Along, 0, Size - 1);
				return bHorizontal ? Plane[Line * Size + Clamped] : Plane[Clamped * Size + Line];
			};
			float Sum = 0.0f;
			for (int32 Offset = -Radius; Offset <= Radius; ++Offset)
			{
				Sum += At(Offset);
			}
			for (int32 Along = 0; Along < Size; ++Along)
			{
				Scratch[bHorizontal ? Line * Size + Along : Along * Size + Line] = Sum * Inverse;
				Sum += At(Along + Radius + 1) - At(Along - Radius);
			}
		}
		Swap(Plane, Scratch);
	}
}

void FMattekarMapPack::FControlCache::Trim(int32 KeepFromX)
{
	for (auto It = Decoded.CreateIterator(); It; ++It)
	{
		if ((It.Key() >> 8) < KeepFromX)
		{
			It.RemoveCurrent();
		}
	}
}

bool FMattekarMapPack::RenderDetailedLandblock(uint16 Word, FControlCache& Cache, TArray<FColor>& OutPixels,
	FString& OutError, const TAtomic<bool>* CancelRequested, int32 ShadeStride) const
{
	using namespace MattekarMapRuntimePrivate;
	constexpr int32 Size = GMapTerrainFieldSize;
	constexpr int32 Margin = GMapTerrainMargin;
	// Premultiplied colour planes: land red, green, blue, weight; then water's; then the marks'.
	TArray<float> Planes[12];
	for (TArray<float>& Plane : Planes)
	{
		Plane.SetNumZeroed(Size * Size);
	}
	TArray<bool> Written;
	Written.SetNumZeroed(Size * Size);
	const TArray<uint8>* Own = nullptr;
	const int32 BlockX = Word >> 8;
	const int32 BlockY = Word & 0xff;
	// Decode the 3 x 3 first: adding to the cache may move what it holds, so nothing is read from it until all are in.
	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			const int32 NeighbourX = BlockX + DeltaX;
			const int32 NeighbourY = BlockY + DeltaY;
			if (NeighbourX < 0 || NeighbourX > 254 || NeighbourY < 0 || NeighbourY > 254)
			{
				continue; // beyond the world's edge (checked before the key is packed)
			}
			const uint16 Neighbour = static_cast<uint16>((NeighbourX << 8) | NeighbourY);
			if (!WorldRecords.Contains(Neighbour) || Cache.Decoded.Contains(Neighbour))
			{
				continue;
			}
			TArray<uint8> Fresh;
			if (!DecodeControl(Neighbour, Fresh, OutError, CancelRequested))
			{
				return false;
			}
			Cache.Decoded.Add(Neighbour, MoveTemp(Fresh));
		}
	}
	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			const int32 NeighbourX = BlockX + DeltaX;
			const int32 NeighbourY = BlockY + DeltaY;
			const TArray<uint8>* Found = NeighbourX < 0 || NeighbourX > 254 || NeighbourY < 0 || NeighbourY > 254 ? nullptr :
				Cache.Decoded.Find(static_cast<uint16>((NeighbourX << 8) | NeighbourY));
			if (!Found)
			{
				continue;
			}
			const TArray<uint8>& Control = *Found;
			for (int32 PixelY = 0; PixelY < TilePixels; ++PixelY)
			{
				const int32 FieldY = PixelY + DeltaY * TilePixels + Margin;
				if (FieldY < 0 || FieldY >= Size)
				{
					continue;
				}
				for (int32 PixelX = 0; PixelX < TilePixels; ++PixelX)
				{
					const int32 FieldX = PixelX + DeltaX * TilePixels + Margin;
					if (FieldX < 0 || FieldX >= Size)
					{
						continue;
					}
					const int32 Pixel = PixelY * TilePixels + PixelX;
					const uint8 First = Control[Pixel * 2];
					const uint8 Second = Control[Pixel * 2 + 1];
					const float Blend = Control[TilePixels * TilePixels * 2 + Pixel * 2] / 255.0f;
					const int32 Field = FieldY * Size + FieldX;
					const auto Add = [&Planes, Field](uint8 Type, float Weight)
					{
						const FColor& Color = Type < UE_ARRAY_COUNT(Palette) ? Palette[Type] : UnknownColor;
						const int32 Base = IsMapWaterType(Type) ? 4 : IsMapMarkType(Type) ? 8 : 0;
						Planes[Base][Field] += Color.R * Weight;
						Planes[Base + 1][Field] += Color.G * Weight;
						Planes[Base + 2][Field] += Color.B * Weight;
						Planes[Base + 3][Field] += Weight;
					};
					Add(First, 1.0f - Blend);
					Add(Second, Blend);
					Written[Field] = true;
				}
			}
			if (DeltaX == 0 && DeltaY == 0)
			{
				Own = &Control;
			}
		}
	}
	if (!Own)
	{
		OutError = TEXT("control record is absent");
		return false;
	}
	// Beyond the world's edge (or a missing neighbour) the landblock's own edge carries on.
	for (int32 FieldY = 0; FieldY < Size; ++FieldY)
	{
		for (int32 FieldX = 0; FieldX < Size; ++FieldX)
		{
			const int32 Field = FieldY * Size + FieldX;
			if (!Written[Field])
			{
				const int32 Source = FMath::Clamp(FieldY, Margin, Margin + TilePixels - 1) * Size +
					FMath::Clamp(FieldX, Margin, Margin + TilePixels - 1);
				for (TArray<float>& Plane : Planes)
				{
					Plane[Field] = Plane[Source];
				}
			}
		}
	}
	TArray<float> Scratch;
	Scratch.SetNumUninitialized(Size * Size);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Planes); ++Index)
	{
		BlurMapTerrainPlane(Planes[Index], Scratch, Size, Index >= 8 ? GMapMarkBlurRadius : GMapTerrainBlurRadius);
	}
	OutPixels.SetNumUninitialized(TilePixels * TilePixels);
	for (int32 PixelY = 0; PixelY < TilePixels; ++PixelY)
	{
		if (IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map tile cancelled");
			return false;
		}
		for (int32 PixelX = 0; PixelX < TilePixels; ++PixelX)
		{
			const int32 Field = (PixelY + Margin) * Size + PixelX + Margin;
			const float LandWeight = Planes[3][Field];
			const float WaterWeight = Planes[7][Field];
			const float MarkWeight = Planes[11][Field];
			const auto Mean = [&Planes, Field](int32 Base, float Weight, int32 OtherBase, float OtherWeight)
			{
				const int32 From = Weight > 1.0e-4f ? Base : OtherBase;
				const float Divisor = FMath::Max(Weight > 1.0e-4f ? Weight : OtherWeight, 1.0e-4f);
				return FLinearColor(Planes[From][Field] / Divisor, Planes[From + 1][Field] / Divisor,
					Planes[From + 2][Field] / Divisor);
			};
			const FLinearColor Land = Mean(0, LandWeight, 4, WaterWeight);
			const FLinearColor Water = Mean(4, WaterWeight, 0, LandWeight);
			// The coast: water where the blurred share of it passes a half, a pixel or so of anti-aliasing.
			const float Share = WaterWeight / FMath::Max(LandWeight + WaterWeight, 1.0e-4f);
			const float WaterAlpha = FMath::SmoothStep(0.44f, 0.56f, Share);
			FLinearColor Mixed = FMath::Lerp(Land, Water, WaterAlpha);
			if (MarkWeight > 1.0e-3f)
			{
				// A mark over the ground, its edge cut where a third of the pixel is mark.
				const FLinearColor Mark(Planes[8][Field] / MarkWeight, Planes[9][Field] / MarkWeight,
					Planes[10][Field] / MarkWeight);
				Mixed = FMath::Lerp(Mixed, Mark, FMath::SmoothStep(0.2f, 0.45f, MarkWeight));
			}
			FColor Color(static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Mixed.R), 0, 255)),
				static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Mixed.G), 0, 255)),
				static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Mixed.B), 0, 255)), 255);
			const uint8 Road = (*Own)[TilePixels * TilePixels * 2 + (PixelY * TilePixels + PixelX) * 2 + 1];
			Color = BlendColor(Color, RoadColor, static_cast<uint8>((static_cast<int32>(Road) * 209) / 255));
			// A zoom that reads one pixel in ShadeStride each way (from its middle) shades only those.
			const bool bRead = ShadeStride <= 1 ||
				(PixelX % ShadeStride == ShadeStride / 2 && PixelY % ShadeStride == ShadeStride / 2);
			OutPixels[PixelY * TilePixels + PixelX] = bRead ? ShadeTerrain(Word, PixelX, PixelY, Color, WaterAlpha < 0.5f) : Color;
			// The coastline inked a pixel or so wide (#4917 atlas look), where the water's share crosses a half (its
			// distance in pixels is the share's distance from a half over its slope). Where the share lies near a half
			// and flat (a shallow stream's mixed cells) there is no edge to ink.
			const auto ShareAt = [&Planes](int32 At)
			{
				return Planes[7][At] / FMath::Max(Planes[3][At] + Planes[7][At], 1.0e-4f);
			};
			const float SlopeX = 0.5f * (ShareAt(Field + 1) - ShareAt(Field - 1));
			const float SlopeY = 0.5f * (ShareAt(Field + Size) - ShareAt(Field - Size));
			const float Slope = FMath::Sqrt(SlopeX * SlopeX + SlopeY * SlopeY);
			const float Pixels = Slope > 1.0e-3f ? FMath::Abs(Share - 0.5f) / Slope : 1.0e6f;
			const float Ink = 1.0f - FMath::SmoothStep(0.6f, 1.4f, Pixels);
			FColor& Pixel = OutPixels[PixelY * TilePixels + PixelX];
			Pixel = BlendColor(Pixel, AcMapAtlas::CoastInk(), static_cast<uint8>(FMath::RoundToInt(Ink * 230.0f)));
		}
	}
	return true;
}

FColor FMattekarMapPack::ShadeTerrain(uint16 Word, int32 PixelX, int32 PixelY, const FColor& Color, bool bLand) const
{
	using namespace MattekarMapRuntimePrivate;
	const double WorldX = static_cast<double>(Word >> 8) + (PixelX + 0.5) / TilePixels;
	const double WorldY = static_cast<double>(Word & 0xff) + (PixelY + 0.5) / TilePixels;
	// Slopes over half a terrain cell (12 m) each way, so the 24 m cells' facets do not show in the shading.
	const double Step = 1.0 / 16.0;
	const double StepMetres = 192.0 * Step;
	double Center = 0.0;
	double Left = 0.0;
	double Right = 0.0;
	double Down = 0.0;
	double Up = 0.0;
	if (!TrySampleWorldHeight(WorldX, WorldY, Center))
	{
		return Color;
	}
	if (!TrySampleWorldHeight(WorldX - Step, WorldY, Left)) Left = Center;
	if (!TrySampleWorldHeight(WorldX + Step, WorldY, Right)) Right = Center;
	if (!TrySampleWorldHeight(WorldX, WorldY - Step, Down)) Down = Center;
	if (!TrySampleWorldHeight(WorldX, WorldY + Step, Up)) Up = Center;
	const double Gx = (Right - Left) / (2.0 * StepMetres);
	const double Gy = (Up - Down) / (2.0 * StepMetres);
	const double Nz = 1.0;
	const double Norm = FMath::Sqrt(Gx * Gx + Gy * Gy + Nz * Nz);
	// Light from the north-west, as a drawn map's: flat ground keeps its colour, slopes to the light brighten.
	const double Hillshade = (Gx * 0.55 + Gy * 0.55 + Nz * 0.72) / Norm;
	double Factor = FMath::Clamp(1.0 + 0.5 * (Hillshade - 0.72), 0.62, 1.2);
	if (bLand)
	{
		// Contours on a smoothed height, a pixel or so wide whatever the slope; every fifth a little heavier.
		const double Height = (2.0 * Center + Left + Right + Down + Up) / 6.0;
		const double Slope = FMath::Sqrt(Gx * Gx + Gy * Gy);
		const double PixelMetres = 192.0 / TilePixels;
		const double Line = Height / GMapContourMetres;
		const double Distance = FMath::Abs(Line - FMath::RoundToDouble(Line)) * GMapContourMetres;
		if (Slope > 0.02 && Distance < Slope * PixelMetres * 0.6)
		{
			const bool bIndex = FMath::RoundToInt(Line) % GMapIndexContourEvery == 0;
			Factor *= bIndex ? 0.78 : 0.88;
		}
	}
	return Shade(Color, static_cast<float>(Factor));
}
