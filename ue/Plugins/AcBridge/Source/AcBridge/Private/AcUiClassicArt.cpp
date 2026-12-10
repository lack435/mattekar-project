#include "AcUiClassicArt.h"

#include "AcBridgeLog.h"
#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewRetailArt.h"
#include "AcUiTheme.h"
#include "Components/ProgressBar.h"

#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Math/IntVector.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/Paths.h"
#include "UObject/SoftObjectPath.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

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
		const FSlateBrush* Brush = SurfaceId ? FindImage(SurfaceId) : nullptr;
		return Brush ? Cast<UTexture2D>(Brush->GetResourceObject()) : nullptr;
	}

	/** Retail's icon for the DID, or its Remastered icon outside Classic (FindSkillIcon). */
	static UTexture2D* FindCharacterIcon(uint32 SurfaceId, const UObject* WorldContext)
	{
		if (!SurfaceId)
		{
			return nullptr;
		}
		if (AcUiTheme::GetStyle() != EAcUiStyle::Classic)
		{
			if (UTexture2D* Remastered = AcUiClassicArtPrivate::FindRemasteredIcon(SurfaceId, WorldContext))
			{
				return Remastered;
			}
		}
		return FindIconTexture(SurfaceId);
	}

	UTexture2D* FindSkillIcon(uint32 Skill, const UObject* WorldContext)
	{
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		return Art ? FindCharacterIcon(Art->FindSkillIcon(Skill), WorldContext) : nullptr;
	}

	UTexture2D* FindAttributeIcon(uint32 Attribute, bool bVital, const UObject* WorldContext)
	{
		// The enum maps retail's character pages read (AcOriginalViewRetailArt.cpp, FindRetailAttributeIcon).
		FAcRetailUiLibrary* Art = AcUiClassicArtPrivate::Library();
		return Art ? FindCharacterIcon(Art->FindEnumId(bVital ? 0x10000003u : 0x10000002u,
			bVital ? Attribute + 1u : Attribute), WorldContext) : nullptr;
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
		const uint32* Ids = bDestructive ? Red : Blue;
		const int32 Row = State == EControlState::Pressed ? 1 : State == EControlState::Disabled ? 2 : 0;
		return FindThreeSlice(Ids[Row * 3], Ids[Row * 3 + 1], Ids[Row * 3 + 2]);
	}

	const FSlateBrush* FindTab(bool bOpen)
	{
		// Tab_Blue (layout 0x2100004D): state 0x0C open, 0x0B closed.
		return !IsClassic() ? nullptr : bOpen ? FindThreeSlice(0x06005D92, 0x06005D94, 0x06005D96)
			: FindThreeSlice(0x06005D93, 0x06005D95, 0x06005D97);
	}

	const FSlateBrush* FindScrollTrack()
	{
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
		// The thumb's top, middle and bottom fields: state 1, 2 (rollover) and 3 (pressed).
		const uint32 Offset = State == EControlState::Pressed ? 2 : State == EControlState::Hovered ? 1 : 0;
		return JoinSlices(0x06004C60 + Offset, 0x06004C63 + Offset, 0x06004C66 + Offset, true);
	}

	const FSlateBrush* FindCheckBox(bool bChecked)
	{
		return IsClassic() ? FindImage(bChecked ? 0x0600191A : 0x0600191F) : nullptr;
	}

	const FSlateBrush* FindSelectedRow()
	{
		// The spellbook's selection overlay (0x10000342): a dark bar in a gold edge, its 3-pixel edge kept as it stretches.
		return IsClassic() ? FindVariant(0x06001397, 2, ESlateBrushDrawType::Box, ESlateBrushTileType::NoTile, 3.0f)
			: nullptr;
	}

	const FSlateBrush* FindEmptyItemSlot()
	{
		return IsClassic() ? FindImage(0x06004D20) : nullptr;
	}

	const FSlateBrush* FindGround(EGround Ground)
	{
		using namespace AcUiClassicArtPrivate;
		if (Ground == EGround::Inventory)
		{
			static const FSlateBrush* GInventory = nullptr;
			static bool bGInventoryTried = false;
			if (!bGInventoryTried)
			{
				bGInventoryTried = true;
				// A painted scene, not a texture: stretched to the window, less its own title strip.
				FSlateBrush* Brush = const_cast<FSlateBrush*>(FindVariant(InventoryGroundSurfaceId, 4,
					ESlateBrushDrawType::Image, ESlateBrushTileType::NoTile, 0.0f));
				if (Brush && Brush->ImageSize.Y > InventoryGroundTitleRows)
				{
					Brush->SetUVRegion(FBox2f(FVector2f(0.0f, InventoryGroundTitleRows / Brush->ImageSize.Y),
						FVector2f(1.0f, 1.0f)));
				}
				GInventory = Brush;
			}
			if (GInventory)
			{
				return GInventory;
			}
		}
		const FWindowArt* Art = FindWindowArt();
		return Art ? Art->Ground : nullptr;
	}

	const FWindowArt* FindWindowArt()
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
