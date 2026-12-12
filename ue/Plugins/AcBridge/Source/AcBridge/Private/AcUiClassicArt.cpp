#include "AcUiClassicArt.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewRetailArt.h"
#include "AcUiTheme.h"
#include "Components/ProgressBar.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Math/IntVector.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/Paths.h"
#include "UObject/SoftObjectPath.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#include <algorithm>

namespace AcUiClassicArtPrivate
{
	/**
	 * Retail's textured ("munged") ground: the gameplay root's and the journal's (layouts 0x21000005, 0x21000066),
	 * a brown earth that tiles; the flat dark panel ground (re/wire/ui-combat-panel.md) is its fallback.
	 */
	static constexpr uint32 TexturedGroundSurfaceId = 0x060022BA;
	static constexpr uint32 GroundSurfaceId = 0x06004CC2;
	/**
	 * The floating panel's resizable frame (layout 0x2100006E, PanelTopLeftCorner..PanelRightBorder: a 5-pixel bronze
	 * bevel) in EFramePiece order: one corner image for all four, then the top, left, right and bottom edges.
	 */
	static constexpr uint32 FramePieceIds[] = {
		0x06006129, 0x0600612A, 0x06006129, 0x0600612B, 0x0600612D, 0x06006129, 0x0600612C, 0x06006129};
	/** The panel title's box (TitleBackground, 276 x 25) and the inventory's ground (InvBackgroundImage, 300 x 362). */
	static constexpr uint32 TitleBarSurfaceId = 0x06004CFA;
	static constexpr uint32 InventoryGroundSurfaceId = 0x06004D0A;
	/** The inventory ground's own title strip (its top rows), which the frame's title box replaces. */
	static constexpr float InventoryGroundTitleRows = 26.0f;

	struct FClassicImage
	{
		TStrongObjectPtr<UTexture2D> Texture;
		FSlateBrush Brush;
	};

	static TSharedPtr<FAcRetailUiLibrary> GLibrary;
	static bool bGLibraryTried = false;
	static TMap<uint32, TUniquePtr<FClassicImage>> GImages;
	/** Retail's character icons, their black ground cleared (KeyIconBackground). */
	static TMap<uint32, TUniquePtr<FClassicImage>> GIcons;
	/** A native session's own DATs, for the skills its server's table adds (FindSessionSkillIcon). */
	struct FSessionArt
	{
		AcOriginalView::FDatSourceTracker Source;
		TSharedPtr<FAcRetailUiLibrary> Library;
		/** Its skill icons by DID, their black ground cleared, as GIcons. */
		TMap<uint32, TUniquePtr<FClassicImage>> Icons;
	};
	static FSessionArt GSessionArt;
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

	/**
	 * Clear the black an icon was drawn on (retail's character icons are opaque, made for its black lists): every
	 * near-black texel reachable from the border goes clear, and the texels beside it fade with their brightness, so
	 * the icon's antialiased rim keeps a soft edge on any ground.
	 */
	static void KeyIconBackground(TArray<uint32>& Pixels, int32 Width, int32 Height)
	{
		// Retail's grounds are black or nearly (the vitals' corners are 5).
		static constexpr uint32 BackgroundMax = 8;
		static constexpr uint32 RimFull = 28;
		const auto Brightness = [&Pixels](int32 Index)
		{
			const uint32 Word = Pixels[Index];
			return FMath::Max3(Word & 0xFFu, (Word >> 8) & 0xFFu, (Word >> 16) & 0xFFu);
		};
		TArray<bool> Clear;
		Clear.SetNumZeroed(Pixels.Num());
		TArray<int32> Open;
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				if (X == 0 || Y == 0 || X == Width - 1 || Y == Height - 1)
				{
					Open.Add(Y * Width + X);
				}
			}
		}
		while (Open.Num() > 0)
		{
			const int32 Index = Open.Pop(EAllowShrinking::No);
			if (Clear[Index] || Brightness(Index) > BackgroundMax)
			{
				continue;
			}
			Clear[Index] = true;
			const int32 X = Index % Width;
			const int32 Y = Index / Width;
			if (X > 0) { Open.Add(Index - 1); }
			if (X < Width - 1) { Open.Add(Index + 1); }
			if (Y > 0) { Open.Add(Index - Width); }
			if (Y < Height - 1) { Open.Add(Index + Width); }
		}
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 Index = Y * Width + X;
				uint32 Alpha = 255;
				if (Clear[Index])
				{
					Alpha = 0;
				}
				else if ((X > 0 && Clear[Index - 1]) || (X < Width - 1 && Clear[Index + 1]) ||
					(Y > 0 && Clear[Index - Width]) || (Y < Height - 1 && Clear[Index + Width]))
				{
					Alpha = FMath::Min<uint32>(255, Brightness(Index) * 255 / RimFull);
				}
				uint32 Rgb = Pixels[Index] & 0x00FFFFFFu;
				if (Alpha > 0 && Alpha < 255)
				{
					// The rim was matted on black: take that out, so blending at this alpha does not darken it twice.
					Rgb = 0;
					for (int32 Shift = 0; Shift < 24; Shift += 8)
					{
						const uint32 Channel = (Pixels[Index] >> Shift) & 0xFFu;
						Rgb |= FMath::Min<uint32>(255, Channel * 255 / Alpha) << Shift;
					}
				}
				Pixels[Index] = Rgb | (Alpha << 24);
			}
		}
	}

	static FClassicImage* MakeImage(const AcCore::FUiSurface& Surface, bool bKeyIconBackground = false)
	{
		if (Surface.Kind != AcCore::EUiSurfaceKind::Pixels || Surface.Width == 0 || Surface.Height == 0 ||
			Surface.Pixels.size() != static_cast<size_t>(Surface.Width) * Surface.Height)
		{
			return nullptr;
		}
		const int32 Width = static_cast<int32>(Surface.Width);
		const int32 Height = static_cast<int32>(Surface.Height);
		TArray<uint32> Pixels(Surface.Pixels.data(), static_cast<int32>(Surface.Pixels.size()));
		if (bKeyIconBackground)
		{
			KeyIconBackground(Pixels, Width, Height);
		}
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
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(uint32));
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

	/** A loaded Remastered icon and the provider path it came from: a catalog change moves the path and reloads it. */
	struct FRemasteredIcon
	{
		FString Path;
		/** A preview file's modification time, so a refined final shows on the next row build. */
		FDateTime FileStamp{FDateTime::MinValue()};
		TStrongObjectPtr<UTexture2D> Texture;
	};
	static TMap<uint32, FRemasteredIcon> GRemasteredIcons;

#if !UE_BUILD_SHIPPING
	/**
	 * #7662: an icon batch in review is seen in place before it is promoted. Set to an art-lab batch's final/ folder,
	 * an icon whose <DID>.png is there (0x060002C8.png) is shown from it, sized as promotion sizes it.
	 */
	static TAutoConsoleVariable<FString> CVarIconPreview(TEXT("ac.Ui.IconPreview"), TEXT(""),
		TEXT("Folder of icon finals (<DID>.png, an art-lab batch's final/) the Character window shows outside Classic "
			 "in place of retail's, before they are promoted. Empty: off."));
	static constexpr int32 PreviewResolution = 256;

	static UTexture2D* FindPreviewIcon(uint32 SurfaceId)
	{
		const FString Folder = CVarIconPreview.GetValueOnGameThread();
		if (Folder.IsEmpty())
		{
			return nullptr;
		}
		const FString File = FPaths::Combine(Folder, FString::Printf(TEXT("0x%08X.png"), SurfaceId));
		// A missing file is not cached, so a final written later is picked up; a replaced one reloads by its stamp.
		const FDateTime FileStamp = IFileManager::Get().GetTimeStamp(*File);
		if (FileStamp == FDateTime::MinValue())
		{
			GRemasteredIcons.Remove(SurfaceId);
			return nullptr;
		}
		if (FRemasteredIcon* Found = GRemasteredIcons.Find(SurfaceId);
			Found && Found->Path == File && Found->FileStamp == FileStamp)
		{
			return Found->Texture.Get();
		}
		UTexture2D* Texture = nullptr;
		FImage Source;
		if (FImageUtils::LoadImage(*File, Source))
		{
			// The finals are 1024 px: drawn at 24 without mips they alias, so take the promoted payload's size.
			FImage Sized;
			Source.ResizeTo(Sized, PreviewResolution, PreviewResolution, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			Texture = FImageUtils::CreateTexture2DFromImage(Sized);
			if (Texture)
			{
				Texture->LODGroup = TEXTUREGROUP_UI;
				Texture->Filter = TF_Trilinear;
			}
		}
		FRemasteredIcon& Entry = GRemasteredIcons.Add(SurfaceId);
		Entry.Path = File;
		Entry.FileStamp = FileStamp;
		Entry.Texture.Reset(Texture);
		return Texture;
	}
#endif

	/** The promoted Remastered icon for retail's DID (its item provider) while Interface Art is Remastered, else null. */
	static UTexture2D* FindRemasteredIcon(uint32 SurfaceId, const UObject* WorldContext)
	{
		check(IsInGameThread());
#if !UE_BUILD_SHIPPING
		if (!CVarIconPreview.GetValueOnGameThread().IsEmpty())
		{
			return FindPreviewIcon(SurfaceId);
		}
#endif
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		const UMattekarRenditionSubsystem* Rendition =
			GameInstance ? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
		if (!Rendition)
		{
			return nullptr;
		}
		// Interface Art resolves per icon from the player's requested rendition, as the inventory's icons do.
		EMattekarRenditionChoiceV1 Requested = EMattekarRenditionChoiceV1::Classic;
		for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::InterfaceArt)
			{
				Requested = Family.Requested;
			}
		}
		FMattekarRenditionAssetResolution Resolution;
		if (Requested == EMattekarRenditionChoiceV1::Classic ||
			!Rendition->ResolveAcPortalIcon(SurfaceId, EMattekarRenditionIconUsage::Item, Requested, Resolution) ||
			Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Remastered)
		{
			return nullptr;
		}
		if (FRemasteredIcon* Found = GRemasteredIcons.Find(SurfaceId); Found && Found->Path == Resolution.ObjectPath)
		{
			return Found->Texture.Get();
		}
		// Small UI textures, loaded once each the first time the window shows them.
		UTexture2D* Texture = Cast<UTexture2D>(FSoftObjectPath(Resolution.ObjectPath).TryLoad());
		if (!Texture)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Remastered icon 0x%08X did not load from %s; retail's stays"), SurfaceId,
				*Resolution.ObjectPath);
		}
		FRemasteredIcon& Entry = GRemasteredIcons.Add(SurfaceId);
		Entry.Path = Resolution.ObjectPath;
		Entry.Texture.Reset(Texture);
		return Texture;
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
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		if (!SurfaceId)
		{
			return nullptr;
		}
		const TUniquePtr<FClassicImage>* Found = GIcons.Find(SurfaceId);
		if (!Found)
		{
			FClassicImage* Image = nullptr;
			if (FAcRetailUiLibrary* Art = Library())
			{
				if (const AcCore::FUiSurface* Surface = Art->FindImage(SurfaceId))
				{
					Image = MakeImage(*Surface, true);
				}
			}
			Found = &GIcons.Add(SurfaceId, TUniquePtr<FClassicImage>(Image));
		}
		return Found->IsValid() ? (*Found)->Texture.Get() : nullptr;
	}

	/** The Remastered icon for the DID while Interface Art is Remastered (any theme), else retail's (FindSkillIcon). */
	static UTexture2D* FindCharacterIcon(uint32 SurfaceId, const UObject* WorldContext)
	{
		if (!SurfaceId)
		{
			return nullptr;
		}
		if (UTexture2D* Remastered = AcUiClassicArtPrivate::FindRemasteredIcon(SurfaceId, WorldContext))
		{
			return Remastered;
		}
		return FindIconTexture(SurfaceId);
	}

	/**
	 * The session's own icon for a skill from its DATs (a native session's server DAT directory): the skill table's icon
	 * and the image it names, both read from those DATs. Null for a retail session or a skill the table lacks.
	 */
	static UTexture2D* FindSessionSkillIcon(uint32 Skill, const AcOriginalView::FDatSource& Session)
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		if (!Session.bNative || Session.Directory.IsEmpty())
		{
			return nullptr;
		}
		// A new directory, a server overlay reset or new portal records (a DAT download in world) drop the decoded
		// table and images; the library reads them again on next use.
		if (GSessionArt.Source.Refresh(Session, /*bReloadOnPortalRecords=*/true))
		{
			GSessionArt.Icons.Reset();
			GSessionArt.Library = FAcRetailUiLibrary::Open(Session);
		}
		FAcRetailUiLibrary* Art = GSessionArt.Library.Get();
		const uint32 SurfaceId = Art ? Art->FindSkillIcon(Skill) : 0u;
		if (!SurfaceId)
		{
			return nullptr;
		}
		const TUniquePtr<FClassicImage>* Found = GSessionArt.Icons.Find(SurfaceId);
		if (!Found)
		{
			const AcCore::FUiSurface* Surface = Art->FindImage(SurfaceId);
			Found = &GSessionArt.Icons.Add(SurfaceId, TUniquePtr<FClassicImage>(Surface ? MakeImage(*Surface, true) : nullptr));
		}
		return Found->IsValid() ? (*Found)->Texture.Get() : nullptr;
	}

	UTexture2D* FindSkillIcon(uint32 Skill, const AcOriginalView::FDatSource& Session, const UObject* WorldContext)
	{
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		if (UTexture2D* Icon = Art ? FindCharacterIcon(Art->FindSkillIcon(Skill), WorldContext) : nullptr)
		{
			return Icon;
		}
		// A server's own skill table (Dark Destiny re-adds retail's retired weapon skills) names skills retail's lacks.
		return FindSessionSkillIcon(Skill, Session);
	}

	UTexture2D* FindSkillIcon(uint32 Skill, const UObject* WorldContext)
	{
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const FAcBridgeReader* Reader = Bridge ? Bridge->GetReader() : nullptr;
		return FindSkillIcon(Skill, Reader && Reader->IsNative() ? AcOriginalView::FDatSource::Resolve(Reader)
			: AcOriginalView::FDatSource{}, WorldContext);
	}

	UTexture2D* FindAttributeIcon(uint32 Attribute, bool bVital, const UObject* WorldContext)
	{
		// The enum maps retail's character pages read (AcOriginalViewRetailArt.cpp, FindRetailAttributeIcon).
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		return Art ? FindCharacterIcon(Art->FindEnumId(bVital ? 0x10000003u : 0x10000002u,
			bVital ? Attribute + 1u : Attribute), WorldContext) : nullptr;
	}

	UTexture2D* FindItemOverlay(uint32 OverlayDid, uint32 UiEffects)
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		if (!OverlayDid)
		{
			return nullptr;
		}
		// Only the effect's lowest bit picks its art, so that is all the key needs.
		const uint32 EffectBit = UiEffects & (~UiEffects + 1u);
		static TMap<TPair<uint32, uint32>, TUniquePtr<FClassicImage>> GOverlays;
		const TPair<uint32, uint32> Key(OverlayDid, EffectBit);
		if (const TUniquePtr<FClassicImage>* Found = GOverlays.Find(Key))
		{
			return Found->IsValid() ? (*Found)->Texture.Get() : nullptr;
		}
		FClassicImage* Image = nullptr;
		FAcRetailUiLibrary* Art = Library();
		const AcCore::FUiSurface* Overlay = Art ? Art->FindImage(OverlayDid) : nullptr;
		if (Overlay && Overlay->Kind == AcCore::EUiSurfaceKind::Pixels &&
			std::find(Overlay->Pixels.begin(), Overlay->Pixels.end(), 0xFFFFFFFFu) != Overlay->Pixels.end())
		{
			AcCore::FUiItemIconSource Item;
			Item.Overlay = OverlayDid;
			Item.Effects = EffectBit;
			AcCore::FUiItemIconArt Lookups;
			Lookups.FindImage = [Art](uint32_t SurfaceId) -> const AcCore::FUiSurface*
			{
				const AcCore::FUiSurface* Surface = Art->FindImage(SurfaceId);
				return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
			};
			Lookups.FindEnumImage = [Art](uint32_t Category, uint32_t Value) { return Art->FindEnumImage(Category, Value); };
			Image = MakeImage(AcCore::ComposeUiItemOverlay(Item, Lookups));
			if (Image)
			{
				// Pixel art, as the inventory's other icon layers draw it.
				Image->Texture->Filter = TF_Nearest;
				Image->Texture->UpdateResource();
			}
		}
		GOverlays.Add(Key, TUniquePtr<FClassicImage>(Image));
		return Image ? Image->Texture.Get() : nullptr;
	}

	/**
	 * Three images joined into one box brush whose end pieces keep their size while the middle stretches: across when
	 * they share a height, or down (bVertical) when they share a width. Cached by the three ids and the direction.
	 */
	static const FSlateBrush* JoinSlices(uint32 FirstId, uint32 MiddleId, uint32 LastId, bool bVertical)
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		static TMap<FIntVector4, TUniquePtr<FClassicImage>> GSlices;
		const FIntVector4 Key(static_cast<int32>(FirstId), static_cast<int32>(MiddleId), static_cast<int32>(LastId),
			bVertical ? 1 : 0);
		if (const TUniquePtr<FClassicImage>* Found = GSlices.Find(Key))
		{
			return Found->IsValid() ? &(*Found)->Brush : nullptr;
		}
		FClassicImage* Image = nullptr;
		FAcRetailUiLibrary* Art = Library();
		const AcCore::FUiSurface* Parts[3] = {
			Art ? Art->FindImage(FirstId) : nullptr, Art ? Art->FindImage(MiddleId) : nullptr,
			Art ? Art->FindImage(LastId) : nullptr};
		bool bJoinable = Parts[0] && Parts[1] && Parts[2];
		for (int32 Index = 0; bJoinable && Index < 3; ++Index)
		{
			bJoinable = Parts[Index]->Kind == AcCore::EUiSurfaceKind::Pixels &&
				Parts[Index]->Pixels.size() == static_cast<size_t>(Parts[Index]->Width) * Parts[Index]->Height &&
				(bVertical ? Parts[Index]->Width == Parts[0]->Width : Parts[Index]->Height == Parts[0]->Height);
		}
		if (bJoinable)
		{
			AcCore::FUiSurface Strip;
			Strip.Kind = AcCore::EUiSurfaceKind::Pixels;
			Strip.Width = bVertical ? Parts[0]->Width : Parts[0]->Width + Parts[1]->Width + Parts[2]->Width;
			Strip.Height = bVertical ? Parts[0]->Height + Parts[1]->Height + Parts[2]->Height : Parts[0]->Height;
			Strip.Pixels.resize(static_cast<size_t>(Strip.Width) * Strip.Height);
			uint32 Offset = 0;
			for (const AcCore::FUiSurface* Part : Parts)
			{
				for (uint32 Y = 0; Y < Part->Height; ++Y)
				{
					const uint32 X = bVertical ? 0 : Offset;
					const uint32 Row = bVertical ? Offset + Y : Y;
					FMemory::Memcpy(&Strip.Pixels[Row * Strip.Width + X], &Part->Pixels[Y * Part->Width],
						Part->Width * sizeof(uint32));
				}
				Offset += bVertical ? Part->Height : Part->Width;
			}
			Image = MakeImage(Strip);
			if (Image)
			{
				Image->Brush.DrawAs = ESlateBrushDrawType::Box;
				Image->Brush.Margin = bVertical
					? FMargin(0.0f, static_cast<float>(Parts[0]->Height) / Strip.Height, 0.0f,
						static_cast<float>(Parts[2]->Height) / Strip.Height)
					: FMargin(static_cast<float>(Parts[0]->Width) / Strip.Width, 0.0f,
						static_cast<float>(Parts[2]->Width) / Strip.Width, 0.0f);
			}
		}
		GSlices.Add(Key, TUniquePtr<FClassicImage>(Image));
		return Image ? &Image->Brush : nullptr;
	}

	const FSlateBrush* FindThreeSlice(uint32 LeftId, uint32 MiddleId, uint32 RightId)
	{
		return JoinSlices(LeftId, MiddleId, RightId, false);
	}

	/** One image redrawn as Draw (tiled, or a box with Margin pixels kept at each edge), cached by id and use. */
	static const FSlateBrush* FindVariant(uint32 SurfaceId, uint32 Use, ESlateBrushDrawType::Type Draw,
		ESlateBrushTileType::Type Tiling, float MarginPixels)
	{
		using namespace AcUiClassicArtPrivate;
		static TMap<TPair<uint32, uint32>, TUniquePtr<FClassicImage>> GVariants;
		const TPair<uint32, uint32> Key(SurfaceId, Use);
		if (const TUniquePtr<FClassicImage>* Found = GVariants.Find(Key))
		{
			return Found->IsValid() ? &(*Found)->Brush : nullptr;
		}
		FClassicImage* Variant = nullptr;
		if (FindImage(SurfaceId))
		{
			Variant = new FClassicImage(*GImages.FindChecked(SurfaceId));
			Variant->Brush.DrawAs = Draw;
			Variant->Brush.Tiling = Tiling;
			const FVector2D Size = Variant->Brush.ImageSize;
			if (MarginPixels > 0.0f && Size.X > 0.0 && Size.Y > 0.0)
			{
				Variant->Brush.Margin = FMargin(MarginPixels / Size.X, MarginPixels / Size.Y, MarginPixels / Size.X,
					MarginPixels / Size.Y);
			}
		}
		GVariants.Add(Key, TUniquePtr<FClassicImage>(Variant));
		return Variant ? &Variant->Brush : nullptr;
	}

	static bool IsClassic()
	{
		return AcUiTheme::GetStyle() == EAcUiStyle::Classic;
	}

	static bool IsAuthoredArtOn();
	static const FSlateBrush* FindAuthored(const TCHAR* Name, ESlateBrushDrawType::Type Draw,
		ESlateBrushTileType::Type Tiling, const FVector2D& DisplaySize, const FMargin& MarginPixels);

	const FSlateBrush* FindBarButton(EControlState State, bool bDestructive)
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		// Button_BlueBar and Button_RedBar (layout 0x21000040): left, middle and right of state 1 (normal, and hover:
		// retail's rollover changes the label only), 3 (pressed) and 0x0D (ghosted).
		static constexpr uint32 Blue[] = {0x060074A9, 0x060074AC, 0x060074AF, 0x060074A8, 0x060074AB, 0x060074AE,
			0x060074A7, 0x060074AA, 0x060074AD};
		static constexpr uint32 Red[] = {0x06004C96, 0x06004C99, 0x06004C9C, 0x06004C95, 0x06004C98, 0x06004C9B,
			0x06004C94, 0x06004C97, 0x06004C9A};
		const int32 Row = State == EControlState::Pressed ? 1 : State == EControlState::Disabled ? 2 : 0;
		if (IsAuthoredArtOn())
		{
			// The authored bar: enamel in a thin gold line, its line and gloss kept as it stretches.
			static const TCHAR* const Names[] = {TEXT("ButtonBlue"), TEXT("ButtonBluePressed"), TEXT("ButtonBlueDisabled"),
				TEXT("ButtonRed"), TEXT("ButtonRedPressed"), TEXT("ButtonRedDisabled")};
			if (const FSlateBrush* Authored = FindAuthored(Names[(bDestructive ? 3 : 0) + Row], ESlateBrushDrawType::Box,
				ESlateBrushTileType::NoTile, FVector2D(32.0, 20.0), FMargin(8.0f, 12.0f, 8.0f, 12.0f)))
			{
				return Authored;
			}
		}
		const uint32* Ids = bDestructive ? Red : Blue;
		return FindThreeSlice(Ids[Row * 3], Ids[Row * 3 + 1], Ids[Row * 3 + 2]);
	}

	const FSlateBrush* FindHoverGlow()
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		static TUniquePtr<AcUiClassicArtPrivate::FClassicImage> GGlow;
		if (!GGlow)
		{
			// A faint white light that falls off softly from the middle (a Gaussian, eased to nothing at the rim, so no edge
			// shows), tinted by whoever draws it.
			// Its alpha is zero: drawn with premultiplied alpha it adds its colour to what is under it, as retail's
			// rollover lights a bar button.
			static constexpr int32 Size = 64;
			static const FLinearColor Light = FLinearColor::White;
			static constexpr float Peak = 0.32f;
			static constexpr float Spread = 3.0f;
			const float Rim = FMath::Exp(-Spread);
			UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8,
				MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), TEXT("AcUiClassicHoverGlow")));
			if (!Texture)
			{
				return nullptr;
			}
			Texture->SRGB = false;
			Texture->Filter = TF_Bilinear;
			Texture->LODGroup = TEXTUREGROUP_UI;
			Texture->NeverStream = true;
			FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
			FColor* Pixels = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
			for (int32 Y = 0; Y < Size; ++Y)
			{
				for (int32 X = 0; X < Size; ++X)
				{
					const float DX = (X + 0.5f) / Size * 2.0f - 1.0f;
					const float DY = (Y + 0.5f) / Size * 2.0f - 1.0f;
					const float Fall = FMath::Max(0.0f, (FMath::Exp(-Spread * (DX * DX + DY * DY)) - Rim) / (1.0f - Rim));
					const FLinearColor Added = Light * (Peak * Fall);
					Pixels[Y * Size + X] = FColor(static_cast<uint8>(FMath::RoundToInt(Added.R * 255.0f)),
						static_cast<uint8>(FMath::RoundToInt(Added.G * 255.0f)), static_cast<uint8>(FMath::RoundToInt(Added.B * 255.0f)), 0);
				}
			}
			Mip.BulkData.Unlock();
			Texture->UpdateResource();
			GGlow = MakeUnique<AcUiClassicArtPrivate::FClassicImage>();
			GGlow->Texture.Reset(Texture);
			GGlow->Brush.DrawAs = ESlateBrushDrawType::Image;
			GGlow->Brush.Tiling = ESlateBrushTileType::NoTile;
			GGlow->Brush.SetResourceObject(Texture);
			GGlow->Brush.ImageSize = FVector2D(Size, Size);
		}
		return &GGlow->Brush;
	}

	const FSlateBrush* FindTab(bool bOpen)
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		if (IsAuthoredArtOn())
		{
			// The authored tab: a thin gold line with cut top corners, its corners kept as it stretches across.
			if (const FSlateBrush* Authored = FindAuthored(bOpen ? TEXT("TabOpen") : TEXT("TabClosed"),
				ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile, FVector2D(46.0, 25.0),
				FMargin(34.0f, 0.0f, 34.0f, 0.0f)))
			{
				return Authored;
			}
		}
		// Tab_Blue (layout 0x2100004D): state 0x0C open, 0x0B closed.
		return bOpen ? FindThreeSlice(0x06005D92, 0x06005D94, 0x06005D96)
			: FindThreeSlice(0x06005D93, 0x06005D95, 0x06005D97);
	}

	const FSlateBrush* FindTabRule()
	{
		return IsClassic() && IsAuthoredArtOn() && FindTab(true) ? FindAuthored(TEXT("TabRule"),
			ESlateBrushDrawType::Image, ESlateBrushTileType::Horizontal, FVector2D(16.0, 2.0), FMargin(0.0f)) : nullptr;
	}

	const FSlateBrush* FindScrollTrack()
	{
		if (IsClassic() && IsAuthoredArtOn())
		{
			// The authored track: a gold chain, repeating down the bar.
			if (const FSlateBrush* Chain = FindAuthored(TEXT("ScrollTrack"), ESlateBrushDrawType::Image,
				ESlateBrushTileType::Vertical, FVector2D(16.0, 24.0), FMargin(0.0f)))
			{
				return Chain;
			}
		}
		// VScrollbar_16 (layout 0x2100003E): its own image under the thumb.
		return IsClassic() ? FindVariant(0x06004C5F, 1, ESlateBrushDrawType::Image, ESlateBrushTileType::Vertical, 0.0f)
			: nullptr;
	}

	const FSlateBrush* FindScrollThumb(EControlState State)
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		if (IsAuthoredArtOn())
		{
			// The authored thumb: a lapis bar on end in its gold line, its ends kept as it stretches.
			const TCHAR* Name = State == EControlState::Pressed ? TEXT("ScrollThumbPressed")
				: State == EControlState::Hovered ? TEXT("ScrollThumbHovered") : TEXT("ScrollThumb");
			if (const FSlateBrush* Authored = FindAuthored(Name, ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile,
				FVector2D(16.0, 32.0), FMargin(0.0f, 8.0f, 0.0f, 8.0f)))
			{
				return Authored;
			}
		}
		// The thumb's top, middle and bottom fields: state 1, 2 (rollover) and 3 (pressed).
		const uint32 Offset = State == EControlState::Pressed ? 2 : State == EControlState::Hovered ? 1 : 0;
		return JoinSlices(0x06004C60 + Offset, 0x06004C63 + Offset, 0x06004C66 + Offset, true);
	}

	const FSlateBrush* FindCheckBox(bool bChecked)
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		if (IsAuthoredArtOn())
		{
			// The authored check box is its gem alone, lit or dull; both or neither.
			const FSlateBrush* On = FindAuthored(TEXT("CheckOn"), ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile,
				FVector2D(16.0, 16.0), FMargin(0.0f));
			const FSlateBrush* Off = FindAuthored(TEXT("CheckOff"), ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile,
				FVector2D(16.0, 16.0), FMargin(0.0f));
			if (On && Off)
			{
				return bChecked ? On : Off;
			}
		}
		return FindImage(bChecked ? 0x0600191A : 0x0600191F);
	}

	const FSlateBrush* FindSelectedRow()
	{
		if (IsClassic() && IsAuthoredArtOn())
		{
			// The authored selection: a dark bar in a thin gold line, its line kept as it stretches.
			if (const FSlateBrush* Authored = FindAuthored(TEXT("SelectedRow"), ESlateBrushDrawType::Box,
				ESlateBrushTileType::NoTile, FVector2D(100.0, 16.0), FMargin(8.0f, 8.0f, 8.0f, 8.0f)))
			{
				return Authored;
			}
		}
		// The spellbook's selection overlay (0x10000342): a dark bar in a gold edge, its 3-pixel edge kept as it stretches.
		return IsClassic() ? FindVariant(0x06001397, 2, ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile, 3.0f)
			: nullptr;
	}

	const FSlateBrush* FindParchment()
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		if (IsAuthoredArtOn())
		{
			// The authored parchment, seamless, tiled at its two texels a unit.
			if (const FSlateBrush* Authored = FindAuthored(TEXT("GroundParchment"), ESlateBrushDrawType::Image,
				ESlateBrushTileType::Both, FVector2D(256.0, 256.0), FMargin(0.0f)))
			{
				return Authored;
			}
		}
		return FindVariant(0x0600126F, 1, ESlateBrushDrawType::Image, ESlateBrushTileType::Both, 0.0f);
	}

	/**
	 * #7687: Mattekar's authored Classic kit (ue/SourceArt/Mattekar/UI/ClassicKit, tools/interface_art/classic_kit.py),
	 * which Classic prefers to retail's art piece by piece. ac.Ui.ClassicArt 0 shows retail's throughout, to compare.
	 */
	static const FWindowArt* FindRetailWindowArt();

	static void OnClassicArtChanged(IConsoleVariable* Variable)
	{
		(void)Variable;
		AcUiTheme::Reload();
	}

	static TAutoConsoleVariable<int32> CVarClassicArt(
		TEXT("ac.Ui.ClassicArt"),
		1,
		TEXT("The Classic theme's window art: 1 (the default) Mattekar's authored kit where a piece has one, 0 retail's "
			"art from the player's game files throughout. Repainted at once."),
		FConsoleVariableDelegate::CreateStatic(&OnClassicArtChanged),
		ECVF_Default);

	static bool IsAuthoredArtOn()
	{
		return CVarClassicArt.GetValueOnGameThread() != 0;
	}

	/** One authored piece as a brush drawn at DisplaySize layout units; null when its texture is not in the build. */
	static const FSlateBrush* FindAuthored(const TCHAR* Name, ESlateBrushDrawType::Type Draw,
		ESlateBrushTileType::Type Tiling, const FVector2D& DisplaySize, const FMargin& MarginPixels = FMargin(0.0f))
	{
		using namespace AcUiClassicArtPrivate;
		check(IsInGameThread());
		static TMap<FString, TUniquePtr<FClassicImage>> GAuthored;
		if (const TUniquePtr<FClassicImage>* Found = GAuthored.Find(Name))
		{
			return Found->IsValid() ? &(*Found)->Brush : nullptr;
		}
		const FString Asset = FString::Printf(TEXT("/Game/Mattekar/UI/ClassicKit/T_ClassicKit_%s.T_ClassicKit_%s"), Name, Name);
		UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Asset, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Texture)
		{
			// Not remembered: a piece imported while the editor runs is found on the next ask.
			return nullptr;
		}
#if WITH_EDITOR
		// The editor builds a loaded texture in the background and shows a small stand-in meanwhile; a brush made
		// then kept drawing the stand-in (a fine smear for the ground, square title corners). Finish it first.
		if (Texture->IsCompiling())
		{
			FTextureCompilingManager::Get().FinishCompilation({Texture});
		}
#endif
		FClassicImage* Image = new FClassicImage();
		Image->Texture.Reset(Texture);
		Image->Brush.SetResourceObject(Texture);
		Image->Brush.DrawAs = Draw;
		Image->Brush.Tiling = Tiling;
		Image->Brush.ImageSize = DisplaySize;
		// The kit is drawn at two texels a unit, so a piece's texels follow from its display size. The texture's
		// own size is not used: in the editor it reads wrong until the texture has compiled, which made the
		// margins overlap on a fresh launch (a seam through every tab).
		static constexpr double TexelsPerUnit = 2.0;
		const double Width = DisplaySize.X * TexelsPerUnit;
		const double Height = DisplaySize.Y * TexelsPerUnit;
		if (Width > 0.0 && Height > 0.0)
		{
			Image->Brush.Margin = FMargin(MarginPixels.Left / Width, MarginPixels.Top / Height,
				MarginPixels.Right / Width, MarginPixels.Bottom / Height);
		}
		GAuthored.Add(Name, TUniquePtr<FClassicImage>(Image));
		return &Image->Brush;
	}

	/** The authored earth tiles at this many layout units: large enough that its slabs read, and seldom repeat. */
	static const FVector2D AuthoredGroundTile(640.0, 640.0);

	/** The authored frame and title box, complete or not at all; each piece's retail fallback is the whole set. */
	static const FWindowArt* FindAuthoredWindowArt()
	{
		static TOptional<FWindowArt> GArt;
		// An incomplete set is tried again now and then, not every paint: a piece imported meanwhile (the editor)
		// takes over without a restart, and a kit that is not there costs one lookup a few seconds.
		static constexpr double RetrySeconds = 5.0;
		static double GLastTry = -RetrySeconds;
		const double Now = FPlatformTime::Seconds();
		if (!GArt.IsSet() && Now - GLastTry >= RetrySeconds)
		{
			GLastTry = Now;
			// The frame's moulding draws 5 units thick, as retail's, at two texels a unit; the title
			// box 26 units tall, its cut corners and gold edge kept as it stretches.
			static const FVector2D Frame(5.0, 5.0);
			static const TCHAR* const PieceNames[] = {TEXT("FrameTopLeft"), TEXT("FrameTop"), TEXT("FrameTopRight"),
				TEXT("FrameLeft"), TEXT("FrameRight"), TEXT("FrameBottomLeft"), TEXT("FrameBottom"), TEXT("FrameBottomRight")};
			FWindowArt Art;
			bool bComplete = true;
			Art.Ground = FindAuthored(TEXT("GroundEarth"), ESlateBrushDrawType::Image, ESlateBrushTileType::Both,
				AuthoredGroundTile);
			bComplete &= Art.Ground != nullptr;
			Art.TitleBar = FindAuthored(TEXT("TitleBar"), ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile,
				FVector2D(100.0, 26.0), FMargin(18.0f, 18.0f, 18.0f, 18.0f));
			bComplete &= Art.TitleBar != nullptr;
			// The edges repeat along their length (each piece wraps end to end) rather than stretch, so the moulding's
			// grain keeps its scale on a window of any size.
			static const FVector2D Across(96.0, 5.0);
			static const FVector2D Down(5.0, 96.0);
			for (int32 Index = 0; Index < static_cast<int32>(EFramePiece::Count); ++Index)
			{
				const EFramePiece Which = static_cast<EFramePiece>(Index);
				const bool bAcross = Which == EFramePiece::Top || Which == EFramePiece::Bottom;
				const bool bDown = Which == EFramePiece::Left || Which == EFramePiece::Right;
				Art.Pieces[Index] = FindAuthored(PieceNames[Index], ESlateBrushDrawType::Image,
					bAcross ? ESlateBrushTileType::Horizontal : bDown ? ESlateBrushTileType::Vertical
						: ESlateBrushTileType::NoTile,
					bAcross ? Across : bDown ? Down : Frame);
				bComplete &= Art.Pieces[Index] != nullptr;
			}
			if (bComplete)
			{
				GArt = Art;
			}
		}
		return GArt.IsSet() ? &GArt.GetValue() : nullptr;
	}

	const FWindowArt* FindWindowArt()
	{
		if (IsAuthoredArtOn())
		{
			if (const FWindowArt* Authored = FindAuthoredWindowArt())
			{
				return Authored;
			}
		}
		return FindRetailWindowArt();
	}

	const FSlateBrush* FindEmptyItemSlot()
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		// The authored well is a dark recess between thin raised dividers: a grid of empty slots reads as fine lines.
		const FSlateBrush* Well = IsAuthoredArtOn() ? FindAuthored(TEXT("SlotWell"), ESlateBrushDrawType::Image,
			ESlateBrushTileType::NoTile, FVector2D(36.0, 36.0), FMargin(0.0f)) : nullptr;
		return Well ? Well : FindImage(0x06004D20);
	}

	/** Retail's inventory ground from the player's DATs: a painted scene stretched to the window, less its title strip. */
	static const FSlateBrush* FindRetailInventoryGround()
	{
		using namespace AcUiClassicArtPrivate;
		static const FSlateBrush* GInventory = nullptr;
		static bool bGInventoryTried = false;
		if (!bGInventoryTried)
		{
			bGInventoryTried = true;
			FSlateBrush* Brush = const_cast<FSlateBrush*>(FindVariant(InventoryGroundSurfaceId, 4,
				ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile, 0.0f));
			if (Brush && Brush->ImageSize.Y > InventoryGroundTitleRows)
			{
				Brush->SetUVRegion(FBox2f(FVector2f(0.0f, InventoryGroundTitleRows / Brush->ImageSize.Y),
					FVector2f(1.0f, 1.0f)));
			}
			GInventory = Brush;
		}
		return GInventory;
	}

	const FSlateBrush* FindGround(EGround Ground)
	{
		const FWindowArt* Authored = IsAuthoredArtOn() ? FindAuthoredWindowArt() : nullptr;
		if (Ground == EGround::Inventory)
		{
			// The inventory's ground is a painted stone cave stretched to the window, as retail's; with no authored
			// cave it is retail's, piece by piece, before any window's shared ground.
			if (Authored)
			{
				if (const FSlateBrush* Cave = FindAuthored(TEXT("GroundInventory"), ESlateBrushDrawType::Image,
					ESlateBrushTileType::NoTile, FVector2D(384.0, 512.0)))
				{
					return Cave;
				}
			}
			if (const FSlateBrush* RetailCave = FindRetailInventoryGround())
			{
				return RetailCave;
			}
		}
		if (Authored)
		{
			return Authored->Ground;
		}
		const FWindowArt* Art = FindRetailWindowArt();
		return Art ? Art->Ground : nullptr;
	}

	/** The authored radar (the disc, its ring, a blank plaque), complete or not at all; tried again as the window art is. */
	static const FRadarArt* FindAuthoredRadarArt()
	{
		static TOptional<FRadarArt> GArt;
		static constexpr double RetrySeconds = 5.0;
		static double GLastTry = -RetrySeconds;
		const double Now = FPlatformTime::Seconds();
		if (!GArt.IsSet() && Now - GLastTry >= RetrySeconds)
		{
			GLastTry = Now;
			const FWindowArt* Window = FindAuthoredWindowArt();
			FRadarArt Art;
			// The disc and ring are drawn 280 units across (the radar's own size), the plaque 22 x 20, at two texels a unit.
			Art.Disc = FindAuthored(TEXT("RadarDisc"), ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile,
				FVector2D(280.0, 280.0));
			Art.Ring = FindAuthored(TEXT("RadarRing"), ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile,
				FVector2D(280.0, 280.0));
			const FSlateBrush* Plaque = FindAuthored(TEXT("RadarPlaque"), ESlateBrushDrawType::Image,
				ESlateBrushTileType::NoTile, FVector2D(22.0, 20.0));
			for (const FSlateBrush*& Each : Art.Plaques)
			{
				Each = Plaque;
			}
			// The coordinates stand in the title box's black bar in its gold line.
			Art.CoordinatesPlate = Window ? Window->TitleBar : nullptr;
			if (Art.Disc && Art.Ring && Plaque && Art.CoordinatesPlate)
			{
				GArt = Art;
			}
		}
		return GArt.IsSet() ? &GArt.GetValue() : nullptr;
	}

	/** Retail's radar from the player's DATs (layout 0x21000074, re/wire/ui-radar.md), complete or not at all. */
	static const FRadarArt* FindRetailRadarArt()
	{
		static TOptional<FRadarArt> GArt;
		static bool bGTried = false;
		if (!bGTried)
		{
			bGTried = true;
			FRadarArt Art;
			// Its disc carries its ring; its tokens carry their letters; its coordinates line tiles a dark ground.
			Art.Disc = FindImage(0x06004CC1);
			static constexpr uint32 TokenIds[] = {0x060011FB, 0x06001938, 0x0600193A, 0x0600193C};
			bool bComplete = Art.Disc != nullptr;
			for (int32 Index = 0; Index < 4; ++Index)
			{
				Art.Plaques[Index] = FindImage(TokenIds[Index]);
				bComplete &= Art.Plaques[Index] != nullptr;
			}
			Art.bLetteredPlaques = true;
			Art.CoordinatesPlate = FindVariant(0x06004CC0, 6, ESlateBrushDrawType::Image, ESlateBrushTileType::Both, 0.0f);
			bComplete &= Art.CoordinatesPlate != nullptr;
			if (bComplete)
			{
				GArt = Art;
			}
			else
			{
				UE_LOG(LogAcUi, Warning, TEXT("Classic style: retail radar art incomplete; the radar keeps its own drawing."));
			}
		}
		return GArt.IsSet() ? &GArt.GetValue() : nullptr;
	}

	const FRadarArt* FindRadarArt()
	{
		if (!IsClassic())
		{
			return nullptr;
		}
		if (IsAuthoredArtOn())
		{
			if (const FRadarArt* Authored = FindAuthoredRadarArt())
			{
				return Authored;
			}
		}
		return FindRetailRadarArt();
	}

	/** Retail's window art from the player's DATs: FindWindowArt's fallback while a piece has no authored version. */
	static const FWindowArt* FindRetailWindowArt()
	{
		using namespace AcUiClassicArtPrivate;
		if (!bGWindowArtTried)
		{
			bGWindowArtTried = true;
			FWindowArt Art;
			bool bComplete = true;
			// The ground repeats under the page, as retail tiles it.
			Art.Ground = FindVariant(TexturedGroundSurfaceId, 3, ESlateBrushDrawType::Image, ESlateBrushTileType::Both, 0.0f);
			if (!Art.Ground)
			{
				Art.Ground = FindVariant(GroundSurfaceId, 3, ESlateBrushDrawType::Image, ESlateBrushTileType::Both, 0.0f);
			}
			if (!Art.Ground)
			{
				bComplete = false;
			}
			// The title box keeps its cut corners and its gold edge as it stretches.
			Art.TitleBar = FindVariant(TitleBarSurfaceId, 5, ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile, 0.0f);
			if (FSlateBrush* TitleBar = const_cast<FSlateBrush*>(Art.TitleBar))
			{
				const FVector2D Size = TitleBar->ImageSize;
				TitleBar->Margin = FMargin(10.0f / Size.X, 4.0f / Size.Y, 10.0f / Size.X, 3.0f / Size.Y);
			}
			bComplete &= Art.TitleBar != nullptr;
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
				for (const uint32 Id : {GroundSurfaceId, TitleBarSurfaceId, FramePieceIds[0], FramePieceIds[1], FramePieceIds[2],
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
