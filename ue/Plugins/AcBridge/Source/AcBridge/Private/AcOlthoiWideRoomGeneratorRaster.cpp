#include "AcOlthoiWideRoomGeneratorRaster.h"

#include <cmath>

// Pillow's C does its scanline and blur-radius arithmetic in float (and some of it in double); every
// expression below keeps the same types and order. Precise, uncontracted, like the other generator units.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
/** libImaging/Draw.c Edge. */
struct FRasterEdge
{
	int32 X0 = 0;
	int32 Y0 = 0;
	int32 XMin = 0;
	int32 YMin = 0;
	int32 XMax = 0;
	int32 YMax = 0;
	float Dx = 0.0f;
};

bool FRasterMask::TryGet(int32 X, int32 Y, uint8& OutValue) const
{
	if (X < 0) { X += Width; }
	if (Y < 0) { Y += Height; }
	if (X < 0 || X >= Width || Y < 0 || Y >= Height) { return false; }
	OutValue = Pixels[Y * Width + X];
	return true;
}

FRasterMask MakeRasterMask(int32 Width, int32 Height)
{
	FRasterMask Mask;
	Mask.Width = Width;
	Mask.Height = Height;
	Mask.Pixels.Init(0, Width * Height);
	return Mask;
}

// Draw.c ROUND_UP / ROUND_DOWN on a float: the positive branch adds in float, the negative one
// goes through C fabs, so in double.
static int32 RoundUp(float Value)
{
	return Value >= 0.0f ? static_cast<int32>(std::floor(Value + 0.5f))
		: static_cast<int32>(-std::floor(std::fabs(static_cast<double>(Value)) + 0.5));
}

static int32 RoundDown(float Value)
{
	return Value >= 0.0f ? static_cast<int32>(std::ceil(Value - 0.5f))
		: static_cast<int32>(-std::ceil(std::fabs(static_cast<double>(Value)) - 0.5));
}

// Draw.c hline8 without a mask.
static void HorizontalLine(FRasterMask& Mask, int32 X0, int32 Y, int32 X1, uint8 Ink)
{
	if (Y < 0 || Y >= Mask.Height) { return; }
	if (X0 < 0) { X0 = 0; }
	else if (X0 >= Mask.Width) { return; }
	if (X1 < 0) { return; }
	if (X1 >= Mask.Width) { X1 = Mask.Width - 1; }
	for (int32 X = X0; X <= X1; ++X) { Mask.Pixels[Y * Mask.Width + X] = Ink; }
}

// Draw.c add_edge.
static FRasterEdge MakeEdge(int32 X0, int32 Y0, int32 X1, int32 Y1)
{
	FRasterEdge Edge;
	Edge.XMin = X0 <= X1 ? X0 : X1;
	Edge.XMax = X0 <= X1 ? X1 : X0;
	Edge.YMin = Y0 <= Y1 ? Y0 : Y1;
	Edge.YMax = Y0 <= Y1 ? Y1 : Y0;
	Edge.Dx = Y0 == Y1 ? 0.0f : static_cast<float>(X1 - X0) / static_cast<float>(Y1 - Y0);
	Edge.X0 = X0;
	Edge.Y0 = Y0;
	return Edge;
}

static float EdgeX(const FRasterEdge& Edge, int32 Y)
{
	return static_cast<float>(Y - Edge.Y0) * Edge.Dx + static_cast<float>(Edge.X0);
}

// Draw.c polygon_generic for an 8-bit image without alpha or mask (non-zero winding is not used).
static void PolygonGeneric(FRasterMask& Mask, TConstArrayView<FRasterEdge> Edges, uint8 Ink)
{
	if (Edges.IsEmpty()) { return; }
	TArray<const FRasterEdge*> Table;
	int32 YMin = Mask.Height - 1;
	int32 YMax = 0;
	for (const FRasterEdge& Edge : Edges)
	{
		if (YMin > Edge.YMin) { YMin = Edge.YMin; }
		if (YMax < Edge.YMax) { YMax = Edge.YMax; }
		if (Edge.YMin == Edge.YMax)
		{
			HorizontalLine(Mask, Edge.XMin, Edge.YMin, Edge.XMax, Ink);
			continue;
		}
		Table.Add(&Edge);
	}
	if (YMin < 0) { YMin = 0; }
	if (YMax > Mask.Height) { YMax = Mask.Height; }
	TArray<float> Crossings;
	for (; YMin <= YMax; ++YMin)
	{
		Crossings.Reset();
		for (int32 Index = 0; Index < Table.Num(); ++Index)
		{
			const FRasterEdge& Current = *Table[Index];
			if (YMin < Current.YMin || YMin > Current.YMax) { continue; }
			Crossings.Add(EdgeX(Current, YMin));
			if (YMin == Current.YMax && YMin < YMax)
			{
				// Needed to draw consistent polygons.
				const float Repeated = Crossings.Last();
				Crossings.Add(Repeated);
			}
			else if ((YMin == Current.YMin || YMin == Current.YMax) && Current.Dx != 0.0f)
			{
				// Connect discontiguous corners.
				for (int32 Other = 0; Other < Index; ++Other)
				{
					const FRasterEdge& OtherEdge = *Table[Other];
					if ((YMin != OtherEdge.YMin && YMin != OtherEdge.YMax) || OtherEdge.Dx == 0.0f) { continue; }
					float& Last = Crossings.Last();
					if (std::roundf(Last) != std::roundf(EdgeX(OtherEdge, YMin))) { continue; }
					const int32 Offset = YMin == Current.YMax ? -1 : 1;
					const float Adjacent = EdgeX(Current, YMin + Offset);
					if (YMin + Offset >= OtherEdge.YMin && YMin + Offset <= OtherEdge.YMax)
					{
						const float AdjacentOther = EdgeX(OtherEdge, YMin + Offset);
						if (Last > Adjacent + 1.0f && Last > AdjacentOther + 1.0f)
						{
							Last = std::roundf(static_cast<float>(std::fmax(static_cast<double>(Adjacent), static_cast<double>(AdjacentOther)))) + 1.0f;
						}
						else if (Last < Adjacent - 1.0f && Last < AdjacentOther - 1.0f)
						{
							Last = std::roundf(static_cast<float>(std::fmin(static_cast<double>(Adjacent), static_cast<double>(AdjacentOther)))) - 1.0f;
						}
						break;
					}
				}
			}
		}
		Crossings.Sort();
		for (int32 Index = 1; Index < Crossings.Num(); Index += 2)
		{
			HorizontalLine(Mask, RoundUp(Crossings[Index - 1]), YMin, RoundDown(Crossings[Index]), Ink);
		}
	}
}

void FillPolygon(FRasterMask& Mask, TConstArrayView<FVector2D> Points, uint8 Ink)
{
	// _imaging.c _draw_polygon: (int) casts of the flattened doubles.
	const int32 Count = Points.Num();
	if (Count < 2) { return; }
	TArray<int32> Xy;
	for (const FVector2D& Point : Points)
	{
		Xy.Add(static_cast<int32>(Point.X));
		Xy.Add(static_cast<int32>(Point.Y));
	}
	// Draw.c ImagingDrawPolygon, fill: consecutive horizontal edges running the same way merge.
	TArray<FRasterEdge> Edges;
	int32 Index = 0;
	for (; Index < Count - 1; ++Index)
	{
		const int32 X0 = Xy[Index * 2];
		const int32 Y0 = Xy[Index * 2 + 1];
		const int32 X1 = Xy[Index * 2 + 2];
		const int32 Y1 = Xy[Index * 2 + 3];
		if (Y0 == Y1 && Index != 0 && Y0 == Xy[Index * 2 - 1])
		{
			FRasterEdge& Last = Edges.Last();
			if (X1 > X0 && X0 > Xy[Index * 2 - 2])
			{
				Last.XMax = X1;
				continue;
			}
			if (X1 < X0 && X0 < Xy[Index * 2 - 2])
			{
				Last.XMin = X1;
				continue;
			}
		}
		Edges.Add(MakeEdge(X0, Y0, X1, Y1));
	}
	if (Xy[Index * 2] != Xy[0] || Xy[Index * 2 + 1] != Xy[1]) { Edges.Add(MakeEdge(Xy[Index * 2], Xy[Index * 2 + 1], Xy[0], Xy[1])); }
	PolygonGeneric(Mask, Edges, Ink);
}

FRasterMask MaxFilter(const FRasterMask& Mask, int32 Size)
{
	// ImageFilter.RankFilter expands the image by Size // 2 with its edge pixels, then takes the
	// maximum of each Size x Size window: per axis, as the maximum is separable.
	const int32 Margin = Size / 2;
	FRasterMask Rows = MakeRasterMask(Mask.Width, Mask.Height);
	for (int32 Y = 0; Y < Mask.Height; ++Y)
	{
		for (int32 X = 0; X < Mask.Width; ++X)
		{
			uint8 Value = 0;
			for (int32 Other = X - Margin; Other <= X + Margin; ++Other)
			{
				const int32 Column = Other < 0 ? 0 : Other >= Mask.Width ? Mask.Width - 1 : Other;
				const uint8 Pixel = Mask.Pixels[Y * Mask.Width + Column];
				Value = Pixel > Value ? Pixel : Value;
			}
			Rows.Pixels[Y * Mask.Width + X] = Value;
		}
	}
	FRasterMask Result = MakeRasterMask(Mask.Width, Mask.Height);
	for (int32 Y = 0; Y < Mask.Height; ++Y)
	{
		for (int32 X = 0; X < Mask.Width; ++X)
		{
			uint8 Value = 0;
			for (int32 Other = Y - Margin; Other <= Y + Margin; ++Other)
			{
				const int32 Row = Other < 0 ? 0 : Other >= Mask.Height ? Mask.Height - 1 : Other;
				const uint8 Pixel = Rows.Pixels[Row * Mask.Width + X];
				Value = Pixel > Value ? Pixel : Value;
			}
			Result.Pixels[Y * Mask.Width + X] = Value;
		}
	}
	return Result;
}

// BoxBlur.c _gaussian_blur_radius: float, except the sqrt and floor in double.
static float GaussianBoxRadius(float Radius, int32 Passes)
{
	const float Sigma2 = Radius * Radius / static_cast<float>(Passes);
	const float Length = static_cast<float>(std::sqrt(12.0 * static_cast<double>(Sigma2) + 1.0));
	const float Lower = static_cast<float>(std::floor((static_cast<double>(Length) - 1.0) / 2.0));
	float Fraction = (2.0f * Lower + 1.0f) * (Lower * (Lower + 1.0f) - 3.0f * Sigma2);
	Fraction /= 6.0f * (Sigma2 - (Lower + 1.0f) * (Lower + 1.0f));
	return Lower + Fraction;
}

// BoxBlur.c ImagingLineBoxBlur8: 8.24 fixed point, the edges replicated.
static void LineBoxBlur(uint8* Out, const uint8* In, int32 LastX, int32 Radius, int32 EdgeA, int32 EdgeB, uint32 Whole, uint32 Far)
{
	uint32 Accumulator = static_cast<uint32>(In[0] * (Radius + 1));
	for (int32 X = 0; X < EdgeA - 1; ++X) { Accumulator += In[X]; }
	Accumulator += static_cast<uint32>(In[LastX] * (Radius - EdgeA + 1));
	const auto Step = [&](int32 X, int32 Subtract, int32 Add, int32 Left, int32 Right)
	{
		Accumulator += static_cast<uint32>(In[Add] - In[Subtract]);
		const uint32 Bulk = Accumulator * Whole + static_cast<uint32>(In[Left] + In[Right]) * Far;
		Out[X] = static_cast<uint8>((Bulk + (1u << 23)) >> 24);
	};
	if (EdgeA <= EdgeB)
	{
		for (int32 X = 0; X < EdgeA; ++X) { Step(X, 0, X + Radius, 0, X + Radius + 1); }
		for (int32 X = EdgeA; X < EdgeB; ++X) { Step(X, X - Radius - 1, X + Radius, X - Radius - 1, X + Radius + 1); }
		for (int32 X = EdgeB; X <= LastX; ++X) { Step(X, X - Radius - 1, LastX, X - Radius - 1, LastX); }
	}
	else
	{
		for (int32 X = 0; X < EdgeB; ++X) { Step(X, 0, X + Radius, 0, X + Radius + 1); }
		for (int32 X = EdgeB; X < EdgeA; ++X) { Step(X, 0, LastX, 0, LastX); }
		for (int32 X = EdgeA; X <= LastX; ++X) { Step(X, X - Radius - 1, LastX, X - Radius - 1, LastX); }
	}
}

// BoxBlur.c ImagingHorizontalBoxBlur over Rows rows of Columns pixels, in place.
static void HorizontalBoxBlur(TArray<uint8>& Pixels, int32 Columns, int32 Rows, float FloatRadius)
{
	const int32 Radius = static_cast<int32>(FloatRadius);
	const uint32 Whole = static_cast<uint32>(static_cast<float>(1u << 24) / (FloatRadius * 2.0f + 1.0f));
	const uint32 Far = ((1u << 24) - static_cast<uint32>(Radius * 2 + 1) * Whole) / 2u;
	const int32 EdgeA = Radius + 1 < Columns ? Radius + 1 : Columns;
	const int32 EdgeB = Columns - Radius - 1 > 0 ? Columns - Radius - 1 : 0;
	TArray<uint8> Line;
	Line.SetNumZeroed(Columns);
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		uint8* Data = Pixels.GetData() + Row * Columns;
		LineBoxBlur(Line.GetData(), Data, Columns - 1, Radius, EdgeA, EdgeB, Whole, Far);
		for (int32 X = 0; X < Columns; ++X) { Data[X] = Line[X]; }
	}
}

static TArray<uint8> Transposed(const TArray<uint8>& Pixels, int32 Columns, int32 Rows)
{
	TArray<uint8> Result;
	Result.SetNumZeroed(Columns * Rows);
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 X = 0; X < Columns; ++X) { Result[X * Rows + Row] = Pixels[Row * Columns + X]; }
	}
	return Result;
}

FRasterMask GaussianBlur(const FRasterMask& Mask, float Radius)
{
	// BoxBlur.c ImagingBoxBlur with ImageFilter.GaussianBlur's three passes: rows, then the
	// transposed image's rows.
	constexpr int32 Passes = 3;
	FRasterMask Result = Mask;
	if (Mask.Width == 0 || Mask.Height == 0 || Radius == 0.0f) { return Result; }
	const float BoxRadius = GaussianBoxRadius(Radius, Passes);
	if (BoxRadius != 0.0f)
	{
		for (int32 Pass = 0; Pass < Passes; ++Pass) { HorizontalBoxBlur(Result.Pixels, Mask.Width, Mask.Height, BoxRadius); }
		TArray<uint8> Columns = Transposed(Result.Pixels, Mask.Width, Mask.Height);
		for (int32 Pass = 0; Pass < Passes; ++Pass) { HorizontalBoxBlur(Columns, Mask.Height, Mask.Width, BoxRadius); }
		Result.Pixels = Transposed(Columns, Mask.Height, Mask.Width);
	}
	return Result;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
