#include "AcOriginalViewRetailArt.h"

#include "AcBridgeLog.h"
#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcUiLayoutState.h"
#include "AcPaperDollPortrait.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include <string>

// FAcRetailUiLibrary: the retail UI's layouts, images, fonts, strings and enum maps read from the player's DATs.

static constexpr uint32 GAcUiMasterPropertyId = 0x39000001u;
static constexpr uint32 GAcUiMasterEnumMapId = 0x25000000u;
static constexpr uint32 GAcUiStringTableCategory = 4;
static constexpr uint32 GAcUiStringTableIdHighByte = 0x23;
// Retail's item slot layout (DBObj::GetByEnum(0x10000038, 5)), and an item list's property naming its slot.
static constexpr uint32 GAcUiItemSlotLayoutId = 0x21000037u;

static const AcCore::FUiLayoutElement* FindRetailElement(const std::vector<AcCore::FUiLayoutElement>& Elements,
	uint32 Key)
{
	for (const AcCore::FUiLayoutElement& Element : Elements)
	{
		if (Element.Key == Key)
		{
			return &Element;
		}
		if (const AcCore::FUiLayoutElement* Found = FindRetailElement(Element.Children, Key))
		{
			return Found;
		}
	}
	return nullptr;
}

TSharedPtr<FAcRetailUiLibrary> FAcRetailUiLibrary::Open(const AcOriginalView::FDatSource& Source)
{
	if (Source.Directory.IsEmpty())
	{
		return nullptr;
	}
	TSharedPtr<FAcRetailUiLibrary> Library = MakeShared<FAcRetailUiLibrary>();
	if (!Source.Open(Library->Portal, TEXT("client_portal.dat")) ||
		!Source.Open(Library->Language, TEXT("client_local_English.dat"))
		|| !Library->Portal.ReadBytes(GAcUiMasterPropertyId, Library->PropertyTable))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Original View retail UI art unavailable: the DATs in %s did not open."), *Source.Directory);
		return nullptr;
	}
	return Library;
}

const AcCore::FUiLayoutDat* FAcRetailUiLibrary::FindLayout(uint32 LayoutId)
{
	if (const TUniquePtr<AcCore::FUiLayoutDat>* Found = Layouts.Find(LayoutId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiLayoutDat> Layout = MakeUnique<AcCore::FUiLayoutDat>();
	std::vector<uint8_t> Bytes;
	if (!Language.ReadBytes(LayoutId, Bytes) || !AcCore::DecodeUiLayoutDat(Bytes.data(), Bytes.size(),
		PropertyTable.data(), PropertyTable.size(), *Layout) || Layout->Id != LayoutId)
	{
		Layout.Reset();
	}
	return Layouts.Add(LayoutId, MoveTemp(Layout)).Get();
}

static bool DecodeRetailJpeg(AcCore::FUiSurface& Surface)
{
	FImage Image;
	if (!FImageUtils::DecompressImage(Surface.Jpeg.data(), static_cast<int64>(Surface.Jpeg.size()), Image) ||
		Image.Format != ERawImageFormat::BGRA8 || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		return false;
	}
	Surface.Width = static_cast<uint32>(Image.SizeX);
	Surface.Height = static_cast<uint32>(Image.SizeY);
	Surface.Kind = AcCore::EUiSurfaceKind::Pixels;
	Surface.Pixels.resize(static_cast<size_t>(Image.SizeX) * Image.SizeY);
	FMemory::Memcpy(Surface.Pixels.data(), Image.RawData.GetData(), Image.RawData.Num());
	Surface.Jpeg = {};
	return true;
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindImage(uint32 SurfaceId)
{
	if (const TUniquePtr<AcCore::FUiSurface>* Found = Images.Find(SurfaceId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiSurface> Surface = MakeUnique<AcCore::FUiSurface>();
	std::vector<uint8_t> Bytes;
	if (!Portal.ReadBytes(SurfaceId, Bytes) || !AcCore::DecodeUiSurface(Bytes.data(), Bytes.size(), *Surface)
		|| (Surface->Kind == AcCore::EUiSurfaceKind::Jpeg && !DecodeRetailJpeg(*Surface)))
	{
		Surface.Reset();
	}
	return Images.Add(SurfaceId, MoveTemp(Surface)).Get();
}

const AcCore::FUiFont* FAcRetailUiLibrary::FindFont(uint32 FontId)
{
	if (const TUniquePtr<AcCore::FUiFont>* Found = Fonts.Find(FontId))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiFont> Font = MakeUnique<AcCore::FUiFont>();
	std::vector<uint8_t> Bytes;
	if (!Portal.ReadBytes(FontId, Bytes) || !AcCore::DecodeUiFont(Bytes.data(), Bytes.size(), *Font))
	{
		Font.Reset();
	}
	return Fonts.Add(FontId, MoveTemp(Font)).Get();
}

uint32 FAcRetailUiLibrary::FindEnumId(uint32 Category, uint32 Value)
{
	const auto LoadMap = [this](uint32 MapId, uint32 Key) -> const AcCore::FUiEnumIdMap*
	{
		if (const TUniquePtr<AcCore::FUiEnumIdMap>* Found = EnumMaps.Find(Key))
		{
			return Found->Get();
		}
		TUniquePtr<AcCore::FUiEnumIdMap> Map = MakeUnique<AcCore::FUiEnumIdMap>();
		std::vector<uint8_t> Bytes;
		if (!MapId || !Portal.ReadBytes(MapId, Bytes) || !AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), *Map))
		{
			Map.Reset();
		}
		return EnumMaps.Add(Key, MoveTemp(Map)).Get();
	};
	// The master map (keyed 0 here: no category is 0) names each category's map.
	const AcCore::FUiEnumIdMap* Master = LoadMap(GAcUiMasterEnumMapId, 0);
	const AcCore::FUiEnumIdMap* Map = Master ? LoadMap(Master->FindId(Category), Category) : nullptr;
	return Map ? Map->FindId(Value) : 0;
}

bool FAcRetailUiLibrary::FindBarberArt(uint32 Heritage, uint32 Gender, TArray<uint32>& OutHair,
	TArray<uint32>& OutEyes, uint32& OutSkin, uint32& OutEnvironmentSetup)
{
	const FIntPoint Key(static_cast<int32>(Heritage), static_cast<int32>(Gender));
	if (!BarberSwatches.Contains(Key))
	{
		AcCore::FBarberCatalog Catalog;
		TOptional<AcCore::FBarberSwatches>& Entry = BarberSwatches.Add(Key);
		if (Catalog.Load(Portal, Heritage, Gender))
		{
			Entry = Catalog.ReadSwatches(Portal);
		}
	}
	const TOptional<AcCore::FBarberSwatches>& Entry = BarberSwatches.FindChecked(Key);
	if (!Entry)
	{
		return false;
	}
	OutHair = TArray<uint32>(Entry->Hair.data(), static_cast<int32>(Entry->Hair.size()));
	OutEyes = TArray<uint32>(Entry->Eyes.data(), static_cast<int32>(Entry->Eyes.size()));
	OutSkin = Entry->Skin;
	OutEnvironmentSetup = Entry->EnvironmentSetupId;
	return true;
}

bool FAcRetailUiLibrary::FindPaperDollPose(int32 Heritage, FAcOriginalViewDollPose& OutPose)
{
	// gmPaperDollUI's pose animation and camera by heritage (UpdateForRace; re/wire/ui-paperdoll.md).
	constexpr uint32 IdCategory = 7;
	const uint32 PoseEnum = Heritage == 12 ? 0x10000011u : Heritage == 13 ? 0x10000013u : 0x10000005u;
	switch (Heritage)
	{
	case 6:
	case 7:
		OutPose.Camera = FVector(0.12, -3.0, 0.88);
		break;
	case 8:
		OutPose.Camera = FVector(0.12, -3.4, 1.0);
		break;
	case 9:
	case 12:
	case 13:
		OutPose.Camera = FVector(0.12, -3.4, 0.88);
		break;
	default:
		OutPose.Camera = FVector(0.12, -2.4, 0.88);
		break;
	}
	const uint32 AnimationId = FindEnumId(IdCategory, PoseEnum);
	TArray<FAcOriginalViewDollPose::FPart>* Parts = DollFrames.Find(AnimationId);
	if (!Parts)
	{
		Parts = &DollFrames.Add(AnimationId);
		std::vector<uint8_t> Bytes;
		AcCore::FDatAnimation Animation;
		if (AnimationId && Portal.ReadBytes(AnimationId, Bytes) &&
			AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation) && !Animation.Frames.empty())
		{
			// The doll holds frame 1 (set_sequence_animation's low frame), the last when there is no second.
			const AcCore::FDatAnimationFrame& Held = Animation.Frames[FMath::Min<size_t>(1, Animation.Frames.size() - 1)];
			for (const AcCore::FDatFrame& Frame : Held.Parts)
			{
				Parts->Add({FVector(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z),
					FQuat(Frame.X, Frame.Y, Frame.Z, Frame.W).GetNormalized()});
			}
		}
	}
	OutPose.Parts = *Parts;
	return !Parts->IsEmpty();
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindEnumImage(uint32 Category, uint32 Value)
{
	const uint32 SurfaceId = FindEnumId(Category, Value);
	const AcCore::FUiSurface* Surface = SurfaceId ? FindImage(SurfaceId) : nullptr;
	return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
}

std::u16string FAcRetailUiLibrary::FindString(uint32 StringId, uint32 TableReference,
	const std::map<uint32_t, std::u16string>& Values)
{
	// A layout names the table by data id; code names it by enum, in the string-table category.
	const uint32 TableId = (TableReference >> 24) == GAcUiStringTableIdHighByte ? TableReference
		: FindEnumId(GAcUiStringTableCategory, TableReference);
	if (!TableId)
	{
		return std::u16string();
	}
	const TUniquePtr<AcCore::FUiStringTable>* Found = StringTables.Find(TableId);
	if (!Found)
	{
		TUniquePtr<AcCore::FUiStringTable> Table = MakeUnique<AcCore::FUiStringTable>();
		std::vector<uint8_t> Bytes;
		if (!Language.ReadBytes(TableId, Bytes) || !AcCore::FUiStringTable::Decode(Bytes.data(), Bytes.size(), *Table))
		{
			Table.Reset();
		}
		Found = &StringTables.Add(TableId, MoveTemp(Table));
	}
	const AcCore::FUiStringRow* Row = *Found ? (*Found)->FindRow(StringId) : nullptr;
	return Row ? AcCore::RenderUiString(*Row, Values) : std::u16string();
}

const AcCore::FUiLayoutElement* FAcRetailUiLibrary::FindSlotTemplate(uint32 SlotKey)
{
	return FindTemplate(GAcUiItemSlotLayoutId, SlotKey);
}

const AcCore::FUiLayoutElement* FAcRetailUiLibrary::FindTemplate(uint32 LayoutId, uint32 Key)
{
	const uint64 CacheKey = (static_cast<uint64>(LayoutId) << 32) | Key;
	if (const TUniquePtr<AcCore::FUiLayoutElement>* Found = SlotTemplates.Find(CacheKey))
	{
		return Found->Get();
	}
	TUniquePtr<AcCore::FUiLayoutElement> Resolved = MakeUnique<AcCore::FUiLayoutElement>();
	const AcCore::FUiLayoutDat* Layout = FindLayout(LayoutId);
	const AcCore::FUiLayoutElement* Element = Layout ? FindRetailElement(Layout->Elements, Key) : nullptr;
	const AcCore::FUiLayoutLookup Lookup = [this](uint32_t Id) { return FindLayout(Id); };
	if (!Element || !AcCore::ResolveUiLayoutTree(*Element, Lookup, *Resolved))
	{
		Resolved.Reset();
	}
	return SlotTemplates.Add(CacheKey, MoveTemp(Resolved)).Get();
}

const AcCore::FUiSurface* FAcRetailUiLibrary::FindItemIcon(const AcCore::FUiItemIconSource& Item)
{
	const FItemIconKey Key(Item.Icon, Item.Underlay, Item.Overlay, Item.ItemType, Item.Effects, Item.bIsPlayer, Item.bSpell,
		Item.SpellPowerLevel, Item.SpellBitfield, Item.bDrawBackdrop);
	if (const TUniquePtr<AcCore::FUiSurface>* Found = ItemIcons.Find(Key))
	{
		return Found->Get();
	}
	return ItemIcons.Add(Key, MakeUnique<AcCore::FUiSurface>(AcCore::ComposeUiItemIcon(Item, MakeItemIconArt()))).Get();
}

AcCore::FUiSurface FAcRetailUiLibrary::ComposeDragIcon(const AcCore::FUiItemIconSource& Item)
{
	return AcCore::ComposeUiDragIcon(Item, MakeItemIconArt());
}

AcCore::FUiItemIconArt FAcRetailUiLibrary::MakeItemIconArt()
{
	AcCore::FUiItemIconArt Art;
	Art.FindImage = [this](uint32_t SurfaceId) -> const AcCore::FUiSurface*
	{
		const AcCore::FUiSurface* Surface = FindImage(SurfaceId);
		return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
	};
	Art.FindEnumImage = [this](uint32_t Category, uint32_t Value) { return FindEnumImage(Category, Value); };
	return Art;
}

AcCore::FUiPanelResources FAcRetailUiLibrary::MakeResources()
{
	AcCore::FUiPanelResources Resources;
	Resources.FindImage = [this](uint32_t SurfaceId)
	{
		const AcCore::FUiSurface* Surface = FindImage(SurfaceId);
		return Surface && Surface->Kind == AcCore::EUiSurfaceKind::Pixels ? Surface : nullptr;
	};
	Resources.FindFont = [this](uint32_t FontId) { return FindFont(FontId); };
	Resources.FindString = [this](uint32_t StringId, uint32_t TableReference) { return FindString(StringId, TableReference); };
	Resources.FindAtlases = [this](const AcCore::FUiFont& Font)
	{
		const AcCore::FUiFontMetrics& Metrics = Font.GetMetrics();
		return AcCore::FUiFontAtlases{Metrics.ForegroundSurface ? FindImage(Metrics.ForegroundSurface) : nullptr,
			Metrics.BackgroundSurface ? FindImage(Metrics.BackgroundSurface) : nullptr};
	};
	return Resources;
}
