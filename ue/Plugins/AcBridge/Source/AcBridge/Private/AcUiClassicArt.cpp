#include "AcUiClassicArt.h"

#include "AcBridgeLog.h"
#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewRetailArt.h"
#include "AcUiTheme.h"
#include "Components/ProgressBar.h"

#include "Engine/Texture2D.h"
#include "Math/IntVector.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace AcUiClassicArtPrivate
{
	/** Retail's panel ground (re/wire/ui-combat-panel.md, ui-env-panel.md, ui-journal.md). */
	static constexpr uint32 GroundSurfaceId = 0x06004CC2;
	/** The locked frame's images in EFramePiece order (re/wire/ui-toolbar.md: TL C3, T C4, TR BF, L C0, BL C5, B C1, BR C6, R C2). */
	static constexpr uint32 FramePieceIds[] = {
		0x060074C3, 0x060074C4, 0x060074BF, 0x060074C0, 0x060074C2, 0x060074C5, 0x060074C1, 0x060074C6};

	struct FClassicImage
	{
		TStrongObjectPtr<UTexture2D> Texture;
		FSlateBrush Brush;
	};

	static TSharedPtr<FAcRetailUiLibrary> GLibrary;
	static bool bGLibraryTried = false;
	static TMap<uint32, TUniquePtr<FClassicImage>> GImages;
	static TOptional<AcUiClassicArt::FWindowArt> GWindowArt;
	static bool bGWindowArtTried = false;

	static FAcRetailUiLibrary* Library()
	{
		if (!bGLibraryTried)
		{
			bGLibraryTried = true;
			// The retail DAT directory Original View reads (the player's own install); nothing is copied anywhere.
			GLibrary = FAcRetailUiLibrary::Open(AcOriginalView::FDatSource::Resolve(nullptr));
			if (!GLibrary.IsValid())
			{
				UE_LOG(LogAcUi, Display, TEXT("Classic style: retail UI art unavailable (no DATs); the kit's drawing stays"));
			}
		}
		return GLibrary.Get();
	}

	static FClassicImage* MakeImage(const AcCore::FUiSurface& Surface)
	{
		if (Surface.Kind != AcCore::EUiSurfaceKind::Pixels || Surface.Width == 0 || Surface.Height == 0 ||
			Surface.Pixels.size() != static_cast<size_t>(Surface.Width) * Surface.Height)
		{
			return nullptr;
		}
		const int32 Width = static_cast<int32>(Surface.Width);
		const int32 Height = static_cast<int32>(Surface.Height);
		UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8,
			MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), TEXT("AcUiClassicArt")));
		if (!Texture)
		{
			return nullptr;
		}
		// The A8R8G8B8 words are display (sRGB) values in B, G, R, A byte order, as Original View uploads them.
		Texture->SRGB = true;
		Texture->Filter = TF_Bilinear;
		Texture->LODGroup = TEXTUREGROUP_UI;
		Texture->NeverStream = true;
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Surface.Pixels.data(), Surface.Pixels.size() * sizeof(uint32));
		Mip.BulkData.Unlock();
		Texture->UpdateResource();
		FClassicImage* Image = new FClassicImage();
		Image->Texture.Reset(Texture);
		Image->Brush.DrawAs = ESlateBrushDrawType::Image;
		Image->Brush.Tiling = ESlateBrushTileType::NoTile;
		Image->Brush.SetResourceObject(Texture);
		Image->Brush.ImageSize = FVector2D(Width, Height);
		return Image;
	}
}

namespace AcUiClassicArt
{
	const FSlateBrush* FindImage(uint32 SurfaceId)
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		if (const TUniquePtr<FClassicImage>* Found = GImages.Find(SurfaceId))
		{
			return Found->IsValid() ? &(*Found)->Brush : nullptr;
		}
		FClassicImage* Image = nullptr;
		if (FAcRetailUiLibrary* Art = Library())
		{
			if (const AcCore::FUiSurface* Surface = Art->FindImage(SurfaceId))
			{
				Image = MakeImage(*Surface);
			}
		}
		GImages.Add(SurfaceId, TUniquePtr<FClassicImage>(Image));
		return Image ? &Image->Brush : nullptr;
	}

	static UTexture2D* FindIconTexture(uint32 SurfaceId)
	{
		const FSlateBrush* Brush = SurfaceId ? FindImage(SurfaceId) : nullptr;
		return Brush ? Cast<UTexture2D>(Brush->GetResourceObject()) : nullptr;
	}

	UTexture2D* FindSkillIcon(uint32 Skill)
	{
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		return Art ? FindIconTexture(Art->FindSkillIcon(Skill)) : nullptr;
	}

	UTexture2D* FindAttributeIcon(uint32 Attribute, bool bVital)
	{
		// The enum maps retail's character pages read (AcOriginalViewRetailArt.cpp, FindRetailAttributeIcon).
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		return Art ? FindIconTexture(Art->FindEnumId(bVital ? 0x10000003u : 0x10000002u,
			bVital ? Attribute + 1u : Attribute)) : nullptr;
	}

	const FSlateBrush* FindThreeSlice(uint32 LeftId, uint32 MiddleId, uint32 RightId)
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		static TMap<FIntVector, TUniquePtr<FClassicImage>> GSlices;
		const FIntVector Key(static_cast<int32>(LeftId), static_cast<int32>(MiddleId), static_cast<int32>(RightId));
		if (const TUniquePtr<FClassicImage>* Found = GSlices.Find(Key))
		{
			return Found->IsValid() ? &(*Found)->Brush : nullptr;
		}
		FClassicImage* Image = nullptr;
		FAcRetailUiLibrary* Art = Library();
		const AcCore::FUiSurface* Parts[3] = {
			Art ? Art->FindImage(LeftId) : nullptr, Art ? Art->FindImage(MiddleId) : nullptr,
			Art ? Art->FindImage(RightId) : nullptr};
		const bool bAll = Parts[0] && Parts[1] && Parts[2];
		if (bAll && Parts[0]->Height == Parts[1]->Height && Parts[1]->Height == Parts[2]->Height)
		{
			// One strip, left cap then middle then right cap, stretched as a box: the caps keep their width.
			AcCore::FUiSurface Strip;
			Strip.Kind = AcCore::EUiSurfaceKind::Pixels;
			Strip.Height = Parts[0]->Height;
			Strip.Width = Parts[0]->Width + Parts[1]->Width + Parts[2]->Width;
			Strip.Pixels.resize(static_cast<size_t>(Strip.Width) * Strip.Height);
			bool bPixels = true;
			uint32 X = 0;
			for (const AcCore::FUiSurface* Part : Parts)
			{
				bPixels &= Part->Kind == AcCore::EUiSurfaceKind::Pixels;
				for (uint32 Y = 0; bPixels && Y < Part->Height; ++Y)
				{
					FMemory::Memcpy(&Strip.Pixels[Y * Strip.Width + X], &Part->Pixels[Y * Part->Width],
						Part->Width * sizeof(uint32));
				}
				X += Part->Width;
			}
			Image = bPixels ? MakeImage(Strip) : nullptr;
			if (Image)
			{
				Image->Brush.DrawAs = ESlateBrushDrawType::Box;
				Image->Brush.Margin = FMargin(static_cast<float>(Parts[0]->Width) / Strip.Width, 0.0f,
					static_cast<float>(Parts[2]->Width) / Strip.Width, 0.0f);
			}
		}
		GSlices.Add(Key, TUniquePtr<FClassicImage>(Image));
		return Image ? &Image->Brush : nullptr;
	}

	const FWindowArt* FindWindowArt()
	{
		using namespace AcUiClassicArtPrivate;
		if (!bGWindowArtTried)
		{
			bGWindowArtTried = true;
			FWindowArt Art;
			bool bComplete = true;
			if (const FSlateBrush* Ground = FindImage(GroundSurfaceId))
			{
				// The ground repeats under the page, as retail tiles it.
				FClassicImage* Tiled = new FClassicImage(*GImages.FindChecked(GroundSurfaceId));
				Tiled->Brush.Tiling = ESlateBrushTileType::Both;
				GImages.Add(GroundSurfaceId | 0x80000000u, TUniquePtr<FClassicImage>(Tiled));
				Art.Ground = &Tiled->Brush;
				(void)Ground;
			}
			else
			{
				bComplete = false;
			}
			for (int32 Index = 0; Index < static_cast<int32>(EFramePiece::Count); ++Index)
			{
				Art.Pieces[Index] = FindImage(FramePieceIds[Index]);
				bComplete &= Art.Pieces[Index] != nullptr;
			}
			if (bComplete)
			{
				GWindowArt = Art;
			}
			else
			{
				TArray<FString> Missing;
				for (const uint32 Id : {GroundSurfaceId, FramePieceIds[0], FramePieceIds[1], FramePieceIds[2],
					FramePieceIds[3], FramePieceIds[4], FramePieceIds[5], FramePieceIds[6], FramePieceIds[7]})
				{
					const TUniquePtr<FClassicImage>* Found = GImages.Find(Id);
					if (!Found || !Found->IsValid())
					{
						const AcCore::FUiSurface* Surface = Library() ? Library()->FindImage(Id) : nullptr;
						Missing.Add(FString::Printf(TEXT("0x%08X (%s)"), Id, !Surface ? TEXT("not found")
							: *FString::Printf(TEXT("kind %d, %ux%u"), static_cast<int32>(Surface->Kind), Surface->Width,
								Surface->Height)));
					}
				}
				UE_LOG(LogAcUi, Warning, TEXT("Classic style: retail window art incomplete; the kit frame stays. Missing: %s"),
					*FString::Join(Missing, TEXT(", ")));
			}
		}
		return GWindowArt.IsSet() ? &GWindowArt.GetValue() : nullptr;
	}

	bool ApplyMeterStyle(UProgressBar& Bar, EVital Vital, TMap<UProgressBar*, FProgressBarStyle>& StockStyles)
	{
		// re/wire/ui-vitals.md: each meter's fill and background as left, middle, right pieces.
		static constexpr uint32 FillLeft[] = {0x06007481, 0x06007487, 0x0600748D};
		static constexpr uint32 BackgroundLeft[] = {0x0600747E, 0x06007484, 0x0600748A};
		const int32 Index = static_cast<int32>(Vital);
		const bool bClassic = AcUiTheme::GetStyle() == EAcUiStyle::Classic;
		const FSlateBrush* Fill = bClassic
			? FindThreeSlice(FillLeft[Index], FillLeft[Index] + 1, FillLeft[Index] + 2) : nullptr;
		const FSlateBrush* Background = bClassic
			? FindThreeSlice(BackgroundLeft[Index], BackgroundLeft[Index] + 1, BackgroundLeft[Index] + 2) : nullptr;
		if (Fill && Background)
		{
			if (!StockStyles.Contains(&Bar))
			{
				StockStyles.Add(&Bar, Bar.GetWidgetStyle());
			}
			FProgressBarStyle Style = Bar.GetWidgetStyle();
			Style.SetBackgroundImage(*Background);
			Style.SetFillImage(*Fill);
			Bar.SetWidgetStyle(Style);
			Bar.SetFillColorAndOpacity(FLinearColor::White);
			return true;
		}
		if (const FProgressBarStyle* Stock = StockStyles.Find(&Bar))
		{
			Bar.SetWidgetStyle(*Stock);
			StockStyles.Remove(&Bar);
		}
		return false;
	}
}
