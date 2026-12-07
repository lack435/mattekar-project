#include "Util/AcContactSheet.h"

#include "Containers/UnrealString.h"
#include "ImageCore.h"
#include "Math/UnrealMathUtility.h"

/** A 3x5 digit font, one row of three bits per entry, top row first. */
static const uint8 GAcContactSheetDigits[10][5] = {{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7},
	{5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}};

void AcContactSheet::Plot(FImage& Image, int32 X, int32 Y, const FColor& Color)
{
	if (X >= 0 && Y >= 0 && X < static_cast<int32>(Image.SizeX) && Y < static_cast<int32>(Image.SizeY))
	{
		Image.AsBGRA8()[static_cast<int64>(Y) * Image.SizeX + X] = Color;
	}
}

void AcContactSheet::DrawNumber(FImage& Image, int32 Left, int32 Top, int32 Number, int32 Scale, const FColor& Color)
{
	const FString Digits = FString::FromInt(Number);
	for (int32 Index = 0; Index < Digits.Len(); ++Index)
	{
		const uint8* Rows = GAcContactSheetDigits[Digits[Index] - TEXT('0')];
		for (int32 Row = 0; Row < 5; ++Row)
		{
			for (int32 Column = 0; Column < 3; ++Column)
			{
				if (Rows[Row] & (4 >> Column))
				{
					for (int32 Y = 0; Y < Scale; ++Y)
					{
						for (int32 X = 0; X < Scale; ++X)
						{
							Plot(Image, Left + (Index * 4 + Column) * Scale + X, Top + Row * Scale + Y, Color);
						}
					}
				}
			}
		}
	}
}

void AcContactSheet::Tile(const TArray<FImage>& Frames, int32 Columns, bool bNumberEachRow, FImage& OutImage)
{
	if (Frames.IsEmpty())
	{
		OutImage = FImage();
		return;
	}
	const int32 Size = static_cast<int32>(Frames[0].SizeX);
	Columns = FMath::Clamp(Columns, 1, Frames.Num());
	const int32 Rows = FMath::DivideAndRoundUp(Frames.Num(), Columns);
	const int32 Width = Columns * Size;
	OutImage.Init(Width, Rows * Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	TArrayView64<FColor> Out = OutImage.AsBGRA8();
	for (FColor& Pixel : Out)
	{
		Pixel = FColor(8, 8, 10, 255);
	}
	const int32 Scale = FMath::Max(2, Size / 128);
	for (int32 Frame = 0; Frame < Frames.Num(); ++Frame)
	{
		const int32 Left = (Frame % Columns) * Size;
		const int32 Top = (Frame / Columns) * Size;
		const TArrayView64<const FColor> In = Frames[Frame].AsBGRA8();
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				// A one-pixel seam between frames.
				const bool bSeam = X == 0 || Y == 0;
				Out[static_cast<int64>(Top + Y) * Width + Left + X] =
					bSeam ? FColor(8, 8, 10, 255) : In[static_cast<int64>(Y) * Size + X];
			}
		}
		const int32 Number = (bNumberEachRow ? Frame % Columns : Frame) + 1;
		DrawNumber(OutImage, Left + 2 * Scale + 1, Top + 2 * Scale + 1, Number, Scale, FColor::Black);
		DrawNumber(OutImage, Left + 2 * Scale, Top + 2 * Scale, Number, Scale, FColor::White);
	}
}
