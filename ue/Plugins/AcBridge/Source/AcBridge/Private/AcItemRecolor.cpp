#include "AcItemRecolor.h"
#include "AcRuntimeTexture.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"

const FName AcItemRecolor::RegionsParameter(TEXT("RecolorRegions"));
const FName AcItemRecolor::PaletteParameter(TEXT("RecolorPalette"));
const FName AcItemRecolor::IndexScaleParameter(TEXT("RecolorIndexScale"));
const FName AcItemRecolor::PaletteOnParameter(TEXT("RecolorPaletteOn"));
const FName AcItemRecolor::HueParameter(TEXT("RecolorHue"));
const FName AcItemRecolor::HueTableParameter(TEXT("RecolorHueTable"));
const FName AcItemRecolor::HueOnParameter(TEXT("RecolorHueOn"));
const FName AcItemRecolor::SwapParameter(TEXT("RecolorSwap"));
const FName AcItemRecolor::SwapOnParameter(TEXT("RecolorSwapOn"));

static FLinearColor AcRecolorLinearFromArgb(uint32 Argb)
{
	return FLinearColor(FColor(static_cast<uint8>(Argb >> 16), static_cast<uint8>(Argb >> 8), static_cast<uint8>(Argb)));
}

FVector3f AcItemRecolor::Chroma(const FLinearColor& Color)
{
	constexpr float Epsilon = 0.01f;
	const float Sum = Color.R + Color.G + Color.B + 3.0f * Epsilon;
	return FVector3f((Color.R + Epsilon) / Sum, (Color.G + Epsilon) / Sum, (Color.B + Epsilon) / Sum);
}

// A colour's hue and saturation as a luminance-normalised colour (luminance 1), steadied near black.
static FLinearColor AcRecolorHue(const FLinearColor& Color)
{
	constexpr float Epsilon = 0.002f;
	const float Luminance = Color.GetLuminance() + Epsilon;
	return FLinearColor((Color.R + Epsilon) / Luminance, (Color.G + Epsilon) / Luminance, (Color.B + Epsilon) / Luminance);
}

// How saturated an AcHue colour is: its distance from neutral (1, 1, 1), 0 for a grey.
static float AcRecolorSaturation(const FLinearColor& Hue)
{
	return FVector3f(Hue.R - 1.0f, Hue.G - 1.0f, Hue.B - 1.0f).Size();
}

// How much a palette entry changes a colour's hue, 0 (same hue) .. 1 (a different colour).
static float AcRecolorHueChange(const FLinearColor& From, const FLinearColor& To)
{
	const float Gap = FVector3f::Distance(AcItemRecolor::Chroma(From), AcItemRecolor::Chroma(To)) /
		AcItemRecolor::ChromaSigma;
	return 1.0f - FMath::Exp(-0.5f * Gap * Gap);
}

bool AcItemRecolor::BuildRegions(const AcItemReplacement::FRegionMap& Map, TConstArrayView<FColor> Guide, int32 Width,
	int32 Height, FRegions& OutRegions)
{
	OutRegions = {};
	const int32 Size = Map.Size;
	if (Size <= 0 || Map.Indices.Num() != Size * Size || Width <= 0 || Height <= 0 || Guide.Num() != Width * Height)
	{
		return false;
	}
	// Per texel, the authored colour it covers (the mean of its guide pixels).
	TArray<FLinearColor> Authored;
	Authored.Init(FLinearColor::Transparent, Size * Size);
	TArray<int32> Samples;
	Samples.Init(0, Size * Size);
	for (int32 Y = 0; Y < Height; ++Y)
	{
		const int32 Row = FMath::Min(Y * Size / Height, Size - 1) * Size;
		for (int32 X = 0; X < Width; ++X)
		{
			const int32 Texel = Row + FMath::Min(X * Size / Width, Size - 1);
			Authored[Texel] += FLinearColor(Guide[Y * Width + X]);
			++Samples[Texel];
		}
	}
	for (int32 Texel = 0; Texel < Size * Size; ++Texel)
	{
		Authored[Texel] /= static_cast<float>(FMath::Max(Samples[Texel], 1));
	}
	// The local palette: the distinct indices the map shows, in first-seen order.
	TMap<uint16, int32> Local;
	TArray<int32> Entries;
	Entries.Init(INDEX_NONE, Size * Size);
	for (int32 Texel = 0; Texel < Size * Size; ++Texel)
	{
		const uint16 Index = Map.Indices[Texel];
		if (Index == AcItemReplacement::FRegionMap::NoIndex)
		{
			continue;
		}
		if (const int32* Found = Local.Find(Index))
		{
			Entries[Texel] = *Found;
		}
		else
		{
			Entries[Texel] = OutRegions.PaletteIndices.Add(Index);
			Local.Add(Index, Entries[Texel]);
		}
	}
	if (OutRegions.PaletteIndices.IsEmpty())
	{
		return false;
	}
	// Two passes of the guided smoothing over each texel's paletted 3 x 3 neighbourhood (unpaletted texels neither
	// give nor take), as weights per local entry.
	using FWeights = TArray<TPair<int32, float>, TInlineAllocator<4>>;
	TArray<FWeights> Field;
	Field.SetNum(Size * Size);
	for (int32 Texel = 0; Texel < Size * Size; ++Texel)
	{
		if (Entries[Texel] != INDEX_NONE)
		{
			Field[Texel].Emplace(Entries[Texel], 1.0f);
		}
	}
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		TArray<FWeights> Smoothed;
		Smoothed.SetNum(Size * Size);
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				const int32 Texel = Y * Size + X;
				if (Entries[Texel] == INDEX_NONE)
				{
					continue;
				}
				FWeights& Sum = Smoothed[Texel];
				float Total = 0.0f;
				for (int32 NeighbourY = FMath::Max(Y - 1, 0); NeighbourY <= FMath::Min(Y + 1, Size - 1); ++NeighbourY)
				{
					for (int32 NeighbourX = FMath::Max(X - 1, 0); NeighbourX <= FMath::Min(X + 1, Size - 1); ++NeighbourX)
					{
						const int32 Neighbour = NeighbourY * Size + NeighbourX;
						if (Entries[Neighbour] == INDEX_NONE)
						{
							continue;
						}
						const FLinearColor Difference = Authored[Neighbour] - Authored[Texel];
						const float Distance = Difference.R * Difference.R + Difference.G * Difference.G +
							Difference.B * Difference.B;
						const float Weight = FMath::Exp(-Distance / (2.0f * 0.06f * 0.06f));
						Total += Weight;
						for (const TPair<int32, float>& Part : Field[Neighbour])
						{
							TPair<int32, float>* Existing = Sum.FindByPredicate(
								[&Part](const TPair<int32, float>& Entry) { return Entry.Key == Part.Key; });
							if (Existing)
							{
								Existing->Value += Weight * Part.Value;
							}
							else
							{
								Sum.Emplace(Part.Key, Weight * Part.Value);
							}
						}
					}
				}
				for (TPair<int32, float>& Part : Sum)
				{
					Part.Value /= Total;
				}
			}
		}
		Field = MoveTemp(Smoothed);
	}
	OutRegions.Size = Size;
	OutRegions.BasePaletteId = Map.BasePaletteId;
	OutRegions.Texels.SetNum(Size * Size);
	for (int32 Texel = 0; Texel < Size * Size; ++Texel)
	{
		FWeights& Parts = Field[Texel];
		if (Parts.IsEmpty())
		{
			continue;
		}
		Parts.Sort([](const TPair<int32, float>& A, const TPair<int32, float>& B)
		{
			return A.Value > B.Value || (A.Value == B.Value && A.Key < B.Key);
		});
		FRegionTexel& Out = OutRegions.Texels[Texel];
		Out.First = static_cast<uint16>(Parts[0].Key + 1);
		if (Parts.Num() > 1 && Parts[1].Value > 0.0f)
		{
			Out.Second = static_cast<uint16>(Parts[1].Key + 1);
			Out.Weight = static_cast<uint8>(FMath::RoundToInt32(255.0f * Parts[0].Value / (Parts[0].Value + Parts[1].Value)));
		}
	}
	return true;
}

TArray<FLinearColor> AcItemRecolor::BuildPaletteTransforms(const FRegions& Regions, TConstArrayView<uint32> LiveColors,
	TConstArrayView<uint32> DefaultColors)
{
	// Per entry, what the live palette does to the default colour: a brightness change (the luminance ratio), how far
	// it moves the hue, and how much of the default's saturation it keeps. A per-channel live/default ratio is not
	// used: an entry whose default has an almost empty channel (orange-gold has next to no blue) turns that channel's
	// ratio into a large gain, so pale brass recoloured to grey came out blue.
	//
	// Folded into one set of coefficients per entry, so that the smoothing across an entry boundary averages the
	// transformed colours. The kept authored hue is desaturated as far as the palette desaturates the default: the
	// hue weight alone stays well short of 1 for a dark or pale entry (the chroma gap shrinks there), so a purple
	// drumhead recoloured to a black ramp kept a purple cast.
	const int32 Count = FMath::Min(LiveColors.Num(), DefaultColors.Num());
	TArray<FLinearColor> Transforms;
	Transforms.Init(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f), Regions.PaletteIndices.Num());
	constexpr float LuminanceFloor = 0.005f;
	constexpr float SaturationSigma = 0.1f;
	for (int32 Entry = 0; Entry < Regions.PaletteIndices.Num(); ++Entry)
	{
		const int32 Index = Regions.PaletteIndices[Entry];
		if (Index >= Count)
		{
			continue;
		}
		const FLinearColor Live = AcRecolorLinearFromArgb(LiveColors[Index]);
		const FLinearColor Default = AcRecolorLinearFromArgb(DefaultColors[Index]);
		const float Scale = FMath::Clamp((Live.GetLuminance() + LuminanceFloor) / (Default.GetLuminance() + LuminanceFloor),
			0.0f, 8.0f);
		const float HueWeight = LiveColors[Index] == DefaultColors[Index] ? 0.0f : AcRecolorHueChange(Default, Live);
		const FLinearColor LiveHue = AcRecolorHue(Live);
		// The live / default saturation ratio, never above 1 (a palette that only deepens the default's own hue
		// leaves the authored saturation as it is), counted only as far as the default has a hue to lose: a
		// near-grey default's tint is noise, and turning it exactly grey must not strip the authored colour.
		const float DefaultSaturation = AcRecolorSaturation(AcRecolorHue(Default));
		const float SaturationRatio =
			FMath::Min(AcRecolorSaturation(LiveHue) / FMath::Max(DefaultSaturation, KINDA_SMALL_NUMBER), 1.0f);
		const float DefaultHueConfidence = 1.0f - FMath::Exp(-0.5f * FMath::Square(DefaultSaturation / SaturationSigma));
		const float SaturationKept = 1.0f - DefaultHueConfidence * (1.0f - SaturationRatio);
		const float AuthoredKept = (1.0f - HueWeight) * SaturationKept;
		const float GreyShare = (1.0f - HueWeight) * (1.0f - SaturationKept);
		FLinearColor& Transform = Transforms[Entry];
		Transform.R = (LiveHue.R * HueWeight + GreyShare) * Scale;
		Transform.G = (LiveHue.G * HueWeight + GreyShare) * Scale;
		Transform.B = (LiveHue.B * HueWeight + GreyShare) * Scale;
		Transform.A = AuthoredKept * Scale;
	}
	return Transforms;
}

FLinearColor AcItemRecolor::ApplyPalette(const FLinearColor& Authored, const FRegions& Regions, int32 Texel,
	TConstArrayView<FLinearColor> Transforms)
{
	if (!Regions.Texels.IsValidIndex(Texel))
	{
		return Authored;
	}
	const FRegionTexel& Region = Regions.Texels[Texel];
	if (Region.First == 0 || !Transforms.IsValidIndex(Region.First - 1))
	{
		return Authored;
	}
	FLinearColor Transform = Transforms[Region.First - 1];
	if (Region.Second != 0 && Transforms.IsValidIndex(Region.Second - 1))
	{
		Transform = FMath::Lerp(Transforms[Region.Second - 1], Transform, Region.Weight / 255.0f);
	}
	// Keep the authored hue where the palette keeps the default's, take the live hue at the authored texel's own
	// brightness where it changes it, then apply the entry's brightness change.
	FLinearColor Color = Authored * Transform.A + FLinearColor(Transform.R, Transform.G, Transform.B) * Authored.GetLuminance();
	// Past full brightness, scale the colour down rather than clipping each channel, so a strong tint keeps its hue
	// instead of washing out to white.
	const float Brightest = FMath::Max3(Color.R, Color.G, Color.B);
	if (Brightest > 1.0f)
	{
		Color /= Brightest;
	}
	Color = Color.GetClamped();
	Color.A = Authored.A;
	return Color;
}

void AcItemRecolor::ShiftHue(FColor& Color, const AcItemReplacement::FSurfaceTint& Tint)
{
	const FLinearColor Hsv = FLinearColor(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f, 1.0f).LinearRGBToHSV();
	const float FromBase = FMath::Abs(FMath::FindDeltaAngleDegrees(Hsv.R, Tint.BaseHue));
	const float Weight = (1.0f - FMath::SmoothStep(30.0f, 60.0f, FromBase)) * FMath::SmoothStep(0.08f, 0.2f, Hsv.G);
	if (Weight <= 0.0f)
	{
		return;
	}
	FLinearColor Shifted = Hsv;
	Shifted.R = FMath::Fmod(Hsv.R + FMath::FindDeltaAngleDegrees(Tint.BaseHue, Tint.VariantHue) + 360.0f, 360.0f);
	const FLinearColor Rgb = Shifted.HSVToLinearRGB();
	const FLinearColor Authored(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f, 1.0f);
	const FLinearColor Result = FMath::Lerp(Authored, Rgb, Weight);
	Color.R = static_cast<uint8>(FMath::RoundToInt32(FMath::Clamp(Result.R, 0.0f, 1.0f) * 255.0f));
	Color.G = static_cast<uint8>(FMath::RoundToInt32(FMath::Clamp(Result.G, 0.0f, 1.0f) * 255.0f));
	Color.B = static_cast<uint8>(FMath::RoundToInt32(FMath::Clamp(Result.B, 0.0f, 1.0f) * 255.0f));
}

// A Width x Height data texture of Format holding Bytes, read texel by texel (Load) and never filtered or mipped.
static UTexture2D* AcRecolorDataTexture(int32 Width, int32 Height, EPixelFormat Format, const void* Bytes, int64 ByteCount)
{
	if (Width <= 0 || Height <= 0 || ByteCount != static_cast<int64>(Width) * Height * GPixelFormats[Format].BlockBytes)
	{
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, Format);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = false;
	Texture->Filter = TF_Nearest;
	Texture->NeverStream = true;
	void* Mip = Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Mip, Bytes, ByteCount);
	Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	return Texture;
}

UTexture2D* AcItemRecolor::CreateRegionsTexture(const FRegions& Regions, float& OutIndexScale)
{
	OutIndexScale = 255.0f;
	if (!Regions.IsValid())
	{
		return nullptr;
	}
	// Eight bits an entry hold all but a rare item's local palette; the rest take sixteen.
	if (Regions.PaletteIndices.Num() < 255)
	{
		TArray<FColor> Texels;
		Texels.Reserve(Regions.Texels.Num());
		for (const FRegionTexel& Texel : Regions.Texels)
		{
			Texels.Emplace(static_cast<uint8>(Texel.First), static_cast<uint8>(Texel.Second), Texel.Weight, 255);
		}
		return AcRecolorDataTexture(Regions.Size, Regions.Size, PF_B8G8R8A8, Texels.GetData(), Texels.Num() * sizeof(FColor));
	}
	OutIndexScale = 65535.0f;
	TArray<uint16> Texels;
	Texels.Reserve(Regions.Texels.Num() * 4);
	for (const FRegionTexel& Texel : Regions.Texels)
	{
		// The weight in 255ths, as the eight-bit form stores it: 255 x 257 = 65535.
		Texels.Append({Texel.First, Texel.Second, static_cast<uint16>(Texel.Weight * 257), 65535});
	}
	return AcRecolorDataTexture(Regions.Size, Regions.Size, PF_A16B16G16R16, Texels.GetData(), Texels.Num() * sizeof(uint16));
}

UTexture2D* AcItemRecolor::CreatePaletteTexture(TConstArrayView<FLinearColor> Transforms)
{
	return AcRecolorDataTexture(Transforms.Num(), 1, PF_A32B32G32R32F, Transforms.GetData(), Transforms.Num() * sizeof(FLinearColor));
}

UTexture2D* AcItemRecolor::CreateHueTexture(TConstArrayView<uint8> Entries, int32 Width, int32 Height)
{
	return Entries.Num() == Width * Height ? AcRecolorDataTexture(Width, Height, PF_G8, Entries.GetData(), Entries.Num()) : nullptr;
}

UTexture2D* AcItemRecolor::CreateHueTableTexture(TConstArrayView<AcItemReplacement::FSurfaceTint> Table)
{
	TArray<FLinearColor> Texels;
	for (const AcItemReplacement::FSurfaceTint& Tint : Table)
	{
		Texels.Emplace(Tint.BaseHue, Tint.VariantHue, 0.0f, 0.0f);
	}
	return AcRecolorDataTexture(Texels.Num(), 1, PF_A32B32G32R32F, Texels.GetData(), Texels.Num() * sizeof(FLinearColor));
}

UTexture2D* AcItemRecolor::CreateSwapTexture(TConstArrayView<int32> Source, int32 Width, int32 Height)
{
	if (Width <= 0 || Height <= 0 || Source.Num() != Width * Height)
	{
		return nullptr;
	}
	TArray<uint16> Texels;
	Texels.Reserve(Source.Num() * 2);
	for (const int32 Pixel : Source)
	{
		const int32 Clamped = FMath::Clamp(Pixel, 0, Source.Num() - 1);
		const float U = (Clamped % Width + 0.5f) / Width;
		const float V = (Clamped / Width + 0.5f) / Height;
		Texels.Append({static_cast<uint16>(FMath::RoundToInt32(U * 65535.0f)),
			static_cast<uint16>(FMath::RoundToInt32(V * 65535.0f))});
	}
	return AcRecolorDataTexture(Width, Height, PF_G16R16, Texels.GetData(), Texels.Num() * sizeof(uint16));
}

bool AcItemRecolor::DrawsRecolor(const UMaterialInterface& Material)
{
	float Value = 0.0f;
	return Material.GetScalarParameterValue(FHashedMaterialParameterInfo(PaletteOnParameter), Value);
}

void AcItemRecolor::SetPalette(UMaterialInstanceDynamic& Material, UTexture2D* Regions, float IndexScale,
	UTexture2D* Palette)
{
	const bool bOn = Regions && Palette;
	if (bOn)
	{
		Material.SetTextureParameterValue(RegionsParameter, Regions);
		Material.SetTextureParameterValue(PaletteParameter, Palette);
		Material.SetScalarParameterValue(IndexScaleParameter, IndexScale);
	}
	Material.SetScalarParameterValue(PaletteOnParameter, bOn ? 1.0f : 0.0f);
}

void AcItemRecolor::SetHue(UMaterialInstanceDynamic& Material, UTexture2D* Hue, UTexture2D* Table)
{
	const bool bOn = Hue && Table;
	if (bOn)
	{
		Material.SetTextureParameterValue(HueParameter, Hue);
		Material.SetTextureParameterValue(HueTableParameter, Table);
	}
	Material.SetScalarParameterValue(HueOnParameter, bOn ? 1.0f : 0.0f);
}

void AcItemRecolor::SetSwap(UMaterialInstanceDynamic& Material, UTexture2D* Swap)
{
	if (Swap)
	{
		Material.SetTextureParameterValue(SwapParameter, Swap);
	}
	Material.SetScalarParameterValue(SwapOnParameter, Swap ? 1.0f : 0.0f);
}
