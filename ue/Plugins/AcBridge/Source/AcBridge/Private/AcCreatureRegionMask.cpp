#include "AcCreatureRegionMask.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"

bool AcValidateCreatureRegionMask(const FImage& Image, FString& OutError)
{
	if (Image.Format != ERawImageFormat::BGRA8 || Image.SizeX <= 0 || Image.SizeY <= 0 || Image.NumSlices != 1)
	{
		OutError = TEXT("Region mask requires an 8-bit RGB/RGBA image.");
		return false;
	}
	for (const FColor& Pixel : Image.AsBGRA8())
	{
		// Allow one code value of rounding at blended boundaries. Alpha is not a family: it is how much of the tint the
		// texel takes (255 all, 0 none: paint retail never recolours keeps its authored colour). The share all
		// three channels hold is no family either: it is an eye (white), which palette-5's eyes tint colours.
		const int32 Eye = FMath::Min3(Pixel.R,Pixel.G,Pixel.B);
		if (static_cast<int32>(Pixel.R) + Pixel.G + Pixel.B - 2 * Eye > 256)
		{
			OutError = TEXT("Region weights must sum to at most one.");
			return false;
		}
	}
	return true;
}

bool AcLoadCreatureRegionMask(const FString& Directory, FImage& OutImage, FString& OutError)
{
	const FString Path = FPaths::Combine(Directory, TEXT("regions-skin-cloth-metal.png"));
	if (Directory.IsEmpty() || !FPaths::FileExists(Path))
	{
		OutError = TEXT("No authored region mask for this creature.");
		return false;
	}
	if (!FImageUtils::LoadImage(*Path, OutImage))
	{
		OutError = TEXT("Cannot decode authored region mask.");
		return false;
	}
	// PNG metadata does not determine data-map sampling: these bytes are linear weights.
	OutImage.GammaSpace = EGammaSpace::Linear;
	return AcValidateCreatureRegionMask(OutImage, OutError);
}
